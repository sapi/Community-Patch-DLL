// ui_art.cpp - the compositor's UI art switch: records the game's interface textures by pixel hash and substitutes the size in use at bind.
// SPDX-License-Identifier: GPL-3.0-or-later
// Written 2026-12-06 for this repository; see ui_art.h. Compiled into shell_composite.dll and shell/tests/ui_art_test.exe.
//
// Locks: one CRITICAL_SECTION (g_cs) guards the registry, the stores' state and the size in use; one SRWLOCK (g_srw) guards the
// pointer to the bind-side table. g_srw is only ever taken inside g_cs (publishing) or alone (BeginBind), so they cannot deadlock.
// No D3D object is released while either lock is held: every release is collected and done after leaving, so a lifetime object's
// final Release (which takes g_cs) never runs under g_srw, and never re-enters a registry walk. The only D3D call made under a
// lock is AddRef, so g_cs never waits on a D3D lock that a thread running a lifetime object's final Release might hold. File reads and D3D creations run
// outside both locks; their results are installed afterwards, checked against each record's id and the switch epoch.
#include "ui_art.h"
#include "ui_art_format.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <new>
#include <unordered_map>
#include <vector>

namespace
{
	// {8d3f6c1a-5b2e-4f7d-9a41-c6e2b07d3f58}
	const GUID kLifetimeGuid = { 0x8d3f6c1a, 0x5b2e, 0x4f7d, { 0x9a, 0x41, 0xc6, 0xe2, 0xb0, 0x7d, 0x3f, 0x58 } };
	const UINT kSlots = D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT;
	const uint64_t kMaxIndexBytes = 256ull << 20;

	struct Store
	{
		bool loaded;
		std::vector<uint8_t> bytes;
		const UiArtFmt::IndexRecord* recs;   // into bytes (unaligned reads go through memcpy)
		uint32_t count;
	};

	struct TexRec
	{
		uint64_t id;
		uint64_t hash;
		UINT w, h;
		DXGI_FORMAT format;
		D3D11_USAGE usage;
		UINT bind;
		std::vector<void*> views;   // view keys
		ID3D11Texture2D* art;       // owned: the art of size artAt, or null
		int artAt;                  // the size art holds (0: none)
		int tried;                  // the size its art was last loaded for (0: none)
	};
	struct ViewRec
	{
		uint64_t id;
		void* tex;                           // the texture's key
		ID3D11ShaderResourceView* obj;       // the game's view (raw, non-owning)
		D3D11_SHADER_RESOURCE_VIEW_DESC desc;
		ID3D11ShaderResourceView* art;       // owned: the substitute, or null
	};

	// the bind-side table: open addressing, key -> substitute (one reference of sub owned by the table)
	struct Entry { void* key; ID3D11ShaderResourceView* obj; ID3D11ShaderResourceView* sub; };
	struct Table { uint32_t mask; Entry* e; };

	CRITICAL_SECTION g_cs;
	struct CsInit { CsInit() { InitializeCriticalSection(&g_cs); } } g_csInit;
	SRWLOCK g_srw = SRWLOCK_INIT;
	Table* g_table;                 // under g_srw
	volatile LONG g_inUse;          // a size is in use (BeginBind's quick refusal)
	volatile LONG g_recCount;       // textures recorded (OnWrite's quick refusal)

	UiArtEnv g_env;
	Store g_stores[UiArtFmt::kSizeCount];
	std::vector<uint64_t> g_sizes;  // (w << 32 | h) of every store record, sorted
	ID3D11Device* g_dev;            // the first device seen (raw)
	std::unordered_map<void*, TexRec> g_tex;
	std::unordered_map<void*, ViewRec> g_views;
	uint64_t g_nextId = 1;          // never reset: a lifetime object from before a reset never matches
	int g_cur, g_target;
	uint64_t g_epoch;
	void* (*g_keyMap)(void*);
	UiArtCounts g_counts;

	typedef std::vector<IUnknown*> RelList;

#define ALOG(...) do { if (g_env.log) g_env.log(__VA_ARGS__); } while (0)

	struct Lock { Lock() { EnterCriticalSection(&g_cs); } ~Lock() { LeaveCriticalSection(&g_cs); } };

	bool Own() { return g_env.ownFlag && *g_env.ownFlag(); }
	struct OwnScope
	{
		int* f; int old;
		OwnScope() : f(g_env.ownFlag ? g_env.ownFlag() : nullptr), old(0) { if (f) { old = *f; *f = 1; } }
		~OwnScope() { if (f) *f = old; }
	};

	void* Key(void* p) { return g_keyMap ? g_keyMap(p) : p; }

	int SizeIndex(int pct)
	{
		for (int i = 0; i < UiArtFmt::kSizeCount; ++i)
			if (UiArtFmt::kSizes[i] == pct) return i;
		return -1;
	}

	void Rel(RelList& rel, IUnknown* p) { if (p) rel.push_back(p); }   // reserve()d by the callers that hold a lock
	void ReleaseAll(RelList& rel) { for (IUnknown* p : rel) p->Release(); rel.clear(); }

	// ---- the table ------------------------------------------------------------------------------------------------------------
	uint32_t HashPtr(void* p) { return (uint32_t)(((uint64_t)(uintptr_t)p * 0x9E3779B97F4A7C15ull) >> 32); }

	Entry* Lookup(Table* t, void* key)
	{
		if (!t || !key) return nullptr;
		for (uint32_t i = HashPtr(key) & t->mask;; i = (i + 1) & t->mask)
		{
			if (t->e[i].key == key) return &t->e[i];
			if (!t->e[i].key) return nullptr;
		}
	}

	void FreeTable(Table* t)
	{
		if (!t) return;
		for (uint32_t i = 0; i <= t->mask; ++i)
			if (t->e[i].key) t->e[i].sub->Release();
		free(t->e);
		free(t);
	}

	// under g_cs: a table of every view with art (null when none, or out of memory: then everything passes through)
	Table* BuildTable()
	{
		uint32_t n = 0;
		for (auto& kv : g_views)
			if (kv.second.art) ++n;
		if (!n) return nullptr;
		uint32_t cap = 16;
		while (cap < n * 2) cap <<= 1;
		Table* t = (Table*)malloc(sizeof(Table));
		Entry* e = t ? (Entry*)calloc(cap, sizeof(Entry)) : nullptr;
		if (!e)
		{
			free(t);
			InterlockedIncrement(&g_counts.oom);
			ALOG("ui art: out of memory for the bind table: art off until the next change");
			return nullptr;
		}
		t->mask = cap - 1; t->e = e;
		for (auto& kv : g_views)
		{
			if (!kv.second.art) continue;
			uint32_t i = HashPtr(kv.first) & t->mask;
			while (e[i].key) i = (i + 1) & t->mask;
			e[i].key = kv.first; e[i].obj = kv.second.obj; e[i].sub = kv.second.art;
			e[i].sub->AddRef();
		}
		return t;
	}

	// under g_cs: builds the table and swaps it in; returns the old one, to be freed by the caller after leaving g_cs
	Table* Publish()
	{
		Table* nt = BuildTable();
		AcquireSRWLockExclusive(&g_srw);
		Table* old = g_table;
		g_table = nt;
		ReleaseSRWLockExclusive(&g_srw);
		return old;
	}

	// ---- the registry (under g_cs) --------------------------------------------------------------------------------------------
	// drops a texture record and its views' records; true when any art went (the table needs publishing)
	bool DropTex(std::unordered_map<void*, TexRec>::iterator it, RelList& rel)
	{
		bool art = it->second.art != nullptr;
		for (void* vk : it->second.views)
		{
			auto vit = g_views.find(vk);
			if (vit == g_views.end() || vit->second.tex != it->first) continue;
			if (vit->second.art) art = true;
			Rel(rel, vit->second.art);
			g_views.erase(vit);
		}
		Rel(rel, it->second.art);
		g_tex.erase(it);
		g_counts.recorded = (LONG)g_tex.size();
		g_recCount = (LONG)g_tex.size();
		return art;
	}

	bool DropView(std::unordered_map<void*, ViewRec>::iterator vit, RelList& rel)
	{
		auto it = g_tex.find(vit->second.tex);
		if (it != g_tex.end())
		{
			std::vector<void*>& v = it->second.views;
			v.erase(std::remove(v.begin(), v.end(), vit->first), v.end());
		}
		const bool art = vit->second.art != nullptr;
		Rel(rel, vit->second.art);
		g_views.erase(vit);
		return art;
	}

	// what a lifetime object's final Release calls: drops its record when the record is still the one it was attached for
	void OnGone(bool view, void* key, uint64_t id)
	{
		RelList rel;
		Table* old = nullptr;
		{
			Lock l;
			rel.reserve(64);
			bool publish = false;
			if (view)
			{
				auto vit = g_views.find(key);
				if (vit != g_views.end() && vit->second.id == id) publish = DropView(vit, rel);
			}
			else
			{
				auto it = g_tex.find(key);
				if (it != g_tex.end() && it->second.id == id) publish = DropTex(it, rel);
			}
			if (publish) old = Publish();
		}
		FreeTable(old);
		ReleaseAll(rel);
	}

	// one per recorded texture and per recorded view, held by the object's private data
	class Lifetime : public IUnknown
	{
	public:
		Lifetime(bool view, void* key, uint64_t id) : m_ref(1), m_view(view), m_key(key), m_id(id) {}
		HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override
		{
			if (!out) return E_POINTER;
			if (riid == __uuidof(IUnknown)) { *out = static_cast<IUnknown*>(this); AddRef(); return S_OK; }
			*out = nullptr;
			return E_NOINTERFACE;
		}
		ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&m_ref); }
		ULONG STDMETHODCALLTYPE Release() override
		{
			const LONG r = InterlockedDecrement(&m_ref);
			if (r == 0)
			{
				OnGone(m_view, m_key, m_id);
				delete this;
			}
			return (ULONG)r;
		}
	private:
		volatile LONG m_ref;
		bool m_view;
		void* m_key;
		uint64_t m_id;
	};

	// attaches a lifetime object; false (nothing attached) when that fails
	bool Attach(ID3D11DeviceChild* obj, bool view, void* key, uint64_t id)
	{
		Lifetime* l = new (std::nothrow) Lifetime(view, key, id);
		if (!l) return false;
		const HRESULT hr = obj->SetPrivateDataInterface(kLifetimeGuid, l);
		l->Release();   // the object's private data holds it now (on failure this deletes it; its id is not recorded yet)
		return SUCCEEDED(hr);
	}

	// ---- files ----------------------------------------------------------------------------------------------------------------
	enum ReadResult { RD_OK, RD_MISSING, RD_BAD, RD_NOMEM };
	// reads the whole file; with exact != 0 its length must be exactly that (checked before anything is allocated)
	struct Why { char s[48]; };
	void SetWhy(Why* w, const char* s) { snprintf(w->s, sizeof w->s, "%s", s); }
	ReadResult ReadAll(const std::wstring& path, uint64_t maxBytes, uint64_t exact, std::vector<uint8_t>* out, Why* why)
	{
		HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (f == INVALID_HANDLE_VALUE)
		{
			const DWORD e = GetLastError();
			if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) { SetWhy(why, "missing"); return RD_MISSING; }
			snprintf(why->s, sizeof why->s, "unreadable (%lu)", (unsigned long)e);
			return RD_BAD;
		}
		ReadResult r = RD_OK;
		LARGE_INTEGER sz;
		if (!GetFileSizeEx(f, &sz) || sz.QuadPart < 0) { snprintf(why->s, sizeof why->s, "unreadable (%lu)", (unsigned long)GetLastError()); r = RD_BAD; }
		else if ((uint64_t)sz.QuadPart > maxBytes || (exact && (uint64_t)sz.QuadPart != exact)) { SetWhy(why, "wrong length"); r = RD_BAD; }
		else
		{
			try { out->resize((size_t)sz.QuadPart); }
			catch (const std::bad_alloc&) { SetWhy(why, "out of memory"); r = RD_NOMEM; }
			size_t done = 0;
			while (r == RD_OK && done < out->size())
			{
				const DWORD want = (DWORD)std::min<size_t>(out->size() - done, 1u << 24);
				DWORD got = 0;
				if (!ReadFile(f, out->data() + done, want, &got, nullptr) || got == 0) { SetWhy(why, "read error"); r = RD_BAD; }
				done += got;
			}
		}
		CloseHandle(f);
		return r;
	}

	std::wstring StorePath(int pct, const char* name)
	{
		std::wstring p = g_env.storeRoot;
		p += L"\\";
		p += std::to_wstring(pct);
		p += L"\\";
		while (*name) p += (wchar_t)(unsigned char)*name++;
		return p;
	}

	// ---- loading art (outside the locks) --------------------------------------------------------------------------------------
	struct SnapView { void* key; uint64_t id; D3D11_SHADER_RESOURCE_VIEW_DESC desc; };
	struct Snap
	{
		void* key; uint64_t id; uint64_t hash; UINT w, h; DXGI_FORMAT format; D3D11_USAGE usage; UINT bind;
		std::vector<SnapView> views;
	};
	struct LoadedView { void* key; uint64_t id; ID3D11ShaderResourceView* v; };
	struct Loaded { void* key; uint64_t id; ID3D11Texture2D* tex; std::vector<LoadedView> views; };

	enum LoadResult { LA_OK, LA_ABSENT, LA_FAIL, LA_STOP };

	bool Stops(HRESULT hr) { return hr == E_OUTOFMEMORY || hr == DXGI_ERROR_DEVICE_REMOVED; }

	void ReleaseLoaded(Loaded& L)
	{
		for (LoadedView& v : L.views) if (v.v) v.v->Release();
		L.views.clear();
		if (L.tex) L.tex->Release();
		L.tex = nullptr;
	}

	// views on an art texture for each snapshot view; LA_FAIL / LA_STOP release what was made
	LoadResult MakeViews(ID3D11Device* dev, ID3D11Texture2D* tex, const std::vector<SnapView>& views, Loaded* out)
	{
		for (const SnapView& sv : views)
		{
			ID3D11ShaderResourceView* v = nullptr;
			HRESULT hr;
			{
				OwnScope own;
				hr = dev->CreateShaderResourceView(tex, &sv.desc, &v);
			}
			if (FAILED(hr) || !v)
			{
				for (LoadedView& lv : out->views) if (lv.v) lv.v->Release();
				out->views.clear();
				return Stops(hr) ? LA_STOP : LA_FAIL;
			}
			LoadedView lv = { sv.key, sv.id, v };
			try { out->views.push_back(lv); }
			catch (const std::bad_alloc&) { v->Release(); for (LoadedView& x : out->views) x.v->Release(); out->views.clear(); return LA_STOP; }
		}
		return LA_OK;
	}

	// the art of one texture at pct: its index entry, its file, the texture and one view per recorded view
	LoadResult LoadTexArt(ID3D11Device* dev, const Snap& s, int pct, Loaded* out)
	{
		out->key = s.key; out->id = s.id; out->tex = nullptr; out->views.clear();
		const int si = SizeIndex(pct);
		if (si < 0 || !g_stores[si].loaded) return LA_ABSENT;
		const UiArtFmt::IndexRecord* f = UiArtFmt::Find(g_stores[si].recs, g_stores[si].count, s.hash, s.w, s.h, (uint32_t)s.format);
		if (!f) return LA_ABSENT;
		UiArtFmt::IndexRecord rec;
		memcpy(&rec, f, sizeof rec);
		char name[48];
		UiArtFmt::FileName(name, rec.hash, rec.w, rec.h);
		if (!rec.outW || !rec.outH || rec.outW > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || rec.outH > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION)
		{
			ALOG("ui art: %d%%\\%s: size %ux%u refused", pct, name, rec.outW, rec.outH);
			return LA_FAIL;
		}
		if (rec.mips != 1) { ALOG("ui art: %d%%\\%s: a mipped original is not supported yet", pct, name); return LA_FAIL; }
		const uint64_t want = sizeof(UiArtFmt::FileHeader) + UiArtFmt::LevelBytes(rec.outW, rec.outH, 0);   // 64-bit: <= 1 GiB + 32 here
		std::vector<uint8_t> data;
		Why why = {};
		const ReadResult rr = ReadAll(StorePath(pct, name), want, want, &data, &why);
		if (rr == RD_NOMEM) return LA_STOP;
		if (rr != RD_OK) { ALOG("ui art: %d%%\\%s: %s", pct, name, why.s); return LA_FAIL; }
		const char* err = "";
		if (!UiArtFmt::ParseFileHeader(data.data(), data.size(), rec, nullptr, &err)) { ALOG("ui art: %d%%\\%s: %s", pct, name, err); return LA_FAIL; }

		D3D11_TEXTURE2D_DESC td = {};
		td.Width = rec.outW; td.Height = rec.outH; td.MipLevels = 1; td.ArraySize = 1; td.Format = s.format;
		td.SampleDesc.Count = 1; td.Usage = s.usage; td.BindFlags = s.bind;
		D3D11_SUBRESOURCE_DATA sd = { data.data() + sizeof(UiArtFmt::FileHeader), rec.outW * 4, 0 };
		ID3D11Texture2D* tex = nullptr;
		HRESULT hr;
		{
			OwnScope own;
			hr = dev->CreateTexture2D(&td, &sd, &tex);
		}
		if (FAILED(hr) || !tex)
		{
			if (Stops(hr)) return LA_STOP;
			ALOG("ui art: %d%%\\%s: texture refused (%08lx)", pct, name, (unsigned long)hr);
			return LA_FAIL;
		}
		const LoadResult vr = MakeViews(dev, tex, s.views, out);
		if (vr != LA_OK)
		{
			tex->Release();
			if (vr == LA_FAIL) ALOG("ui art: %d%%\\%s: view refused", pct, name);
			return vr;
		}
		out->tex = tex;
		return LA_OK;
	}

	void SnapOf(void* key, const TexRec& t, Snap* s)
	{
		s->key = key; s->id = t.id; s->hash = t.hash; s->w = t.w; s->h = t.h; s->format = t.format; s->usage = t.usage; s->bind = t.bind;
		s->views.clear();
		for (void* vk : t.views)
		{
			auto vit = g_views.find(vk);
			if (vit == g_views.end()) continue;
			SnapView sv = { vk, vit->second.id, vit->second.desc };
			s->views.push_back(sv);
		}
	}

	// under g_cs: puts loaded art on its record (when the record is still the one loaded for); the rest goes to rel
	void Install(Loaded& L, int pct, RelList& rel)
	{
		auto it = g_tex.find(L.key);
		if (it == g_tex.end() || it->second.id != L.id)
		{
			for (LoadedView& v : L.views) Rel(rel, v.v);
			Rel(rel, L.tex);
			return;
		}
		TexRec& t = it->second;
		if (L.tex)
		{
			if (t.art == L.tex) Rel(rel, L.tex);   // a view made on the art already there: the extra reference
			else { Rel(rel, t.art); t.art = L.tex; }
			t.artAt = pct;
		}
		for (LoadedView& v : L.views)
		{
			auto vit = g_views.find(v.key);
			if (vit == g_views.end() || vit->second.id != v.id || vit->second.tex != L.key || t.art != L.tex) { Rel(rel, v.v); continue; }
			Rel(rel, vit->second.art);
			vit->second.art = v.v;
		}
		L.views.clear();
		L.tex = nullptr;
	}

	void CountLoad(LoadResult r)
	{
		if (r == LA_FAIL) InterlockedIncrement(&g_counts.failed);
		if (r == LA_STOP) InterlockedIncrement(&g_counts.oom);
	}

	// The immediate context's pixel-shader slots: for each slot whose view was substituted at bind, our own reference on the game's
	// original view, so that a switch can put the original back without ever taking a reference from a registry pointer (a raw
	// pointer may name a view whose destruction is under way on another thread). PRECONDITION: D3D11's immediate context is
	// single-threaded, so this array is touched only on the thread that owns it: from UiArt_AfterImmediateBind (the PS bind hook on
	// the immediate context), UiArt_Tick (which is handed the immediate context), UiArt_ReleaseDevice and UiArt_ResetForTest. No lock
	// guards it, and no entry is released under a lock (a final Release runs a lifetime object, which takes g_cs).
	ID3D11ShaderResourceView* g_shadow[kSlots];

	void ReleaseShadows()
	{
		for (UINT i = 0; i < kSlots; ++i)
		{
			ID3D11ShaderResourceView* v = g_shadow[i];
			g_shadow[i] = nullptr;
			if (v) v->Release();
		}
	}

	// Views without art on textures that have art at the size in use (onlyTex: that texture only; null: all): made outside the
	// locks, then installed and published. Stops at out of video memory, like the rest of a switch.
	void FillMissingViews(ID3D11Device* dev, void* onlyTex)
	{
		struct Missing { void* key; uint64_t id; void* texKey; ID3D11Texture2D* art; D3D11_SHADER_RESOURCE_VIEW_DESC desc; ID3D11ShaderResourceView* made; };
		std::vector<Missing> missing;
		int pct = 0;
		{
			Lock l;
			pct = g_cur;
			if (!pct) return;
			try
			{
				auto add = [&](void* tk, TexRec& t)
				{
					if (!t.art || t.artAt != pct) return;
					for (void* vk : t.views)
					{
						auto vit = g_views.find(vk);
						if (vit == g_views.end() || vit->second.art) continue;
						Missing m = { vk, vit->second.id, tk, t.art, vit->second.desc, nullptr };
						missing.push_back(m);
						t.art->AddRef();   // after the push: the entry owns this reference
					}
				};
				if (onlyTex)
				{
					auto it = g_tex.find(onlyTex);
					if (it != g_tex.end()) add(it->first, it->second);
				}
				else
					for (auto& kv : g_tex) add(kv.first, kv.second);
			}
			catch (const std::bad_alloc&) { InterlockedIncrement(&g_counts.oom); }
		}
		if (missing.empty()) return;
		for (Missing& m : missing)
		{
			HRESULT hr;
			{
				OwnScope own;
				hr = dev->CreateShaderResourceView(m.art, &m.desc, &m.made);
			}
			if (SUCCEEDED(hr) && m.made) continue;
			m.made = nullptr;
			if (Stops(hr))
			{
				CountLoad(LA_STOP);
				ALOG("ui art: out of video memory making views at %d%%: the rest stay original", pct);
				break;
			}
			CountLoad(LA_FAIL);
		}
		RelList rel;
		Table* old = nullptr;
		{
			Lock l;
			rel.reserve(missing.size() * 2 + 16);
			bool any = false;
			for (Missing& m : missing)
			{
				Rel(rel, m.art);
				if (!m.made) continue;
				auto vit = g_views.find(m.key);
				auto it = g_tex.find(m.texKey);
				if (g_cur == pct && vit != g_views.end() && vit->second.id == m.id && !vit->second.art && it != g_tex.end() && it->second.art == m.art)
				{
					vit->second.art = m.made;
					any = true;
				}
				else
					Rel(rel, m.made);
			}
			if (any) old = Publish();
		}
		FreeTable(old);
		ReleaseAll(rel);
	}
}

// =========================================================================================================================
void UiArt_SetEnv(const UiArtEnv& env)
{
	Lock l;
	g_env = env;
}

int UiArt_LoadStores()
{
	Lock l;
	int n = 0;
	g_sizes.clear();
	for (int i = 0; i < UiArtFmt::kSizeCount; ++i)
	{
		const int pct = UiArtFmt::kSizes[i];
		Store& s = g_stores[i];
		s.loaded = false; s.bytes.clear(); s.recs = nullptr; s.count = 0;
		Why why = {};
		const ReadResult rr = ReadAll(StorePath(pct, "index.bin"), kMaxIndexBytes, 0, &s.bytes, &why);
		if (rr == RD_MISSING) continue;   // that size was not built
		if (rr != RD_OK) { ALOG("ui art: store %d%% refused: index: %s", pct, why.s); s.bytes.clear(); continue; }
		UiArtFmt::IndexHeader hdr;
		const UiArtFmt::IndexRecord* recs = nullptr;
		const char* err = "";
		if (!UiArtFmt::ParseIndex(s.bytes.data(), s.bytes.size(), &hdr, &recs, &err)) { ALOG("ui art: store %d%% refused: %s", pct, err); s.bytes.clear(); continue; }
		if ((int)hdr.pct != pct) { ALOG("ui art: store %d%% refused: index: size does not match its folder", pct); s.bytes.clear(); continue; }
		try
		{
			for (uint32_t k = 0; k < hdr.count; ++k)
			{
				UiArtFmt::IndexRecord r;
				memcpy(&r, &recs[k], sizeof r);
				g_sizes.push_back((uint64_t)r.w << 32 | r.h);
			}
		}
		catch (const std::bad_alloc&) { ALOG("ui art: store %d%% refused: out of memory", pct); s.bytes.clear(); continue; }
		s.loaded = true; s.recs = recs; s.count = hdr.count;
		++n;
	}
	std::sort(g_sizes.begin(), g_sizes.end());
	g_sizes.erase(std::unique(g_sizes.begin(), g_sizes.end()), g_sizes.end());
	ALOG("ui art: %d store(s) loaded, %u texture size(s)", n, (unsigned)g_sizes.size());
	return n;
}

int UiArt_LoadedSizes(int* out, int max)
{
	Lock l;
	int n = 0;
	for (int i = 0; i < UiArtFmt::kSizeCount && n < max && out; ++i)
		if (g_stores[i].loaded) out[n++] = UiArtFmt::kSizes[i];
	return n;
}

int UiArtPickPct(LONG appliedPct, const int* built, int n)
{
	if (appliedPct <= 100 || !built) return 0;
	int best = 0;
	for (int i = 0; i < n; ++i)
		if (built[i] > 100 && built[i] <= appliedPct && built[i] > best) best = built[i];
	return best;
}

void UiArt_OnCreateTex2D(ID3D11Device* d, const D3D11_TEXTURE2D_DESC* td, const D3D11_SUBRESOURCE_DATA* sd, ID3D11Texture2D* created)
{
	if (!d || !td || !created || Own()) return;
	{
		Lock l;
		if (!g_dev) g_dev = d;
		if (d != g_dev) return;
	}
	// spec 5.5's qualification
	if (!sd || !sd->pSysMem) return;
	if (td->Usage != D3D11_USAGE_DEFAULT && td->Usage != D3D11_USAGE_IMMUTABLE) return;
	if (td->CPUAccessFlags) return;
	if (td->Format != DXGI_FORMAT_R8G8B8A8_TYPELESS) return;
	if (td->BindFlags & (D3D11_BIND_RENDER_TARGET | D3D11_BIND_DEPTH_STENCIL)) return;
	if (td->MipLevels != 1 || td->ArraySize != 1 || td->SampleDesc.Count != 1) return;
	if (!td->Width || !td->Height || sd->SysMemPitch < (uint64_t)td->Width * 4) return;
	if (!std::binary_search(g_sizes.begin(), g_sizes.end(), (uint64_t)td->Width << 32 | td->Height)) return;

	const uint64_t hash = UiArtFmt::HashRows((const uint8_t*)sd->pSysMem, sd->SysMemPitch, td->Width, td->Height);
	bool known = false;
	for (int i = 0; i < UiArtFmt::kSizeCount && !known; ++i)
		known = g_stores[i].loaded && UiArtFmt::Find(g_stores[i].recs, g_stores[i].count, hash, td->Width, td->Height, (uint32_t)td->Format);
	if (!known)
	{
		InterlockedIncrement(&g_counts.notInStore);
		if (g_env.listMisses) ALOG("ui art: miss %016llx %ux%u", (unsigned long long)hash, td->Width, td->Height);
		return;
	}

	void* key = Key(created);
	uint64_t id;
	{
		Lock l;
		id = g_nextId++;
	}
	if (!Attach(created, false, key, id)) return;
	RelList rel;
	Table* old = nullptr;
	{
		Lock l;
		rel.reserve(64);
		auto it = g_tex.find(key);
		if (it != g_tex.end() && DropTex(it, rel)) old = Publish();   // a stale record under this key (never expected)
		TexRec r;
		r.id = id; r.hash = hash; r.w = td->Width; r.h = td->Height; r.format = td->Format; r.usage = td->Usage; r.bind = td->BindFlags;
		r.art = nullptr; r.artAt = 0; r.tried = 0;
		try { g_tex.emplace(key, r); }
		catch (const std::bad_alloc&) { InterlockedIncrement(&g_counts.oom); }
		g_counts.recorded = (LONG)g_tex.size();
		g_recCount = (LONG)g_tex.size();
	}
	FreeTable(old);
	ReleaseAll(rel);
}

void UiArt_OnCreateSRV(ID3D11Device* d, ID3D11Resource* r, const D3D11_SHADER_RESOURCE_VIEW_DESC* vd, ID3D11ShaderResourceView* created)
{
	(void)vd;   // the created view's own description is stored (a null vd is the texture's default view)
	if (!d || !r || !created || Own()) return;
	void* texKey = Key(r);
	void* viewKey = Key(created);
	uint64_t id;
	{
		Lock l;
		if (d != g_dev || g_tex.find(texKey) == g_tex.end()) return;
		id = g_nextId++;
	}
	D3D11_SHADER_RESOURCE_VIEW_DESC desc;
	created->GetDesc(&desc);
	if (!Attach(created, true, viewKey, id)) return;

	enum { PLAN_NONE, PLAN_VIEW, PLAN_FULL } plan = PLAN_NONE;
	Snap snap;
	ID3D11Texture2D* artTex = nullptr;
	int pct = 0;
	uint64_t epoch = 0;
	RelList rel;
	Table* old = nullptr;
	{
		Lock l;
		rel.reserve(64);
		auto it = g_tex.find(texKey);
		if (it == g_tex.end()) return;   // dropped meanwhile (its lifetime object is ignored when it goes)
		try
		{
			auto vit = g_views.find(viewKey);
			if (vit != g_views.end() && DropView(vit, rel)) old = Publish();   // a stale record under this key (never expected)
			ViewRec v;
			v.id = id; v.tex = texKey; v.obj = created; v.desc = desc; v.art = nullptr;
			g_views.emplace(viewKey, v);
			try { it->second.views.push_back(viewKey); }
			catch (const std::bad_alloc&) { g_views.erase(viewKey); throw; }
			TexRec& t = it->second;
			pct = g_cur; epoch = g_epoch;
			if (pct)
			{
				if (t.art && t.artAt == pct)
				{
					plan = PLAN_VIEW;
					artTex = t.art;
					artTex->AddRef();
					snap.key = texKey; snap.id = t.id;
					SnapView sv = { viewKey, id, desc };
					snap.views.push_back(sv);
				}
				else if (t.tried != pct)
				{
					plan = PLAN_FULL;
					t.tried = pct;
					SnapOf(texKey, t, &snap);
				}
			}
		}
		catch (const std::bad_alloc&)
		{
			InterlockedIncrement(&g_counts.oom);
			if (artTex) { Rel(rel, artTex); artTex = nullptr; }
			plan = PLAN_NONE;
		}
	}
	FreeTable(old);
	old = nullptr;
	ReleaseAll(rel);
	if (plan == PLAN_NONE) return;

	// a texture recorded while a size is in use: its art, on this (the creating) thread
	ID3D11Device* dev = d;
	Loaded L;
	L.key = texKey; L.id = snap.id; L.tex = nullptr;
	LoadResult lr;
	if (plan == PLAN_VIEW)
	{
		lr = MakeViews(dev, artTex, snap.views, &L);
		if (lr == LA_OK) L.tex = artTex;
		else artTex->Release();
	}
	else
		lr = LoadTexArt(dev, snap, pct, &L);
	CountLoad(lr);
	if (lr == LA_STOP) ALOG("ui art: out of video memory loading a new texture at %d%%", pct);
	if (lr != LA_OK) return;
	{
		Lock l;
		rel.reserve(64);
		if (g_epoch == epoch)
		{
			Install(L, pct, rel);
			old = Publish();
		}
		else
			ReleaseLoaded(L);
	}
	FreeTable(old);
	ReleaseAll(rel);
	// another view of this texture recorded while its art loaded (it found the load under way) gets its view now
	FillMissingViews(dev, texKey);
}

bool UiArt_BeginBind(UINT start, UINT n, ID3D11ShaderResourceView* const* in, UiArtBind* b)
{
	if (!b) return false;
	b->nHeld = 0;
	if (!in || n > kSlots || start > kSlots - n) return false;
	if (Own() || !g_inUse) return false;
	bool changed = false;
	AcquireSRWLockShared(&g_srw);
	Table* t = g_table;
	if (t)
	{
		for (UINT i = 0; i < n; ++i)
		{
			ID3D11ShaderResourceView* v = in[i];
			b->views[i] = v;
			Entry* e = v ? Lookup(t, Key(v)) : nullptr;
			if (!e) continue;
			e->sub->AddRef();
			b->held[b->nHeld++] = e->sub;
			b->views[i] = e->sub;
			changed = true;
		}
		b->n = n;
	}
	ReleaseSRWLockShared(&g_srw);
	if (changed) InterlockedIncrement(&g_counts.substitutedBinds);
	return changed;
}

void UiArt_EndBind(UiArtBind* b)
{
	if (!b) return;
	for (UINT i = 0; i < b->nHeld; ++i) b->held[i]->Release();
	b->nHeld = 0;
}

void UiArt_OnWrite(ID3D11Resource* r)
{
	if (!r || !g_recCount) return;
	void* key = Key(r);
	RelList rel;
	Table* old = nullptr;
	{
		Lock l;
		auto it = g_tex.find(key);
		if (it == g_tex.end()) return;
		rel.reserve(64);
		if (DropTex(it, rel)) old = Publish();
		InterlockedIncrement(&g_counts.droppedWritten);
	}
	FreeTable(old);
	ReleaseAll(rel);
}

void UiArt_AfterImmediateBind(UINT start, UINT n, ID3D11ShaderResourceView* const* in, bool substituted, const UiArtBind* b)
{
	if (!in || n > kSlots || start > kSlots - n || Own()) return;
	for (UINT i = 0; i < n; ++i)
	{
		ID3D11ShaderResourceView* keep = nullptr;
		if (substituted && b && in[i] && b->views[i] != in[i]) { keep = in[i]; keep->AddRef(); }
		ID3D11ShaderResourceView* prev = g_shadow[start + i];
		g_shadow[start + i] = keep;
		if (prev) prev->Release();
	}
}

void UiArt_Tick(ID3D11Device* d, ID3D11DeviceContext* immediate, int targetPct)
{
	if (!d) return;
	int p = 0;
	std::vector<Snap> snaps;
	ID3D11Device* dev = nullptr;
	{
		Lock l;
		if (!g_dev) g_dev = d;   // the adopted swap chain's device, when no texture has been seen yet
		if (d != g_dev) return;
		if (targetPct == g_target) return;
		g_target = targetPct;
		const int si = SizeIndex(targetPct);
		p = si >= 0 && g_stores[si].loaded ? targetPct : 0;
		if (p == g_cur) return;
		g_cur = p;
		++g_epoch;
		g_inUse = p != 0;
		++g_counts.switched;
		dev = g_dev;
		if (p)
		{
			try
			{
				snaps.reserve(g_tex.size());
				for (auto& kv : g_tex)
				{
					snaps.push_back(Snap());
					SnapOf(kv.first, kv.second, &snaps.back());
					kv.second.tried = p;
				}
			}
			catch (const std::bad_alloc&)
			{
				snaps.clear();
				InterlockedIncrement(&g_counts.oom);
				ALOG("ui art: out of memory starting the switch to %d%%: art off", p);
			}
		}
	}

	// the files and creations, outside the locks
	std::vector<Loaded> loaded;
	loaded.reserve(snaps.size());
	for (const Snap& s : snaps)
	{
		Loaded L;
		const LoadResult r = LoadTexArt(dev, s, p, &L);
		CountLoad(r);
		if (r == LA_STOP)
		{
			ALOG("ui art: out of video memory switching to %d%%: %u of %u textures loaded, the rest stay original", p, (unsigned)loaded.size(), (unsigned)snaps.size());
			break;
		}
		if (r == LA_OK) loaded.push_back(std::move(L));
	}

	// A view can stay bound without the game setting it again, so every PS slot holding an original or an old substitute gets the
	// current one. The slots are read before the lock (this thread owns the immediate context: nothing binds in between).
	ID3D11ShaderResourceView* slots[kSlots] = {};
	ID3D11ShaderResourceView* to[kSlots] = {};
	bool set[kSlots] = {};
	if (immediate) immediate->PSGetShaderResources(0, kSlots, slots);

	RelList rel;
	Table* old = nullptr;
	{
		Lock l;
		rel.reserve(g_tex.size() * 2 + g_views.size() + kSlots + 64);
		std::unordered_map<void*, Loaded*> byKey;
		for (Loaded& L : loaded) byKey[L.key] = &L;
		for (auto& kv : g_tex)
		{
			TexRec& t = kv.second;
			auto lit = byKey.find(kv.first);
			const bool fresh = lit != byKey.end() && lit->second->id == t.id;
			if (fresh || !p || t.artAt != p)   // new art, or none at p (a texture recorded during the load keeps the art it got at p)
			{
				for (void* vk : t.views)
				{
					auto vit = g_views.find(vk);
					if (vit != g_views.end() && vit->second.art) { Rel(rel, vit->second.art); vit->second.art = nullptr; }
				}
				if (fresh) Install(*lit->second, p, rel);
				else { Rel(rel, t.art); t.art = nullptr; t.artAt = 0; }
			}
		}
		for (Loaded& L : loaded)
			if (L.tex) { for (LoadedView& v : L.views) Rel(rel, v.v); L.views.clear(); Rel(rel, L.tex); L.tex = nullptr; }   // record gone
		// one publish: the rebind below is computed from exactly the table it replaced
		old = Publish();
		if (immediate)
		{
			for (UINT i = 0; i < kSlots; ++i)
			{
				ID3D11ShaderResourceView* v = slots[i];   // our reference (PSGetShaderResources)
				ID3D11ShaderResourceView* sh = g_shadow[i];
				if (!v) { if (sh) { Rel(rel, sh); g_shadow[i] = nullptr; } continue; }
				if (Entry* e = Lookup(g_table, Key(v)))
				{
					// a game original bound as it is: its substitute, with the original kept as the slot's shadow
					to[i] = e->sub; to[i]->AddRef(); set[i] = true;
					if (sh != v) { if (sh) Rel(rel, sh); v->AddRef(); g_shadow[i] = v; }
					continue;
				}
				const Entry* oe = nullptr;
				if (old)
					for (uint32_t j = 0; j <= old->mask; ++j)
						if (old->e[j].key && old->e[j].sub == v) { oe = &old->e[j]; break; }
				if (!oe) { if (sh) { Rel(rel, sh); g_shadow[i] = nullptr; } continue; }   // not ours: a shadow is stale
				if (sh && Key(sh) != oe->key) { Rel(rel, sh); g_shadow[i] = sh = nullptr; }   // the shadow of another view
				set[i] = true;
				if (Entry* ne = Lookup(g_table, oe->key)) { to[i] = ne->sub; to[i]->AddRef(); }
				else if (sh) { to[i] = sh; g_shadow[i] = nullptr; }   // the original, from our own reference (moved into to[])
				else to[i] = nullptr;   // no reference to its original: unbound (the game binds the slot again before it draws with it)
			}
		}
	}
	if (immediate)
	{
		OwnScope own;
		for (UINT i = 0; i < kSlots; ++i)
			if (set[i]) immediate->PSSetShaderResources(i, 1, &to[i]);
	}
	for (UINT i = 0; i < kSlots; ++i)
	{
		if (to[i]) to[i]->Release();
		if (slots[i]) slots[i]->Release();
	}
	FreeTable(old);
	ReleaseAll(rel);
	// views recorded during the load on textures that now have art at p
	if (p) FillMissingViews(dev, nullptr);
}

int UiArt_CurrentPct()
{
	Lock l;
	return g_cur;
}

UiArtCounts UiArt_Counts()
{
	Lock l;
	return g_counts;
}

void UiArt_ReleaseDevice()
{
	RelList rel;
	Table* old = nullptr;
	{
		Lock l;
		rel.reserve(g_tex.size() + g_views.size() + 16);
		for (auto& kv : g_views) Rel(rel, kv.second.art);
		for (auto& kv : g_tex) Rel(rel, kv.second.art);
		g_views.clear();
		g_tex.clear();
		AcquireSRWLockExclusive(&g_srw);
		old = g_table;
		g_table = nullptr;
		ReleaseSRWLockExclusive(&g_srw);
		g_dev = nullptr;
		g_cur = g_target = 0;
		++g_epoch;
		g_inUse = 0;
		g_recCount = 0;
		g_counts.recorded = 0;
	}
	FreeTable(old);
	ReleaseAll(rel);
	ReleaseShadows();
}

void UiArt_SwitchOff(ID3D11Device* d, ID3D11DeviceContext* immediate)
{
	UiArt_Tick(d, immediate, 0);   // the originals bound again (from the slots' own references), the art let go
	UiArt_ReleaseDevice();         // every record: a texture written while the switch is off must not get its old art back
}

void UiArt_ResetForTest()
{
	UiArt_ReleaseDevice();
	Lock l;
	g_keyMap = nullptr;
	memset(&g_counts, 0, sizeof g_counts);
	for (Store& s : g_stores) { s.loaded = false; s.bytes.clear(); s.recs = nullptr; s.count = 0; }
	g_sizes.clear();
}

void UiArt_SetKeyMapForTest(void* (*map)(void* obj))
{
	Lock l;
	g_keyMap = map;
}

int UiArt_ViewCountForTest()
{
	Lock l;
	return (int)g_views.size();
}
