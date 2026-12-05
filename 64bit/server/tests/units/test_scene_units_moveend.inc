// test_scene_units_moveend.inc - ticket 5165 (epic 0042, W234): a plain move whose Arrive is dropped (fork #34's update:
// a unit running in place after a move with no fight; research/05-graphics-composition/unit-combat-server.md 18.82's last
// paragraph). Included by test_scene_units.cpp after test_scene_units_afterwalk.inc (it uses that file's AfterWalkRig).
// Feed level: UnitsCore + AnimFeed in mode exe as the EXE and the DLL send the records; the figures' last request is read
// through the controller's BasicBridge (Move 1400, Arrive 1000), the requests the controller writes on path 4.

// The last path-4 request BasicBridge gives unit `id` over the frames' events, 0 for none (a create, a place: the default
// state). Remove, Create and Place reset it (the controller replaces the unit: its figures restart in the default state).
struct LastRequest
{
	ca::BasicBridge bridge;
	int32_t value = 0;
	std::string kinds;   // every event of the unit, in order (the failure text shows them)
	void follow(const ca::TimelineFrame& f, int32_t id)
	{
		for(const ca::TimelineEvent& e : f.events)
		{
			if(e.id != id)
				continue;
			kinds += std::string(kinds.empty() ? "" : ",") + ca::eventKindName(e.kind);
			if(e.kind == ca::EventKind::Create || e.kind == ca::EventKind::Remove || e.kind == ca::EventKind::Place ||
			   e.kind == ca::EventKind::Reset || e.kind == ca::EventKind::Embark)
			{
				value = 0;
				continue;
			}
			std::vector<ca::Request> rq;
			cu::UnitInput u;
			if(bridge.requests(e, u, rq).ok())
				for(const ca::Request& r : rq)
					if(r.path == 4 && r.value != 0)
						value = r.value;
		}
	}
};

// (a) the arrival record comes for a held unit whose record has no facing 0-5 at that frame: the arrive must still end the
// move's run (the figures stand: 1000), the walk must close and the ops behind it must come back. Main drops it
// (droppedNotHeld): every figure stays on 1400 and the walk stays open.
bool CaseMoveEndArriveNoFacing()
{
	AfterWalkRig r(true, true);
	LastRequest lr;
	lr.follow(r.f, 1001);
	EXPECT(lr.kinds == "create");
	r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
	SrvFeed::Batch mw = MoveBatch(2, 0, 1001, 25, {Ev(3, SrvFeed::kUnitFortify, 0, 1001, 1)});
	EXPECT(r.step(&mw) == "move:1001");
	lr.follow(r.f, 1001);
	EXPECT(lr.value == 1400 && r.af.walkOpen(0, 1001) && r.af.afterWalkWaiting() == 1);
	SrvFeed::Batch p1 = BatchOf({Mark(4, 1, 1), Pos(5, 0, 1001, 150, 140, 2)});
	EXPECT(r.step(&p1).empty());
	// the record's facing leaves 0-5 before the arrival record is taken
	r.port.units[0] = Rec(0, 1001, 7, 25, -1, cu::kFlagVisible, 0, 100, 6);
	const uint64_t dropped = r.af.counters().droppedNotHeld;
	SrvFeed::Batch p2 = BatchOf({Ev(6, SrvFeed::kUnitShouldDimFlag, 0, 1001, 0), Mark(7, 2, 1), Pos(8, 0, 1001, 160, 140, 2, true)});
	const std::string atArrival = r.step(&p2);
	lr.follow(r.f, 1001);
	g_fail.clear();
	if(!(lr.value == 1000))
	{
		g_fail = "line " + std::to_string(__LINE__) + ": after the arrival frame the unit's last request is " + std::to_string(lr.value) +
		         " (events " + lr.kinds + "; droppedNotHeld +" + std::to_string(r.af.counters().droppedNotHeld - dropped) +
		         "; walk open " + (r.af.walkOpen(0, 1001) ? "yes" : "no") + "; waiting " + std::to_string(r.af.afterWalkWaiting()) + ")";
		return false;
	}
	// the stand is the arrive with the facing the unit was drawn with (the create's 4: no turn in this walk)
	EXPECT(atArrival == "arrive:1001" && r.f.events[0].a == 4);
	EXPECT(r.af.counters().droppedNotHeld == dropped && r.af.counters().arrivesNoFacing == 1);
	EXPECT(!r.af.walkOpen(0, 1001) && r.af.afterWalkWaiting() == 0);
	// the fortify the walk held comes first at the next close, as after any arrive (5065)
	EXPECT(r.step() == "fortify:1001");
	lr.follow(r.f, 1001);
	EXPECT(lr.kinds == "create,move,arrive,fortify" && lr.value == 1500);
	return true;
}

// (a') the switch off: the rule before 5165, byte for byte (dropped and counted, the figures on 1400, the walk left
// open and its fortify waiting behind it)
bool CaseMoveEndArriveNoFacingOff()
{
	AfterWalkRig r(true, true);
	EXPECT(r.af.moveEndStands());   // the default
	r.af.setMoveEndStands(false);
	LastRequest lr;
	lr.follow(r.f, 1001);
	r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
	SrvFeed::Batch mw = MoveBatch(2, 0, 1001, 25, {Ev(3, SrvFeed::kUnitFortify, 0, 1001, 1)});
	EXPECT(r.step(&mw) == "move:1001");
	lr.follow(r.f, 1001);
	SrvFeed::Batch p1 = BatchOf({Mark(4, 1, 1), Pos(5, 0, 1001, 150, 140, 2)});
	EXPECT(r.step(&p1).empty());
	r.port.units[0] = Rec(0, 1001, 7, 25, -1, cu::kFlagVisible, 0, 100, 6);
	const uint64_t dropped = r.af.counters().droppedNotHeld;
	SrvFeed::Batch p2 = BatchOf({Ev(6, SrvFeed::kUnitShouldDimFlag, 0, 1001, 0), Mark(7, 2, 1), Pos(8, 0, 1001, 160, 140, 2, true)});
	EXPECT(r.step(&p2).empty());
	for(int k = 0; k < 3; ++k)
		EXPECT(r.step().empty());
	lr.follow(r.f, 1001);
	EXPECT(lr.value == 1400 && lr.kinds == "create,move");
	EXPECT(r.af.counters().droppedNotHeld == dropped + 1 && r.af.counters().arrivesNoFacing == 0);
	EXPECT(r.af.walkOpen(0, 1001) && r.af.afterWalkWaiting() == 1);
	return true;
}

// (a'') no facing 0-5 left at all (the unit was created at facing 6, which the scene draws at the EXE's 1 rad, and the
// walk made no turn): the stand is `action idle` (1000, no facing), the walk closes
bool CaseMoveEndArriveNoFaceLeft()
{
	AfterWalkRig r(true, true);
	LastRequest lr;
	r.port.units[0] = Rec(0, 1001, 7, 23, 6, cu::kFlagVisible, 0, 100, 2);
	SrvFeed::Batch cr = BatchOf({Ev(2, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23)});
	EXPECT(r.step(&cr) == "remove:1001,create:1001");
	lr.follow(r.f, 1001);
	r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
	SrvFeed::Batch mw = MoveBatch(3, 0, 1001, 25);
	EXPECT(r.step(&mw) == "move:1001");
	lr.follow(r.f, 1001);
	EXPECT(lr.value == 1400);
	r.port.units[0] = Rec(0, 1001, 7, 25, -1, cu::kFlagVisible, 0, 100, 4);
	SrvFeed::Batch p2 = BatchOf({Ev(4, SrvFeed::kUnitShouldDimFlag, 0, 1001, 0), Mark(5, 1, 1), Pos(6, 0, 1001, 160, 140, 2, true)});
	EXPECT(r.step(&p2) == "action:1001" && r.f.events[0].action == ca::ActionKind::Idle);
	lr.follow(r.f, 1001);
	EXPECT(lr.value == 1000 && r.af.counters().arrivesNoFacing == 1 && !r.af.walkOpen(0, 1001));
	return true;
}

// (b) the arrival comes after the unit's record is gone (its removal in the same batch): nothing to stand, the removal
// takes the figures (main and the fix alike)
bool CaseMoveEndArriveGone()
{
	AfterWalkRig r(true, true);
	LastRequest lr;
	lr.follow(r.f, 1001);
	r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
	SrvFeed::Batch mw = MoveBatch(2, 0, 1001, 25);
	EXPECT(r.step(&mw) == "move:1001");
	lr.follow(r.f, 1001);
	r.port.units.clear();
	// the walk's arrive taken before the removal, in the same close (as F9's turn bound can end a walk just before the
	// unit leaves the table: positions_quiet_rule's 1002): no record at the close, so no stand, the removal follows
	r.af.arrive(0, 1001);
	const uint64_t dropped = r.af.counters().droppedNotHeld;
	SrvFeed::Batch rm = BatchOf({Ev(4, SrvFeed::kUnitDestroyed, 0, 1001)});
	EXPECT(r.step(&rm) == "remove:1001");
	lr.follow(r.f, 1001);
	EXPECT(lr.value == 0 && !r.af.walkOpen(0, 1001));
	EXPECT(r.af.counters().droppedNotHeld == dropped + 1 && r.af.counters().arrivesNoFacing == 0);
	EXPECT(r.step().empty());
	return true;
}

// (c) the plain walk: its arrival record ends the run with the arrive (1000); the reference the fix must equal
bool CaseMoveEndArrive()
{
	AfterWalkRig r(true, true);
	LastRequest lr;
	lr.follow(r.f, 1001);
	r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
	SrvFeed::Batch mw = MoveBatch(2, 0, 1001, 25);
	EXPECT(r.step(&mw) == "move:1001");
	lr.follow(r.f, 1001);
	SrvFeed::Batch p2 = BatchOf({Mark(4, 1, 1), Pos(5, 0, 1001, 160, 140, 2, true)});
	EXPECT(r.step(&p2) == "arrive:1001" && r.f.events[0].a == 1);
	lr.follow(r.f, 1001);
	EXPECT(lr.value == 1000 && lr.kinds == "create,move,arrive" && !r.af.walkOpen(0, 1001));
	return true;
}

// ---- ticket 5176 (fork #34; research unit-combat-server.md 18.89): in mode exe the move (1400) waits for the walk's first
// EXE position. The EXE's unit stands at its plot until the EXE plays the walk's queue-B record; on main the figures got
// the move at the kind 12 and ran on the spot until then (0974's R0: 11 of 1,144 AI walks waited over 120 drawn frames).
// The held move is given at the first position (or before a fight that names the unit); every other end of the walk
// before a position (the arrival or F9's ends, a place, a removal, a creation, a load) drops it, and that end comes as on
// main. Feed level, the 5065 rig; the switch is AnimFeed::setMoveWaitsFirstPos (default on, off: main).

// the frame's kinds against the expected text, with both in the failure
#define MH_KINDS(got, want)                                                                                                \
	do                                                                                                                     \
	{                                                                                                                      \
		const std::string got_ = (got);                                                                                    \
		if(got_ != (want))                                                                                                 \
		{                                                                                                                  \
			g_fail = "line " + std::to_string(__LINE__) + ": kinds '" + got_ + "', expected '" + std::string(want) + "'";  \
			return false;                                                                                                  \
		}                                                                                                                  \
	} while(0)

// (1) the failing-first case: a walk with no EXE position for 130 drawn frames (its game turn known: 0974's turn bound,
// no frame bound) gives no move; the figures keep the create's default state; the first position gives the move main
// gives (facing 1, path 2) in that close; the arrival gives the arrive
bool CaseMoveHeldFirstPos()
{
	AfterWalkRig r(true, true);
	r.af.setMoveWaitsFirstPos(true);   // the default (the rig turns it off for the older cases)
	LastRequest lr;
	lr.follow(r.f, 1001);
	r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
	SrvFeed::Batch mw = MoveBatch(2, 0, 1001, 25);
	MH_KINDS(r.step(&mw), "");
	EXPECT(r.af.walkOpen(0, 1001) && r.core.walking(0, 1001) && !r.core.walkHasPos(0, 1001));
	for(int k = 0; k < 130; ++k)
		MH_KINDS(r.step(), "");
	lr.follow(r.f, 1001);
	EXPECT(lr.value == 0 && lr.kinds == "create" && r.core.walking(0, 1001) && r.af.walkOpen(0, 1001));
	EXPECT(r.af.counters().movesHeld == 1 && r.af.movesWaiting() == 1 && r.af.counters().movesGiven == 0);
	SrvFeed::Batch p1 = BatchOf({Mark(4, 1, 1), Pos(5, 0, 1001, 150, 140, 2)});
	MH_KINDS(r.step(&p1), "move:1001");
	EXPECT(r.f.events[0].a == 1 && r.f.events[0].b == 2 && r.core.walkHasPos(0, 1001));
	EXPECT(r.af.counters().movesGiven == 1 && r.af.movesWaiting() == 0 && r.af.counters().movesDropped == 0);
	lr.follow(r.f, 1001);
	EXPECT(lr.value == 1400);
	SrvFeed::Batch p2 = BatchOf({Mark(6, 2, 1), Pos(7, 0, 1001, 160, 140, 2, true)});
	MH_KINDS(r.step(&p2), "arrive:1001");
	EXPECT(r.f.events[0].a == 1);
	lr.follow(r.f, 1001);
	EXPECT(lr.value == 1000 && lr.kinds == "create,move,arrive" && !r.af.walkOpen(0, 1001) && !r.core.walkHasPos(0, 1001));
	return true;
}

// (2) 0974's turn bound ends a walk the EXE never showed (a unit event of turn 3 after the kind 12 of turn 1): the held
// move is dropped, the arrive comes in that close as on main (no move in this frame to carry it behind)
bool CaseMoveHeldTurnBound()
{
	AfterWalkRig r(true, true);
	r.af.setMoveWaitsFirstPos(true);   // the default (the rig turns it off for the older cases)
	LastRequest lr;
	lr.follow(r.f, 1001);
	r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
	SrvFeed::Batch mw = MoveBatch(2, 0, 1001, 25);
	MH_KINDS(r.step(&mw), "");
	for(int k = 0; k < 5; ++k)
		MH_KINDS(r.step(), "");
	SrvFeed::Event late = Ev(3, SrvFeed::kUnitShouldDimFlag, 0, 1001, 0);
	late.turn = 3;
	SrvFeed::Batch tb = BatchOf({late});
	MH_KINDS(r.step(&tb), "arrive:1001");
	EXPECT(r.f.events[0].a == 1 && !r.core.walking(0, 1001) && !r.af.walkOpen(0, 1001));
	lr.follow(r.f, 1001);
	EXPECT(lr.value == 1000 && lr.kinds == "create,arrive");
	EXPECT(r.af.counters().movesHeld == 1 && r.af.counters().movesDropped == 1 && r.af.movesWaiting() == 0);
	MH_KINDS(r.step(), "");
	return true;
}

// (3) a place, a removal, a creation or a load while the move waits: the move is dropped, the end comes as on main
bool CaseMoveHeldEnds()
{
	for(int v = 0; v < 4; ++v)
	{
		AfterWalkRig r(true, true);
		r.af.setMoveWaitsFirstPos(true);   // the default (the rig turns it off for the older cases)
		LastRequest lr;
		lr.follow(r.f, 1001);
		r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
		SrvFeed::Batch mw = MoveBatch(2, 0, 1001, 25);
		MH_KINDS(r.step(&mw), "");
		MH_KINDS(r.step(), "");
		SrvFeed::Batch end;
		std::string want;
		if(v == 0)
		{
			r.port.units[0] = Rec(0, 1001, 7, 26, 1, cu::kFlagVisible, 0, 100, 4);
			end = BatchOf({Ev(3, SrvFeed::kUnitTeleported, 0, 1001, 26)});
			want = "place:1001";
		}
		else if(v == 1)
		{
			r.port.units.clear();
			end = BatchOf({Ev(3, SrvFeed::kUnitDestroyed, 0, 1001)});
			want = "remove:1001";
		}
		else if(v == 2)
		{
			r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 4);
			end = BatchOf({Ev(3, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 25)});
			want = "remove:1001,create:1001";
		}
		else
		{
			r.port.units.clear();
			end = BatchOf({Ev(3, SrvFeed::kLoadBegin, 1, 0)});
			want = "remove:1001";
		}
		MH_KINDS(r.step(&end), want);
		lr.follow(r.f, 1001);
		EXPECT(!r.af.walkOpen(0, 1001) && !r.core.walking(0, 1001));
		for(int k = 0; k < 3; ++k)
			MH_KINDS(r.step(), "");
		EXPECT(lr.kinds == "create," + want.substr(0, want.find(':')) + (v == 2 ? ",create" : ""));   // no move at all
		EXPECT(r.af.counters().movesHeld == 1 && r.af.counters().movesDropped == 1 && r.af.movesWaiting() == 0);
	}
	return true;
}

// (4) 5065's fortify behind the walk still waits for the walk's end: the move at the first position, the arrive at the
// arrival, the fortify at the next close
bool CaseMoveHeldFortify()
{
	AfterWalkRig r(true, true);
	r.af.setMoveWaitsFirstPos(true);   // the default (the rig turns it off for the older cases)
	LastRequest lr;
	lr.follow(r.f, 1001);
	r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
	SrvFeed::Batch mw = MoveBatch(2, 0, 1001, 25, {Ev(3, SrvFeed::kUnitFortify, 0, 1001, 1)});
	MH_KINDS(r.step(&mw), "");
	EXPECT(r.af.walkOpen(0, 1001) && r.af.afterWalkWaiting() == 1);
	MH_KINDS(r.step(), "");
	SrvFeed::Batch p1 = BatchOf({Mark(4, 1, 1), Pos(5, 0, 1001, 150, 140, 2)});
	MH_KINDS(r.step(&p1), "move:1001");
	lr.follow(r.f, 1001);
	EXPECT(r.af.afterWalkWaiting() == 1 && lr.value == 1400);
	SrvFeed::Batch p2 = BatchOf({Mark(6, 2, 1), Pos(7, 0, 1001, 160, 140, 2, true)});
	MH_KINDS(r.step(&p2), "arrive:1001");
	lr.follow(r.f, 1001);
	MH_KINDS(r.step(), "fortify:1001");
	lr.follow(r.f, 1001);
	EXPECT(lr.kinds == "create,move,arrive,fortify" && lr.value == 1500);
	return true;
}

// (6) a second kind 12 before the first position: both moves wait and come at the first position, in feed order
bool CaseMoveHeldTwoMoves()
{
	AfterWalkRig r(true, true);
	r.af.setMoveWaitsFirstPos(true);   // the default (the rig turns it off for the older cases)
	r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
	SrvFeed::Batch m1 = MoveBatch(2, 0, 1001, 25);
	MH_KINDS(r.step(&m1), "");
	r.port.units[0] = Rec(0, 1001, 7, 27, 2, cu::kFlagVisible, 0, 100, 4);
	SrvFeed::Batch m2 = MoveBatch(3, 0, 1001, 27);
	MH_KINDS(r.step(&m2), "");
	SrvFeed::Batch p1 = BatchOf({Mark(4, 1, 1), Pos(5, 0, 1001, 150, 140, 2)});
	MH_KINDS(r.step(&p1), "move:1001,move:1001");
	EXPECT(r.f.events[0].a == 1 && r.f.events[1].a == 2);   // each with the facing main gave it at its own kind 12
	return true;
}

// (9) mode own has no EXE positions: unchanged (the move and the arrive at once)
bool CaseMoveHeldModeOwn()
{
	AfterWalkRig r(false, true);
	r.af.setMoveWaitsFirstPos(true);   // the default (the rig turns it off for the older cases)
	r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
	SrvFeed::Batch mw = MoveBatch(2, 0, 1001, 25);
	MH_KINDS(r.step(&mw), "move:1001,arrive:1001");
	EXPECT(r.af.counters().movesHeld == 0);
	return true;
}

// (8) the switch off: main's rule byte for byte (the move at its kind 12: the figures run on the spot until the walk);
// a new feed has it on (the default)
bool CaseMoveHeldOff()
{
	EXPECT(AnimFeed().moveWaitsFirstPos());
	AfterWalkRig r(true, true);
	r.af.setMoveWaitsFirstPos(false);
	LastRequest lr;
	lr.follow(r.f, 1001);
	r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
	SrvFeed::Batch mw = MoveBatch(2, 0, 1001, 25);
	MH_KINDS(r.step(&mw), "move:1001");
	lr.follow(r.f, 1001);
	for(int k = 0; k < 130; ++k)
		MH_KINDS(r.step(), "");
	EXPECT(lr.value == 1400 && r.af.walkOpen(0, 1001));
	SrvFeed::Batch p1 = BatchOf({Mark(4, 1, 1), Pos(5, 0, 1001, 150, 140, 2)});
	MH_KINDS(r.step(&p1), "");
	SrvFeed::Batch p2 = BatchOf({Mark(6, 2, 1), Pos(7, 0, 1001, 160, 140, 2, true)});
	MH_KINDS(r.step(&p2), "arrive:1001");
	lr.follow(r.f, 1001);
	EXPECT(lr.value == 1000 && lr.kinds == "create,move,arrive");
	const AnimCounters& c = r.af.counters();
	EXPECT(c.movesHeld == 0 && c.movesGiven == 0 && c.movesByFight == 0 && c.movesDropped == 0 && r.af.movesWaiting() == 0);
	return true;
}

// (7) 5171's embark behind the walk: the kind 21 in the walk's batch waits in the core for the walk's arrival on its plot
// (no grid here: no reach test), the move for the walk's first position. Every close of the switch-on arm equals the
// switch-off arm's (main's) except that the move comes at the first position instead of the kind 12.
bool CaseMoveHeldEmbark()
{
	std::vector<std::string> arms[2];
	for(int on = 0; on < 2; ++on)
	{
		AfterWalkRig r(true, true);
		r.af.setMoveWaitsFirstPos(on != 0);
		EXPECT(r.core.holdWalkEmbarks());
		r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible | cu::kFlagEmbarked, 0, 100, 3);
		SrvFeed::Batch mw = MoveBatch(2, 0, 1001, 25, {Ev(3, SrvFeed::kUnitEmbark, 0, 1001, 1, 0, 25)});
		arms[on].push_back(r.step(&mw));
		EXPECT(r.core.walkEmbarkUnits() == 1);
		arms[on].push_back(r.step());
		SrvFeed::Batch p1 = BatchOf({Mark(4, 1, 1), Pos(5, 0, 1001, 150, 140, 2)});
		arms[on].push_back(r.step(&p1));
		SrvFeed::Batch p2 = BatchOf({Mark(6, 2, 1), Pos(7, 0, 1001, 160, 140, 2, true)});
		arms[on].push_back(r.step(&p2));
		for(int k = 0; k < 3; ++k)
			arms[on].push_back(r.step());
		EXPECT(r.core.walkEmbarkUnits() == 0 && !r.af.walkOpen(0, 1001) && r.af.movesWaiting() == 0);
	}
	std::string off, on;
	for(size_t k = 0; k < arms[0].size(); ++k)
	{
		off += arms[0][k] + ";";
		on += arms[1][k] + ";";
	}
	// main: the move at the kind 12's close (0); with the fix it comes with the first position (close 2)
	EXPECT(arms[0][0] == "move:1001" && arms[1][0].empty());
	EXPECT(arms[1][2] == (arms[0][2].empty() ? std::string("move:1001") : "move:1001," + arms[0][2]));
	g_fail.clear();
	for(size_t k = 3; k < arms[0].size(); ++k)
		if(arms[0][k] != arms[1][k])
		{
			g_fail = "line " + std::to_string(__LINE__) + ": close " + std::to_string(k) + " differs: off '" + off + "' on '" + on + "'";
			return false;
		}
	EXPECT(arms[0][1] == arms[1][1]);
	return true;
}

// (6b) a later event of the unit that no hold keeps gives the kept move first (the controller sees main's order): a
// damage two closes after the kind 12; and with 5065 off, the work posted with the move (main: move, then work)
bool CaseMoveHeldOrder()
{
	{
		AfterWalkRig r(true, true);
		r.af.setMoveWaitsFirstPos(true);   // the default (the rig turns it off for the older cases)
		r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
		SrvFeed::Batch mw = MoveBatch(2, 0, 1001, 25);
		MH_KINDS(r.step(&mw), "");
		MH_KINDS(r.step(), "");
		SrvFeed::Batch dm = BatchOf({Ev(3, SrvFeed::kUnitSetDamage, 0, 1001, 20, 0)});
		MH_KINDS(r.step(&dm), "move:1001,damage:1001");
		EXPECT(r.af.counters().movesByOrder == 1 && r.af.movesWaiting() == 0 && r.af.walkOpen(0, 1001));
		SrvFeed::Batch p2 = BatchOf({Mark(6, 2, 1), Pos(7, 0, 1001, 160, 140, 2, true)});
		MH_KINDS(r.step(&p2), "arrive:1001");
	}
	{
		AfterWalkRig r(true, false);   // 5065 off: the work is not held behind the walk
		r.af.setMoveWaitsFirstPos(true);
		r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
		SrvFeed::Batch mw = MoveBatch(2, 0, 1001, 25, {Ev(3, SrvFeed::kUnitWork, 0, 1001, 0)});
		MH_KINDS(r.step(&mw), "move:1001,action:1001");
		EXPECT(r.af.counters().movesHeld == 1 && r.af.counters().movesByOrder == 1);
	}
	return true;
}

// (1b) the drawn facing while the move waits (WalkRig: the frame as AnimRunner::apply makes it, WalkFacings::holdWalks):
// the unit keeps the facing it had (east, 1), not the record's end facing (north-east, 0), as the EXE's unit stands until
// its walk; the arrival gives the record's facing back. Without the hold of the facing it would face 0 at once.
bool CaseMoveHeldFacing()
{
	WalkRig r(1, true, true);
	EXPECT(Kinds(r.f) == "create:1001" && r.drawn() == 1 && r.af.moveWaitsFirstPos());
	r.move(25, 0);
	MH_KINDS(Kinds(r.f), "");
	EXPECT(r.drawn() == 1 && r.wf.walking() == 1 && r.af.movesWaiting() == 1);
	for(int k = 0; k < 10; ++k)
		r.step();
	EXPECT(r.drawn() == 1 && r.wf.walking() == 1);
	r.pos(100, 100);   // the first position: the move, the facing still 1
	MH_KINDS(Kinds(r.f), "move:1001");
	EXPECT(r.drawn() == 1 && r.wf.walking() == 1 && r.af.movesWaiting() == 0);
	r.pos(110, 100);
	r.pos(110, 100, true);   // the arrival
	MH_KINDS(Kinds(r.f), "arrive:1001");
	EXPECT(r.drawn() == 0 && r.wf.walking() == 0);
	// a walk dropped by a teleport: the place's facing, not walking
	r.move(26, 2);
	EXPECT(Kinds(r.f).empty() && r.drawn() == 0 && r.wf.walking() == 1);
	r.teleport(27);
	MH_KINDS(Kinds(r.f), "place:1001");
	EXPECT(r.drawn() == 2 && r.wf.walking() == 0 && r.af.counters().movesDropped == 1);
	return true;
}

// (5) a fight names a unit whose move waits (2001 has walked with no EXE position yet when 1001 attacks it): the move is
// given before the fight takes the figures, in the combat's close (main gave it at the kind 12, then the fight)
bool CaseMoveHeldFight()
{
	MergeRig r;
	r.af.setMoveWaitsFirstPos(true);   // the default (the rig turns it off for the older cases)
	r.port.units[1] = Rec(1, 2001, 7, 25, 4, cu::kFlagVisible, 0, 100, r.seq);
	SrvFeed::Batch m = BatchOf({});
	AddMove(m, r.seq++, 1, 2001, {25});
	r.step(&m);
	MH_KINDS(Kinds(r.f), "");
	EXPECT(r.af.movesWaiting() == 1 && r.af.walkOpen(1, 2001));
	r.step();
	MH_KINDS(Kinds(r.f), "");
	r.port.units[1] = Rec(1, 2001, 7, 25, 4, cu::kFlagVisible, 30, 100, r.seq + 1);
	SrvFeed::Batch c = BatchOf({});
	const uint32_t cs = r.seq;
	r.fp.length[cs] = 2;
	AddCombat(c, cs, 0, 1001, 1, 2001, kFightFlags & ~SrvFeed::kCombatAttackerAdvances, 950 + cs, 0, 30);
	c.events.push_back(Ev(r.seq + 1, SrvFeed::kUnitSetDamage, 1, 2001, 30, 0));
	r.seq += 2;
	r.step(&c);
	const std::string k = Kinds(r.f);
	g_fail.clear();
	if(k.rfind("move:2001", 0) != 0)
	{
		g_fail = "line " + std::to_string(__LINE__) + ": the combat's close gave '" + k + "', expected the kept move first";
		return false;
	}
	EXPECT(r.af.counters().movesHeld == 1 && r.af.counters().movesByFight == 1 && r.af.movesWaiting() == 0);
	EXPECT(r.af.hold().named(1, 2001));
	return true;
}
