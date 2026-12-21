// test_scene_units_activate.inc - ticket 5465 F2 (research/05-graphics-composition/civilian-work-pose.md 1.2, 3, 5): a
// missionary's spread. CvUnit::DoSpreadReligion posts GameplayUnitActivate (kind 20, `action activate`, 1990) and, with
// spreads left, at once GameplayUnitResetAnimationState (kind 31, `reset`) in one DLL call; stock's EXE plays the activate
// clip (the raised arms in the glow) and resets after it. Before 5465 both reached the controller in one frame and the
// reset re-created the unit before a frame of 1990 was drawn (live on VP 5.5.1 with 0.1b8, 2026-12-10). Included by
// test_scene_units.cpp after test_scene_units_restorework.inc (it uses StartRig, LowerClips and FramesWith).
// Written 2026-12-10 for this repository (GPL-3.0-or-later).

// StartRig with a fake playing query: `playing` answers for unit (0, 1001), figure 0, code 1990.
struct ActivateRig : StartRig
{
	bool playing = false;
	int asked = 0;
	ActivateRig()
	{
		af.setPlayingQuery([this](int32_t owner, int32_t id, uint16_t fig, int32_t code) {
			if(owner == 0 && id == 1001 && fig == 0 && code == AnimFeed::kActivateCode)
			{
				asked++;
				return playing;
			}
			return false;
		});
	}
	// steps until a frame is not empty (at most n): the step's index (1-based) and its kinds; -1 when none
	int stepsUntil(int n, std::string& kinds)
	{
		for(int k = 1; k <= n; ++k)
		{
			kinds = step();
			if(!kinds.empty())
				return k;
		}
		kinds.clear();
		return -1;
	}
};

static SrvFeed::Batch SpreadBatch(uint32_t seq)
{
	return BatchOf({Ev(seq, SrvFeed::kUnitActivate, 0, 1001), Ev(seq + 1, SrvFeed::kUnitResetAnimationState, 0, 1001)});
}

bool CaseActivateFeed()
{
	// the spread: the activate at once, the reset only after 1990 was seen playing and then not
	{
		ActivateRig r;
		EXPECT(r.start(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23)})) == "create:1001");
		SrvFeed::Batch b = SpreadBatch(2);
		EXPECT(r.step(&b) == "action:1001");   // failed before 5465: "action:1001,reset:1001"
		EXPECT(r.f.events[0].action == ca::ActionKind::Activate);
		EXPECT(r.af.activatesOpen() == 1 && r.af.counters().activateHolds == 1 && r.af.counters().activateHeldOps == 1);
		EXPECT(r.step().empty() && r.step().empty());   // not yet playing (a blend into 1990): within the grace, held
		r.playing = true;
		for(int k = 0; k < 20; ++k)
			EXPECT(r.step().empty());   // the clip plays
		r.playing = false;
		EXPECT(r.step() == "reset:1001");   // the clip ended: the reset now
		EXPECT(r.af.activatesOpen() == 0 && r.af.counters().activateEnded == 1 && r.asked > 0);
		EXPECT(r.step().empty());
	}
	// the clip never seen (no 1990 in the unit's machine, or no controller): the reset after the grace (1 s)
	{
		ActivateRig r;
		EXPECT(r.start(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23)})) == "create:1001");
		SrvFeed::Batch b = SpreadBatch(2);
		EXPECT(r.step(&b) == "action:1001");
		std::string k;
		const int at = r.stepsUntil(60, k);
		EXPECT(k == "reset:1001" && at * 33 >= 1000 && at * 33 < 1000 + 2 * 33);
		EXPECT(r.af.counters().activateNoClip == 1 && r.af.counters().activateEnded == 0);
	}
	// the clip never ends: the reset at the bound (10 s)
	{
		ActivateRig r;
		EXPECT(r.start(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23)})) == "create:1001");
		SrvFeed::Batch b = SpreadBatch(2);
		r.playing = true;
		EXPECT(r.step(&b) == "action:1001");
		std::string k;
		const int at = r.stepsUntil(400, k);
		EXPECT(k == "reset:1001" && at * 33 >= 10000 && at * 33 < 10000 + 2 * 33);
		EXPECT(r.af.counters().activateBound == 1);
	}
	// a reset with no activate before it passes at once (as before 5465)
	{
		ActivateRig r;
		EXPECT(r.start(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23)})) == "create:1001");
		SrvFeed::Batch b = BatchOf({Ev(2, SrvFeed::kUnitResetAnimationState, 0, 1001)});
		EXPECT(r.step(&b) == "reset:1001" && r.af.counters().activateHolds == 0);
	}
	// later ops of the unit wait behind the reset in feed order; another unit's ops pass
	{
		ActivateRig r;
		r.port.units.push_back(Rec(0, 1002, 7, 24, 4, cu::kFlagVisible, 0, 100, 1));
		EXPECT(r.start(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23)})) == "create:1001,create:1002");
		SrvFeed::Batch b = SpreadBatch(2);
		EXPECT(r.step(&b) == "action:1001");
		r.playing = true;
		SrvFeed::Batch d = BatchOf({Ev(4, SrvFeed::kUnitSetDamage, 0, 1001, 30, 0), Ev(5, SrvFeed::kUnitSetDamage, 0, 1002, 20, 0)});
		EXPECT(r.step(&d) == "damage:1002");
		r.playing = false;
		EXPECT(r.step() == "reset:1001,damage:1001");
		EXPECT(r.af.counters().activateHeldOps == 2);
	}
	// a load while held: the waiting ops first, then the load's removals
	{
		ActivateRig r;
		EXPECT(r.start(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23)})) == "create:1001");
		SrvFeed::Batch b = SpreadBatch(2);
		EXPECT(r.step(&b) == "action:1001");
		r.playing = true;
		SrvFeed::Batch l = BatchOf({Ev(4, SrvFeed::kLoadBegin, 2, 0)});
		const std::string k = r.step(&l);
		EXPECT(k.rfind("reset:1001,remove:1001", 0) == 0);   // (the table's follow may create it again after the load)
		EXPECT(r.af.activatesOpen() == 0 && r.af.counters().activateByEvent == 1);
	}
	// a creation of the unit while held (the era's re-creation): the waiting ops first, then remove + create
	{
		ActivateRig r;
		EXPECT(r.start(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23)})) == "create:1001");
		SrvFeed::Batch b = SpreadBatch(2);
		EXPECT(r.step(&b) == "action:1001");
		r.playing = true;
		SrvFeed::Batch c = BatchOf({Ev(4, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23)});
		EXPECT(r.step(&c) == "reset:1001,remove:1001,create:1001");
		EXPECT(r.af.activatesOpen() == 0 && r.af.counters().activateByEvent == 1);
	}
	// two spreads in quick order (two pairs held one behind the other): each reset after its own clip
	{
		ActivateRig r;
		EXPECT(r.start(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23)})) == "create:1001");
		SrvFeed::Batch b = BatchOf({Ev(2, SrvFeed::kUnitActivate, 0, 1001), Ev(3, SrvFeed::kUnitResetAnimationState, 0, 1001),
		                            Ev(4, SrvFeed::kUnitActivate, 0, 1001), Ev(5, SrvFeed::kUnitResetAnimationState, 0, 1001)});
		EXPECT(r.step(&b) == "action:1001");
		r.playing = true;
		EXPECT(r.step().empty());
		r.playing = false;
		EXPECT(r.step() == "reset:1001,action:1001");   // the first reset, then the second activate opens a new hold
		r.playing = true;
		EXPECT(r.step().empty());
		r.playing = false;
		EXPECT(r.step() == "reset:1001");
		EXPECT(r.af.counters().activateHolds == 2 && r.af.counters().activateEnded == 2);
	}
	// off: the rule before 5465 (the activate and the reset in one frame)
	{
		ActivateRig r;
		r.af.setActivateHolds(false);
		EXPECT(r.start(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23)})) == "create:1001");
		SrvFeed::Batch b = SpreadBatch(2);
		EXPECT(r.step(&b) == "action:1001,reset:1001");
		EXPECT(r.af.counters().activateHolds == 0 && r.asked == 0);
	}
	return true;
}

// The missionary's art rows on top of TestDb (the install's VP 5.5.1 / G&K art: ART_DEF_UNIT_MISSIONARY, three members of
// one figure each, Missionary*.fxsxml; Civ5ArtDefines_Expansion2_Inherited_Units.xml / _UnitMembers.xml): unit type 11.
EnvOpener MissionaryEnv()
{
	return [](const std::wstring&, Env& out, std::string& why) {
		const c5r::Status s = out.gf.open(c5r::gamefs::fromUtf8(g_game));
		if(!s.ok())
		{
			why = s.str();
			return false;
		}
		std::unique_ptr<c5m::TsvTables> db = TestDb(false);
		c5m::Error e;
		db->add("Units", Tsv({{"ID", "Type", "UnitArtInfo", "UnitArtInfoCulturalVariation", "UnitArtInfoEraVariation"},
		                      {"7", "UNIT_WARRIOR", "ART_DEF_UNIT__WARRIOR", "0", "0"},
		                      {"11", "UNIT_MISSIONARY", "ART_DEF_UNIT_MISSIONARY", "0", "0"}}),
		        &e);
		db->add("ArtDefine_UnitInfos", Tsv({{"Type", "Formation", "DamageStates"},
		                                    {"ART_DEF_UNIT__WARRIOR", "Warrior", "1"},
		                                    {"ART_DEF_UNIT_MISSIONARY", "LooseCivilian", "1"}}),
		        &e);
		db->add("ArtDefine_UnitInfoMemberInfos", Tsv({{"UnitInfoType", "UnitMemberInfoType", "NumMembers"},
		                                              {"ART_DEF_UNIT__WARRIOR", "ART_DEF_UNIT_MEMBER_WARRIOR", "6"},
		                                              {"ART_DEF_UNIT_MISSIONARY", "ART_DEF_UNIT_MEMBER_MISSIONARY", "1"},
		                                              {"ART_DEF_UNIT_MISSIONARY", "ART_DEF_UNIT_MEMBER_MISSIONARY_01", "1"},
		                                              {"ART_DEF_UNIT_MISSIONARY", "ART_DEF_UNIT_MEMBER_MISSIONARY_02", "1"}}),
		        &e);
		db->add("ArtDefine_UnitMemberInfos",
		        Tsv({{"Type", "Scale", "ZOffset", "Domain", "Model", "MaterialTypeTag"},
		             {"ART_DEF_UNIT_MEMBER_WARRIOR", "0.14000000059604645", "\\N", "", "Assets/Units/Warrior/Warrior.fxsxml", "CLOTH"},
		             {"ART_DEF_UNIT_MEMBER_MISSIONARY", "0.11999999731779099", "\\N", "", "Missionary.fxsxml", "CLOTH"},
		             {"ART_DEF_UNIT_MEMBER_MISSIONARY_01", "0.11999999731779099", "\\N", "", "Missionary_01.fxsxml", "CLOTH"},
		             {"ART_DEF_UNIT_MEMBER_MISSIONARY_02", "0.11999999731779099", "\\N", "", "Missionary_02.fxsxml", "CLOTH"}}),
		        &e);
		db->add("ArtDefine_UnitMemberCombats",
		        Tsv({{"UnitMemberType", "EnableActions"},
		             {"ART_DEF_UNIT_MEMBER_WARRIOR", "Idle Attack RunCharge AttackCity Death BombardDefend Run Fortify CombatReady"},
		             {"ART_DEF_UNIT_MEMBER_MISSIONARY", "Idle Death BombardDefend Run"},
		             {"ART_DEF_UNIT_MEMBER_MISSIONARY_01", "Idle Death BombardDefend Run"},
		             {"ART_DEF_UNIT_MEMBER_MISSIONARY_02", "Idle Death BombardDefend Run"}}),
		        &e);
		out.db = std::move(db);
		out.exe = c5r::gamefs::fromUtf8(g_exe);
		out.install = c5r::gamefs::fromUtf8(g_game);
		return true;
	};
}

static std::string g_activateField;   // the totals line's activate= field of the last RunActivate

// The product's path (SceneUnits, AnimRunner, the install's missionary machines): a missionary drawn for 15 frames, then
// the spread's pair (activate: kind 20 then kind 31 in one batch) or a reset alone; per frame after it, figure 0's clip.
bool RunActivate(bool activate, std::vector<std::string>& clips, std::string& before, uint64_t& animFailed)
{
	UnitsOptions o;
	o.positionsExe = true;
	Host h(MissionaryEnv(), o);
	h.u->poll();
	h.probe->waitPrecheck();
	EXPECT(h.probe->precheckPassed());
	h.port.units = {Rec(0, 1001, 11, 2 * 10 + 2, 1, cu::kFlagVisible, 0, 100, 1)};
	h.u->feed(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 11, 0, 22)}));
	h.u->setDevice(g_dev);
	Target t;
	const c5r::heightfield::HeightGrid g = Grid();
	float x0 = 0, y0 = 0;
	EXPECT(cu::plotCentre(g, 2, 2, x0, y0).ok());
	UnitsCamera cam = LookAt(x0, y0);
	auto frame = [&]() -> std::string {
		h.t += 33;
		cam.frameId++;
		t.clear();
		h.u->drawScene(g_ctx, t.rtv, t.dsv, t.w, t.h, cam, &g);
		const BuiltFrame& bf = h.probe->lastBuilt();
		if(bf.copies[1].units.size() != 1 || bf.copies[1].units[0].figures.empty())
			return std::string("-");
		std::string c = bf.copies[1].units[0].figures[0].clip;
		for(char& ch : c)
			ch = (char)tolower((unsigned char)ch);
		return c;
	};
	for(int k = 0; k < 15; ++k)
		before = frame();
	if(activate)
		h.u->feed(BatchOf({Ev(2, SrvFeed::kUnitActivate, 0, 1001), Ev(3, SrvFeed::kUnitResetAnimationState, 0, 1001)}));
	else
		h.u->feed(BatchOf({Ev(2, SrvFeed::kUnitResetAnimationState, 0, 1001)}));
	for(int k = 0; k < 150; ++k)   // 5 s
		clips.push_back(frame());
	animFailed = h.probe->core().counters().byStatus[(int)Status::kAnimFailed];
	char line[8192];
	h.u->totalsLine(line, sizeof(line));
	const char* a = strstr(line, " activate=");
	g_activateField = a ? std::string(a + 1, strcspn(a + 1, " ")) : std::string("none");
	return true;
}

// frames whose figure 0 plays something else than the clip it played before the batch (and is drawn)
static size_t FramesOff(const std::vector<std::string>& v, const std::string& idle)
{
	size_t n = 0;
	for(const std::string& c : v)
		if(c != "-" && c != idle)
			n++;
	return n;
}

bool CaseActivateHost()
{
	std::vector<std::string> spread, reset;
	std::string idleS, idleR;
	uint64_t fS = 0, fR = 0;
	EXPECT(RunActivate(true, spread, idleS, fS));
	const std::string fieldS = g_activateField;
	EXPECT(RunActivate(false, reset, idleR, fR));
	const std::string fieldR = g_activateField;
	printf("activate_host: totals '%s' | reset alone '%s'\n", fieldS.c_str(), fieldR.c_str());
	// opened 1, held 1 (the reset), ended by the clip's end 1, no clip 0, bound 0, by an event 0
	EXPECT(fieldS == "activate=1/1/1/0/0/0" && fieldR == "activate=0/0/0/0/0/0");
	std::string seen;
	for(const std::string& c : spread)
		if(seen.find(c) == std::string::npos)
			seen += c + " ";
	printf("activate_host: before '%s'; spread: %zu of %zu frames off it, clips seen: %s, last '%s' | reset alone: %zu off, "
	       "last '%s'\n", idleS.c_str(), FramesOff(spread, idleS), spread.size(), seen.c_str(), spread.back().c_str(),
	       FramesOff(reset, idleR), reset.back().c_str());
	EXPECT(fS == 0 && fR == 0 && idleS != "-" && idleS == idleR);
	// the spread: figure 0 plays the activate clip for a while (stock: the raised arms), then the default again
	EXPECT(FramesOff(spread, idleS) >= 10);   // failed before 5465: 0 (the reset in the same frame)
	EXPECT(spread.back() == idleS);
	// a reset alone: no clip
	EXPECT(FramesOff(reset, idleR) == 0);
	return true;
}
