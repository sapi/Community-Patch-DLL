// test_scene_units_particles.inc - ticket 4790 stage 4 (epic 0042, route S stage B, E5; research/05-graphics-composition/
// effects-server.md 5.13.1 "Live look"): the particles reach their draw through UnitsHost as the product calls it.
// Written 2026-12-07 for this repository (GPL-3.0-or-later). Included by test_scene_units.cpp after
// test_scene_units_fights.inc (its TestEnvCombat); its case is the particles_after_units row of kCases.
//
// The first live look (2026-12-07) diverted 50 particle-only effects and drew none: Scene::draw calls
// UnitsHost::drawScene and then UnitsHost::drawParticles, and drawScene clears m_frameBegun ("the frame's plans are used
// once"), so drawParticles returned at its frame gate on every frame and never reached SrvParticleScene::draw.

// render_particles = 1 on the install (the trigger stream open by a log, the effect routes from the install's files),
// one particle-only VisEffect started in the scene at a plot the camera looks at, then frames as srv_render_scene.cpp
// draws them: drawScene, then drawParticles. The scene must draw (draws > 0, quads > 0, no draw failure). If the Fork
// programs do not open on this exe, the open's LOUD line is printed and the case FAILS as well (it cannot pass with
// nothing drawn).
bool CaseParticlesAfterUnits()
{
	char tmp[MAX_PATH];
	GetTempPathA(MAX_PATH, tmp);
	UnitsOptions uo;
	uo.triggerLog = std::string(tmp) + "c5_4790_" + std::to_string(GetCurrentProcessId()) + ".log";
	uo.install = c5r::gamefs::fromUtf8(g_game);
	uo.particles = true;
	// Particle-only VisEffects of the cannon's and the artillery's triggers (the live look's, effects-server.md 5.13.1)
	// and stage 3's offline shots (names only), each tried with and without the ART_DEF_VEFFECT_ prefix: the first that
	// starts is used.
	const char* const kBases[] = {"CANNON_SMOKE", "ASKIA_SMOKE_F_01", "ARTILLERY_IGNITESMOKE_01", "ARTILLERY_MUZBLAST_01",
	                              "FIRE_QTIP", "TANK_DUST_RING_MD", "CANNON_IGNITE"};
	std::vector<std::string> kNames;
	for(const char* b : kBases)
	{
		kNames.push_back(std::string("ART_DEF_VEFFECT_") + b);
		kNames.push_back(b);
	}
	std::string used, openLoud;
	srveffects::ParticleSceneCounters k;
	uint64_t frames = 0, started = 0;
	bool haveScene = false;
	{
		// geometry: the fight geometry's columns, so that the trigger stream's effect routes open (the particle divert
		// needs them; without them the stream says 'render_particles=1 but no particle is drawn', W286's first stub run)
		Host h(TestEnvCombat(false, false, true), uo);
		h.u->poll();
		h.probe->waitPrecheck();
		EXPECT(h.probe->precheckPassed());
		Target t;
		const c5r::heightfield::HeightGrid g = Grid();
		float cx = 0, cy = 0;
		cu::plotCentre(g, 2, 2, cx, cy);
		UnitsCamera cam = LookAt(cx, cy);
		auto frame = [&]() {   // as Scene::draw: the units' scene pass, then the particles
			t.clear();
			h.u->drawScene(g_ctx, t.rtv, t.dsv, t.w, t.h, cam, &g);
			h.u->drawParticles(g_ctx, t.rtv, t.dsv, t.w, t.h, cam);
			h.t += 1000.0 / 30.0;
			cam.frameId++;
			frames++;
		};
		h.port.units = {Rec(0, 1001, 7, 22, 1, cu::kFlagVisible, 0, 100, 1)};
		h.u->feed(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 22)}));
		h.u->setDevice(g_dev);
		for(int i = 0; i < 3; ++i)
			frame();
		srveffects::TriggerStream* ts = h.probe->triggerStream();
		EXPECT(ts);
		srveffects::SrvParticleScene* p = ts->particles();
		haveScene = p != nullptr;
		EXPECT(LogCount("units: particles (4790): on") == 1);
		EXPECT(p);
		for(const std::string& n : kNames)
		{
			c5r::effects::ParticleEffectStart s;
			s.handle = 0x47900001u;
			s.effect = n;
			s.world.m[12] = cx;
			s.world.m[13] = cy;
			s.duration = 2.0f;
			s.seed = 7;
			if(p->start(s) == c5r::effects::ParticleEffectSet::Result::Started)
			{
				used = n;
				break;
			}
		}
		EXPECT(!used.empty());
		started = p->set().counters().started;
		for(int i = 0; i < 60 && p->counters().draws == 0 && !p->set().instances().empty(); ++i)
			frame();
		k = p->counters();
		for(const std::string& l : g_log)
			if(l.find("LOUD: units: particles (4790)") != std::string::npos)
				openLoud = l;
	}
	DeleteFileA(uo.triggerLog.c_str());
	printf("particles_after_units: scene %d, effect %s, started %llu, frames %llu: draws %llu, quads %llu, draw failed %llu, "
	       "no program %llu, no texture %llu%s%s\n",
	       haveScene ? 1 : 0, used.c_str(), (unsigned long long)started, (unsigned long long)frames,
	       (unsigned long long)k.draws, (unsigned long long)k.quads, (unsigned long long)k.drawFailed,
	       (unsigned long long)k.noProgram, (unsigned long long)k.noTexture, openLoud.empty() ? "" : "\n  ", openLoud.c_str());
	EXPECT(openLoud.empty());   // the Fork programs opened and the draw did not fail (else the case names why, and fails)
	EXPECT(k.draws > 0 && k.quads > 0 && k.drawFailed == 0);
	return true;
}

// Ticket 4794 (W291, 2026-12-08; effects-server.md 7): the TEST ONLY per-frame particle stats under
// VP64_TEST_PARTICLE_STATS (stage B's side of note 2.5's measures). Three runs of one particle-only VisEffect (seed 7, at
// the plot the camera looks at, 45 frames as Scene::draw): (1) the variable unset: no file, no stats line, statsOn()
// false; (2) set: the file holds the header, one I line naming the effect and its handle, one E line per emitter, an F
// line per drawn frame and S lines with quads > 0 adding up to at least the scene's drawn quads (one wrap copy), and the
// draws, quads and instance lines equal those of run (1) (the stats only read the set); (3) set with a cap of 6 lines:
// exactly 6 lines written, one LOUD trace line about the cap, drawing unchanged. Called from CaseParticlesInstanceLine
// (its row in kCases; test_scene_units.cpp is not 4794's file).
namespace t4794 {
struct Run
{
	std::string used, path, file;
	bool on = false, existed = false;
	uint64_t draws = 0, quads = 0, statsLines = 0;
	std::vector<std::string> trace, statsTrace;
};

struct EnvGuard   // the variables are unset again on every way out (EXPECT returns early)
{
	EnvGuard(const char* v, bool noDraw)
	{
		SetEnvironmentVariableA("VP64_TEST_PARTICLE_STATS", v);   // null: unset
		SetEnvironmentVariableA("VP64_TEST_PARTICLE_NODRAW", noDraw ? "1" : nullptr);
	}
	~EnvGuard()
	{
		SetEnvironmentVariableA("VP64_TEST_PARTICLE_STATS", nullptr);
		SetEnvironmentVariableA("VP64_TEST_PARTICLE_NODRAW", nullptr);
	}
};

static bool RunOne(const char* statsPath, uint64_t cap, Run& r, bool noDraw = false)
{
	char tmp[MAX_PATH];
	GetTempPathA(MAX_PATH, tmp);
	UnitsOptions uo;
	uo.triggerLog = std::string(tmp) + "c5_4794_" + std::to_string(GetCurrentProcessId()) + ".log";
	uo.install = c5r::gamefs::fromUtf8(g_game);
	uo.particles = true;
	EnvGuard env(statsPath, noDraw);
	r.path = statsPath ? statsPath : "";
	if(statsPath)
		DeleteFileA(statsPath);
	const char* const kBases[] = {"CANNON_SMOKE", "ASKIA_SMOKE_F_01", "ARTILLERY_MUZBLAST_01", "CANNON_IGNITE"};
	const size_t logAt = g_log.size();
	{
		Host h(TestEnvCombat(false, false, true), uo);
		h.u->poll();
		h.probe->waitPrecheck();
		EXPECT(h.probe->precheckPassed());
		Target t;
		const c5r::heightfield::HeightGrid g = Grid();
		float cx = 0, cy = 0;
		cu::plotCentre(g, 2, 2, cx, cy);
		UnitsCamera cam = LookAt(cx, cy);
		auto frame = [&]() {
			t.clear();
			h.u->drawScene(g_ctx, t.rtv, t.dsv, t.w, t.h, cam, &g);
			h.u->drawParticles(g_ctx, t.rtv, t.dsv, t.w, t.h, cam);
			h.t += 1000.0 / 30.0;
			cam.frameId++;
		};
		h.port.units = {Rec(0, 1001, 7, 22, 1, cu::kFlagVisible, 0, 100, 1)};
		h.u->feed(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 22)}));
		h.u->setDevice(g_dev);
		for(int i = 0; i < 3; ++i)
			frame();
		srveffects::TriggerStream* ts = h.probe->triggerStream();
		srveffects::SrvParticleScene* p = ts ? ts->particles() : nullptr;
		EXPECT(p);
		if(p)
		{
			r.on = p->statsOn();
			if(cap)
				p->setStatsCap(cap);
			for(const char* b : kBases)
			{
				c5r::effects::ParticleEffectStart s;
				s.handle = 0x47940001u;
				s.effect = std::string("ART_DEF_VEFFECT_") + b;
				s.world.m[12] = cx;
				s.world.m[13] = cy;
				s.duration = 1.0f;
				s.seed = 7;
				if(p->start(s) == c5r::effects::ParticleEffectSet::Result::Started)
				{
					r.used = s.effect;
					break;
				}
			}
			for(int i = 0; i < 45; ++i)
				frame();
			r.draws = p->counters().draws;
			r.quads = p->counters().quads;
			r.statsLines = p->statsLines();
		}
	}
	DeleteFileA(uo.triggerLog.c_str());
	for(size_t i = logAt; i < g_log.size(); ++i)
		if(g_log[i].find("units: particles (4790) TEST ONLY:") != std::string::npos)
			(g_log[i].find("particle stats (4794)") != std::string::npos ? r.statsTrace : r.trace).push_back(g_log[i]);
	if(statsPath)
	{
		FILE* f = fopen(statsPath, "rb");
		r.existed = f != nullptr;
		if(f)
		{
			char buf[4096];
			size_t n;
			while((n = fread(buf, 1, sizeof(buf), f)) > 0)
				r.file.append(buf, n);
			fclose(f);
		}
		DeleteFileA(statsPath);
	}
	return true;
}

static std::vector<std::string> Lines(const std::string& s)
{
	std::vector<std::string> out;
	size_t a = 0;
	while(a < s.size())
	{
		size_t b = s.find('\n', a);
		if(b == std::string::npos)
			b = s.size();
		if(b > a)
			out.push_back(s.substr(a, b - a));
		a = b + 1;
	}
	return out;
}
}  // namespace t4794

static bool CaseParticlesStats4794()
{
	char tmp[MAX_PATH];
	GetTempPathA(MAX_PATH, tmp);
	const std::string path = std::string(tmp) + "c5_4794_stats_" + std::to_string(GetCurrentProcessId()) + ".tsv";
	t4794::Run off, on, capped, nodraw;
	if(!t4794::RunOne(nullptr, 0, off) || !t4794::RunOne(path.c_str(), 0, on) || !t4794::RunOne(path.c_str(), 6, capped) ||
	   !t4794::RunOne(path.c_str(), 0, nodraw, true))
		return false;
	size_t ndS = 0;
	for(const std::string& l : t4794::Lines(nodraw.file))
		ndS += (!l.empty() && l[0] == 'S') ? 1 : 0;
	const std::vector<std::string> L = t4794::Lines(on.file);
	size_t nI = 0, nE = 0, nF = 0, nS = 0, nHead = 0;
	unsigned long long sQuads = 0;
	bool sPositive = true, iNames = false;
	for(const std::string& l : L)
	{
		const char k = l.empty() ? 0 : l[0];
		if(k == '#')
			++nHead;
		else if(k == 'I')
		{
			++nI;
			const std::string head = "\t47940001\t" + on.used + "\t";
			const size_t at = l.find(head);
			float x = 0, y = 0, z = 0, sc = 0;
			unsigned ne = 0, w = 0, hh = 0;
			int px = -2, py = -2;
			iNames = at != std::string::npos &&
			         sscanf(l.c_str() + at + head.size(), "%f\t%f\t%f\t%f\t%u\t%d\t%d\t%u\t%u", &x, &y, &z, &sc, &ne, &px,
			                &py, &w, &hh) == 9 &&
			         w > 0 && hh > 0 && px >= 0 && py >= 0 && px < (int)w && py < (int)hh;   // the plot is in view
		}
		else if(k == 'E')
			++nE;
		else if(k == 'F')
			++nF;
		else if(k == 'S')
		{
			++nS;
			unsigned long long q = 0;
			double tt = 0;
			unsigned h = 0, e = 0;
			if(sscanf(l.c_str(), "S\t%lf\t%x\t%u\t%llu", &tt, &h, &e, &q) != 4 || q == 0)
				sPositive = false;
			sQuads += q;
		}
	}
	printf("particles_stats_4794: effect %s; off: on %d, file %d, draws %llu, quads %llu, stats trace %zu; on: on %d, "
	       "lines %zu (head %zu, I %zu, E %zu, F %zu, S %zu, S quads %llu), draws %llu, quads %llu, stats trace %zu; capped: "
	       "lines %llu, file lines %zu, stats trace %zu, draws %llu\n",
	       on.used.c_str(), off.on ? 1 : 0, off.existed ? 1 : 0, (unsigned long long)off.draws,
	       (unsigned long long)off.quads, off.statsTrace.size(), on.on ? 1 : 0, L.size(), nHead, nI, nE, nF, nS, sQuads,
	       (unsigned long long)on.draws, (unsigned long long)on.quads, on.statsTrace.size(),
	       (unsigned long long)capped.statsLines, t4794::Lines(capped.file).size(), capped.statsTrace.size(),
	       (unsigned long long)capped.draws);
	EXPECT(!off.used.empty() && off.used == on.used && on.used == capped.used);
	// (1) unset: nothing
	EXPECT(!off.on && off.statsTrace.empty() && off.statsLines == 0);
	// (2) set: the file and its lines; drawing as with the variable unset
	EXPECT(on.on && on.existed);
	EXPECT(nHead == 1 && nI == 1 && iNames && nE >= 1 && nF > 0 && nS > 0 && sPositive);
	EXPECT(sQuads >= on.quads && sQuads > 0);   // the set's records; the renderer leaves out strips and rest streaks
	EXPECT(on.draws == off.draws && on.quads == off.quads && on.draws > 0);
	EXPECT(on.trace == off.trace);
	EXPECT(on.statsTrace.size() == 1 && on.statsTrace[0].find("writing") != std::string::npos);
	EXPECT(on.statsLines == L.size());
	// (3) the cap: 6 lines, one LOUD line, drawing unchanged
	EXPECT(capped.statsLines == 6 && t4794::Lines(capped.file).size() == 6);
	size_t loud = 0;
	for(const std::string& l : capped.statsTrace)
		loud += (l.find("LOUD") != std::string::npos && l.find("cap") != std::string::npos) ? 1 : 0;
	EXPECT(loud == 1);
	EXPECT(capped.draws == off.draws && capped.quads == off.quads);
	// (4) VP64_TEST_PARTICLE_NODRAW=1 (the control arm): the stats as in (2), nothing drawn, one trace line about it
	printf("particles_stats_4794 nodraw: draws %llu, quads %llu, S lines %zu, stats trace %zu\n",
	       (unsigned long long)nodraw.draws, (unsigned long long)nodraw.quads, ndS, nodraw.statsTrace.size());
	EXPECT(nodraw.draws == 0 && nodraw.quads == 0 && ndS == nS);
	size_t ndLine = 0;
	for(const std::string& l : nodraw.statsTrace)
		ndLine += l.find("NODRAW=1") != std::string::npos ? 1 : 0;
	EXPECT(ndLine == 1);
	return true;
}

// Ticket 4790 stage 4 (W287; effects-server.md 5.13.1 "Live look, second attempt"): the second live look could not say
// where the server drew each effect. Every instance now ends with one TEST ONLY line: the effect, its world position,
// its pixel under the last camera that drew it, its sight, the frames that drew it, its peak and total quads. One
// particle-only VisEffect is started at the plot the camera looks at and run past its end: exactly one line for it,
// naming the effect, a pixel inside the target and frames > 0, quads > 0. Fails while nothing writes the line.
bool CaseParticlesInstanceLine()
{
	char tmp[MAX_PATH];
	GetTempPathA(MAX_PATH, tmp);
	UnitsOptions uo;
	uo.triggerLog = std::string(tmp) + "c5_4790i_" + std::to_string(GetCurrentProcessId()) + ".log";
	uo.install = c5r::gamefs::fromUtf8(g_game);
	uo.particles = true;
	const char* const kBases[] = {"CANNON_SMOKE", "ASKIA_SMOKE_F_01", "ARTILLERY_MUZBLAST_01", "CANNON_IGNITE"};
	std::string used, line;
	uint64_t frames = 0;
	size_t lines = 0;
	bool ended = false;
	uint32_t tw = 0, th = 0;
	{
		Host h(TestEnvCombat(false, false, true), uo);
		h.u->poll();
		h.probe->waitPrecheck();
		EXPECT(h.probe->precheckPassed());
		Target t;
		tw = t.w;
		th = t.h;
		const c5r::heightfield::HeightGrid g = Grid();
		float cx = 0, cy = 0;
		cu::plotCentre(g, 2, 2, cx, cy);
		UnitsCamera cam = LookAt(cx, cy);
		auto frame = [&]() {   // as Scene::draw: the units' scene pass, then the particles
			t.clear();
			h.u->drawScene(g_ctx, t.rtv, t.dsv, t.w, t.h, cam, &g);
			h.u->drawParticles(g_ctx, t.rtv, t.dsv, t.w, t.h, cam);
			h.t += 1000.0 / 30.0;
			cam.frameId++;
			frames++;
		};
		h.port.units = {Rec(0, 1001, 7, 22, 1, cu::kFlagVisible, 0, 100, 1)};
		h.u->feed(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 22)}));
		h.u->setDevice(g_dev);
		for(int i = 0; i < 3; ++i)
			frame();
		srveffects::TriggerStream* ts = h.probe->triggerStream();
		EXPECT(ts);
		srveffects::SrvParticleScene* p = ts ? ts->particles() : nullptr;
		EXPECT(p);
		if(p)
		{
			for(const char* b : kBases)
			{
				c5r::effects::ParticleEffectStart s;
				s.handle = 0x47900002u;
				s.effect = std::string("ART_DEF_VEFFECT_") + b;
				s.world.m[12] = cx;
				s.world.m[13] = cy;
				s.duration = 1.0f;
				s.seed = 7;
				if(p->start(s) == c5r::effects::ParticleEffectSet::Result::Started)
				{
					used = s.effect;
					break;
				}
			}
			EXPECT(!used.empty());
			for(int i = 0; i < 1800 && !p->set().instances().empty(); ++i)   // at most 60 s of the effect's life
				frame();
			ended = p->set().instances().empty();
			for(int i = 0; i < 3; ++i)   // the host says the ended instance's line at its next particle call
				frame();
		}
		for(const std::string& l : g_log)
			if(l.find("units: particles (4790) TEST ONLY: instance") != std::string::npos)
			{
				++lines;
				line = l;
			}
	}
	DeleteFileA(uo.triggerLog.c_str());
	int px = -1, py = -1;
	unsigned lw = 0, lh = 0;
	unsigned long long lf = 0, lq = 0;
	const size_t at = line.find("pixel (");
	if(at != std::string::npos)
		sscanf(line.c_str() + at, "pixel (%d, %d) of %u x %u", &px, &py, &lw, &lh);
	const size_t af = line.find(", frames ");
	if(af != std::string::npos)
		sscanf(line.c_str() + af, ", frames %llu, peak quads %*u, quads %llu", &lf, &lq);
	printf("particles_instance_line: effect %s, ended %d after %llu frames, lines %zu: %s\n", used.c_str(), ended ? 1 : 0,
	       (unsigned long long)frames, lines, line.c_str());
	EXPECT(ended);
	EXPECT(lines == 1);
	EXPECT(!used.empty() && line.find(used + ":") != std::string::npos);
	EXPECT(lw == tw && lh == th && px >= 0 && py >= 0 && px < (int)tw && py < (int)th);
	EXPECT(lf > 0 && lq > 0);
	return CaseParticlesStats4794();   // ticket 4794: the TEST ONLY stats file (its own checks, above)
}

// Ticket 4790 stage 4 (W288; effects-server.md 5.13.1 "The third look's causes"): the third live look's BLUNT_HIT_MD /
// _SM (duration 0.010 s) said 'frames 0': ParticleEffectSet::tick stopped an instance whose end fell inside the tick
// BEFORE ticking its emitters, so a one-shot shorter than a frame never had a birth. A particle-only one-shot of 0.010 s
// is started at the plot the camera looks at, then frames as Scene::draw: it must draw (draws > 0) and its TEST ONLY
// line must say frames > 0.
bool CaseParticlesOneShot()
{
	char tmp[MAX_PATH];
	GetTempPathA(MAX_PATH, tmp);
	UnitsOptions uo;
	uo.triggerLog = std::string(tmp) + "c5_4790o_" + std::to_string(GetCurrentProcessId()) + ".log";
	uo.install = c5r::gamefs::fromUtf8(g_game);
	uo.particles = true;
	const char* const kBases[] = {"BLUNT_HIT_MD", "BLUNT_HIT_SM", "CANNON_SMOKE", "CANNON_IGNITE"};
	std::string used, line;
	srveffects::ParticleSceneCounters k;
	uint64_t frames = 0;
	size_t lines = 0;
	bool ended = false;
	{
		Host h(TestEnvCombat(false, false, true), uo);
		h.u->poll();
		h.probe->waitPrecheck();
		EXPECT(h.probe->precheckPassed());
		Target t;
		const c5r::heightfield::HeightGrid g = Grid();
		float cx = 0, cy = 0;
		cu::plotCentre(g, 2, 2, cx, cy);
		UnitsCamera cam = LookAt(cx, cy);
		auto frame = [&]() {   // as Scene::draw: the units' scene pass, then the particles
			t.clear();
			h.u->drawScene(g_ctx, t.rtv, t.dsv, t.w, t.h, cam, &g);
			h.u->drawParticles(g_ctx, t.rtv, t.dsv, t.w, t.h, cam);
			h.t += 1000.0 / 30.0;
			cam.frameId++;
			frames++;
		};
		h.port.units = {Rec(0, 1001, 7, 22, 1, cu::kFlagVisible, 0, 100, 1)};
		h.u->feed(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 22)}));
		h.u->setDevice(g_dev);
		for(int i = 0; i < 3; ++i)
			frame();
		srveffects::TriggerStream* ts = h.probe->triggerStream();
		EXPECT(ts);
		srveffects::SrvParticleScene* p = ts ? ts->particles() : nullptr;
		EXPECT(p);
		if(p)
		{
			for(const char* b : kBases)
			{
				c5r::effects::ParticleEffectStart s;
				s.handle = 0x47900003u;
				s.effect = std::string("ART_DEF_VEFFECT_") + b;
				s.world.m[12] = cx;
				s.world.m[13] = cy;
				s.duration = 0.010f;   // BLUNT_HIT_MD's own (5.13.1)
				s.lasting = false;
				s.seed = 7;
				if(p->start(s) == c5r::effects::ParticleEffectSet::Result::Started)
				{
					used = s.effect;
					break;
				}
			}
			EXPECT(!used.empty());
			for(int i = 0; i < 1800 && !p->set().instances().empty(); ++i)   // at most 60 s
				frame();
			ended = p->set().instances().empty();
			for(int i = 0; i < 3; ++i)   // the host says the ended instance's line at its next particle call
				frame();
			k = p->counters();
		}
		for(const std::string& l : g_log)
			if(l.find("units: particles (4790) TEST ONLY: instance") != std::string::npos &&
			   (used.empty() || l.find(used + ":") != std::string::npos))
			{
				++lines;
				line = l;
			}
	}
	DeleteFileA(uo.triggerLog.c_str());
	unsigned long long lf = 0, lq = 0;
	const size_t af = line.find(", frames ");
	if(af != std::string::npos)
		sscanf(line.c_str() + af, ", frames %llu, peak quads %*u, quads %llu", &lf, &lq);
	printf("particles_one_shot: effect %s (0.010 s), ended %d after %llu frames, draws %llu, quads %llu, lines %zu: %s\n",
	       used.c_str(), ended ? 1 : 0, (unsigned long long)frames, (unsigned long long)k.draws,
	       (unsigned long long)k.quads, lines, line.c_str());
	EXPECT(ended);
	EXPECT(lines == 1);
	EXPECT(k.draws > 0 && k.quads > 0);
	EXPECT(lf > 0 && lq > 0);
	return true;
}

// Ticket 4790 stage 4 (W289; effects-server.md 5.13.1 "Live look, fourth attempt"): the fourth live look's FIRE_QTIP x 6
// and ARTILLERY_DUST_TRAIL_SM x 2 (duration 0.100 s, lasting, bone-following) said 'end: a stop at age 0.000, frames 0':
// their stop came before the set's next tick and ParticleEffectSet::stop turned emission off before any birth. A stop
// before an instance's first tick now takes effect after that tick. A lasting particle-only effect is started at the
// plot the camera looks at and stopped at once, then frames as Scene::draw: it must draw (draws > 0), its TEST ONLY line
// must say frames > 0 and the stop at age 0, the set must count the stop as deferred, and the instance must end.
bool CaseParticlesStopBeforeTick()
{
	char tmp[MAX_PATH];
	GetTempPathA(MAX_PATH, tmp);
	UnitsOptions uo;
	uo.triggerLog = std::string(tmp) + "c5_4790s_" + std::to_string(GetCurrentProcessId()) + ".log";
	uo.install = c5r::gamefs::fromUtf8(g_game);
	uo.particles = true;
	const char* const kBases[] = {"FIRE_QTIP", "ARTILLERY_DUST_TRAIL_SM", "BLUNT_HIT_MD", "CANNON_SMOKE"};
	std::string used, line;
	srveffects::ParticleSceneCounters k;
	uint64_t frames = 0, deferred = 0;
	size_t lines = 0;
	bool ended = false;
	{
		Host h(TestEnvCombat(false, false, true), uo);
		h.u->poll();
		h.probe->waitPrecheck();
		EXPECT(h.probe->precheckPassed());
		Target t;
		const c5r::heightfield::HeightGrid g = Grid();
		float cx = 0, cy = 0;
		cu::plotCentre(g, 2, 2, cx, cy);
		UnitsCamera cam = LookAt(cx, cy);
		auto frame = [&]() {   // as Scene::draw: the units' scene pass, then the particles
			t.clear();
			h.u->drawScene(g_ctx, t.rtv, t.dsv, t.w, t.h, cam, &g);
			h.u->drawParticles(g_ctx, t.rtv, t.dsv, t.w, t.h, cam);
			h.t += 1000.0 / 30.0;
			cam.frameId++;
			frames++;
		};
		h.port.units = {Rec(0, 1001, 7, 22, 1, cu::kFlagVisible, 0, 100, 1)};
		h.u->feed(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 22)}));
		h.u->setDevice(g_dev);
		for(int i = 0; i < 3; ++i)
			frame();
		srveffects::TriggerStream* ts = h.probe->triggerStream();
		EXPECT(ts);
		srveffects::SrvParticleScene* p = ts ? ts->particles() : nullptr;
		EXPECT(p);
		if(p)
		{
			for(const char* b : kBases)
			{
				c5r::effects::ParticleEffectStart s;
				s.handle = 0x47900004u;
				s.effect = std::string("ART_DEF_VEFFECT_") + b;
				s.world.m[12] = cx;
				s.world.m[13] = cy;
				s.duration = 0.100f;   // FIRE_QTIP's own (5.13.1)
				s.lasting = true;
				s.seed = 7;
				if(p->start(s) == c5r::effects::ParticleEffectSet::Result::Started)
				{
					used = s.effect;
					break;
				}
			}
			EXPECT(!used.empty());
			EXPECT(p->stop(0x47900004u) == c5r::effects::ParticleEffectSet::Result::Stopped);   // before any tick
			for(int i = 0; i < 1800 && !p->set().instances().empty(); ++i)   // at most 60 s
				frame();
			ended = p->set().instances().empty();
			for(int i = 0; i < 3; ++i)   // the host says the ended instance's line at its next particle call
				frame();
			k = p->counters();
			deferred = p->set().counters().stopsDeferred;
		}
		for(const std::string& l : g_log)
			if(l.find("units: particles (4790) TEST ONLY: instance") != std::string::npos &&
			   (used.empty() || l.find(used + ":") != std::string::npos))
			{
				++lines;
				line = l;
			}
	}
	DeleteFileA(uo.triggerLog.c_str());
	unsigned long long lf = 0, lq = 0;
	const size_t af = line.find(", frames ");
	if(af != std::string::npos)
		sscanf(line.c_str() + af, ", frames %llu, peak quads %*u, quads %llu", &lf, &lq);
	printf("particles_stop_before_tick: effect %s (0.100 s, lasting, stopped at once), ended %d after %llu frames, "
	       "stops deferred %llu, draws %llu, quads %llu, lines %zu: %s\n",
	       used.c_str(), ended ? 1 : 0, (unsigned long long)frames, (unsigned long long)deferred,
	       (unsigned long long)k.draws, (unsigned long long)k.quads, lines, line.c_str());
	EXPECT(ended);
	EXPECT(lines == 1);
	EXPECT(deferred == 1);
	EXPECT(k.draws > 0 && k.quads > 0);
	EXPECT(lf > 0 && lq > 0);
	EXPECT(line.find("a stop at age 0.000") != std::string::npos);
	return true;
}
