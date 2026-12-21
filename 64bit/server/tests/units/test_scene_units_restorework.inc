// test_scene_units_restorework.inc - ticket 5461 F1 (research/05-graphics-composition/civilian-work-pose.md 1.1, 3): a
// worker mid-build keeps its work over a load. The DLL's CvUnit::setupGraphical posts, for each unit at a load, Created,
// the dim flag, Fortify(IsFortified()), the damage and Work(getBuildType()) when the unit works; a multi-turn build gets
// no other work event later. AnimFeed takes nothing before the controller starts (the first drawn units frame, after the
// load), and the start created every unit in its default state: before 5461 the worker stood idle until its next order
// (live on VP 5.5.1 with 0.1b8, 2026-12-10; stock works at once). Included by test_scene_units.cpp after
// test_scene_units_routework.inc (it uses AfterWalkRig's parts, WorkerEnv, LowerClips, FramesWith and IsWork).
// Written 2026-12-10 for this repository (GPL-3.0-or-later).

// The feed before the controller's start (a load's setup), then the start and its first close: the frame's kinds.
struct StartRig
{
	FakePort port;
	UnitsCore core;
	AnimFeed af;
	BuiltFrame bf;
	ca::TimelineFrame f;
	std::vector<cu::PlayerInput> pl;
	int64_t fr = 20;
	double t = 1000;
	StartRig() : core(port, Log)
	{
		port.units = {Rec(0, 1001, 7, 23, 4, cu::kFlagVisible, 0, 100, 1)};
		port.players = {Player(0, 3, 5, 0)};
		core.setDatabase(TestLookups(), nullptr);
		core.setPositionsExe(true);
		core.setAnimFeed(&af);
	}
	// the batch before the start, then the start and one close
	std::string start(const SrvFeed::Batch& before)
	{
		core.onBatch(before, t);
		core.build(nullptr, nullptr, t, bf, fr);
		af.start();
		af.close(core, t, fr, f, pl);
		return Kinds(f);
	}
	std::string step(const SrvFeed::Batch* b = nullptr)
	{
		t += 33;
		fr++;
		if(b)
			core.onBatch(*b, t);
		core.build(nullptr, nullptr, t, bf, fr);
		af.close(core, t, fr, f, pl);
		return Kinds(f);
	}
};

bool CaseRestoreWorkFeed()
{
	// the load's setup as setupGraphical posts it: Created, Fortify(0), Work(3): the start gives the work after the create
	{
		StartRig r;
		const std::string k = r.start(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23), Ev(2, SrvFeed::kUnitFortify, 0, 1001, 0),
		                                       Ev(3, SrvFeed::kUnitWork, 0, 1001, 3)}));
		EXPECT(k == "create:1001,action:1001");   // failed before 5461: "create:1001"
		EXPECT(IsWork(r.f.events[1], false) && r.f.events[1].argument == "BUILD_UNKNOWN_INDEX_3");
		EXPECT(r.af.counters().workRestored == 1);
		EXPECT(r.step().empty());   // given once
	}
	// the work stopped (-1) before the start: nothing to restore
	{
		StartRig r;
		EXPECT(r.start(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23), Ev(2, SrvFeed::kUnitWork, 0, 1001, 3),
		                        Ev(3, SrvFeed::kUnitWork, 0, 1001, -1)})) == "create:1001");
		EXPECT(r.af.counters().workRestored == 0);
	}
	// fortified after the work (a sleep order): nothing to restore
	{
		StartRig r;
		EXPECT(r.start(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23), Ev(2, SrvFeed::kUnitWork, 0, 1001, 3),
		                        Ev(3, SrvFeed::kUnitFortify, 0, 1001, 1)})) == "create:1001");
		EXPECT(r.af.counters().workRestored == 0);
	}
	// a load clears what an earlier game kept; the new setup has no work for the unit
	{
		StartRig r;
		EXPECT(r.start(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23), Ev(2, SrvFeed::kUnitWork, 0, 1001, 3),
		                        Ev(3, SrvFeed::kLoadBegin, 2, 0), Ev(4, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23)})) == "create:1001");
		EXPECT(r.af.counters().workRestored == 0);
	}
	// a creation after the work (the unit made again, e.g. an era change's re-creation, whose own setup follows): the
	// earlier build is not kept
	{
		StartRig r;
		EXPECT(r.start(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23), Ev(2, SrvFeed::kUnitWork, 0, 1001, 3),
		                        Ev(3, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23)})) == "create:1001");
		EXPECT(r.af.counters().workRestored == 0);
	}
	// after the start, a creation and its work in one batch (a unit made during play) give the work once, as before 5461
	{
		StartRig r;
		EXPECT(r.start(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23)})) == "create:1001");
		r.port.units.push_back(Rec(0, 1002, 7, 24, 4, cu::kFlagVisible, 0, 100, 3));
		SrvFeed::Batch b = BatchOf({Ev(2, SrvFeed::kUnitCreated, 0, 1002, 7, 0, 24), Ev(3, SrvFeed::kUnitWork, 0, 1002, 3)});
		EXPECT(r.step(&b) == "create:1002,action:1002");
		EXPECT(r.af.counters().workRestored == 0);
	}
	// after the start: a work for a unit the controller does not hold is dropped (droppedNotHeld); the overflow's resync
	// creates it from the table, and then gives its kept work
	{
		StartRig r;
		EXPECT(r.start(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 23)})) == "create:1001");
		const uint64_t dropped = r.af.counters().droppedNotHeld;
		r.port.units.push_back(Rec(0, 1003, 7, 25, 4, cu::kFlagVisible, 0, 100, 4));
		SrvFeed::Batch b = BatchOf({Ev(4, SrvFeed::kUnitWork, 0, 1003, 5), Ev(5, SrvFeed::kOverflow, 3, 0)});
		b.events[1].a[0] = 3;
		const std::string k = r.step(&b);
		EXPECT(k == "create:1003,action:1003");
		EXPECT(r.af.counters().droppedNotHeld == dropped + 1 && r.af.counters().resyncs == 1);
		EXPECT(r.af.counters().workRestored == 1 && r.f.events[1].argument == "BUILD_UNKNOWN_INDEX_5");
	}
	return true;
}

// The product's path (SceneUnits, AnimRunner, the install's worker machine): the load's setup (Created and Work(0) =
// BUILD_ROAD, the shovel) fed before the first drawn frame, as at a load; per frame the clips of the worker's figures.
// liveOrder (5461's live check, 2026-12-11, civilian-work-pose.md 5): the setup is fed BEFORE the host sees the load's
// database, as live: the render thread drained the load's kLoadBegin and setup at 44.94 s, its poll found the database
// copy of the load (generation 1) at 45.04 s, and UnitsHost::startDatabase made a new AnimFeed (47.59 s) after the setup
// was taken. Otherwise the setup comes after the pre-check (the order of F1's first host case).
bool RunRestoreWork(bool work, bool stop, std::vector<std::string>& clips, uint64_t& restored, uint64_t& animFailed,
                    bool liveOrder = false)
{
	UnitsOptions o;
	o.positionsExe = true;
	Host h(WorkerEnv(), o);
	h.port.units = {Rec(0, 1001, 10, 2 * 10 + 2, 1, cu::kFlagVisible, 0, 100, 1)};
	const uint32_t s0 = liveOrder ? 1 : 0;   // live order: the load's clear first (seq 1), then its setup
	std::vector<SrvFeed::Event> setup = {Ev(s0 + 1, SrvFeed::kUnitCreated, 0, 1001, 10, 0, 22), Ev(s0 + 2, SrvFeed::kUnitFortify, 0, 1001, 0)};
	if(liveOrder)
		setup.insert(setup.begin(), Ev(1, SrvFeed::kLoadBegin, 1, 0));
	if(work)
		setup.push_back(Ev(s0 + 3, SrvFeed::kUnitWork, 0, 1001, 0));
	if(stop)
		setup.push_back(Ev(s0 + 4, SrvFeed::kUnitWork, 0, 1001, -1));
	if(liveOrder)
		h.u->feed(BatchOf(setup));   // taken before the host knows the load's database
	h.u->poll();
	h.probe->waitPrecheck();
	EXPECT(h.probe->precheckPassed());
	if(!liveOrder)
		h.u->feed(BatchOf(setup));
	h.u->setDevice(g_dev);
	Target t;
	const c5r::heightfield::HeightGrid g = Grid();
	float x0 = 0, y0 = 0;
	EXPECT(cu::plotCentre(g, 2, 2, x0, y0).ok());
	UnitsCamera cam = LookAt(x0, y0);
	for(int k = 0; k < 75; ++k)   // 2.5 s from the first drawn frame (the controller's start)
	{
		h.t += 33;
		cam.frameId++;
		t.clear();
		h.u->drawScene(g_ctx, t.rtv, t.dsv, t.w, t.h, cam, &g);
		const BuiltFrame& bf = h.probe->lastBuilt();
		clips.push_back(bf.copies[1].units.size() == 1 ? LowerClips(bf.copies[1].units[0]) : std::string("-"));
	}
	char line[8192];
	h.u->totalsLine(line, sizeof(line));
	const char* wr = strstr(line, " work_restored=");
	restored = wr ? strtoull(wr + 15, nullptr, 10) : 0;
	animFailed = h.probe->core().counters().byStatus[(int)Status::kAnimFailed];
	return true;
}

bool CaseRestoreWorkHost()
{
	std::vector<std::string> on, stopped, none;
	uint64_t rOn = 0, rStop = 0, rNone = 0, fOn = 0, fStop = 0, fNone = 0;
	EXPECT(RunRestoreWork(true, false, on, rOn, fOn));
	EXPECT(RunRestoreWork(true, true, stopped, rStop, fStop));
	EXPECT(RunRestoreWork(false, false, none, rNone, fNone));
	printf("restorework_host: work kept: shovel %zu of %zu, last '%s', restored %llu | stopped: %zu, last '%s' | none: %zu, last '%s'\n",
	       FramesWith(on, "shovel"), on.size(), on.back().c_str(), (unsigned long long)rOn, FramesWith(stopped, "shovel"),
	       stopped.back().c_str(), FramesWith(none, "shovel"), none.back().c_str());
	// the load's work kept (5461): the worker digs from the controller's start, as stock's does after a load
	EXPECT(fOn == 0 && rOn == 1 && on.back().find("shovel") != std::string::npos);   // failed before 5461: idle
	// the work stopped before the start, or none: idle, nothing restored
	EXPECT(fStop == 0 && rStop == 0 && FramesWith(stopped, "shovel") == 0);
	EXPECT(fNone == 0 && rNone == 0 && FramesWith(none, "shovel") == 0);
	return true;
}

// 5461's live order (civilian-work-pose.md 5): the load's setup taken before the host sees the load's database, whose
// pre-check then makes a new AnimFeed. The kept work must survive that new feed.
bool CaseRestoreWorkHostLiveOrder()
{
	std::vector<std::string> on, stopped, none;
	uint64_t rOn = 0, rStop = 0, rNone = 0, fOn = 0, fStop = 0, fNone = 0;
	EXPECT(RunRestoreWork(true, false, on, rOn, fOn, true));
	EXPECT(RunRestoreWork(true, true, stopped, rStop, fStop, true));
	EXPECT(RunRestoreWork(false, false, none, rNone, fNone, true));
	printf("restorework_host_live_order: work kept: shovel %zu of %zu, last '%s', restored %llu | stopped: %zu, last '%s' | none: "
	       "%zu, last '%s'\n",
	       FramesWith(on, "shovel"), on.size(), on.back().c_str(), (unsigned long long)rOn, FramesWith(stopped, "shovel"),
	       stopped.back().c_str(), FramesWith(none, "shovel"), none.back().c_str());
	EXPECT(fOn == 0 && rOn == 1 && on.back().find("shovel") != std::string::npos);   // failed with F1 alone: idle, restored 0
	EXPECT(fStop == 0 && rStop == 0 && FramesWith(stopped, "shovel") == 0);
	EXPECT(fNone == 0 && rNone == 0 && FramesWith(none, "shovel") == 0);
	return true;
}
