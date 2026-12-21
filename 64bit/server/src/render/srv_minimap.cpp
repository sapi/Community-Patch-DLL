// srv_minimap.cpp - the server's minimap on the product path (epic 0377, ticket 5203). See srv_minimap.h; findings and
// commands: research/05-graphics-composition/minimap-server.md section 4. Written 2026-12-01 for this repository
// (GPL-3.0-or-later). Render thread only. Own code; the EXE's behaviour from the knowledge base's description (D83).
#include "srv_render_common.h"
#include "srv_minimap.h"
#include "srv_water_tap.h"
#include "feed/srv_feed.h"
#include "c5r/minimap/minimap.h"
#include "c5r/ice/ice.h"
#include "c5r/gamefs/gamefiles.h"
#include "c5models/art.h"
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <math.h>
#include <stdlib.h>
#include <algorithm>
#include <map>
#include <mutex>

namespace srvrender {

namespace mm = c5r::minimap;

bool MinimapIceTriangles(const c5r::ice::Mesh& m, std::vector<mm::Vec2>* out, std::string* why)
{
	out->clear();
	auto bad = [&](const char* w) {
		out->clear();
		if(why)
			*why = w;
		return false;
	};
	if(m.chunks.empty())
		return true;
	if(m.vb.size() % 8 || m.ib.size() % 2)
		return bad("the ice VB is not of 8-byte vertices or the IB not of 16-bit indices");
	const float x0 = m.fields.get(c5r::ice::field::kBox), y0 = m.fields.get(c5r::ice::field::kBox + 4);
	const float x1 = m.fields.get(c5r::ice::field::kBox + 8), y1 = m.fields.get(c5r::ice::field::kBox + 12);
	if(!(isfinite(x0) && isfinite(y0) && isfinite(x1) && isfinite(y1)) || x1 < x0 || y1 < y0)
		return bad("the ice mesh's box (Ice+0xFF1C) is not finite or not ordered");
	const size_t nv = m.vb.size() / 8, ni = m.ib.size() / 2;
	auto vtx = [&](size_t v) {
		int16_t sx, sy;
		memcpy(&sx, &m.vb[8 * v], 2);
		memcpy(&sy, &m.vb[8 * v + 2], 2);
		// R16G16_SNORM: -32768 and -32767 both give -1
		const float u = std::max(sx / 32767.0f, -1.0f), w = std::max(sy / 32767.0f, -1.0f);
		mm::Vec2 p;
		p.x = x0 + (u + 1.0f) * 0.5f * (x1 - x0);
		p.y = y0 + (w + 1.0f) * 0.5f * (y1 - y0);
		return p;
	};
	size_t total = 0;
	for(const c5r::ice::Chunk& c : m.chunks)
		total += 3ull * c.triangles;
	if(total > (3ull << 22))
		return bad("the ice mesh has more triangles than the minimap's file form takes");
	out->reserve(total);
	for(const c5r::ice::Chunk& c : m.chunks)
	{
		if((uint64_t)c.startIndex + 3ull * c.triangles > ni || c.baseVertex < 0)
			return bad("an ice chunk's index range or base vertex is outside the mesh");
		for(uint32_t k = 0; k < 3 * c.triangles; ++k)
		{
			uint16_t ix;
			memcpy(&ix, &m.ib[2 * ((size_t)c.startIndex + k)], 2);
			const size_t v = (size_t)ix + (size_t)c.baseVertex;
			if(v >= nv)
				return bad("an ice index is past the VB");
			out->push_back(vtx(v));
		}
	}
	return true;
}

bool MinimapRiverTriangles(const std::vector<WaterTapRecordCopy>& recs, std::vector<mm::Vec2>* out, std::string* why)
{
	out->clear();
	auto bad = [&](const char* w) {
		out->clear();
		if(why)
			*why = w;
		return false;
	};
	for(const WaterTapRecordCopy& d : recs)
	{
		if(d.rec.system != VPWSYS_RIVER || d.rec.role != VPWROLE_DRAW)
			continue;
		if(d.rec.topology != 4)   // D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST (water-system.md 9.2: the river draw)
			return bad("a river draw is not a triangle list");
		if(d.rec.vbRecord >= recs.size() || d.rec.ibRecord >= recs.size())
			return bad("a river draw names no VB or IB record");
		const WaterTapRecordCopy& vb = recs[d.rec.vbRecord];
		const WaterTapRecordCopy& ib = recs[d.rec.ibRecord];
		if(vb.rec.role != VPWROLE_VB || ib.rec.role != VPWROLE_IB || vb.rec.stride < 8)
			return bad("a river draw's buffers are not a VB of x, y floats and an IB");
		const uint32_t e = ib.rec.dxgiFormat == 42 ? 4u : (ib.rec.dxgiFormat == 57 ? 2u : 0u);   // R32_UINT, R16_UINT
		if(!e)
			return bad("a river IB is neither R32 nor R16");
		const size_t ni = ib.data.size() / e;
		if((uint64_t)d.rec.startIndex + d.rec.indexCount > ni || d.rec.indexCount % 3)
			return bad("a river draw's index range is outside its IB or not whole triangles");
		if(out->size() + d.rec.indexCount > (3ull << 22))
			return bad("the river mesh has more triangles than the minimap's file form takes");
		for(uint32_t k = 0; k < d.rec.indexCount; ++k)
		{
			uint32_t ix = 0;
			memcpy(&ix, &ib.data[(size_t)e * ((size_t)d.rec.startIndex + k)], e);
			const int64_t v = (int64_t)ix + d.rec.baseVertex;
			const uint64_t at = (uint64_t)d.rec.vbOffset + (uint64_t)v * vb.rec.stride;
			if(v < 0 || at + 8 > vb.data.size())
				return bad("a river index is past its VB");
			mm::Vec2 p;
			memcpy(&p.x, &vb.data[(size_t)at], 4);
			memcpy(&p.y, &vb.data[(size_t)at + 4], 4);
			if(!(isfinite(p.x) && isfinite(p.y)))
				return bad("a river vertex is not finite");
			out->push_back(p);
		}
	}
	return true;
}

// Ticket 5207: the DLL's two minimap calls (srv_remote_objects.cpp, on the DLL's thread) to the pass's dot list (render
// thread). Off (no pass configured on): nothing is kept.
namespace {
struct DotCall
{
	int kind, x, y, id;
};
std::mutex g_dotLock;
std::vector<DotCall> g_dotCalls;
volatile LONG g_dotsOn = 0;
uint64_t g_dotDropped = 0;
}

void MinimapDotCall(int kind, int x, int y, int id)
{
	if(!g_dotsOn)
		return;
	std::lock_guard<std::mutex> l(g_dotLock);
	if(g_dotCalls.size() >= 4096)
	{
		g_dotDropped++;   // nobody drains (the render thread stopped): keep the newest by dropping this one
		return;
	}
	g_dotCalls.push_back(DotCall{kind, x, y, id});
}

void MinimapFillPlots(const std::vector<SrvFeed::PlotRecord>& t, int w, int h, mm::Inputs* in, const MinimapFogOverride* over)
{
	// ticket 5472: an explored EXE-side whole-map override of this table's size (MinimapFogOverride)
	const uint8_t* ov = over && over->explored && over->plots && w > 0 && h > 0 && over->width == (uint32_t)w &&
	                            over->height == (uint32_t)h ? over->plots : nullptr;
	in->map.width = w;
	in->map.height = h;
	in->plots.assign((size_t)w * h, mm::Plot());
	const size_t n = std::min(in->plots.size(), t.size());
	for(size_t i = 0; i < n; ++i)
	{
		const SrvFeed::PlotRecord& r = t[i];
		mm::Plot& p = in->plots[i];
		p.terrainClass = r.terrain == 5 ? mm::kCoast : (r.terrain == 6 ? mm::kOcean : mm::kLand);
		p.flags = (uint8_t)((r.plotType == 0 ? mm::kMountain : 0) | (((r.fow & 1) || (ov && ov[i])) ? mm::kExplored : 0));
		p.owner = (p.terrainClass == mm::kLand && r.owner >= 0 && r.owner < mm::kMaxPlayers) ? r.owner : (int8_t)-1;
		p.riverEdges = (r.known & SrvFeed::kPlotKnownRiverEdges) ? (uint8_t)(r.riverEdges & 7) : 0;
	}
}

uint8_t MinimapColourByte(double value)
{
	const float f = (float)value;
	const int v = (int)(f * 255.0f);
	return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

void MinimapFillMap(const VPShellCamera* cam, int w, int h, mm::MapInfo* m)
{
	m->width = w;
	m->height = h;
	m->ox = m->oy = m->gridWorldW = m->gridWorldH = 0;
	// The grid record (camera-and-picking.md 5 [L], asset-pipeline.md 4.2 point 5 [C]): samples 64 W x 64 (H + 4) (two
	// margin rows north and south), scale sx 1.0 / sy 0.866, offsets ox = 64 W x sx / 2, oy = 64 (H + 4) x sy / 2, world
	// size +0xC0 / +0xC4 = X, Y x 0.866. A plot's world centre is (hex-to-world(q, r) x (sx, sy)) - (ox, oy) with the
	// hex-to-world translation (32.0007, 128.0033): y = 55.4256 r + 128.0033 x sy - oy, so c5r::minimap's plot-centre offset
	// (55.4256 r - oy') is oy' = oy - 128.0033 x sy = H x 27.71 (5203 passed the grid's oy itself: every plot 2 rows south of
	// the world, the camera frame 2 rows north of the land; minimap-server.md 4.11).
	if(cam && cam->gridValid == 1 && w > 0 && h > 0 && cam->sx > 0.5f && cam->sx < 2.0f && cam->sy > 0.5f && cam->sy < 1.0f &&
	   cam->samplesX == 64u * (uint32_t)w && cam->samplesY % 64u == 0 && cam->samplesY >= 64u * (uint32_t)h &&
	   isfinite(cam->ox) && isfinite(cam->oy))
	{
		const float marginRows = (float)(cam->samplesY / 64u - (uint32_t)h) * 0.5f;   // 2 on every map seen
		float ty = cam->h2w[13];                                                       // 128.0033 [L]
		if(!(isfinite(ty) && fabsf(ty - 64.0f * marginRows) < 1.0f))
			ty = 64.0f * marginRows;
		m->ox = cam->ox;
		m->oy = cam->oy - ty * cam->sy;
		m->gridWorldW = (float)cam->samplesX * cam->sx;
		m->gridWorldH = (float)cam->samplesY * cam->sy;
	}
	m->setDefaults();
}

int MinimapDrawnWidth(int width, int height, int paddingX, const mm::MapInfo& m)
{
	const int byPad = width - 2 * paddingX;
	if(width < 1 || height < 1 || !(m.gridWorldW > 0) || !(m.gridWorldH > 0))
		return byPad;
	const float aspect = m.gridWorldW / m.gridWorldH;
	if(aspect >= (float)width / (float)height)
		return paddingX == 0 ? width : byPad;
	const int d = (int)((float)height * aspect);   // truncated (4.11: 314.79 -> 314 on 66 x 42 [L]; 299.17 -> 299 on 60 x 40)
	return (d > 0 && d <= width && (width - d) / 2 == paddingX) ? d : byPad;
}

namespace {

const int64_t kStatsEveryMs = 60000;

// A 4 x 4 affine inverse (row vectors, D3DX: the last column 0, 0, 0, 1): the rotation transposed, the translation turned.
void InvertAffine(const float m[16], float out[16])
{
	for(int r = 0; r < 3; ++r)
		for(int c = 0; c < 3; ++c)
			out[r * 4 + c] = m[c * 4 + r];
	for(int c = 0; c < 3; ++c)
		out[c * 4 + 3] = 0;
	for(int c = 0; c < 3; ++c)
		out[12 + c] = -(m[12] * out[0 * 4 + c] + m[13] * out[1 * 4 + c] + m[14] * out[2 * 4 + c]);
	out[15] = 1;
}

struct CityEntry
{
	int x, y, owner;
};

}  // namespace

struct MinimapPass::Impl
{
	std::wstring install;
	// inputs kept from the drains
	std::vector<SrvFeed::PlotRecord> plots;
	uint32_t plotGen = 0, plotW = 0, plotH = 0;
	bool plotsDirty = true;
	SrvFeed::PlayerRecord players[mm::kMaxPlayers];
	bool havePlayer[mm::kMaxPlayers] = {};
	std::vector<CityEntry> cities;
	uint64_t cityEvents = 0, cityNoXY = 0;
	// ticket 5472: the fog scene's EXE-side whole-map override at the last tick (0 none, 1 taken, 2 unexplored: not taken,
	// 3 another table size: not taken) and the lines written at its changes (at most 40)
	int overLast = 0;
	uint64_t overNotes = 0;
	// colours from the database
	std::wstring dbPath;
	uint32_t dbGen = 0;
	bool dbTried = false;
	std::map<int, std::pair<std::string, std::string>> playerColours;   // PlayerColors ID -> (Primary, Secondary)
	std::map<std::string, float> colourR, colourG, colourB;
	// the pass
	bool texTried = false;
	bool failed = false;
	std::string failWhy;
	mm::Textures tex;
	mm::Minimap pass;
	bool passReady = false;
	mm::Inputs in;
	mm::Frame lastFrame;
	bool haveLastInputs = false;      // ticket 5207: `in` holds the inputs of the newest picture (encoded on request)
	// ticket 5207: the meshes (ice from the scene, the River mesh from the water tap) and the dot clock
	const void* iceSeen = nullptr;
	uint32_t iceGenSeen = 0;
	int64_t waterSeen = -1;
	std::vector<mm::Vec2> ice, river;
	bool riverMesh = false;
	uint64_t meshKey = 1;
	uint64_t iceTris = 0, riverTris = 0, meshFailures = 0;
	mm::DotList dots;
	int64_t dotQpc = 0;
	uint64_t unitSelects = 0, pings = 0, dotsOffMap = 0;
	// the shared textures
	ID3D11Device* dev = nullptr;
	ID3D11Texture2D* slot[VPSHELL_MMLIVE_SLOTS] = {};
	IDXGIKeyedMutex* km[VPSHELL_MMLIVE_SLOTS] = {};
	HANDLE nt[VPSHELL_MMLIVE_SLOTS] = {};
	uint32_t texW = 0, texH = 0, epoch = 0;
	uint32_t newestSlot = 0;
	uint64_t picSeq = 0;              // the published picture's sequence (0 none)
	uint64_t drawnSeq = 0;            // the pass's sequence of the picture waiting to be published
	uint32_t drawnBoxGen = 0, drawnLoadGen = 0;
	uint32_t seqS = 0;
	uint64_t published = 0, skipped = 0;
	// waits by reason (counted per tick)
	uint64_t waitNoBroadcast = 0, waitNoBox = 0, waitNoPlots = 0, waitLoad = 0;
	uint32_t lastWaitLogged = 0;
	int64_t lastStatsQpc = 0;
	std::string lastStats;

	void closeSlots()
	{
		for(uint32_t i = 0; i < VPSHELL_MMLIVE_SLOTS; ++i)
		{
			SafeRelease(km[i]);
			SafeRelease(slot[i]);
			if(nt[i])
				CloseHandle(nt[i]);
			nt[i] = nullptr;
		}
		texW = texH = 0;
		dev = nullptr;
	}

	void fail(const char* why)
	{
		if(!failed)
			RNote("LOUD: minimap: %s; the server's minimap is OFF for this run (the EXE draws its own; ticket 5203)", why);
		failed = true;
		failWhy = why;
	}

	bool loadColours()
	{
		std::wstring p;
		uint32_t g = 0;
		if(!SrvFeed::GetUnitDatabase(p, g))
			return false;
		if(dbTried && g == dbGen)
			return !playerColours.empty();
		dbTried = true;
		dbGen = g;
		dbPath = p;
		playerColours.clear();
		colourR.clear();
		colourG.clear();
		colourB.clear();
		c5m::SqliteTables db;
		c5m::Error e;
		if(!c5m::SqliteTables::available() || !db.open(c5r::gamefs::toUtf8(p), &e))
		{
			RNote("LOUD: minimap: the game database copy could not be opened (%s): no player colours", e.what.c_str());
			return false;
		}
		std::vector<c5m::DbRow> rows;
		if(!db.rows("PlayerColors", {"ID", "PrimaryColor", "SecondaryColor"}, rows, &e))
		{
			RNote("LOUD: minimap: PlayerColors not read (%s): no player colours", e.what.c_str());
			return false;
		}
		for(const c5m::DbRow& r : rows)
			if(r.size() == 3 && !r[0].null)
				playerColours[atoi(r[0].text.c_str())] = std::make_pair(r[1].text, r[2].text);
		rows.clear();
		if(!db.rows("Colors", {"Type", "Red", "Green", "Blue"}, rows, &e))
		{
			RNote("LOUD: minimap: Colors not read (%s): no player colours", e.what.c_str());
			playerColours.clear();
			return false;
		}
		for(const c5m::DbRow& r : rows)
			if(r.size() == 4)
			{
				colourR[r[0].text] = (float)atof(r[1].text.c_str());
				colourG[r[0].text] = (float)atof(r[2].text.c_str());
				colourB[r[0].text] = (float)atof(r[3].text.c_str());
			}
		RNote("minimap: player colours from the database copy (generation %u): %zu PlayerColors rows, %zu Colors rows", g,
		      playerColours.size(), colourR.size());
		return true;
	}

	void colourOf(const std::string& type, uint8_t out[4])
	{
		auto r = colourR.find(type);
		if(r == colourR.end())
		{
			out[0] = out[1] = out[2] = 0;
			out[3] = 255;
			return;
		}
		out[0] = MinimapColourByte(r->second);
		out[1] = MinimapColourByte(colourG[type]);
		out[2] = MinimapColourByte(colourB[type]);
		out[3] = 255;
	}

	void fillColours()
	{
		for(int p = 0; p < mm::kMaxPlayers; ++p)
		{
			in.colours[p] = mm::PlayerColours();
			if(!havePlayer[p])
				continue;
			auto it = playerColours.find(players[p].colour);
			if(it == playerColours.end())
				continue;
			uint8_t prim[4], sec[4];
			colourOf(it->second.first, prim);
			colourOf(it->second.second, sec);
			const bool minor = (players[p].flags & 1) != 0;
			memcpy(in.colours[p].a, minor ? sec : prim, 4);
			memcpy(in.colours[p].b, minor ? prim : sec, 4);
		}
	}

	bool makeSlots(ID3D11Device* d, uint32_t w, uint32_t h)
	{
		closeSlots();
		epoch++;
		const uint32_t pid = GetCurrentProcessId();
		for(uint32_t i = 0; i < VPSHELL_MMLIVE_SLOTS; ++i)
		{
			D3D11_TEXTURE2D_DESC td = {};
			td.Width = w;
			td.Height = h;
			td.MipLevels = 1;
			td.ArraySize = 1;
			td.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS;
			td.SampleDesc.Count = 1;
			td.Usage = D3D11_USAGE_DEFAULT;
			td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
			td.MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
			HRESULT hr = d->CreateTexture2D(&td, nullptr, &slot[i]);
			wchar_t name[96];
			_snwprintf_s(name, 96, _TRUNCATE, VPSHELL_MMLIVE_TEXTURE_FMT, pid, epoch, i);
			IDXGIResource1* r = nullptr;
			if(SUCCEEDED(hr))
				hr = slot[i]->QueryInterface(__uuidof(IDXGIResource1), (void**)&r);
			if(SUCCEEDED(hr))
				hr = r->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, name, &nt[i]);
			SafeRelease(r);
			if(SUCCEEDED(hr))
				hr = slot[i]->QueryInterface(__uuidof(IDXGIKeyedMutex), (void**)&km[i]);
			if(FAILED(hr))
			{
				char why[300];
				_snprintf_s(why, sizeof(why), _TRUNCATE, "the shared texture %ls (%u x %u) could not be made (0x%08lX)", name, w, h,
				            (unsigned long)hr);
				closeSlots();
				fail(why);
				return false;
			}
		}
		dev = d;
		texW = w;
		texH = h;
		newestSlot = 0;
		picSeq = 0;
		RNote("minimap: two shared textures %u x %u R8G8B8A8_TYPELESS made (epoch %u, keyed mutex, NT handles)", w, h, epoch);
		return true;
	}

	void publishServer(VPShellHeader* hdr, uint32_t state)
	{
		VPShellMinimapLive* L = VPSHELL_MMLIVE(hdr);
		seqS = L->seqS;   // the block may have been written by an earlier server of this section: go on from its seq
		if(!(seqS & 1))
			seqS++;
		else
			seqS += 2;
		InterlockedExchange((volatile LONG*)&L->seqS, (LONG)seqS);
		MemoryBarrier();
		L->serverPid = GetCurrentProcessId();
		L->state = state;
		L->epoch = epoch;
		L->width = texW;
		L->height = texH;
		L->dxgiFormat = DXGI_FORMAT_R8G8B8A8_TYPELESS;
		L->newestSlot = newestSlot;
		L->picSeq = picSeq;
		L->picBoxGen = drawnBoxGen;
		L->picLoadGen = drawnLoadGen;
		L->pictures = published;
		L->skipped = skipped;
		MemoryBarrier();
		InterlockedExchange((volatile LONG*)&L->seqS, (LONG)(seqS + 1));
		seqS++;
	}

	// The drawn picture into the slot that is not the newest; true when published.
	bool writeSlot(ID3D11DeviceContext* ctx, VPShellHeader* hdr)
	{
		const uint32_t s = picSeq == 0 ? 0 : (newestSlot ^ 1u);
		HRESULT hr = km[s]->AcquireSync(0, 0);
		if(hr != S_OK)
			hr = km[s]->AcquireSync(1, 0);
		if(hr != S_OK)
		{
			skipped++;   // the compositor holds it for its copy: the next tick
			return false;
		}
		ctx->UpdateSubresource(slot[s], 0, nullptr, pass.rgba().data(), (UINT)pass.width() * 4, 0);
		km[s]->ReleaseSync(1);
		ctx->Flush();
		newestSlot = s;
		picSeq = drawnSeq;
		published++;
		publishServer(hdr, VPMMS_PUBLISHING);
		return true;
	}
};

MinimapPass::MinimapPass() : m(new Impl()) {}

MinimapPass::~MinimapPass()
{
	if(m)
		m->closeSlots();
}

void MinimapPass::configure(bool on, const std::wstring& install)
{
	m_on = on;
	m->install = install;
	InterlockedExchange(&g_dotsOn, on ? 1 : 0);   // ticket 5207: the DLL's dot calls are kept only while on
	if(on)
		RNote("minimap: render_minimap=1: the server draws the minimap (ticket 5203; the install %ls)", install.c_str());
}

void MinimapPass::feed(const SrvFeed::Batch& b, bool live)
{
	if(!m_on)
		return;
	if(live && (b.snapshotGen != m->plotGen || !b.changedPlots.empty()))
		m->plotsDirty = true;
	for(const SrvFeed::PlayerRecord& p : b.players)
		if(p.player >= 0 && p.player < mm::kMaxPlayers)
		{
			m->players[p.player] = p;
			m->havePlayer[p.player] = true;
		}
	for(const SrvFeed::Event& e : b.events)
	{
		if(e.kind == SrvFeed::kLoadBegin)
		{
			m->cities.clear();
			m->dots = mm::DotList();   // ticket 5207: a new load starts with no dot (the EXE's block is new)
			{
				std::lock_guard<std::mutex> l(g_dotLock);   // calls queued before this drain are of the old game [I: a
				g_dotCalls.clear();                          // call of the new load's set-up before it would be lost too]
			}
			continue;
		}
		if(e.kind != SrvFeed::kCityCreated && e.kind != SrvFeed::kCityCaptured && e.kind != SrvFeed::kCityDestroyed)
			continue;
		m->cityEvents++;
		int x = 0, y = 0;
		if(!SrvFeed::UnpackCityXY(e.a[3], x, y))
		{
			m->cityNoXY++;
			continue;
		}
		size_t at = m->cities.size();
		for(size_t i = 0; i < m->cities.size(); ++i)
			if(m->cities[i].x == x && m->cities[i].y == y)
			{
				at = i;
				break;
			}
		if(e.kind == SrvFeed::kCityDestroyed)
		{
			if(at < m->cities.size())
			{
				m->cities[at] = m->cities.back();   // the EXE's list: the last entry moved into the gap (2.5)
				m->cities.pop_back();
			}
			continue;
		}
		// created: a[1] the owner; captured: a[0] the new owner
		const int owner = e.kind == SrvFeed::kCityCaptured ? e.a[0] : e.a[1];
		if(at < m->cities.size())
			m->cities[at].owner = owner;
		else
			m->cities.push_back(CityEntry{x, y, owner});
	}
}

void MinimapPass::meshes(const std::shared_ptr<const c5r::ice::Mesh>& ice, uint32_t iceGen,
                         const std::vector<WaterTapRecordCopy>* water, int64_t waterAccepted)
{
	if(!m_on)
		return;
	Impl& s = *m;
	if(ice.get() != s.iceSeen || iceGen != s.iceGenSeen)
	{
		s.iceSeen = ice.get();
		s.iceGenSeen = iceGen;
		std::string why;
		if(!ice)
			s.ice.clear();
		else if(!MinimapIceTriangles(*ice, &s.ice, &why))
		{
			s.meshFailures++;
			RNote("LOUD: minimap: the ice tap's mesh (generation %u) is not drawn on the minimap: %s", iceGen, why.c_str());
		}
		s.iceTris = s.ice.size() / 3;
		s.meshKey++;
		RNote("minimap: the polar ice: %llu triangles (ice generation %u)", (unsigned long long)s.iceTris, iceGen);
	}
	const int64_t w = water && waterAccepted > 0 ? waterAccepted : -1;   // no image accepted yet: no tap
	if(w != s.waterSeen)
	{
		s.waterSeen = w;
		std::string why;
		s.riverMesh = false;
		s.river.clear();
		if(w > 0)
		{
			if(MinimapRiverTriangles(*water, &s.river, &why))
				s.riverMesh = true;
			else
			{
				s.meshFailures++;
				RNote("LOUD: minimap: the water tap's River mesh is not drawn on the minimap (the stand-in quads instead): %s",
				      why.c_str());
			}
		}
		s.riverTris = s.river.size() / 3;
		s.meshKey++;
		RNote("minimap: the River mesh: %s, %llu triangles (water tap copies %lld)", s.riverMesh ? "the tap's" : "none (stand-in)",
		      (unsigned long long)s.riverTris, (long long)waterAccepted);
	}
}

void MinimapPass::releaseDevice()
{
	if(m->slot[0])
		RNote("minimap: the device is released: the shared textures dropped (new ones with the next device)");
	m->closeSlots();
}

void MinimapPass::tick(ID3D11Device* dev, ID3D11DeviceContext* ctx, VPShellHeader* hdr, const MinimapFogOverride* fog)
{
	if(!m_on || !hdr || !dev || !ctx)
		return;
	Impl& s = *m;
	VPShellMinimapLive* L = VPSHELL_MMLIVE(hdr);
	InterlockedExchange64(&L->heartbeatQpc, Qpc());
	if(s.failed)
	{
		if(L->state != VPMMS_FAILED || L->serverPid != GetCurrentProcessId())
			s.publishServer(hdr, VPMMS_FAILED);
		return;
	}
	if(!s.texTried)
	{
		s.texTried = true;
		c5r::gamefs::GameFiles fs;
		c5r::Status st = fs.open(s.install);
		if(st.ok())
			st = s.tex.load(fs);
		if(st.ok())
			st = s.pass.init(s.tex);
		if(!st.ok())
		{
			s.fail(("the Minimap textures could not be loaded from the install: " + st.str()).c_str());
			return;
		}
		s.passReady = true;
		RNote("minimap: the seven Minimap textures loaded from the install");
	}
	// what waits (counted; the compositor sees WAITING and the proxy keeps the EXE's own minimap)
	auto wait = [&](uint64_t& counter, uint32_t code) {
		counter++;
		if(s.lastWaitLogged != code)
		{
			static const char* const kWhy[] = {"", "no broadcast of the EXE's minimap texture yet", "no explored box from the proxy yet",
			                                  "no plot table yet", "the box, the broadcast and the plots are of different loads"};
			RLog("minimap: waiting: %s", code < 5 ? kWhy[code] : "?");
			s.lastWaitLogged = code;
		}
		if(s.slot[0] && L->state != VPMMS_PUBLISHING)
			s.publishServer(hdr, VPMMS_PUBLISHING);
		else if(!s.slot[0] && L->state != VPMMS_WAITING)
			s.publishServer(hdr, VPMMS_WAITING);
	};
	VPShellMinimap b;
	if(!SnapBlock(VPSHELL_MINIMAP(hdr), b) || b.version != VPSHELL_MINIMAP_VERSION || b.width == 0 || b.height == 0 ||
	   b.width > 4096 || b.height > 4096)
		return wait(s.waitNoBroadcast, 1);
	VPShellMinimapLive pl;
	if(!SnapBlock(L, pl) || pl.version != VPSHELL_MMLIVE_VERSION || pl.boxState != VPMMBOX_OK)
		return wait(s.waitNoBox, 2);
	if(s.plotsDirty)
	{
		uint32_t g = 0, w = 0, h = 0;
		SrvFeed::CopyPlots(s.plots, g, w, h);
		s.plotGen = g;
		s.plotW = w;
		s.plotH = h;
		s.plotsDirty = false;
	}
	if(s.plots.empty() || !s.plotW || !s.plotH)
		return wait(s.waitNoPlots, 3);
	if(pl.loadGen != b.loadGen || pl.mapW != s.plotW || pl.mapH != s.plotH)
		return wait(s.waitLoad, 4);
	s.lastWaitLogged = 0;
	// the inputs
	mm::Inputs& in = s.in;
	in.panel.width = (int)b.width;
	in.panel.height = (int)b.height;
	in.panel.paddingX = b.paddingX < 0 ? 0 : b.paddingX;
	in.panel.drawnWidth = (int)b.width - 2 * in.panel.paddingX;
	// ticket 5472: the EXE-side whole-map override (InGame Editor+'s Glance at map) is drawn as the EXE's minimap draws it
	{
		const int over = !fog || !fog->plots ? 0 : (!fog->explored ? 2 : (fog->width != s.plotW || fog->height != s.plotH ? 3 : 1));
		if(over != s.overLast)
		{
			if(s.overNotes < 40)
			{
				s.overNotes++;
				static const char* const kOver[] = {"none: the DLL's fog only",
				                                    "taken: the plots that hold it are drawn explored, as the EXE's minimap does",
				                                    "unexplored: not taken (the EXE's minimap ignores it)",
				                                    "of another table size: not taken"};
				RNote("minimap: the fog's EXE-side whole-map override (ticket 5472): %s (fog table %ux%u, plots %ux%u)", kOver[over],
				      fog ? fog->width : 0, fog ? fog->height : 0, s.plotW, s.plotH);
			}
			s.overLast = over;
		}
	}
	MinimapFillPlots(s.plots, (int)s.plotW, (int)s.plotH, &in, fog);
	in.map.wrapX = pl.wrap != 0;
	VPShellCamera cam;
	const bool haveCam = SnapCamera(hdr, cam);
	// the grid's plot-centre offsets and world size from the camera block's grid constants (4.11; 4.2 before it took the
	// grid's oy itself, 2 rows off)
	// (a torn camera read keeps the last values of this map: no full redraw from a default that differs in the last digit)
	if(haveCam || in.map.gridWorldW != 64.0f * (float)s.plotW)
		MinimapFillMap(haveCam ? &cam : nullptr, (int)s.plotW, (int)s.plotH, &in.map);
	in.panel.drawnWidth = MinimapDrawnWidth(in.panel.width, in.panel.height, in.panel.paddingX, in.map);
	in.box.lowCol = pl.lowCol;
	in.box.lowRow = pl.lowRow;
	in.box.highCol = pl.highCol;
	in.box.highRow = pl.highRow;
	if(s.loadColours() || !s.playerColours.empty())
		s.fillColours();
	in.cities.clear();
	for(const CityEntry& c : s.cities)
		if(c.x >= 0 && c.y >= 0 && (uint32_t)c.x < s.plotW && (uint32_t)c.y < s.plotH && c.owner >= 0 && c.owner < mm::kMaxPlayers)
			in.cities.push_back(mm::City{c.y * (int)s.plotW + c.x, c.owner});
	// ticket 5207: the DLL's dot calls since the last tick, then the dot clock (2.5) by the time since the last tick
	{
		std::vector<DotCall> calls;
		{
			std::lock_guard<std::mutex> l(g_dotLock);
			calls.swap(g_dotCalls);
		}
		for(const DotCall& c : calls)
		{
			if(c.x < 0 || c.y < 0 || (uint32_t)c.x >= s.plotW || (uint32_t)c.y >= s.plotH)
			{
				s.dotsOffMap++;
				continue;
			}
			const int plot = c.y * (int)s.plotW + c.x;
			if(c.kind == kMinimapDotUnitSelect)
			{
				s.dots.selectUnit(plot);
				s.unitSelects++;
			}
			else
			{
				s.dots.ping(c.id, plot);
				s.pings++;
			}
		}
		const int64_t now = Qpc();
		if(s.dotQpc)
			s.dots.advance((float)(QpcToMs(now - s.dotQpc) / 1000.0));
		s.dotQpc = now;
		s.dots.fill(in.dots);
	}
	// ticket 5207: the meshes (meshes(); moved only when their generation moved, so update() compares the key)
	if(in.meshKey != s.meshKey)
	{
		in.iceTriangles = s.ice;
		in.riverMesh = s.riverMesh;
		in.riverTriangles = s.river;
		in.meshKey = s.meshKey;
	}
	if(haveCam && cam.status == VPCAM_OK && cam.numViews >= 1 && cam.numViews <= (uint32_t)mm::kMaxViews)
	{
		mm::Frame f;
		f.views = 0;
		for(uint32_t v = 0; v < cam.numViews; ++v)
		{
			float inv[16];
			InvertAffine(cam.view[v], inv);
			if(mm::groundCorners(inv, cam.proj[0], cam.proj[5], kMinimapWaterZ, f.corners[f.views]))
				f.views++;
		}
		if(f.views)
			s.lastFrame = f;
	}
	in.frame = s.lastFrame;   // the strategic view or a torn read: the last frame stays, as the EXE's does
	bool changed = false;
	c5r::Status st = s.pass.update(in, &changed);
	if(!st.ok())
	{
		static int s_bad = 0;
		if(++s_bad <= 5)
			RNote("LOUD: minimap: the inputs were refused (%s): no new picture", st.str().c_str());
		return;
	}
	if(changed)
	{
		s.drawnSeq = s.pass.sequence();
		s.drawnBoxGen = pl.boxGen;
		s.drawnLoadGen = b.loadGen;
		s.haveLastInputs = true;   // ticket 5207: encoded only when the recorder asks (the ice made it 10 MB per picture)
	}
	// the shared textures at the panel's size on this device
	if(!s.slot[0] || s.dev != dev || s.texW != (uint32_t)s.pass.width() || s.texH != (uint32_t)s.pass.height())
	{
		if(!s.makeSlots(dev, (uint32_t)s.pass.width(), (uint32_t)s.pass.height()))
			return;
		s.publishServer(hdr, VPMMS_PUBLISHING);
	}
	if(s.drawnSeq != s.picSeq && s.drawnSeq != 0)
	{
		if(s.writeSlot(ctx, hdr))
			m_published = s.published;
	}
	const int64_t now = Qpc();
	if(!s.lastStatsQpc || QpcToMs(now - s.lastStatsQpc) >= (double)kStatsEveryMs)
	{
		s.lastStatsQpc = now;
		const std::string line = statsLine();
		if(line != s.lastStats)
		{
			RNote("%s", line.c_str());
			s.lastStats = line;
		}
	}
}

std::string MinimapPass::statsLine() const
{
	const Impl& s = *m;
	char b[800];
	_snprintf_s(b, sizeof(b), _TRUNCATE,
	            "%s; published %llu, skipped %llu (slot held), waits: broadcast %llu, box %llu, plots %llu, load %llu; cities %zu "
	            "(events %llu, without x,y %llu); ice %llu triangles, rivers %s %llu triangles, mesh failures %llu; dots %zu "
	            "(unit selects %llu, pings %llu, off the map %llu); epoch %u; state %s",
	            s.passReady ? s.pass.statsLine().c_str() : "minimap: no pass", (unsigned long long)s.published,
	            (unsigned long long)s.skipped, (unsigned long long)s.waitNoBroadcast, (unsigned long long)s.waitNoBox,
	            (unsigned long long)s.waitNoPlots, (unsigned long long)s.waitLoad, s.cities.size(),
	            (unsigned long long)s.cityEvents, (unsigned long long)s.cityNoXY, (unsigned long long)s.iceTris,
	            s.riverMesh ? "(the tap's)" : "(stand-in)", (unsigned long long)s.riverTris, (unsigned long long)s.meshFailures,
	            s.dots.size(), (unsigned long long)s.unitSelects, (unsigned long long)s.pings, (unsigned long long)s.dotsOffMap,
	            s.epoch,
	            s.failed ? "FAILED" : (s.slot[0] ? "publishing" : "waiting"));
	return b;
}

bool MinimapPass::lastInputs(std::vector<uint8_t>* c5mm) const
{
	if(!m->haveLastInputs)
		return false;
	// the inputs of the newest picture: `in` keeps them until a tick changes them, and a tick that changes them draws
	// a newer picture (a refused input changes no picture but stays in `in` [I: the recorder then writes those])
	*c5mm = mm::encodeInputs(m->in);
	return true;
}

}  // namespace srvrender
