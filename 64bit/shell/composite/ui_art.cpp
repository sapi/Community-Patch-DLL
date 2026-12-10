// ui_art.cpp - the compositor's UI art switch: records the game's interface textures by pixel hash and substitutes the size in use at bind.
// SPDX-License-Identifier: GPL-3.0-or-later
// Written 2026-12-06 for this repository; see ui_art.h. Compiled into shell_composite.dll and shell/tests/ui_art_test.exe.
//
// Locks: one CRITICAL_SECTION (g_cs) guards the registry, the stores' state and the size in use; one SRWLOCK (g_srw) guards the
// pointer to the bind-side table. g_cs also guards the bind queue (g_queue); the bind cache (g_cache) takes no lock. g_srw is
// only ever taken inside g_cs (publishing) or alone (BeginBind), so they cannot deadlock.
// No D3D object is released while either lock is held: every release is collected and done after leaving, so a lifetime object's
// final Release (which takes g_cs) never runs under g_srw, and never re-enters a registry walk. The only D3D call made under a
// lock is AddRef, so g_cs never waits on a D3D lock that a thread running a lifetime object's final Release might hold. File reads and D3D creations run
// outside both locks; their results are installed afterwards, checked against each record's id and the switch epoch.
// Codec 1 (Task 22): Cabinet.dll is loaded the first time a codec-1 file is read (UiArtCodec::LoadSystem, System32 only), under its
// own SRWLOCK (g_codecSrw, taken alone); without it each codec-1 file is a failed load, and the session logs one line.
// Decode threads (Task 24): a switch reads and decodes its files on up to UiArtPipe::DefaultWorkers() threads (ui_art_pipeline.h),
// which touch only the file, the read-only stores, the codec and their item's own buffers; they take no lock of this file and
// make no D3D call. Every D3D creation, log line, count and registry change stays on the switch's thread, in snapshot order.
#include "ui_art.h"
#include "ui_art_format.h"
#include "ui_art_codec.h"
#include "ui_art_pipeline.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <new>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace
{
	// {8d3f6c1a-5b2e-4f7d-9a41-c6e2b07d3f58}
	const GUID kLifetimeGuid = { 0x8d3f6c1a, 0x5b2e, 0x4f7d, { 0x9a, 0x41, 0xc6, 0xe2, 0xb0, 0x7d, 0x3f, 0x58 } };
	// {3b7e91d4-0c6a-4f25-8e13-5d9a2f64c7b0}: the "checked" marker (ui_art.h, recognition at first bind)
	const GUID kCheckedGuid = { 0x3b7e91d4, 0x0c6a, 0x4f25, { 0x8e, 0x13, 0x5d, 0x9a, 0x2f, 0x64, 0xc7, 0xb0 } };
	// {6e0c2f87-41d9-4b3a-a5e2-9f17c3d08b64}: the miss note (only with listMisses): a qualifying texture in no store carries its
	// MissNote, so the first UI draw that samples it can list it (UiArt_OnDraw)
	const GUID kMissGuid = { 0x6e0c2f87, 0x41d9, 0x4b3a, { 0xa5, 0xe2, 0x9f, 0x17, 0xc3, 0xd0, 0x8b, 0x64 } };
	struct MissNote { uint64_t hash; UINT w, h; };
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
		UINT mips;                  // the original's mip count (the store's record must have the same)
		bool viewRefusedLogged;     // a view of it got no substitute, and that was logged (once per texture)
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
		D3D11_SHADER_RESOURCE_VIEW_DESC desc; // the substitute's description (MapViewDesc), when noArt is false
		bool noArt;                          // a part of the chain, or a view format not mapped: never substituted
		ID3D11ShaderResourceView* art;       // owned: the substitute, or null
	};

	// the bind-side table: open addressing, key -> substitute (one reference of sub owned by the table)
	struct Entry { void* key; ID3D11ShaderResourceView* obj; ID3D11ShaderResourceView* sub; };
	// the same substitutes keyed by the substitute itself, with their texture's key (the map-draw audit: a bound view -> its hash)
	struct SubEntry { ID3D11ShaderResourceView* sub; uint64_t hash; UINT w, h; };
	struct Table { uint32_t mask; Entry* e; SubEntry* s; };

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
	LONG g_gameBase;   // recordedTotal at the last UiArt_TakeGameRecorded (under g_cs; 0: the start)
	std::unordered_set<uint64_t> g_audited;   // hashes the map-draw audit logged (under g_cs; once per hash for the session)
	std::unordered_set<uint64_t> g_missLogged;   // hashes listed as a miss at a UI draw (under g_cs; once per hash for the session)

	// codec 1 (Task 22): the decoder, found once through g_codecLoader (all under g_codecSrw)
	SRWLOCK g_codecSrw = SRWLOCK_INIT;
	UiArtCodec::Loader g_codecLoader = UiArtCodec::LoadSystem;
	bool g_codecTried, g_codecOk;
	UiArtCodec::Api g_codec;
	volatile LONG g_codecMissing;      // codec-1 loads failed for want of Cabinet.dll since the session's line (or the start)
	volatile LONG g_codecMissingLogged;
	// the decoder, loaded on first use; null without one (Windows 7)
	const UiArtCodec::Api* Codec()
	{
		AcquireSRWLockExclusive(&g_codecSrw);
		if (!g_codecTried)
		{
			g_codecTried = true;
			g_codecOk = g_codecLoader && g_codecLoader(&g_codec) && UiArtCodec::CanDecode(&g_codec);
		}
		const UiArtCodec::Api* a = g_codecOk ? &g_codec : nullptr;
		ReleaseSRWLockExclusive(&g_codecSrw);
		return a;
	}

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

	// ---- the marker and the description check (recognition at first bind) ------------------------------------------------------
	void Mark(ID3D11DeviceChild* o) { const BYTE one = 1; if (o) o->SetPrivateData(kCheckedGuid, 1, &one); }
	bool IsMarked(ID3D11DeviceChild* o)
	{
		BYTE b = 0;
		UINT n = 1;
		return SUCCEEDED(o->GetPrivateData(kCheckedGuid, &n, &b)) && n == 1;
	}
	volatile LONG g_anyStore;   // a store is loaded (NoteBind's quick refusal); g_sizes is written only by UiArt_LoadStores

	// BC block bytes of an original's format (8 BC1, 16 BC2 and BC3), 0 for R8G8B8A8_TYPELESS
	uint32_t BlockBytes(DXGI_FORMAT f)
	{
		return f == DXGI_FORMAT_BC1_TYPELESS ? 8u : (f == DXGI_FORMAT_BC2_TYPELESS || f == DXGI_FORMAT_BC3_TYPELESS) ? 16u : 0u;
	}
	// the mip count a description makes (0 in a creation's description is the full chain)
	UINT DescMips(const D3D11_TEXTURE2D_DESC& td) { return td.MipLevels ? td.MipLevels : UiArtFmt::ChainLevels(td.Width, td.Height); }

	// Could a texture of this description have art? The one place that says which originals the switch accepts, at creation and at
	// the check of a texture queued at a bind (the design's 5.5 and 5.8 fixes 1-3): DEFAULT or IMMUTABLE usage, no CPU access (so
	// never DYNAMIC or STAGING), no render-target, depth or UAV bind (draws would write it unseen), one sample, an array size of 1,
	// a size in some store, an original's format (R8G8B8A8_TYPELESS or BC1/BC2/BC3_TYPELESS) and any mip count up to the chain.
	bool ArtDescCould(const D3D11_TEXTURE2D_DESC& td)
	{
		if (td.Usage != D3D11_USAGE_DEFAULT && td.Usage != D3D11_USAGE_IMMUTABLE) return false;
		if (td.CPUAccessFlags) return false;
		if (!UiArtFmt::IsArtFormat((uint32_t)td.Format)) return false;
		if (td.BindFlags & (D3D11_BIND_RENDER_TARGET | D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_UNORDERED_ACCESS)) return false;
		if (td.ArraySize != 1 || td.SampleDesc.Count != 1) return false;
		if (!td.Width || !td.Height) return false;
		if (DescMips(td) > UiArtFmt::ChainLevels(td.Width, td.Height)) return false;
		return std::binary_search(g_sizes.begin(), g_sizes.end(), (uint64_t)td.Width << 32 | td.Height);
	}

	// Level 0's hash as uploaded, from its bytes at pitch (initial data at creation, a mapped staging copy at the check): the tight
	// rows of an R8G8B8A8 original (HashRows), the block rows of a BC one (HashBlocks). False when the pitch is below a row.
	bool Level0Hash(const D3D11_TEXTURE2D_DESC& td, const void* p, uint64_t pitch, uint64_t* hash)
	{
		if (!p) return false;
		const uint32_t bb = BlockBytes(td.Format);
		const uint64_t row = bb ? (td.Width + 3ull) / 4 * bb : (uint64_t)td.Width * 4;
		if (pitch < row || pitch > 0xffffffffull) return false;
		*hash = bb ? UiArtFmt::HashBlocks((const uint8_t*)p, (uint32_t)pitch, td.Width, td.Height, bb)
		           : UiArtFmt::HashRows((const uint8_t*)p, (uint32_t)pitch, td.Width, td.Height);
		return true;
	}

	// A game view's description turned into its substitute's (the design's 5.8 fixes 2 and 3), or false: no substitute.
	// - The view must cover the whole chain: MostDetailedMip 0 and MipLevels -1 or the original's count; it then covers the
	//   substitute's whole chain (MipLevels -1). A 2D view, or a 2D array view of the one slice.
	// - Formats: BCn_UNORM to R8G8B8A8_UNORM, BCn_UNORM_SRGB to R8G8B8A8_UNORM_SRGB (n of the original's family); the R8G8B8A8
	//   view formats of an R8G8B8A8 original unchanged. Anything else is refused.
	bool MapViewDesc(D3D11_SHADER_RESOURCE_VIEW_DESC* d, DXGI_FORMAT texFormat, UINT texMips)
	{
		UINT* most;
		UINT* n;
		if (d->ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D) { most = &d->Texture2D.MostDetailedMip; n = &d->Texture2D.MipLevels; }
		else if (d->ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2DARRAY && d->Texture2DArray.FirstArraySlice == 0 && d->Texture2DArray.ArraySize == 1)
		{
			most = &d->Texture2DArray.MostDetailedMip; n = &d->Texture2DArray.MipLevels;
		}
		else return false;
		if (*most != 0 || (*n != (UINT)-1 && *n != texMips)) return false;
		DXGI_FORMAT f = d->Format;
		switch (texFormat)
		{
		case DXGI_FORMAT_R8G8B8A8_TYPELESS:
			if (f < DXGI_FORMAT_R8G8B8A8_UNORM || f > DXGI_FORMAT_R8G8B8A8_SINT) return false;
			break;
		case DXGI_FORMAT_BC1_TYPELESS:
		case DXGI_FORMAT_BC2_TYPELESS:
		case DXGI_FORMAT_BC3_TYPELESS:
			// in each family the UNORM format follows TYPELESS, and UNORM_SRGB follows UNORM (DXGI 70-72, 73-75, 76-78)
			if (f == (DXGI_FORMAT)(texFormat + 1)) f = DXGI_FORMAT_R8G8B8A8_UNORM;
			else if (f == (DXGI_FORMAT)(texFormat + 2)) f = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
			else return false;
			break;
		default:
			return false;
		}
		d->Format = f;
		*n = (UINT)-1;
		return true;
	}

	// The bind cache: views whose answer is settled (recorded, or their texture marked). Direct-mapped by the view's address; each
	// entry is one aligned pointer, read and written without a lock (a lost or torn race only costs another look). A view the
	// creation hook sees is evicted (an address reused by a new view); UiArt_ReleaseDevice empties it.
	const uint32_t kCacheSize = 1024;
	void* volatile g_cache[kCacheSize];
	uint32_t CacheSlot(void* p) { return (uint32_t)(((uint64_t)(uintptr_t)p * 0x9E3779B97F4A7C15ull) >> 32) & (kCacheSize - 1); }
	bool CacheHas(void* p) { return g_cache[CacheSlot(p)] == p; }
	void CacheSet(void* p) { g_cache[CacheSlot(p)] = p; }
	void CacheEvict(void* p) { InterlockedCompareExchangePointer((PVOID volatile*)&g_cache[CacheSlot(p)], nullptr, p); }
	// UiArt_ReleaseDevice bumps the generation before it empties the cache; NoteView takes a snapshot before its lookup and caches
	// nothing when it changed, so a view looked at on another thread during a release is never cached as settled afterwards.
	volatile LONG g_cacheGen;
	void CacheClear() { InterlockedIncrement(&g_cacheGen); for (uint32_t i = 0; i < kCacheSize; ++i) g_cache[i] = nullptr; }
	void CacheSetIf(void* p, LONG gen) { if (g_cacheGen == gen) CacheSet(p); }

	// The miss cache (only with listMisses): views whose miss question is settled at a UI draw (listed, or their texture decided
	// about without a miss: marked, or recorded). Same rules as the bind cache: direct-mapped, no lock, evicted by the creation
	// hook, emptied by UiArt_ReleaseDevice. A view whose texture is not decided yet (queued for its check) is looked at again.
	void* volatile g_missCache[kCacheSize];
	bool MissCacheHas(void* p) { return g_missCache[CacheSlot(p)] == p; }
	void MissCacheEvict(void* p) { InterlockedCompareExchangePointer((PVOID volatile*)&g_missCache[CacheSlot(p)], nullptr, p); }
	void MissCacheClear() { for (uint32_t i = 0; i < kCacheSize; ++i) g_missCache[i] = nullptr; }

	// The bind queue (under g_cs): one entry per texture, each holding one reference on the texture and one on the view it was seen
	// with (ui_art.h explains why references and not lifetime objects). Released outside the locks.
	struct Queued { void* key; ID3D11Texture2D* tex; ID3D11ShaderResourceView* view; D3D11_TEXTURE2D_DESC desc; };
	std::vector<Queued> g_queue;
	volatile LONG g_queueCount;   // g_queue.size() (OnWrite's quick refusal), written under g_cs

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
		free(t->s);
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
		SubEntry* se = e ? (SubEntry*)calloc(cap, sizeof(SubEntry)) : nullptr;
		if (!se)
		{
			free(e);
			free(t);
			InterlockedIncrement(&g_counts.oom);
			ALOG("ui art: out of memory for the bind table: art off until the next change");
			return nullptr;
		}
		t->mask = cap - 1; t->e = e; t->s = se;
		for (auto& kv : g_views)
		{
			if (!kv.second.art) continue;
			uint32_t i = HashPtr(kv.first) & t->mask;
			while (e[i].key) i = (i + 1) & t->mask;
			e[i].key = kv.first; e[i].obj = kv.second.obj; e[i].sub = kv.second.art;
			e[i].sub->AddRef();
			auto it = g_tex.find(kv.second.tex);
			uint32_t j = HashPtr(kv.second.art) & t->mask;
			while (se[j].sub) j = (j + 1) & t->mask;
			se[j].sub = kv.second.art;   // the reference is e[i]'s
			if (it != g_tex.end()) { se[j].hash = it->second.hash; se[j].w = it->second.w; se[j].h = it->second.h; }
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
	// opens the file and checks its length (<= maxBytes; == exact when exact != 0) before anything is allocated
	ReadResult OpenSized(const wchar_t* path, uint64_t maxBytes, uint64_t exact, HANDLE* out, size_t* len, Why* why)
	{
		*out = INVALID_HANDLE_VALUE;
		HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (f == INVALID_HANDLE_VALUE)
		{
			const DWORD e = GetLastError();
			if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) { SetWhy(why, "missing"); return RD_MISSING; }
			snprintf(why->s, sizeof why->s, "unreadable (%lu)", (unsigned long)e);
			return RD_BAD;
		}
		LARGE_INTEGER sz;
		ReadResult r = RD_OK;
		if (!GetFileSizeEx(f, &sz) || sz.QuadPart < 0) { snprintf(why->s, sizeof why->s, "unreadable (%lu)", (unsigned long)GetLastError()); r = RD_BAD; }
		else if ((uint64_t)sz.QuadPart > maxBytes || (exact && (uint64_t)sz.QuadPart != exact)) { SetWhy(why, "wrong length"); r = RD_BAD; }
		if (r != RD_OK) { CloseHandle(f); return r; }
		*out = f;
		*len = (size_t)sz.QuadPart;
		return RD_OK;
	}
	// n bytes of the open file into p (closes nothing)
	ReadResult ReadBytes(HANDLE f, uint8_t* p, size_t n, Why* why)
	{
		size_t done = 0;
		while (done < n)
		{
			const DWORD want = (DWORD)std::min<size_t>(n - done, 1u << 24);
			DWORD got = 0;
			if (!ReadFile(f, p + done, want, &got, nullptr) || got == 0) { SetWhy(why, "read error"); return RD_BAD; }
			done += got;
		}
		return RD_OK;
	}
	ReadResult ReadAll(const std::wstring& path, uint64_t maxBytes, uint64_t exact, std::vector<uint8_t>* out, Why* why)
	{
		HANDLE f;
		size_t n = 0;
		ReadResult r = OpenSized(path.c_str(), maxBytes, exact, &f, &n, why);
		if (r != RD_OK) return r;
		try { out->resize(n); }
		catch (const std::bad_alloc&) { SetWhy(why, "out of memory"); r = RD_NOMEM; }
		if (r == RD_OK) r = ReadBytes(f, out->data(), n, why);
		CloseHandle(f);
		return r;
	}
	// the whole file (at most cap bytes) into buf, uninitialised beyond it (Task 24: the decode pipeline's buffers; allocates nothing)
	ReadResult ReadInto(const wchar_t* path, size_t cap, uint8_t* buf, size_t* n, Why* why)
	{
		HANDLE f;
		ReadResult r = OpenSized(path, cap, 0, &f, n, why);
		if (r != RD_OK) return r;
		r = ReadBytes(f, buf, *n, why);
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
	// StorePath into a fixed buffer, allocating nothing (the decode threads: no exception may leave them); false when it does not fit
	bool StorePathInto(wchar_t* out, size_t cap, int pct, const char* name)
	{
		const int k = _snwprintf_s(out, cap, _TRUNCATE, L"%s\\%d\\", g_env.storeRoot.c_str(), pct);
		if (k < 0) return false;
		size_t at = (size_t)k;
		for (; *name; ++name)
		{
			if (at + 1 >= cap) return false;
			out[at++] = (wchar_t)(unsigned char)*name;
		}
		out[at] = 0;
		return true;
	}

	// ---- loading art (outside the locks) --------------------------------------------------------------------------------------
	struct SnapView { void* key; uint64_t id; D3D11_SHADER_RESOURCE_VIEW_DESC desc; };
	struct Snap
	{
		void* key; uint64_t id; uint64_t hash; UINT w, h; DXGI_FORMAT format; D3D11_USAGE usage; UINT bind; UINT mips;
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

	// ---- the art of one texture, in three steps (Task 24) ----------------------------------------------------------------------
	// PlanArt (the switch's thread): its index entry and sizes. PrepareArt (a decode thread, or the switch's thread): its file, read
	// and decoded into a buffer of the run's pool. FinishArt (the switch's thread, in order): the log line, the counts, the
	// texture and one view per recorded view. A switch runs PrepareArt for its textures on a UiArtPipe::Run, so the D3D calls,
	// the log lines and the counts stay on the switch's thread, in the same order as before.
	const size_t kDecodeBudget = 128u << 20;   // the decode buffers a switch reserves at once (ui_art_pipeline.h)
	volatile LONG g_decodeLive;                // the decode buffers' bytes allocated now (the test hook)
	volatile LONG g_decodeThreads = -1;        // the test hook: -1 the default (UiArtPipe::DefaultWorkers)
	bool (*g_loadHook)(size_t);                // the test hook (the switch's thread only)
	int (*volatile g_prepHook)(size_t);        // the test hook (the decode threads)
	unsigned g_lastThreads;                    // the last switch's decode threads (the test hook)
	size_t g_lastPeak;                         // the last switch's decode buffers at most (the test hook)
	volatile LONG g_countArt;                  // the test hook: art textures carry an ArtCounter
	volatile LONG g_artAlive;

	struct Prep
	{
		LoadResult r;                 // after PlanArt: LA_OK (to read), LA_ABSENT or LA_FAIL; after PrepareArt: the file's result
		UiArtFmt::IndexRecord rec;
		UINT levels;
		uint64_t raw, want;           // the levels' bytes; the header and the levels (the codec-0 length)
		uint8_t* data;                // LA_OK after PrepareArt: the header and the levels (the run's pool)
		bool codecMissing;            // a codec-1 file without Cabinet.dll (counted when finished)
		LONGLONG decodeTicks;
		char name[48];
		char msg[128];                // the texture's log line (logged when finished), or empty
	};
	struct PrepCtx { const Snap* snaps; Prep* preps; int pct; };

	// the memory PrepareArt reserves for p: the file buffer and the decode scratch (0 when nothing is read)
	size_t PrepCost(const Prep& p) { return p.r == LA_OK ? (size_t)(p.want + p.raw) : 0; }

	void PlanArt(const Snap& s, int pct, Prep* p)
	{
		p->r = LA_ABSENT; p->data = nullptr; p->codecMissing = false; p->decodeTicks = 0; p->name[0] = 0; p->msg[0] = 0;
		p->levels = 0; p->raw = p->want = 0;
		const int si = SizeIndex(pct);
		if (si < 0 || !g_stores[si].loaded) return;
		const UiArtFmt::IndexRecord* f = UiArtFmt::Find(g_stores[si].recs, g_stores[si].count, s.hash, s.w, s.h, (uint32_t)s.format);
		if (!f) return;
		memcpy(&p->rec, f, sizeof p->rec);
		const UiArtFmt::IndexRecord& rec = p->rec;
		if (rec.mips != s.mips) return;   // the record is for an original with another mip count
		UiArtFmt::FileName(p->name, rec.hash, rec.w, rec.h);
		if (!rec.outW || !rec.outH || rec.outW > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || rec.outH > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION)
		{
			snprintf(p->msg, sizeof p->msg, "ui art: %d%%\\%s: size %ux%u refused", pct, p->name, rec.outW, rec.outH);
			p->r = LA_FAIL;
			return;
		}
		// the file: one level, or the output size's whole chain when the original is mipped (ui_art_format.h). Codec 0 is exactly
		// the header and the levels; a codec-1 file is shorter (a stream smaller than the levels, and its 4-byte check), so the
		// read is capped at the codec-0 length, and ParseFileHeader checks the length against the header's codec.
		p->levels = rec.mips > 1 ? UiArtFmt::ChainLevels(rec.outW, rec.outH) : 1;
		p->raw = UiArtFmt::ChainBytes(rec.outW, rec.outH, p->levels);   // 64-bit: <= 4/3 GiB here
		p->want = sizeof(UiArtFmt::FileHeader) + p->raw;
		p->r = LA_OK;
	}

	void PrepFail(Prep* p, int pct, const char* why)
	{
		snprintf(p->msg, sizeof p->msg, "ui art: %d%%\\%s: %s", pct, p->name, why);
		p->r = LA_FAIL;
	}

	// PrepareArt's decompressor (one per decode thread, kept for its textures): closed at the thread's end
	void CloseDecoder(void*, void* slot)
	{
		const UiArtCodec::Api* api = Codec();
		if (slot && api) api->closeDecompressor(slot);
	}

	const char kNoDecodeBuffers[] = "decode buffers: out of memory";   // not video memory: this texture alone fails

	// PrepareArt's work; it may throw (only a test hook does: nothing here allocates through new or the standard library)
	void PrepareArtBody(PrepCtx& x, UiArtPipe::Run& run, size_t i, void** slot, Prep* p)
	{
		const int pct = x.pct;
		const bool failAlloc = g_prepHook && g_prepHook(i) == 1;
		uint8_t* data = failAlloc || (uint64_t)(size_t)p->want != p->want ? nullptr : run.Take((size_t)p->want);
		if (!data) { PrepFail(p, pct, kNoDecodeBuffers); return; }
		wchar_t path[2048];
		if (!StorePathInto(path, sizeof path / sizeof path[0], pct, p->name)) { run.Give(data); PrepFail(p, pct, "path too long"); return; }
		Why why = {};
		size_t n = 0;
		const ReadResult rr = ReadInto(path, (size_t)p->want, data, &n, &why);
		if (rr != RD_OK) { run.Give(data); PrepFail(p, pct, rr == RD_NOMEM ? kNoDecodeBuffers : why.s); return; }
		const char* err = "";
		UiArtFmt::FileHeader fh;
		if (!UiArtFmt::ParseFileHeader(data, n, p->rec, &fh, &err)) { run.Give(data); PrepFail(p, pct, err); return; }
		if (fh.codec == 1)
		{
			// the stream decompresses into scratch, which is unfiltered over the stream into data (the codec-0 layout, so the
			// texture is made the same way for both codecs)
			const UiArtCodec::Api* api = Codec();
			if (!api)
			{
				run.Give(data);
				p->codecMissing = true;   // counted as failed; the session's one line is logged at the switch
				p->r = LA_FAIL;
				return;
			}
			LARGE_INTEGER d0 = {}, d1 = {};
			QueryPerformanceCounter(&d0);
			uint8_t* scratch = run.Take((size_t)p->raw);
			if (!scratch) { run.Give(data); PrepFail(p, pct, kNoDecodeBuffers); return; }
			if (!*slot) *slot = UiArtCodec::OpenDecompressor(*api);   // null: DecodeBody makes one per call
			const bool ok = UiArtCodec::DecodeBody(api, fh, data + sizeof fh, n - sizeof fh, data + sizeof fh, scratch, &err, *slot);
			run.Give(scratch);
			run.Release(i, (size_t)p->raw);
			QueryPerformanceCounter(&d1);
			p->decodeTicks = d1.QuadPart - d0.QuadPart;
			if (!ok)
			{
				if (*slot) { api->closeDecompressor(*slot); *slot = nullptr; }   // nothing of a bad stream is kept
				run.Give(data);
				PrepFail(p, pct, err);
				return;
			}
		}
		p->data = data;
	}

	// any thread, no lock but the codec's: the file of texture i into a buffer of the run's pool, decoded (codec 1). No zero-fill:
	// the read fills the header and the stream, and the decode writes every byte of the levels. No exception leaves it (on a
	// decode thread one would end the game): a buffer that cannot be had, or any exception, fails this texture alone, with its own
	// reason (never "out of video memory"); a buffer taken before an exception stays in the pool until the switch's end.
	void PrepareArt(void* c, UiArtPipe::Run& run, size_t i, void** slot)
	{
		PrepCtx& x = *(PrepCtx*)c;
		Prep* p = &x.preps[i];
		if (p->r != LA_OK) return;
		try { PrepareArtBody(x, run, i, slot, p); }
		catch (const std::bad_alloc&) { p->data = nullptr; PrepFail(p, x.pct, kNoDecodeBuffers); }
		catch (...) { p->data = nullptr; PrepFail(p, x.pct, "decode failed (exception)"); }
	}

	// counts the art textures alive for the tests (UiArt_CountArtForTest)
	class ArtCounter : public IUnknown
	{
	public:
		ArtCounter() : m_ref(1) { InterlockedIncrement(&g_artAlive); }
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
			if (r == 0) { InterlockedDecrement(&g_artAlive); delete this; }
			return (ULONG)r;
		}
	private:
		volatile LONG m_ref;
	};
	// {a4d7e2c9-3f61-4b08-9e5a-17c0b6d84f23}
	const GUID kArtCounterGuid = { 0xa4d7e2c9, 0x3f61, 0x4b08, { 0x9e, 0x5a, 0x17, 0xc0, 0xb6, 0xd8, 0x4f, 0x23 } };

	// the switch's thread, in order: texture s's log line and counts from its Prep, then its texture and views
	LoadResult FinishArt(ID3D11Device* dev, const Snap& s, int pct, const Prep& p, Loaded* out, LONGLONG* decodeTicks)
	{
		out->key = s.key; out->id = s.id; out->tex = nullptr; out->views.clear();
		if (p.codecMissing) InterlockedIncrement(&g_codecMissing);
		if (decodeTicks) *decodeTicks += p.decodeTicks;
		if (p.msg[0]) ALOG("%s", p.msg);
		if (p.r != LA_OK) return p.r;
		const UiArtFmt::IndexRecord& rec = p.rec;
		const UINT levels = p.levels;
		// the substitute: always R8G8B8A8_TYPELESS (a BC original's views are mapped by MapViewDesc), with every level of the file
		D3D11_TEXTURE2D_DESC td = {};
		td.Width = rec.outW; td.Height = rec.outH; td.MipLevels = levels; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS;
		td.SampleDesc.Count = 1; td.Usage = s.usage; td.BindFlags = s.bind;
		D3D11_SUBRESOURCE_DATA sd[32] = {};   // ChainLevels of a 32-bit size is at most 32
		const uint8_t* q = p.data + sizeof(UiArtFmt::FileHeader);
		for (UINT l = 0; l < levels && l < 32; ++l)
		{
			sd[l].pSysMem = q;
			sd[l].SysMemPitch = (std::max)(1u, rec.outW >> l) * 4;
			q += (size_t)UiArtFmt::LevelBytes(rec.outW, rec.outH, l);
		}
		ID3D11Texture2D* tex = nullptr;
		HRESULT hr;
		{
			OwnScope own;
			hr = dev->CreateTexture2D(&td, sd, &tex);
		}
		if (FAILED(hr) || !tex)
		{
			if (Stops(hr)) return LA_STOP;
			ALOG("ui art: %d%%\\%s: texture refused (%08lx)", pct, p.name, (unsigned long)hr);
			return LA_FAIL;
		}
		Mark(tex);   // the art itself: a bind of its view (the game rebinding what it read back) never queues it
		if (g_countArt)
			if (ArtCounter* ac = new (std::nothrow) ArtCounter()) { tex->SetPrivateDataInterface(kArtCounterGuid, ac); ac->Release(); }
		const LoadResult vr = MakeViews(dev, tex, s.views, out);
		if (vr != LA_OK)
		{
			tex->Release();
			if (vr == LA_FAIL) ALOG("ui art: %d%%\\%s: view refused", pct, p.name);
			return vr;
		}
		out->tex = tex;
		return LA_OK;
	}

	// the pool's bytes into g_decodeLive while a run lives (the tests' check that a load leaves no buffer behind)
	struct LiveNote
	{
		const UiArtPipe::Run& run; LONG noted;
		explicit LiveNote(const UiArtPipe::Run& r) : run(r), noted(0) {}
		void Note() { const LONG now = (LONG)run.PoolBytes(); InterlockedExchangeAdd(&g_decodeLive, now - noted); noted = now; }
		~LiveNote() { InterlockedExchangeAdd(&g_decodeLive, -noted); }
	};

	// the art of one texture at pct (a texture recorded while a size is in use: on the calling thread, no decode threads)
	LoadResult LoadTexArt(ID3D11Device* dev, const Snap& s, int pct, Loaded* out)
	{
		Prep p;
		PlanArt(s, pct, &p);
		const size_t cost = PrepCost(p);
		PrepCtx ctx = { &s, &p, pct };
		UiArtPipe::Run run;
		run.Start(1, 0, kDecodeBudget, &cost, PrepareArt, CloseDecoder, &ctx);
		LiveNote live(run);
		run.Wait(0);
		live.Note();
		const LoadResult r = FinishArt(dev, s, pct, p, out, nullptr);
		run.Give(p.data);
		run.Done(0);
		run.Stop();
		run.FreeAll();
		live.Note();
		return r;
	}

	void SnapOf(void* key, const TexRec& t, Snap* s)
	{
		s->key = key; s->id = t.id; s->hash = t.hash; s->w = t.w; s->h = t.h; s->format = t.format; s->usage = t.usage; s->bind = t.bind;
		s->mips = t.mips;
		s->views.clear();
		for (void* vk : t.views)
		{
			auto vit = g_views.find(vk);
			if (vit == g_views.end() || vit->second.noArt) continue;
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
						if (vit == g_views.end() || vit->second.art || vit->second.noArt) continue;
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
	g_anyStore = !g_sizes.empty();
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

int UiArtPickPctWhole(LONG appliedPct, const int* built, int n)
{
	if (appliedPct <= 100 || !built) return 0;
	if (appliedPct % 100 == 0) return UiArtPickPct(appliedPct, built, n);
	int best = 0;
	for (int i = 0; i < n; ++i)
		if (built[i] % 100 == 0 && built[i] > appliedPct && (!best || built[i] < best)) best = built[i];
	return best ? best : UiArtPickPct(appliedPct, built, n);
}

namespace
{
	// any loaded store holds this key
	// any loaded store holds this key (hash, w, h, format) with this mip count
	bool InStore(uint64_t hash, UINT w, UINT h, DXGI_FORMAT f, UINT mips)
	{
		for (int i = 0; i < UiArtFmt::kSizeCount; ++i)
		{
			if (!g_stores[i].loaded) continue;
			const UiArtFmt::IndexRecord* r = UiArtFmt::Find(g_stores[i].recs, g_stores[i].count, hash, w, h, (uint32_t)f);
			if (!r) continue;
			UiArtFmt::IndexRecord rec;
			memcpy(&rec, r, sizeof rec);
			if (rec.mips == mips) return true;
		}
		return false;
	}

	// A qualifying texture in no store: counted; with listMisses it gets its miss note (before the caller marks it), and the line
	// "ui art: miss" is written at the first UI draw that samples it (UiArt_OnDraw), not here: most qualifying textures are 3D and
	// terrain art (block-compressed and mipped textures qualify by description) that no UI draw ever samples.
	void CountMiss(ID3D11Texture2D* tex, uint64_t hash, UINT w, UINT h)
	{
		InterlockedIncrement(&g_counts.notInStore);
		if (!g_env.listMisses || !tex) return;
		const MissNote m = { hash, w, h };
		tex->SetPrivateData(kMissGuid, sizeof m, &m);
	}

	// Records a texture whose hash is in a store (any thread, outside the locks): at its creation, or at the check of a texture
	// queued at a bind. False when it could not be (no lifetime object attached, out of memory): the caller marks it.
	bool RecordTex(ID3D11Texture2D* created, const D3D11_TEXTURE2D_DESC& td, uint64_t hash)
	{
		void* key = Key(created);
		uint64_t id;
		{
			Lock l;
			id = g_nextId++;
		}
		if (!Attach(created, false, key, id)) return false;
		RelList rel;
		Table* old = nullptr;
		bool ok = false;
		{
			Lock l;
			rel.reserve(64);
			auto it = g_tex.find(key);
			if (it != g_tex.end() && DropTex(it, rel)) old = Publish();   // a stale record under this key (never expected)
			TexRec r;
			r.id = id; r.hash = hash; r.w = td.Width; r.h = td.Height; r.format = td.Format; r.usage = td.Usage; r.bind = td.BindFlags;
			r.mips = DescMips(td); r.viewRefusedLogged = false;
			r.art = nullptr; r.artAt = 0; r.tried = 0;
			try { g_tex.emplace(key, r); ok = true; ++g_counts.recordedTotal; }
			catch (const std::bad_alloc&) { InterlockedIncrement(&g_counts.oom); }
			g_counts.recorded = (LONG)g_tex.size();
			g_recCount = (LONG)g_tex.size();
		}
		FreeTable(old);
		ReleaseAll(rel);
		return ok;
	}

	// Records a view of a recorded texture (any thread, outside the locks): at its creation, at a bind (a view of a texture recorded
	// late), or with the texture at the check. Loads its art when a size is in use, on this thread. True when the view is recorded
	// (with a substitute or, refused by MapViewDesc, without one: settled either way).
	bool RecordView(ID3D11Device* d, void* texKey, ID3D11ShaderResourceView* created)
	{
		void* viewKey = Key(created);
		uint64_t id;
		{
			Lock l;
			if (d != g_dev || g_tex.find(texKey) == g_tex.end()) return false;
			id = g_nextId++;
		}
		D3D11_SHADER_RESOURCE_VIEW_DESC desc;
		created->GetDesc(&desc);
		if (!Attach(created, true, viewKey, id)) return false;
		bool recorded = false;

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
			if (it == g_tex.end()) return false;   // dropped meanwhile (its lifetime object is ignored when it goes)
			try
			{
				auto vit = g_views.find(viewKey);
				if (vit != g_views.end() && DropView(vit, rel)) old = Publish();   // a stale record under this key (never expected)
				TexRec& t = it->second;
				const D3D11_SHADER_RESOURCE_VIEW_DESC gameDesc = desc;
				ViewRec v;
				v.id = id; v.tex = texKey; v.obj = created; v.desc = desc; v.art = nullptr;
				v.noArt = !MapViewDesc(&v.desc, t.format, t.mips);
				g_views.emplace(viewKey, v);
				try { t.views.push_back(viewKey); }
				catch (const std::bad_alloc&) { g_views.erase(viewKey); throw; }
				recorded = true;
				if (v.noArt)
				{
					++g_counts.viewsRefused;
					if (!t.viewRefusedLogged)
					{
						t.viewRefusedLogged = true;
						const UINT most = gameDesc.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D ? gameDesc.Texture2D.MostDetailedMip : gameDesc.Texture2DArray.MostDetailedMip;
						const UINT n = gameDesc.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D ? gameDesc.Texture2D.MipLevels : gameDesc.Texture2DArray.MipLevels;
						ALOG("ui art: %016llx %ux%u (format %u, %u mips): a view (format %u, dimension %u, mips %u+%d) gets no substitute: only "
						     "a view of the whole chain in a mapped format does", (unsigned long long)t.hash, t.w, t.h, (unsigned)t.format, t.mips,
						     (unsigned)gameDesc.Format, (unsigned)gameDesc.ViewDimension, most, (int)n);
					}
				}
				pct = g_cur; epoch = g_epoch;
				if (pct && !v.noArt)
				{
					if (t.art && t.artAt == pct)
					{
						plan = PLAN_VIEW;
						artTex = t.art;
						artTex->AddRef();
						snap.key = texKey; snap.id = t.id;
						SnapView sv = { viewKey, id, v.desc };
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
		if (plan == PLAN_NONE) return recorded;

		// a texture recorded while a size is in use: its art, on this thread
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
		if (lr != LA_OK) return true;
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
		return true;
	}

	// One bound view the cache does not know (NoteBind; any thread, outside the locks).
	void NoteView(ID3D11ShaderResourceView* v)
	{
		ID3D11Device* dev = nullptr;
		const LONG gen = g_cacheGen;   // a release meanwhile (another thread) empties the cache: nothing is cached after it
		{
			Lock l;
			if (g_views.find(Key(v)) != g_views.end()) { CacheSetIf(v, gen); return; }
		}
		ID3D11Resource* r = nullptr;
		v->GetResource(&r);
		if (!r) return;
		D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
		r->GetType(&dim);
		ID3D11Texture2D* t = nullptr;
		if (dim != D3D11_RESOURCE_DIMENSION_TEXTURE2D || FAILED(r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&t)) || !t || IsMarked(t))
		{
			// a buffer or another dimension, or a texture decided about: settled
			if (t) t->Release();
			r->Release();
			CacheSetIf(v, gen);
			return;
		}
		r->Release();   // t holds its own reference
		void* tk = Key(t);
		bool recorded;
		{
			Lock l;
			recorded = g_tex.find(tk) != g_tex.end();
			dev = g_dev;
		}
		if (recorded)
		{
			// a view of a texture recorded late (or of one whose view creation went unseen): recorded now, substituted at this bind
			// cached only once recorded: a failed record (another device, no lifetime object, out of memory) is looked at again
			if (dev && RecordView(dev, tk, v)) CacheSetIf(v, gen);
			t->Release();
			return;
		}
		D3D11_TEXTURE2D_DESC td;
		t->GetDesc(&td);
		v->AddRef();   // the entry's references: this one on the view, t's (from QueryInterface) on the texture
		bool queued = false;
		{
			Lock l;
			bool dup = false;
			for (const Queued& q : g_queue)
				if (q.key == tk) { dup = true; break; }
			if (!dup && g_queue.size() < (size_t)kUiArtQueueCap)
			{
				const Queued q = { tk, t, v, td };
				try { g_queue.push_back(q); queued = true; g_queueCount = (LONG)g_queue.size(); }
				catch (const std::bad_alloc&) { InterlockedIncrement(&g_counts.oom); }
			}
			else if (!dup)
				InterlockedIncrement(&g_counts.queueFull);
		}
		if (!queued) { v->Release(); t->Release(); }   // not cached either: looked at again at its next bind
	}

	// After textures were recorded at the check (render thread, immediate context): a PS slot holding the game's original of a view
	// that now has a substitute gets it, with the original kept as the slot's shadow (as UiArt_Tick does at a switch), so a view the
	// game keeps bound changes this frame.
	void RebindNew(ID3D11DeviceContext* immediate)
	{
		ID3D11ShaderResourceView* slots[kSlots] = {};
		ID3D11ShaderResourceView* to[kSlots] = {};
		bool set[kSlots] = {};
		immediate->PSGetShaderResources(0, kSlots, slots);
		RelList rel;
		{
			Lock l;
			rel.reserve(kSlots + 16);
			for (UINT i = 0; i < kSlots; ++i)
			{
				ID3D11ShaderResourceView* v = slots[i];
				Entry* e = v ? Lookup(g_table, Key(v)) : nullptr;   // g_table changes only under g_cs
				if (!e) continue;
				to[i] = e->sub; to[i]->AddRef(); set[i] = true;
				ID3D11ShaderResourceView* sh = g_shadow[i];
				if (sh != v) { if (sh) Rel(rel, sh); v->AddRef(); g_shadow[i] = v; }
			}
		}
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
		ReleaseAll(rel);
	}

	void ReleaseQueued(std::vector<Queued>& q)
	{
		for (Queued& e : q) { e.view->Release(); e.tex->Release(); }
		q.clear();
	}
}

void UiArt_OnCreateTex2D(ID3D11Device* d, const D3D11_TEXTURE2D_DESC* td, const D3D11_SUBRESOURCE_DATA* sd, ID3D11Texture2D* created)
{
	if (!d || !td || !created) return;
	if (Own()) { Mark(created); return; }   // the compositor's own textures are never checked at a bind
	bool other;
	{
		Lock l;
		if (!g_dev) g_dev = d;
		other = d != g_dev;
	}
	// every creation decided about here that is not recorded is marked, so a bind never queues it
	if (other) { Mark(created); return; }
	// spec 5.5's qualification (5.8 fixes 2 and 3): a description that could have art and initial data for every level (level 0's
	// at a pitch of at least a row; only level 0 is hashed)
	uint64_t hash = 0;
	bool ok = sd && ArtDescCould(*td);
	const UINT mips = ok ? DescMips(*td) : 0;
	for (UINT l = 0; ok && l < mips; ++l)
		if (!sd[l].pSysMem) ok = false;
	if (!ok || !Level0Hash(*td, sd->pSysMem, sd->SysMemPitch, &hash)) { Mark(created); return; }
	if (!InStore(hash, td->Width, td->Height, td->Format, mips))
	{
		CountMiss(created, hash, td->Width, td->Height);
		Mark(created);
		return;
	}
	if (!RecordTex(created, *td, hash)) Mark(created);
}

void UiArt_OnCreateSRV(ID3D11Device* d, ID3D11Resource* r, const D3D11_SHADER_RESOURCE_VIEW_DESC* vd, ID3D11ShaderResourceView* created)
{
	(void)vd;   // the created view's own description is stored (a null vd is the texture's default view)
	if (!created) return;
	CacheEvict(created);   // a new view: the bind cache may know its address from an older one
	if (g_env.listMisses) MissCacheEvict(created);
	if (!d || !r || Own()) return;
	RecordView(d, Key(r), created);
}

void UiArt_NoteBind(UINT start, UINT n, ID3D11ShaderResourceView* const* in)
{
	if (!in || n > kSlots || start > kSlots - n) return;
	if (!g_anyStore || Own()) return;
	for (UINT i = 0; i < n; ++i)
	{
		ID3D11ShaderResourceView* v = in[i];
		if (v && !CacheHas(v)) NoteView(v);
	}
}

void UiArt_CheckQueued(ID3D11Device* d, ID3D11DeviceContext* immediate, int maxPerFrame)
{
	if (!d || !immediate) return;
	std::vector<Queued> refuse, check, views;
	{
		Lock l;
		if (!g_dev) g_dev = d;   // as UiArt_Tick
		if (d != g_dev || g_queue.empty()) return;
		try
		{
			refuse.reserve(g_queue.size());
			check.reserve(g_queue.size());
			views.reserve(g_queue.size());
		}
		catch (const std::bad_alloc&) { InterlockedIncrement(&g_counts.oom); return; }
		size_t keep = 0;
		for (size_t i = 0; i < g_queue.size(); ++i)
		{
			const Queued& q = g_queue[i];
			if (g_tex.find(q.key) != g_tex.end()) views.push_back(q);   // recorded meanwhile: only its view to record
			else if (!ArtDescCould(q.desc)) refuse.push_back(q);         // never read back (DYNAMIC, STAGING, BC, mipped, ...)
			else if ((int)check.size() < maxPerFrame) check.push_back(q);
			else g_queue[keep++] = q;                                     // a later frame (order kept)
		}
		g_queue.resize(keep);
		g_queueCount = (LONG)keep;
	}

	const unsigned refused = (unsigned)refuse.size();
	for (Queued& q : refuse) { Mark(q.tex); InterlockedIncrement(&g_counts.refusedAtBind); }

	// level 0 of each candidate copied to a staging texture; every copy is issued before the first Map, so the GPU is waited on once
	std::vector<ID3D11Texture2D*> st(check.size(), nullptr);
	for (size_t i = 0; i < check.size(); ++i)
	{
		Queued& q = check[i];
		if (IsMarked(q.tex)) continue;   // decided meanwhile
		ID3D11Device* td = nullptr;
		q.tex->GetDevice(&td);
		const bool same = td == d;
		if (td) td->Release();
		if (!same) { Mark(q.tex); continue; }
		D3D11_TEXTURE2D_DESC sd = q.desc;   // level 0 only (a BC original's staging copy is BC too: its block rows are hashed)
		sd.MipLevels = 1; sd.ArraySize = 1;
		sd.Usage = D3D11_USAGE_STAGING; sd.BindFlags = 0; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ; sd.MiscFlags = 0;
		HRESULT hr;
		{
			OwnScope own;
			hr = d->CreateTexture2D(&sd, nullptr, &st[i]);
			if (SUCCEEDED(hr) && st[i]) immediate->CopySubresourceRegion(st[i], 0, 0, 0, 0, q.tex, 0, nullptr);
		}
		if (FAILED(hr) || !st[i])
		{
			st[i] = nullptr;
			Mark(q.tex);
			ALOG("ui art: bind check: staging texture refused (%08lx)", (unsigned long)hr);
		}
	}
	int checked = 0, recorded = 0;
	for (size_t i = 0; i < check.size(); ++i)
	{
		if (!st[i]) continue;
		Queued& q = check[i];
		D3D11_MAPPED_SUBRESOURCE m = {};
		HRESULT hr;
		{
			OwnScope own;
			hr = immediate->Map(st[i], 0, D3D11_MAP_READ, 0, &m);
		}
		uint64_t hash = 0;
		const bool mapped = SUCCEEDED(hr) && Level0Hash(q.desc, m.pData, m.RowPitch, &hash);
		if (SUCCEEDED(hr))
		{
			OwnScope own;
			immediate->Unmap(st[i], 0);
		}
		st[i]->Release();
		st[i] = nullptr;
		if (!mapped) { Mark(q.tex); ALOG("ui art: bind check: readback refused (%08lx)", (unsigned long)hr); continue; }
		++checked;
		InterlockedIncrement(&g_counts.checkedAtBind);
		if (!InStore(hash, q.desc.Width, q.desc.Height, q.desc.Format, DescMips(q.desc))) { CountMiss(q.tex, hash, q.desc.Width, q.desc.Height); Mark(q.tex); continue; }
		if (!RecordTex(q.tex, q.desc, hash)) { Mark(q.tex); continue; }
		++recorded;
		InterlockedIncrement(&g_counts.recordedAtBind);
		RecordView(d, q.key, q.view);   // the view it was seen with; its others are recorded at their next bind
	}
	for (Queued& q : views) RecordView(d, q.key, q.view);
	ReleaseQueued(refuse);
	ReleaseQueued(check);
	const bool any = recorded || !views.empty();
	ReleaseQueued(views);
	if (any) RebindNew(immediate);
	if (checked || refused || recorded)
		ALOG("ui art: bind check: %d checked, %d recorded, %u refused by description", checked, recorded, refused);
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
	if (!r || (!g_recCount && !g_queueCount)) return;
	void* key = Key(r);
	RelList rel;
	Table* old = nullptr;
	std::vector<Queued> dropped;
	bool any = false;
	{
		Lock l;
		// a texture waiting for its check (a deferred-context write, say): out of the queue, so its written content is never
		// hashed and taken for the content it was created with
		for (size_t i = 0; i < g_queue.size(); ++i)
			if (g_queue[i].key == key)
			{
				try { dropped.push_back(g_queue[i]); }
				catch (const std::bad_alloc&) { InterlockedIncrement(&g_counts.oom); break; }   // stays queued: checked as before
				g_queue.erase(g_queue.begin() + (ptrdiff_t)i);
				g_queueCount = (LONG)g_queue.size();
				any = true;
				break;
			}
		auto it = g_tex.find(key);
		if (it != g_tex.end())
		{
			rel.reserve(64);
			if (DropTex(it, rel)) old = Publish();
			InterlockedIncrement(&g_counts.droppedWritten);
			any = true;
		}
	}
	FreeTable(old);
	ReleaseAll(rel);
	if (!any) return;
	Mark(r);   // the written-later rule: never queued at a bind again (its hash would be of the written content)
	ReleaseQueued(dropped);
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
	LARGE_INTEGER t0 = {}, qf = {};
	QueryPerformanceCounter(&t0);
	size_t released = 0;   // textures recorded when the art goes off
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
		released = g_tex.size();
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

	// the files and creations, outside the locks: each file read and decoded on the decode threads (Task 24), each texture made
	// here, in order, with its log line and counts, as each file is ready
	std::vector<Loaded> loaded;
	loaded.reserve(snaps.size());
	unsigned absent = 0, failed = 0, threads = 0;
	bool stopped = false;
	LONGLONG decodeTicks = 0;
	if (!snaps.empty())
	{
		std::vector<Prep> preps;
		std::vector<size_t> cost;
		try { preps.resize(snaps.size()); cost.resize(snaps.size()); }
		catch (const std::bad_alloc&)
		{
			preps.clear();
			InterlockedIncrement(&g_counts.oom);
			ALOG("ui art: out of memory starting the switch to %d%%: art off", p);
		}
		for (size_t i = 0; i < preps.size(); ++i) { PlanArt(snaps[i], p, &preps[i]); cost[i] = PrepCost(preps[i]); }
		const LONG asked = g_decodeThreads;
		PrepCtx ctx = { snaps.data(), preps.data(), p };
		UiArtPipe::Run run;
		run.Start(preps.size(), asked < 0 ? UiArtPipe::DefaultWorkers() : (unsigned)asked, kDecodeBudget, cost.data(), PrepareArt, CloseDecoder, &ctx);
		threads = run.Workers();
		LiveNote live(run);
		for (size_t i = 0; i < preps.size(); ++i)
		{
			run.Wait(i);
			live.Note();
			Loaded L;
			LoadResult r;
			if (g_loadHook && g_loadHook(i)) { r = LA_STOP; L.key = snaps[i].key; L.id = snaps[i].id; L.tex = nullptr; }
			else r = FinishArt(dev, snaps[i], p, preps[i], &L, &decodeTicks);
			run.Give(preps[i].data);
			preps[i].data = nullptr;
			run.Done(i);
			CountLoad(r);
			if (r == LA_ABSENT) ++absent;
			if (r == LA_FAIL) ++failed;
			if (r == LA_STOP)
			{
				stopped = true;
				ALOG("ui art: out of video memory switching to %d%%: %u of %u textures loaded, the rest stay original", p, (unsigned)loaded.size(), (unsigned)snaps.size());
				break;
			}
			if (r == LA_OK) loaded.push_back(std::move(L));
		}
		run.Stop();   // the decode threads joined (a stop drops what they prepared ahead), then every buffer freed
		g_lastThreads = threads;
		g_lastPeak = run.PeakBytes();
		run.FreeAll();
		live.Note();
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
		// the art in use until this switch, by kind (the game-end line: a game ends with the switch off)
		g_counts.artBefore = g_counts.artBeforeBc = g_counts.artBeforeMipped = 0;
		for (auto& kv : g_tex)
			if (kv.second.art)
			{
				++g_counts.artBefore;
				if (BlockBytes(kv.second.format)) ++g_counts.artBeforeBc;
				if (kv.second.mips > 1) ++g_counts.artBeforeMipped;
			}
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
	// one line at every switch (the design's 5.5 and its log fixes), with the time it took
	LARGE_INTEGER t1 = {};
	QueryPerformanceCounter(&t1);
	QueryPerformanceFrequency(&qf);
	const unsigned long ms = qf.QuadPart ? (unsigned long)((t1.QuadPart - t0.QuadPart) * 1000 / qf.QuadPart) : 0;
	const unsigned long decodeMs = qf.QuadPart ? (unsigned long)(decodeTicks * 1000 / qf.QuadPart) : 0;
	// codec-1 files without Cabinet.dll (Windows 7): one line for the session, with the textures this switch left without art
	const LONG missing = InterlockedExchange(&g_codecMissing, 0);
	if (missing && !InterlockedExchange(&g_codecMissingLogged, 1))
		ALOG("ui art: codec 1 needs Windows 8 or later; %ld textures without art", (long)missing);
	if (p)
	{
		char how[32] = " inline";   // the decode threads (Task 24); decodeMs is their decode time added up
		if (threads) snprintf(how, sizeof how, " on %u threads", threads);
		ALOG("ui art: size %d%%: %u textures switched in %lu ms, %u not in the store, %u failed, decode %lu ms%s%s", p, (unsigned)loaded.size(), ms,
		     absent, failed, decodeMs, how, stopped ? ", stopped by out of video memory" : "");
	}
	else
		ALOG("ui art: off: art released for %u textures in %lu ms", (unsigned)released, ms);
}

bool UiArt_InUse() { return g_inUse != 0; }

unsigned UiArt_SubstituteMask(UINT n, ID3D11ShaderResourceView* const* views)
{
	if (!views || !g_inUse) return 0;
	if (n > 32) n = 32;
	unsigned mask = 0;
	AcquireSRWLockShared(&g_srw);
	if (Table* t = g_table)
		for (UINT i = 0; i < n; ++i)
		{
			ID3D11ShaderResourceView* v = views[i];
			if (!v) continue;
			for (uint32_t j = HashPtr(v) & t->mask; t->s[j].sub; j = (j + 1) & t->mask)
				if (t->s[j].sub == v) { mask |= 1u << i; break; }
		}
	ReleaseSRWLockShared(&g_srw);
	return mask;
}

void UiArt_NoteNonUiDraw(UINT n, ID3D11ShaderResourceView* const* views, ID3D11DeviceContext* c)
{
	if (!views || n > kSlots || !g_inUse || !g_env.listMisses) return;
	struct Hit { uint64_t hash; UINT w, h; };
	Hit hits[kSlots];
	UINT nh = 0;
	AcquireSRWLockShared(&g_srw);
	if (Table* t = g_table)
		for (UINT i = 0; i < n; ++i)
		{
			ID3D11ShaderResourceView* v = views[i];
			if (!v) continue;
			for (uint32_t j = HashPtr(v) & t->mask; t->s[j].sub; j = (j + 1) & t->mask)
				if (t->s[j].sub == v) { hits[nh].hash = t->s[j].hash; hits[nh].w = t->s[j].w; hits[nh].h = t->s[j].h; ++nh; break; }
		}
	ReleaseSRWLockShared(&g_srw);
	if (!nh) return;
	// the fresh hashes under g_cs; the draw described (D3D calls) and logged after it (Task 21 review: no D3D call under g_cs)
	UINT nf = 0;
	{
		Lock l;
		for (UINT i = 0; i < nh; ++i)
		{
			bool fresh = false;
			try { fresh = g_audited.insert(hits[i].hash).second; }
			catch (const std::bad_alloc&) { break; }
			if (!fresh) continue;
			++g_counts.nonUiDraw;
			hits[nf++] = hits[i];
		}
	}
	if (!nf) return;
	char how[256] = "";
	if (c && g_env.describeDraw) { how[0] = ' '; how[1] = '('; g_env.describeDraw(c, how + 2, sizeof how - 3); strcat_s(how, ")"); }
	for (UINT i = 0; i < nf; ++i) ALOG("ui art: non-ui draw %016llx %ux%u%s", (unsigned long long)hits[i].hash, hits[i].w, hits[i].h, how);
}

void UiArt_NoteUiDraw(UINT n, ID3D11ShaderResourceView* const* views)
{
	if (!views || n > kSlots || !g_env.listMisses) return;
	for (UINT i = 0; i < n; ++i)
	{
		ID3D11ShaderResourceView* v = views[i];
		if (!v || MissCacheHas(v)) continue;
		const LONG gen = g_cacheGen;
		ID3D11Resource* r = nullptr;
		v->GetResource(&r);
		if (!r) continue;
		MissNote m = {};
		UINT sz = sizeof m;
		bool settled;
		if (SUCCEEDED(r->GetPrivateData(kMissGuid, &sz, &m)) && sz == sizeof m)
		{
			settled = true;
			Lock l;
			bool fresh = false;
			try { fresh = g_missLogged.insert(m.hash).second; }
			catch (const std::bad_alloc&) { settled = false; }
			if (fresh)
			{
				++g_counts.missAtUiDraw;
				ALOG("ui art: miss %016llx %ux%u", (unsigned long long)m.hash, m.w, m.h);
			}
		}
		else if (IsMarked(r)) settled = true;   // decided about, not a miss (or a miss before listMisses: never)
		else
		{
			Lock l;
			settled = g_tex.count(Key(r)) != 0;   // recorded: in a store
		}
		r->Release();
		if (settled && g_cacheGen == gen) g_missCache[CacheSlot(v)] = v;
	}
}

void UiArt_OnDraw(ID3D11DeviceContext* c)
{
	if (!c || !g_env.listMisses || !g_env.isUiDraw || Own()) return;
	const bool ui = g_env.isUiDraw(c);   // first: it learns the UI vertex shaders (also at 1x, with no mip bias)
	if (!ui && (!g_inUse || !g_env.uiDrawKnown || !g_env.uiDrawKnown())) return;   // the audit: substitutes only, and nothing
	                                                                                   // before a UI draw can be told at all
	ID3D11ShaderResourceView* v[kUiArtDrawSlots] = {};
	c->PSGetShaderResources(0, kUiArtDrawSlots, v);
	if (ui) UiArt_NoteUiDraw(kUiArtDrawSlots, v);
	else UiArt_NoteNonUiDraw(kUiArtDrawSlots, v, c);
	for (UINT i = 0; i < kUiArtDrawSlots; ++i) if (v[i]) v[i]->Release();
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

LONG UiArt_TakeGameRecorded()
{
	Lock l;
	const LONG n = g_counts.recordedTotal - g_gameBase;
	g_gameBase = g_counts.recordedTotal;
	return n;
}

void UiArt_ReleaseDevice()
{
	RelList rel;
	Table* old = nullptr;
	std::vector<Queued> queued;
	{
		Lock l;
		queued.swap(g_queue);
		g_queueCount = 0;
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
	ReleaseQueued(queued);
	CacheClear();
	MissCacheClear();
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
	g_gameBase = 0;
	g_audited.clear();
	g_missLogged.clear();
	for (Store& s : g_stores) { s.loaded = false; s.bytes.clear(); s.recs = nullptr; s.count = 0; }
	g_sizes.clear();
	g_anyStore = 0;
	UiArt_SetCodecLoaderForTest(nullptr);
	g_decodeThreads = -1;   // the Task 24 hooks: the default threads, no load or prepare hook, no art counter
	g_loadHook = nullptr;
	g_prepHook = nullptr;
	g_countArt = 0;
	g_codecMissing = 0;
	g_codecMissingLogged = 0;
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

int UiArt_QueueCountForTest()
{
	Lock l;
	return (int)g_queue.size();
}

void UiArt_SetCodecLoaderForTest(bool (*load)(UiArtCodec::Api* out))
{
	AcquireSRWLockExclusive(&g_codecSrw);
	g_codecLoader = load ? load : UiArtCodec::LoadSystem;
	g_codecTried = false;
	g_codecOk = false;
	memset(&g_codec, 0, sizeof g_codec);
	ReleaseSRWLockExclusive(&g_codecSrw);
}

void UiArt_SetDecodeThreadsForTest(int n) { InterlockedExchange(&g_decodeThreads, n < 0 ? -1 : n); }

UiArtDecodeStats UiArt_DecodeStatsForTest()
{
	UiArtDecodeStats s = { g_lastThreads, g_lastPeak, g_decodeLive };
	return s;
}

void UiArt_SetLoadHookForTest(bool (*hook)(size_t item)) { g_loadHook = hook; }

void UiArt_SetPrepareHookForTest(int (*hook)(size_t item)) { g_prepHook = hook; }

void UiArt_CountArtForTest(bool on) { InterlockedExchange(&g_countArt, on ? 1 : 0); }

LONG UiArt_ArtAliveForTest() { return g_artAlive; }
