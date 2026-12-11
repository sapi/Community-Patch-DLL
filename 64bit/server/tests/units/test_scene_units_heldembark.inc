// test_scene_units_heldembark.inc - ticket 5118 (epic 0042): a unit embarked (or disembarked) out of view with HiddenEmbarks
// = 1 and then held in a fight. The DLL's record changes its embarked bit with no event (the hidden embark) and the Embark is
// flushed at setVisualizeCombat. Of the variants below only those whose hide waited behind 0971's teleport hold (b, f)
// reproduce the 4780 soak on main: the unit is still listed with its old art, the fight freezes that row in its view
// (HoldView), and the Embark the fight gives re-creates the controller's figures with the new art: the old row over the new
// figures for the whole fight ('figure 2 of 2 (ART_DEF_UNIT_GALLEY)', ClipNotFound "Trireme_IdleA.gr2"); the core's record
// agrees with the controller (research unit-combat-server.md 18.100). Written 2026-12-05 for this repository (GPL-3.0-or-later). Included by test_scene_units.cpp
// after test_scene_units_fightend.inc (its FightEndScene's frame pattern, TestEnvCombat, AddCombat, kFightFlags); its cases
// are the heldembark_* rows of kCases.

// TestEnvCombat's database with the embarked art: the embark tables of loadEmbark (no all-water technology, no override for
// Polynesia: an era-0 unit embarks as ART_DEF_UNIT_GALLEY) and ART_DEF_UNIT_GALLEY drawn with two trireme members (the
// install's Trireme model), so an embarked warrior has 2 figures against the land warrior's 12.
EnvOpener TestEnvEmbark()
{
	EnvOpener base = TestEnvCombat();
	return [base](const std::wstring& p, Env& out, std::string& why) {
		if(!base(p, out, why))
			return false;
		c5m::TsvTables* db = dynamic_cast<c5m::TsvTables*>(out.db.get());
		if(!db)
		{
			why = "TestEnvEmbark: not a TsvTables database";
			return false;
		}
		c5m::Error e;
		db->add("Defines", Tsv({{"Name", "Value"}, {"MAX_HIT_POINTS", "100"}, {"LAST_EMBARK_ART_ERA", "4"}}), &e);
		db->add("Technologies", Tsv({{"Type", "Era", "EmbarkedAllWaterPassage"}, {"TECH_SAILING", "ERA_ANCIENT", "0"}}), &e);
		db->add("Traits", Tsv({{"Type", "EmbarkedAllWater", "EmbarkedToLandFlatCost"}, {"TRAIT_OTHER", "0", "0"}}), &e);
		db->add("Leader_Traits", Tsv({{"LeaderType", "TraitType"}, {"LEADER_X", "TRAIT_OTHER"}}), &e);
		db->add("Civilization_Leaders", Tsv({{"CivilizationType", "LeaderheadType"}, {"CIVILIZATION_POLYNESIA", "LEADER_X"}}), &e);
		// TestDb's three art tables again, with the galley (TsvTables::add replaces a table)
		db->add("ArtDefine_UnitInfos", Tsv({{"Type", "Formation", "DamageStates"}, {"ART_DEF_UNIT__WARRIOR", "Warrior", "1"},
		                                    {"ART_DEF_UNIT_TRIREME", "\\N", "3"}, {"ART_DEF_UNIT_GALLEY", "\\N", "3"}}),
		        &e);
		db->add("ArtDefine_UnitInfoMemberInfos",
		        Tsv({{"UnitInfoType", "UnitMemberInfoType", "NumMembers"},
		             {"ART_DEF_UNIT__WARRIOR", "ART_DEF_UNIT_MEMBER_WARRIOR_V2", "3"},
		             {"ART_DEF_UNIT__WARRIOR", "ART_DEF_UNIT_MEMBER_WARRIOR", "6"},
		             {"ART_DEF_UNIT__WARRIOR", "ART_DEF_UNIT_MEMBER_WARRIOR_V4", "3"},
		             {"ART_DEF_UNIT_TRIREME", "ART_DEF_UNIT_MEMBER_TRIREME", "1"},
		             {"ART_DEF_UNIT_GALLEY", "ART_DEF_UNIT_MEMBER_TRIREME", "2"}}),
		        &e);
		db->add("ArtDefine_UnitMemberInfos",
		        Tsv({{"Type", "Scale", "ZOffset", "Domain", "Model", "MaterialTypeTag"},
		             {"ART_DEF_UNIT_MEMBER_WARRIOR_V2", "0.14000000059604645", "\\N", "", "Assets/Units/Warrior/Warrior_V2.fxsxml", "CLOTH"},
		             {"ART_DEF_UNIT_MEMBER_WARRIOR", "0.14000000059604645", "\\N", "", "Assets/Units/Warrior/Warrior.fxsxml", "CLOTH"},
		             {"ART_DEF_UNIT_MEMBER_WARRIOR_V4", "0.14000000059604645", "\\N", "", "Assets/Units/Warrior/Warrior_V4.fxsxml", "CLOTH"},
		             {"ART_DEF_UNIT_MEMBER_TRIREME", "0.07000000029802322", "\\N", "Sea", "Assets/Units/Trireme/Trireme.fxsxml", "WOOD"}}),
		        &e);
		return true;
	};
}

// One run of the soak's shape. Variants (the waits the flushed Embark can meet):
//   'a' plain: 1001 out of view, embarked with no event, then one drain: its Embark (the flush), its attack on 2001, its
//       Visibility(true) (ResolveCombat's) and the damage;
//   'b' 0973's queue: positions exe; 1001 teleported while seen (0971's hold, no EXE position comes) and hidden behind it,
//       so its hide, its flushed Embark and the rest wait behind that hold until the combat gives them;
//   'c' the barrier queue: in the flush's drain a fight of 2001 on 1001 comes first, so 1001 is named by a fight (its view
//       frozen with the land row) before its Embark passes (a create is not a kind the fights' hold keeps);
//   'd' behind its open walk: positions exe; 1001's walk (kind 12) has no EXE arrival when the flush and the attack come;
//   'e' the reverse: 1001 starts embarked (galley figures) and disembarks out of view;
//   'f' 'b' reversed (the soak's Knight and Lancer form, 'figure 2 of 2').
// follow: -1 leaves the runner's switch at its default, 0 / 1 sets it (AnimRunner::setDrawnArtFollowsBound).
struct HeldEmbarkRun
{
	uint64_t refused = 0;      // unit-frames the module refused from the flush on (only 1001 can be refused here)
	int frames = 0;            // frames drawn from the flush to the fight's end line
	std::string end;           // the fight's end line (5117)
	std::string firstDrawn;    // at the first refused frame: the row drawn and the controller's bound row
	bool runner = false;
	bool precheck = false;
};

const cu::UnitInput* HeldEmbarkListed(const BuiltFrame& bf, int owner, int id)
{
	for(const cu::UnitInput& u : bf.copies[1].units)
		if(u.player == owner && u.id == id)
			return &u;
	return nullptr;
}

HeldEmbarkRun RunHeldEmbark(char variant, int follow)
{
	HeldEmbarkRun out;
	UnitsOptions o;
	const bool tele = variant == 'b' || variant == 'f', reverse = variant == 'e' || variant == 'f';
	o.positionsExe = tele || variant == 'd';
	Host h(TestEnvEmbark(), o);
	h.port.players = {Player(0, 3, 5, 0), Player(1, 3, 5, 0)};
	h.u->poll();
	h.probe->waitPrecheck();
	out.precheck = h.probe->precheckPassed();
	Target tg;
	c5r::heightfield::HeightGrid g = Grid();
	float cx = 0, cy = 0;
	cu::plotCentre(g, 2, 2, cx, cy);
	UnitsCamera cam = LookAt(cx, cy);
	auto draw = [&]() {
		tg.clear();
		h.u->drawScene(g_ctx, tg.rtv, tg.dsv, tg.w, tg.h, cam, &g);
		h.t += 1000.0 / 30.0;
		cam.frameId++;
	};
	const uint8_t vis = cu::kFlagVisible, emb0 = reverse ? cu::kFlagEmbarked : 0, emb1 = reverse ? 0 : cu::kFlagEmbarked;
	h.port.units = {Rec(0, 1001, 7, 22, 1, vis | emb0, 0, 100, 1), Rec(1, 2001, 7, 23, 4, vis, 0, 100, 2)};
	h.u->feed(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 22), Ev(2, SrvFeed::kUnitCreated, 1, 2001, 7, 0, 23)}));
	h.u->setDevice(g_dev);
	for(int k = 0; k < 3; ++k)
		draw();
	AnimRunner* runner = const_cast<AnimRunner*>(h.probe->animRunner());
	out.runner = runner != nullptr;
	if(runner && follow >= 0)
		runner->setDrawnArtFollowsBound(follow != 0);
	uint32_t seq = 3;
	if(tele)
	{
		// a teleport while seen: 0971's hold (no EXE position follows); the hide behind it waits in 0973's queue
		h.port.units[0].plot = 32;
		h.port.units[0].seq = seq;
		h.u->feed(BatchOf({Ev(seq, SrvFeed::kUnitTeleported, 0, 1001, 32, 0, 32)}));
		++seq;
		for(int k = 0; k < 3; ++k)
			draw();
	}
	if(variant == 'd')
	{
		// a walk 22 -> 32 whose EXE arrival never comes (the walk stays open)
		h.port.units[0].plot = 32;
		h.port.units[0].seq = seq;
		SrvFeed::Batch wb = BatchOf({});
		AddMove(wb, seq, 0, 1001, {22, 32});
		h.u->feed(wb);
		++seq;
		for(int k = 0; k < 3; ++k)
			draw();
	}
	// out of view: the hide
	h.port.units[0].flags = emb0;
	h.port.units[0].seq = seq;
	h.u->feed(BatchOf({Ev(seq, SrvFeed::kUnitVisibility, 0, 1001, 0, 0, h.port.units[0].plot)}));
	++seq;
	for(int k = 0; k < 5; ++k)
		draw();
	// the hidden embark (disembark for 'e'): the record changes, no event (HiddenEmbarks = 1 holds GameplayUnitEmbark back)
	h.port.units[0].flags = emb1;
	h.port.units[0].seq = seq++;
	h.u->feed(BatchOf({Ev(seq++, SrvFeed::kUnitShouldDimFlag, 1, 2001, 0, 0, 23)}));   // a frame of the table with no event of 1001
	for(int k = 0; k < 5; ++k)
		draw();
	const uint64_t refused0 = h.probe->core().counters().byStatus[(int)Status::kUnitRefused];
	// the flush's drain
	const uint16_t aiTurn = (uint16_t)((kFightFlags & ~(SrvFeed::kCombatAttackerAdvances | SrvFeed::kCombatActiveTurn)) |
	                                   SrvFeed::kCombatDefenderRetaliates);
	const int32_t plot1001 = h.port.units[0].plot;
	SrvFeed::Batch b = BatchOf({});
	if(variant == 'c')
	{
		AddCombat(b, seq++, 1, 2001, 0, 1001, aiTurn, 5100, 10, 0);   // 2001 attacks 1001 first (1001 still land in the EXE)
		b.events.push_back(Ev(seq++, SrvFeed::kUnitSetDamage, 0, 1001, 10, 0));
	}
	b.events.push_back(Ev(seq++, SrvFeed::kUnitEmbark, 0, 1001, emb1 ? 1 : 0, 0, plot1001));   // the flush
	const uint32_t fightSeq = seq;
	AddCombat(b, seq++, 0, 1001, 1, 2001, aiTurn, 5101, 10, variant == 'c' ? 50 : 40);
	b.events.push_back(Ev(seq++, SrvFeed::kUnitVisibility, 0, 1001, 1, FloatBits(0.5f), plot1001));
	b.events.push_back(Ev(seq++, SrvFeed::kUnitSetDamage, 1, 2001, variant == 'c' ? 50 : 40, 0));
	h.port.units = {Rec(0, 1001, 7, plot1001, 1, vis | emb1, 10, 100, seq - 1),   // the table at the drain's end
	                Rec(1, 2001, 7, 23, 4, vis, variant == 'c' ? 50 : 40, 100, seq - 1)};
	h.u->feed(b);
	const std::string needle = "fight end (5117): seq " + std::to_string(fightSeq) + " ";
	auto endLine = [&]() {
		for(const std::string& l : g_log)
			if(l.find(needle) != std::string::npos)
				return l;
		return std::string();
	};
	for(; out.frames < 30 * 30 && endLine().empty(); ++out.frames)
	{
		const uint64_t r0 = h.probe->core().counters().byStatus[(int)Status::kUnitRefused];
		draw();
		if(out.firstDrawn.empty() && h.probe->core().counters().byStatus[(int)Status::kUnitRefused] > r0)
		{
			const cu::UnitInput* d = HeldEmbarkListed(h.probe->lastBuilt(), 0, 1001);
			const cu::UnitInput* bound = runner ? runner->controller().unitInput(0, 1001) : nullptr;
			SrvFeed::UnitRecord rec;
			const bool haveRec = h.probe->core().record(0, 1001, rec);   // the core's drawn record (0973's drawnFlags when frozen)
			char line[500];
			snprintf(line, sizeof(line),
			         "frame %d: drawn row '%s' embarked %d, %zu figures; the controller's row '%s' embarked %d; the core's record "
			         "embarked %d (a drawn bit other than the core's comes from the fights' view)",
			         out.frames, d ? d->art_row.c_str() : "(not listed)", d ? ((d->flags & cu::kFlagEmbarked) ? 1 : 0) : -1,
			         d ? d->figures.size() : 0, bound ? bound->art_row.c_str() : "(not held)",
			         bound ? ((bound->flags & cu::kFlagEmbarked) ? 1 : 0) : -1, haveRec ? ((rec.flags & cu::kFlagEmbarked) ? 1 : 0) : -1);
			out.firstDrawn = line;
		}
	}
	for(int k = 0; k < 30; ++k)   // a second after the end: the walk back and the Embark's swap
		draw();
	out.end = endLine();
	out.refused = h.probe->core().counters().byStatus[(int)Status::kUnitRefused] - refused0;
	printf("heldembark_%c (follow %d): %d frames, %llu refused unit-frames; %s\n  %s\n", variant, follow, out.frames,
	       (unsigned long long)out.refused, out.firstDrawn.empty() ? "(no refusal)" : out.firstDrawn.c_str(), out.end.c_str());
	for(const std::string& l : g_log)
		if(l.find("UnitRefused") != std::string::npos || l.find("(5118)") != std::string::npos)
			printf("  log: %s\n", l.c_str());
	return out;
}

// (1), (2), (4): with the default (the drawn art follows the controller's bound art) no variant refuses a frame of 1001, its
// fight ends Natural, and the controller's swap of 1001's art is said once ('art swap (5118)'). The variants whose drawn row
// ran apart from the controller's figures on main (the teleport hold's, 'b' and 'f') say one follow line each.
bool HeldEmbarkCase(char variant, bool follows)
{
	const HeldEmbarkRun r = RunHeldEmbark(variant, -1);
	EXPECT(r.precheck && r.runner);
	EXPECT(r.refused == 0);
	EXPECT(r.end.find(" Natural ") != std::string::npos);
	const bool reverse = variant == 'e' || variant == 'f';
	const std::string swap = std::string("units: art swap (5118): unit 0/1001 UNIT_WARRIOR: ") +
	                         (reverse ? "ART_DEF_UNIT_GALLEY -> the land row (embarked 1 -> 0; the Embark's model swap, frame "
	                                  : "the land row -> ART_DEF_UNIT_GALLEY (embarked 0 -> 1; the Embark's model swap, frame ");
	EXPECT(LogCount(swap) == 1);
	EXPECT(LogCount("units: art swap (5118): ") == 1);
	const size_t f = LogCount("units: drawn art follows the controller (5118): unit 0/1001 UNIT_WARRIOR drawn with ");
	EXPECT(follows ? f == 1 : f == 0);
	if(follows)
		EXPECT(LogCount(reverse ? "drawn with the land row (embarked 0), the controller's figures' art; the scene had "
		                          "ART_DEF_UNIT_GALLEY (embarked 1)"
		                        : "drawn with ART_DEF_UNIT_GALLEY (embarked 1), the controller's figures' art; the scene had the land "
		                          "row (embarked 0)") == 1);
	EXPECT(LogCount("LOUD") == 0);
	return true;
}
bool CaseHeldEmbarkPlain() { return HeldEmbarkCase('a', false); }
bool CaseHeldEmbarkTeleportHold() { return HeldEmbarkCase('b', true); }
bool CaseHeldEmbarkBarrier() { return HeldEmbarkCase('c', false); }
bool CaseHeldEmbarkWalk() { return HeldEmbarkCase('d', false); }
bool CaseHeldEmbarkDisembark() { return HeldEmbarkCase('e', false); }
bool CaseHeldEmbarkDisembarkHold() { return HeldEmbarkCase('f', true); }

// The switch off (AnimRunner::setDrawnArtFollowsBound(false)): the rule before 5118, the soak's refusals for the whole fight
// (the land figures' clips asked of the galley row and the reverse), no follow line; the swap line stays (log only).
bool CaseHeldEmbarkOff()
{
	for(char v : {'b', 'f'})
	{
		g_log.clear();
		const HeldEmbarkRun r = RunHeldEmbark(v, 0);
		EXPECT(r.precheck && r.runner);
		EXPECT(r.refused > 0 && r.refused + 2 >= (uint64_t)r.frames);   // the whole fight (f: all but its first frame)
		EXPECT(LogCount("LOUD: units: UnitRefused: unit (0, 1001) UNIT_WARRIOR: ") == 1);
		EXPECT(LogCount("units: drawn art follows the controller (5118)") == 0);
		EXPECT(LogCount("units: art swap (5118): unit 0/1001 UNIT_WARRIOR: ") == 1);
	}
	return true;
}

