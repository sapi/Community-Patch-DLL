// particle_tap.cpp - the compositor's particle tap (epic 0042, ticket 4788 E3a). Written 2026-12-06 for this repository
// (GPL-3.0-or-later). What it does and why: particle_tap.h; the section: shell/common/shell_particle_tap.h; the facts and
// the design: research/05-graphics-composition/effects-server.md section 5. TEST ONLY (particle_tap=1). It reads: Get*
// calls and GPU copies into its own staging; nothing of the EXE is written (D228).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "particle_tap.h"
#include <stdio.h>
#include <string.h>
#include <vector>
#include <utility>
#include "fork_programs.h"
#include "shell_particle_tap.h"

#if defined(__SANITIZE_ADDRESS__)
#include <sanitizer/asan_interface.h>
static __declspec(noinline) void PtAsanAfterSeh()   // as unit_filter.cpp UfAsanAfterSeh
{
	volatile char probe = 0;
	char* p = (char*)&probe;
	__asan_unpoison_memory_region(p - 65536, 65536);
}
#else
static inline void PtAsanAfterSeh() {}
#endif

static void (*volatile g_log)(const char* fmt, ...);
#define PLOG(...) do { void (*l_)(const char*, ...) = g_log; if (l_) l_(__VA_ARGS__); } while (0)

static volatile LONG g_key = -1;        // particle_tap: -1 not read yet, 0, 1
static volatile LONG g_off;             // the tap is off for the process
static volatile LONG g_resolved;        // path 2 marked the Fork programs
static char g_offWhy[160];

static inline bool KeyOn() { return g_key == 1; }
bool ParticleTap_Wanted(void) { return g_key == 1 && !g_off; }
bool ParticleTap_Active(void) { return g_key == 1 && !g_off && g_resolved; }

void ParticleTap_Configure(int key, void (*log)(const char* fmt, ...))
{
	if (log) g_log = log;
	if (InterlockedCompareExchange(&g_key, key ? 1 : 0, -1) != -1) return;
	if (key)
		PLOG("particle_tap: particle_tap=1 - TEST ONLY: the Fork programs are resolved by path 2 and every Fork draw's index range, vertex "
		     "range and VS cb1 are copied on its context into the tap's staging and published to Local\\VPShellParticleTap.%u "
		     "(the draws pass unchanged)", GetCurrentProcessId());
}

void ParticleTap_TurnOff(const char* why)
{
	if (!KeyOn()) return;
	if (InterlockedExchange(&g_off, 1) == 0)
	{
		_snprintf_s(g_offWhy, _TRUNCATE, "%s", why ? why : "?");
		PLOG("particle_tap: LOUD: the particle tap is OFF for this process: %s (every draw passes; the unit and model filters go on)", g_offWhy);
	}
}

void ParticleTap_Resolved(void) { InterlockedExchange(&g_resolved, 1); }

// ---------------------------------------------------------------------------------------------------------------------
// Counters ("particletap" lines)
// ---------------------------------------------------------------------------------------------------------------------
enum { PC_DRAWS, PC_RECORDED, PC_NOT_PAIR, PC_NO_ARGS, PC_DEFERRED, PC_NO_STAGE, PC_SLOT_FULL, PC_STALE, PC_VTX_OUTSIDE,
	PC_TRUNCATED, PC_PUBLISHED, PC_MAPS, PC_MAP_FAIL, PC_MISMATCH, PC_LISTS, PC_TEX_KEYS, PC_KEY_REUSE, PC_KEY_FULL, PC_COUNT };
static const char* const kPcNames[PC_COUNT] = { "draws", "recorded", "not_pair", "no_args", "deferred", "no_stage", "slot_full",
	"stale", "vtx_outside", "truncated", "published", "maps", "map_fail", "mismatch", "lists", "tex_keys", "key_reuse", "key_full" };
static volatile LONG g_pc[PC_COUNT];
static volatile LONGLONG g_copyBytes, g_mapQpc, g_pubQpc;
static int64_t g_freq;
static inline void Pc(int i, LONG n = 1) { InterlockedExchangeAdd(&g_pc[i], n); }
static inline int64_t Qpc() { LARGE_INTEGER q; QueryPerformanceCounter(&q); return q.QuadPart; }

// ---------------------------------------------------------------------------------------------------------------------
// The staging ring: slot k % 3 holds the copies of tap frame k (allocated by an interlocked add under the shared lock;
// the Present switches the slot under the exclusive lock)
// ---------------------------------------------------------------------------------------------------------------------
struct Stage { ID3D11Buffer* buf; uint32_t cap; volatile LONG used; uint32_t frame; };
static Stage g_st[VPPTAP_SLOTS];
static SRWLOCK g_stLock = SRWLOCK_INIT;
static volatile LONG g_frame = 1;          // the tap frame being recorded (1, 2, ...)
static volatile LONG g_wantCap;            // the staging size the draws asked for (created at a Present)
static const uint32_t kStageMin = 1u << 20, kStageMax = 32u << 20, kCbMax = 4096u;

struct Rec
{
	VPParticleTapDraw d;
	uint32_t slot, slotFrame;   // the staging slot and its frame (VPPTAP_SLOTS = no copy)
	uint32_t idxAt, vtxAt, cbAt;
	bool filled;
	std::vector<uint8_t> bytes;  // idx, vtx, cb, filled at the slot's Map
};

// ---------------------------------------------------------------------------------------------------------------------
// The records: the current frame's (immediate draws and placed lists), the deferred contexts' pending ones, the finished
// lists', and the closed frames waiting for their staging
// ---------------------------------------------------------------------------------------------------------------------
struct Closed { uint32_t frame; int64_t presentCount, presentQpc; uint32_t truncated, notPair; std::vector<Rec> recs; };
static SRWLOCK g_recLock = SRWLOCK_INIT;
static std::vector<Rec> g_cur;
static std::vector<std::pair<void*, std::vector<Rec>>> g_ctxPend;   // deferred context -> its records since its last Finish
static std::vector<std::pair<void*, std::vector<Rec>>> g_clRecs;    // command list -> its records
static std::vector<Closed> g_closed;
static volatile LONG g_frameTrunc, g_frameNotPair;
static const size_t kClMax = 256;

static std::vector<Rec>* Find(std::vector<std::pair<void*, std::vector<Rec>>>& v, void* k, bool make)
{
	for (auto& e : v) if (e.first == k) return &e.second;
	if (!make) return nullptr;
	v.emplace_back(k, std::vector<Rec>());
	return &v.back().second;
}

static void Place(Rec&& r)   // g_recLock held
{
	if (g_cur.size() >= VPPTAP_MAX_DRAWS) { InterlockedIncrement(&g_frameTrunc); Pc(PC_TRUNCATED); return; }
	if (r.slot < VPPTAP_SLOTS && r.slotFrame + 2 < (uint32_t)g_frame)
	{
		r.d.flags |= VPPTAP_F_STALE | VPPTAP_F_NOBYTES;   // its slot was read (and reused) before its list ran
		r.slot = VPPTAP_SLOTS;
		Pc(PC_STALE);
	}
	g_cur.push_back(std::move(r));
}

// ---------------------------------------------------------------------------------------------------------------------
// The draw
// ---------------------------------------------------------------------------------------------------------------------
template <class T> static void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }
static inline uint32_t Al16(uint32_t n) { return (n + 15u) & ~15u; }
static uint32_t BufBytes(ID3D11Buffer* b) { if (!b) return 0; D3D11_BUFFER_DESC d; b->GetDesc(&d); return d.ByteWidth; }

// The textures' session keys (VPPTAP_VERSION 2, 4788 a3; shell_particle_tap.h VPPTAP_KEY_*): an open-addressed table keyed
// by the texture object (the resource behind the view), read under the shared lock, written under the exclusive one. The
// table never holds a reference (an object's lifetime stays the EXE's); a seen object whose size, format, mips or content
// hash changed (its address reused) gets a new key, counted key_reuse.
struct TexKeyEnt { const void* obj; uint32_t w, h, fmt, mips; uint64_t hash; uint32_t key; };
static const uint32_t kKeyCap = 1024;            // a power of two; the archives hold 206 effect textures
static TexKeyEnt g_keys[kKeyCap];
static uint32_t g_keyN, g_keyFrame, g_keyOrd;   // entries used; the frame of the last new key and its order in it
static SRWLOCK g_keyLock = SRWLOCK_INIT;

static inline uint32_t KeySlot(const void* p) { return (uint32_t)(((uintptr_t)p >> 4) * 2654435761u) & (kKeyCap - 1); }
static inline bool KeySame(const TexKeyEnt& e, const VPParticleTapTex& t)
{
	return e.w == t.width && e.h == t.height && e.fmt == t.format && e.mips == t.mips && e.hash == t.hash;
}

static uint32_t NewKey()   // g_keyLock exclusive
{
	const uint32_t f = (uint32_t)g_frame;
	if (f != g_keyFrame) { g_keyFrame = f; g_keyOrd = 0; }
	if (g_keyOrd >= 255u || f >= (1u << 24)) { Pc(PC_KEY_FULL); return VPPTAP_KEY_FULL; }
	Pc(PC_TEX_KEYS);
	return (f << 8) | ++g_keyOrd;
}

static uint32_t TexKey(const void* obj, const VPParticleTapTex& t)
{
	const uint32_t s0 = KeySlot(obj);
	AcquireSRWLockShared(&g_keyLock);
	for (uint32_t i = 0; i < kKeyCap; ++i)
	{
		const TexKeyEnt& e = g_keys[(s0 + i) & (kKeyCap - 1)];
		if (!e.obj) break;
		if (e.obj == obj && KeySame(e, t)) { const uint32_t k = e.key; ReleaseSRWLockShared(&g_keyLock); return k; }
		if (e.obj == obj) break;
	}
	ReleaseSRWLockShared(&g_keyLock);
	AcquireSRWLockExclusive(&g_keyLock);
	uint32_t key = VPPTAP_KEY_FULL;
	TexKeyEnt* empty = nullptr;
	bool done = false;
	for (uint32_t i = 0; i < kKeyCap && !done; ++i)
	{
		TexKeyEnt& e = g_keys[(s0 + i) & (kKeyCap - 1)];
		if (!e.obj) { empty = &e; break; }
		if (e.obj != obj) continue;
		if (KeySame(e, t)) key = e.key;   // another thread gave it meanwhile
		else
		{
			key = NewKey();
			Pc(PC_KEY_REUSE);
			e.w = t.width; e.h = t.height; e.fmt = t.format; e.mips = t.mips; e.hash = t.hash; e.key = key;
		}
		done = true;
	}
	if (!done)
	{
		if (empty && g_keyN < kKeyCap - kKeyCap / 4)   // the table stays at most three quarters full
		{
			key = NewKey();
			empty->obj = obj; empty->w = t.width; empty->h = t.height; empty->fmt = t.format; empty->mips = t.mips; empty->hash = t.hash;
			empty->key = key;
			++g_keyN;
		}
		else Pc(PC_KEY_FULL);
	}
	ReleaseSRWLockExclusive(&g_keyLock);
	return key;
}

static void TexId(ID3D11ShaderResourceView* v, VPParticleTapTex& t, uint32_t& key)
{
	memset(&t, 0, sizeof(t));
	key = VPPTAP_KEY_NONE;
	if (!v) return;
	ID3D11Resource* r = nullptr;
	v->GetResource(&r);
	if (!r) return;
	D3D11_RESOURCE_DIMENSION dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
	r->GetType(&dim);
	if (dim == D3D11_RESOURCE_DIMENSION_TEXTURE2D)
	{
		D3D11_TEXTURE2D_DESC td;
		((ID3D11Texture2D*)r)->GetDesc(&td);
		t.width = td.Width; t.height = td.Height; t.format = (uint32_t)td.Format; t.mips = td.MipLevels;
		uint64_t h = 0;
		if (UnitFilter_TexIdentity(r, &h)) t.hash = h;
	}
	key = TexKey(r, t);
	r->Release();
}

static void Copy(ID3D11DeviceContext* c, ID3D11Buffer* dst, uint32_t at, ID3D11Buffer* src, uint32_t from, uint32_t n)
{
	D3D11_BOX box = { from, 0, 0, from + n, 1, 1 };
	c->CopySubresourceRegion(dst, 0, at, 0, 0, src, 0, &box);
}

static void OnDraw(const PtDraw& in)
{
	Pc(PC_DRAWS);
	const VPForkPair* pair = nullptr;
	for (int k = 0; k < VPFORK_PAIRS; ++k)
		if (kVPForkPairs[k].vs == in.vs && kVPForkPairs[k].ps == in.ps) { pair = &kVPForkPairs[k]; break; }
	if (!pair) { Pc(PC_NOT_PAIR); InterlockedIncrement(&g_frameNotPair); return; }
	if (!in.indexed) { Pc(PC_NO_ARGS); return; }   // the EXE draws Fork with DrawIndexedInstanced only (5.1)
	ID3D11DeviceContext* c = in.c;
	const bool deferred = c->GetType() == D3D11_DEVICE_CONTEXT_DEFERRED;
	Rec r = {};
	VPParticleTapDraw& d = r.d;
	d.flags = VPPTAP_F_INDEXED | (deferred ? VPPTAP_F_DEFERRED : 0u) | (in.trackOk ? 0u : VPPTAP_F_TRACK_MISMATCH);
	if (!in.trackOk) Pc(PC_MISMATCH);
	d.vs = in.vs; d.ps = in.ps; d.material = pair->material; d.pass = pair->pass;
	d.indexCount = in.indexCount; d.instanceCount = in.instanceCount; d.startIndex = in.startIndex; d.startInstance = in.startInstance;
	d.baseVertex = in.baseVertex;
	d.qpc = Qpc();
	ID3D11Buffer* ib = nullptr; DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN; UINT ibOff = 0;
	ID3D11Buffer* vb = nullptr; UINT stride = 0, vbOff = 0;
	ID3D11Buffer* cb = nullptr;
	ID3D11ShaderResourceView* srv[2] = {};
	ID3D11BlendState* bs = nullptr; FLOAT bf[4]; UINT mask = 0;
	c->IAGetIndexBuffer(&ib, &fmt, &ibOff);
	c->IAGetVertexBuffers(0, 1, &vb, &stride, &vbOff);
	c->VSGetConstantBuffers(1, 1, &cb);
	c->PSGetShaderResources(0, 2, srv);
	c->OMGetBlendState(&bs, bf, &mask);
	d.ibFormat = (uint32_t)fmt; d.ibOffset = ibOff; d.vbStride = stride; d.vbOffset = vbOff;
	d.ibBytes = BufBytes(ib); d.vbBytes = BufBytes(vb); d.cbBytes = BufBytes(cb);
	TexId(srv[0], d.tex[0], d.texKey[0]);
	TexId(srv[1], d.tex[1], d.texKey[1]);
	D3D11_BLEND_DESC bd = {};
	if (bs) bs->GetDesc(&bd);
	else { bd.RenderTarget[0].SrcBlend = bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE; bd.RenderTarget[0].DestBlend = bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
	       bd.RenderTarget[0].BlendOp = bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD; }
	const D3D11_RENDER_TARGET_BLEND_DESC& b0 = bd.RenderTarget[0];
	d.blendEnable = b0.BlendEnable ? 1u : 0u; d.srcBlend = b0.SrcBlend; d.destBlend = b0.DestBlend; d.blendOp = b0.BlendOp;
	d.srcBlendAlpha = b0.SrcBlendAlpha; d.destBlendAlpha = b0.DestBlendAlpha; d.blendOpAlpha = b0.BlendOpAlpha;
	// the ranges: the index range of the draw; the vertex range of its quads (quads of 4 vertices and 6 indices,
	// effects-server.md 5.1) with one quad more on each side (4788 a3, J1 2026-12-06: a frame's quad run can begin 2 vertices
	// after startIndex / 6 * 4, 5.10), checked against the copied indices at the Map (VPPTAP_F_VTX_OUTSIDE); VS cb1 whole
	const uint32_t isz = fmt == DXGI_FORMAT_R32_UINT ? 4u : 2u;
	uint32_t idxFrom = ibOff + in.startIndex * isz, idxN = in.indexCount * isz;
	if (!ib || idxFrom >= d.ibBytes) idxN = 0; else if (idxFrom + idxN > d.ibBytes) idxN = d.ibBytes - idxFrom;
	const bool quads = in.indexCount % 6 == 0;
	if (quads)
	{
		const uint32_t q0 = in.startIndex / 6 * 4;
		d.firstVertex = q0 >= 4u ? q0 - 4u : 0u;
		d.vertexCount = (q0 - d.firstVertex) + in.indexCount / 6 * 4 + 4u;
		d.flags |= VPPTAP_F_VTX_QUADS;
	}
	else if (vb && stride) { d.firstVertex = 0; d.vertexCount = (d.vbBytes > vbOff ? (d.vbBytes - vbOff) / stride : 0); }
	const int64_t v0 = (int64_t)vbOff + ((int64_t)in.baseVertex + d.firstVertex) * stride;
	uint32_t vtxFrom = 0, vtxN = 0;
	if (vb && stride && v0 >= 0 && v0 < d.vbBytes)
	{
		vtxFrom = (uint32_t)v0;
		vtxN = d.vertexCount * stride;
		if (vtxFrom + vtxN > d.vbBytes) vtxN = (d.vbBytes - vtxFrom) / stride * stride;
		if (quads) d.vertexCount = vtxN / stride;   // the range the indices are checked against is the range copied
	}
	const uint32_t cbN = cb && d.cbBytes <= kCbMax ? d.cbBytes : 0;
	r.slot = VPPTAP_SLOTS;
	const uint32_t need = Al16(idxN) + Al16(vtxN) + Al16(cbN);
	if (need)
	{
		AcquireSRWLockShared(&g_stLock);
		d.recordFrame = (uint32_t)g_frame;
		const uint32_t slot = d.recordFrame % VPPTAP_SLOTS;
		Stage& st = g_st[slot];
		if (!st.buf || st.frame != d.recordFrame)
		{
			Pc(PC_NO_STAGE);
			LONG want = (LONG)(2u * (d.ibBytes + d.vbBytes) + 65536u), had;
			while ((had = g_wantCap) < want && InterlockedCompareExchange(&g_wantCap, want, had) != had) {}
		}
		else
		{
			const uint32_t at = (uint32_t)InterlockedExchangeAdd(&st.used, (LONG)need);
			if (at + need > st.cap) Pc(PC_SLOT_FULL);
			else
			{
				r.slot = slot; r.slotFrame = d.recordFrame;
				r.idxAt = at; r.vtxAt = at + Al16(idxN); r.cbAt = r.vtxAt + Al16(vtxN);
				if (idxN) Copy(c, st.buf, r.idxAt, ib, idxFrom, idxN);
				if (vtxN) Copy(c, st.buf, r.vtxAt, vb, vtxFrom, vtxN);
				if (cbN) c->CopySubresourceRegion(st.buf, 0, r.cbAt, 0, 0, cb, 0, nullptr);
				d.idxSize = idxN; d.vtxSize = vtxN; d.cbSize = cbN;
				InterlockedExchangeAdd64(&g_copyBytes, (LONGLONG)(idxN + vtxN + cbN));
			}
		}
		ReleaseSRWLockShared(&g_stLock);
	}
	else d.recordFrame = (uint32_t)g_frame;
	if (r.slot == VPPTAP_SLOTS) { d.flags |= VPPTAP_F_NOBYTES; d.idxSize = d.vtxSize = d.cbSize = 0; }
	Rel(ib); Rel(vb); Rel(cb); Rel(srv[0]); Rel(srv[1]); Rel(bs);
	Pc(PC_RECORDED);
	AcquireSRWLockExclusive(&g_recLock);
	if (deferred) { Pc(PC_DEFERRED); Find(g_ctxPend, c, true)->push_back(std::move(r)); }
	else Place(std::move(r));
	ReleaseSRWLockExclusive(&g_recLock);
}

static int PtFilter(EXCEPTION_POINTERS*) { return EXCEPTION_EXECUTE_HANDLER; }

static __declspec(noinline) void SafeOnDraw(const PtDraw& d)
{
	__try { OnDraw(d); }
	__except (PtFilter(GetExceptionInformation())) { PtAsanAfterSeh(); ParticleTap_TurnOff("an exception in the draw"); }
}

void ParticleTap_OnDraw(const PtDraw& d)
{
	if (!ParticleTap_Active() || !d.c) return;
	SafeOnDraw(d);
}

// ---------------------------------------------------------------------------------------------------------------------
// The lists
// ---------------------------------------------------------------------------------------------------------------------
static void OnFinish(void* c, void* cl)
{
	AcquireSRWLockExclusive(&g_recLock);
	std::vector<Rec>* p = Find(g_ctxPend, c, false);
	if (p && !p->empty())
	{
		if (g_clRecs.size() >= kClMax) g_clRecs.erase(g_clRecs.begin());   // a list never executed: its records go
		std::vector<Rec>* l = Find(g_clRecs, cl, true);
		for (Rec& r : *p) l->push_back(std::move(r));
		p->clear();
	}
	ReleaseSRWLockExclusive(&g_recLock);
}

static void OnExecute(ID3D11DeviceContext* c, void* cl)
{
	const bool deferred = c->GetType() == D3D11_DEVICE_CONTEXT_DEFERRED;
	AcquireSRWLockExclusive(&g_recLock);
	for (size_t i = 0; i < g_clRecs.size(); ++i)
		if (g_clRecs[i].first == cl)
		{
			Pc(PC_LISTS);
			std::vector<Rec> recs = std::move(g_clRecs[i].second);
			g_clRecs.erase(g_clRecs.begin() + i);
			if (deferred) { std::vector<Rec>* p = Find(g_ctxPend, c, true); for (Rec& r : recs) p->push_back(std::move(r)); }
			else for (Rec& r : recs) Place(std::move(r));
			break;
		}
	ReleaseSRWLockExclusive(&g_recLock);
}

static __declspec(noinline) void SafeFinish(void* c, void* cl)
{
	__try { OnFinish(c, cl); }
	__except (PtFilter(GetExceptionInformation())) { PtAsanAfterSeh(); ParticleTap_TurnOff("an exception at FinishCommandList"); }
}
static __declspec(noinline) void SafeExecute(ID3D11DeviceContext* c, void* cl)
{
	__try { OnExecute(c, cl); }
	__except (PtFilter(GetExceptionInformation())) { PtAsanAfterSeh(); ParticleTap_TurnOff("an exception at ExecuteCommandList"); }
}
void ParticleTap_OnFinishList(ID3D11DeviceContext* c, ID3D11CommandList* cl) { if (ParticleTap_Active()) SafeFinish(c, cl); }
void ParticleTap_OnExecuteList(ID3D11DeviceContext* c, ID3D11CommandList* cl) { if (ParticleTap_Active()) SafeExecute(c, cl); }

// ---------------------------------------------------------------------------------------------------------------------
// The section
// ---------------------------------------------------------------------------------------------------------------------
static HANDLE g_map;
static VPParticleTapControl* g_ctl;
static uint64_t g_seq;

static bool EnsureSection()
{
	if (g_ctl) return true;
	wchar_t name[64]; _snwprintf_s(name, _TRUNCATE, VPPTAP_SECTION_FMT, GetCurrentProcessId());
	const uint64_t total = (uint64_t)VPPTAP_CONTROL_REGION + (uint64_t)VPPTAP_SLOTS * VPPTAP_SLOT_BYTES;
	g_map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, (DWORD)(total >> 32), (DWORD)total, name);
	if (!g_map) { char w[96]; _snprintf_s(w, _TRUNCATE, "the section cannot be created (error %u)", GetLastError()); ParticleTap_TurnOff(w); return false; }
	g_ctl = (VPParticleTapControl*)MapViewOfFile(g_map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(VPParticleTapControl));
	if (!g_ctl) { CloseHandle(g_map); g_map = nullptr; ParticleTap_TurnOff("the control block cannot be mapped"); return false; }
	memset((void*)g_ctl, 0, sizeof(*g_ctl));
	g_ctl->magic = VPPTAP_MAGIC; g_ctl->version = VPPTAP_VERSION; g_ctl->state = VPPTAP_STATE_RUNNING; g_ctl->exePid = GetCurrentProcessId();
	g_ctl->slots = VPPTAP_SLOTS; g_ctl->slotBytes = VPPTAP_SLOT_BYTES; g_ctl->slotOffset = VPPTAP_CONTROL_REGION; g_ctl->qpcFrequency = g_freq;
	PLOG("particle_tap: section %ls: %u slots of %u KB", name, VPPTAP_SLOTS, VPPTAP_SLOT_BYTES >> 10);
	return true;
}

// one closed frame into its slot and the control block; records whose bytes did not come are published without them
static void Publish(Closed& f)
{
	const uint32_t hb = sizeof(VPParticleTapFrame), db = sizeof(VPParticleTapDraw);
	uint32_t n = (uint32_t)f.recs.size(), trunc = f.truncated;
	const uint32_t drawAt = hb, dataAt0 = Al16(drawAt + n * db);
	uint32_t data = 0;
	for (uint32_t i = 0; i < n; ++i) if (f.recs[i].filled) data += Al16(f.recs[i].d.idxSize) + Al16(f.recs[i].d.vtxSize) + Al16(f.recs[i].d.cbSize);
	std::vector<uint8_t> img((size_t)dataAt0 + data, 0);
	uint32_t at = dataAt0, stale = 0, outside = 0;
	for (uint32_t i = 0; i < n; ++i)
	{
		Rec& r = f.recs[i];
		r.d.order = i;
		if (r.filled && at + Al16(r.d.idxSize) + Al16(r.d.vtxSize) + Al16(r.d.cbSize) <= VPPTAP_SLOT_BYTES)
		{
			const uint8_t* b = r.bytes.data();
			r.d.idxOffset = at; memcpy(&img[at], b, r.d.idxSize); at += Al16(r.d.idxSize); b += r.d.idxSize;
			r.d.vtxOffset = at; memcpy(&img[at], b, r.d.vtxSize); at += Al16(r.d.vtxSize); b += r.d.vtxSize;
			r.d.cbOffset = at; memcpy(&img[at], b, r.d.cbSize); at += Al16(r.d.cbSize);
		}
		else
		{
			if (r.filled) ++trunc;
			r.d.flags |= VPPTAP_F_NOBYTES;
			r.d.idxOffset = r.d.vtxOffset = r.d.cbOffset = 0; r.d.idxSize = r.d.vtxSize = r.d.cbSize = 0;
		}
		if (r.d.flags & VPPTAP_F_STALE) ++stale;
		if (r.d.flags & VPPTAP_F_VTX_OUTSIDE) ++outside;
		memcpy(&img[drawAt + i * db], &r.d, db);
	}
	const uint32_t bytes = at > dataAt0 ? at : dataAt0;
	VPParticleTapFrame* h = (VPParticleTapFrame*)img.data();
	h->magic = VPPTAP_MAGIC; h->version = VPPTAP_VERSION; h->headerBytes = hb; h->drawBytes = db;
	h->frameSeq = ++g_seq; h->presentCount = (uint64_t)f.presentCount; h->presentQpc = f.presentQpc; h->qpcFrequency = g_freq;
	h->drawCount = n; h->drawOffset = drawAt; h->dataOffset = dataAt0; h->imageBytes = bytes;
	h->truncated = trunc; h->notPair = f.notPair; h->stale = stale; h->vtxOutside = outside;
	h->fnv1a64 = VPPTapFnv(img.data() + hb, bytes - hb);
	const uint32_t slot = (uint32_t)(h->frameSeq % VPPTAP_SLOTS);
	const uint64_t off = (uint64_t)VPPTAP_CONTROL_REGION + (uint64_t)slot * VPPTAP_SLOT_BYTES;
	void* v = MapViewOfFile(g_map, FILE_MAP_WRITE, (DWORD)(off >> 32), (DWORD)off, bytes);
	if (!v) { Pc(PC_MAP_FAIL); return; }
	memcpy(v, img.data(), bytes);
	UnmapViewOfFile(v);
	InterlockedIncrement((volatile LONG*)&g_ctl->seq);
	MemoryBarrier();
	g_ctl->frameSeq = h->frameSeq; g_ctl->slot = slot; g_ctl->frameBytes = bytes; g_ctl->fnv1a64 = h->fnv1a64;
	g_ctl->presentCount = (uint64_t)f.presentCount; g_ctl->presentQpc = f.presentQpc; g_ctl->publishedQpc = Qpc();
	if (trunc) g_ctl->framesTruncated++;
	g_ctl->recordsStale += stale;
	g_ctl->texKeys = (uint32_t)g_pc[PC_TEX_KEYS]; g_ctl->keyReuse = (uint32_t)g_pc[PC_KEY_REUSE]; g_ctl->keyFull = (uint32_t)g_pc[PC_KEY_FULL];
	MemoryBarrier();
	InterlockedIncrement((volatile LONG*)&g_ctl->seq);
	Pc(PC_PUBLISHED);
}

// the bytes of every closed record whose copies are in slot `s` of frame `frame`, from the mapped staging
static void Fill(const uint8_t* m, uint32_t s, uint32_t frame)
{
	for (Closed& f : g_closed)
		for (Rec& r : f.recs)
		{
			if (r.filled || r.slot != s || r.slotFrame != frame) continue;
			const VPParticleTapDraw& d = r.d;
			r.bytes.resize((size_t)d.idxSize + d.vtxSize + d.cbSize);
			if (d.idxSize) memcpy(r.bytes.data(), m + r.idxAt, d.idxSize);
			if (d.vtxSize) memcpy(r.bytes.data() + d.idxSize, m + r.vtxAt, d.vtxSize);
			if (d.cbSize) memcpy(r.bytes.data() + d.idxSize + d.vtxSize, m + r.cbAt, d.cbSize);
			r.filled = true;
			// every index of the range must fall inside the copied vertex range
			const uint32_t isz = d.ibFormat == DXGI_FORMAT_R32_UINT ? 4u : 2u, lo = d.firstVertex, hi = d.firstVertex + d.vertexCount;
			bool out = d.vtxSize == 0 && d.indexCount != 0;
			for (uint32_t k = 0; k < d.idxSize / isz && !out; ++k)
			{
				const uint32_t ix = isz == 4 ? ((const uint32_t*)r.bytes.data())[k] : ((const uint16_t*)r.bytes.data())[k];
				out = ix < lo || ix >= hi;
			}
			if (out) { r.d.flags |= VPPTAP_F_VTX_OUTSIDE; Pc(PC_VTX_OUTSIDE); }
		}
}

static void OnPresent(ID3D11Device* dev, int64_t presentCount)
{
	if (!EnsureSection()) return;
	const int64_t t0 = Qpc();
	// 1. close frame F
	AcquireSRWLockExclusive(&g_recLock);
	const uint32_t F = (uint32_t)g_frame;
	Closed cf;
	cf.frame = F; cf.presentCount = presentCount; cf.presentQpc = t0;
	cf.truncated = (uint32_t)InterlockedExchange(&g_frameTrunc, 0); cf.notPair = (uint32_t)InterlockedExchange(&g_frameNotPair, 0);
	cf.recs.swap(g_cur);
	g_closed.push_back(std::move(cf));
	ReleaseSRWLockExclusive(&g_recLock);
	// 2. the staging of frame F - 2 (no stall in the usual case: two frames old), 3. its slot becomes frame F + 1's
	ID3D11DeviceContext* imm = nullptr;
	dev->GetImmediateContext(&imm);
	AcquireSRWLockExclusive(&g_stLock);
	const uint32_t s = (F + 1) % VPPTAP_SLOTS;   // = (F - 2) % 3
	Stage& st = g_st[s];
	if (st.buf && F >= 2 && st.frame == F - 2 && st.used)
	{
		D3D11_MAPPED_SUBRESOURCE m;
		const int64_t m0 = Qpc();
		if (imm && SUCCEEDED(imm->Map(st.buf, 0, D3D11_MAP_READ, 0, &m)))
		{
			InterlockedExchangeAdd64(&g_mapQpc, Qpc() - m0);
			Pc(PC_MAPS);
			AcquireSRWLockExclusive(&g_recLock);
			Fill((const uint8_t*)m.pData, s, F - 2);
			ReleaseSRWLockExclusive(&g_recLock);
			imm->Unmap(st.buf, 0);
		}
		else Pc(PC_MAP_FAIL);
	}
	const uint32_t want = (uint32_t)g_wantCap;
	if (want && (!st.buf || st.cap < want) && want <= kStageMax)
	{
		if (st.buf) { st.buf->Release(); st.buf = nullptr; st.cap = 0; }
		D3D11_BUFFER_DESC bd = {};
		bd.ByteWidth = want < kStageMin ? kStageMin : (want + 0xFFFFu) & ~0xFFFFu;
		bd.Usage = D3D11_USAGE_STAGING; bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		if (SUCCEEDED(dev->CreateBuffer(&bd, nullptr, &st.buf))) st.cap = bd.ByteWidth;
		else { st.buf = nullptr; PLOG("particle_tap: LOUD: a staging of %u KB cannot be created", bd.ByteWidth >> 10); }
	}
	st.used = 0;
	st.frame = F + 1;
	InterlockedExchange(&g_frame, (LONG)(F + 1));
	ReleaseSRWLockExclusive(&g_stLock);
	if (imm) imm->Release();
	// 4. publish every closed frame up to F - 2 (its records' slots are all read by now)
	AcquireSRWLockExclusive(&g_recLock);
	while (!g_closed.empty() && g_closed.front().frame + 2 <= F)
	{
		Publish(g_closed.front());
		g_closed.erase(g_closed.begin());
	}
	ReleaseSRWLockExclusive(&g_recLock);
	InterlockedExchangeAdd64(&g_pubQpc, Qpc() - t0);
}

static __declspec(noinline) void SafePresent(ID3D11Device* dev, int64_t presentCount)
{
	__try { OnPresent(dev, presentCount); }
	__except (PtFilter(GetExceptionInformation())) { PtAsanAfterSeh(); ParticleTap_TurnOff("an exception at the Present"); }
}

void ParticleTap_OnPresent(ID3D11Device* dev, int64_t presentCount)
{
	if (!g_freq) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); g_freq = f.QuadPart; }
	if (!KeyOn()) return;
	if (g_off)
	{
		if (g_ctl && g_ctl->state != VPPTAP_STATE_OFF)
		{
			InterlockedIncrement((volatile LONG*)&g_ctl->seq); MemoryBarrier();
			g_ctl->state = VPPTAP_STATE_OFF;
			MemoryBarrier(); InterlockedIncrement((volatile LONG*)&g_ctl->seq);
		}
		return;
	}
	if (!g_resolved || !dev) return;
	SafePresent(dev, presentCount);
}

// ---------------------------------------------------------------------------------------------------------------------
// The stats lines (only while the key is 1)
// ---------------------------------------------------------------------------------------------------------------------
void ParticleTap_StatsLine(void (*log)(const char* fmt, ...), double elapsedMs)
{
	static LONG prev[PC_COUNT];
	static LONGLONG prevBytes, prevMap, prevPub;
	if (!log || !KeyOn()) return;
	LONG cur[PC_COUNT];
	for (int i = 0; i < PC_COUNT; ++i) cur[i] = g_pc[i];
	const LONGLONG bytes = g_copyBytes, map = g_mapQpc, pub = g_pubQpc;
	const double us = g_freq ? 1e6 / (double)g_freq : 0.0;
	const char* state = g_off ? "off" : g_resolved ? "on" : "pending";
	for (int pass = 0; pass < 2; ++pass)
	{
		char buf[600]; int o = 0;
		for (int i = 0; i < PC_COUNT; ++i)
			o += _snprintf_s(buf + o, sizeof(buf) - o, _TRUNCATE, " %s=%ld", kPcNames[i], pass ? cur[i] : cur[i] - prev[i]);
		log("particletap %s: state=%s%s copied_kb=%.1f map_us=%.0f present_us=%.0f elapsed_ms=%.0f", pass ? "totals" : "1s", state, buf,
		    (double)(pass ? bytes : bytes - prevBytes) / 1024.0, (double)(pass ? map : map - prevMap) * us,
		    (double)(pass ? pub : pub - prevPub) * us, elapsedMs);
	}
	memcpy(prev, cur, sizeof(prev));
	prevBytes = bytes; prevMap = map; prevPub = pub;
}
