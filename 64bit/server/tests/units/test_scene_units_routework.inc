// test_scene_units_routework.inc - ticket 5222 (fork #51): a worker on Route To keeps its work over the route's moves
// (research/05-graphics-composition/unit-controller.md 21). Included by test_scene_units.cpp after
// test_scene_units_afterwalk.inc (it uses AfterWalkRig, WorkerEnv, LowerClips and FramesWith). The DLL posts the route's
// work once, at the mission's start (kind 18, build 0), before the first kind 12; every later plot is a kind 12 only, and
// the last step posts the stop (kind 18, -1) before its kind 12. The feed marks a kind 12 whose unit's head mission is
// the route (SrvFeed::kEventHeadRoute); before 5222 the server's worker stood idle after the first arrive (the arrive asks
// 1000) while the EXE's own worker dug (the shovel's dust).

// One batch as the DLL sends a route step: the work (when `work` is not kNoWork: a build index, or -1 for the stop) and
// then the kind 12 to plot `to`, marked as the route's when `route`.
constexpr int kNoWork = -2;
SrvFeed::Batch RouteBatch(uint32_t seq, int to, int work, bool route)
{
	SrvFeed::Batch b = MoveBatch(seq + 1, 0, 1001, to);
	if(route)
		b.events[0].flags |= SrvFeed::kEventHeadRoute;
	if(work != kNoWork)
		b.events.insert(b.events.begin(), Ev(seq, SrvFeed::kUnitWork, 0, 1001, work));
	return b;
}

// The EXE's positions to the next plot and its arrival (two frames); returns the arrival frame's kinds.
std::string RouteArrive(AfterWalkRig& r, uint32_t& seq, int& exeFrame, float x)
{
	SrvFeed::Batch p1 = BatchOf({Mark(seq, exeFrame, 1), Pos(seq + 1, 0, 1001, x - 5, 140, 2)});
	seq += 2;
	exeFrame++;
	r.step(&p1);
	SrvFeed::Batch p2 = BatchOf({Mark(seq, exeFrame, 1), Pos(seq + 1, 0, 1001, x, 140, 2, true)});
	seq += 2;
	exeFrame++;
	return r.step(&p2);
}

bool IsWork(const ca::TimelineEvent& e, bool stop)
{
	return e.kind == ca::EventKind::Action && e.action == ca::ActionKind::Work && e.argument.empty() == stop;
}

bool CaseRouteWorkFeed()
{
	// mode exe (the product's): the route's work comes again after every arrive of the route, until its stop
	{
		AfterWalkRig r(true, true);
		uint32_t seq = 2;
		int exeFrame = 1;
		r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
		SrvFeed::Batch b1 = RouteBatch(seq, 25, 0, true);   // the mission's start: work 0, then its first move
		seq += 2;
		EXPECT(r.step(&b1) == "action:1001,move:1001" && IsWork(r.f.events[0], false));
		EXPECT(RouteArrive(r, seq, exeFrame, 160) == "arrive:1001,action:1001");   // failed before 5222: "arrive:1001"
		EXPECT(IsWork(r.f.events[1], false) && r.f.events[1].argument == "BUILD_UNKNOWN_INDEX_0");
		EXPECT(r.step().empty());
		// the next turn: the route's next plot is a kind 12 alone (UnitRoadTo builds there without a kind 18)
		r.port.units[0] = Rec(0, 1001, 7, 26, 1, cu::kFlagVisible, 0, 100, 4);
		SrvFeed::Batch b2 = RouteBatch(seq, 26, kNoWork, true);
		seq += 2;
		EXPECT(r.step(&b2) == "move:1001");
		EXPECT(RouteArrive(r, seq, exeFrame, 170) == "arrive:1001,action:1001" && IsWork(r.f.events[1], false));
		// the last step: the stop (-1) before the kind 12 (ContinueMission's bDone): idle at the end, no work again
		r.port.units[0] = Rec(0, 1001, 7, 27, 1, cu::kFlagVisible, 0, 100, 5);
		SrvFeed::Batch b3 = RouteBatch(seq, 27, -1, true);
		seq += 2;
		EXPECT(r.step(&b3) == "action:1001,move:1001" && IsWork(r.f.events[0], true));
		EXPECT(RouteArrive(r, seq, exeFrame, 180) == "arrive:1001");
		EXPECT(r.af.counters().routeWorkAgain == 2);
		// a route cancelled on a plot with a road (no stop posted: PopMission's getBuildType is NO_BUILD there), then a
		// plain move (its head mission MOVE_TO: no mark): no work after that arrive
		r.port.units[0] = Rec(0, 1001, 7, 28, 1, cu::kFlagVisible, 0, 100, 6);
		SrvFeed::Batch b4 = RouteBatch(seq, 28, 0, true);
		seq += 2;
		EXPECT(r.step(&b4) == "action:1001,move:1001");
		EXPECT(RouteArrive(r, seq, exeFrame, 190) == "arrive:1001,action:1001");
		r.port.units[0] = Rec(0, 1001, 7, 29, 1, cu::kFlagVisible, 0, 100, 7);
		SrvFeed::Batch b5 = RouteBatch(seq, 29, kNoWork, false);
		seq += 2;
		EXPECT(r.step(&b5) == "move:1001");
		EXPECT(RouteArrive(r, seq, exeFrame, 200) == "arrive:1001");
		// a route's kind 12 with no work posted before it (a load on a plot that already had the road: SetupGraphical posts
		// no kind 18): nothing to come back to
		r.port.units[0] = Rec(0, 1001, 7, 30, 1, cu::kFlagVisible, 0, 100, 8);
		SrvFeed::Batch b6 = RouteBatch(seq, 30, kNoWork, true);
		seq += 2;
		EXPECT(r.step(&b6) == "move:1001");
		EXPECT(RouteArrive(r, seq, exeFrame, 210) == "arrive:1001");
		// a fortify (a sleep order) ends the route's work as well
		r.port.units[0] = Rec(0, 1001, 7, 31, 1, cu::kFlagVisible, 0, 100, 9);
		SrvFeed::Batch b7 = RouteBatch(seq, 31, 0, true);
		seq += 2;
		EXPECT(r.step(&b7) == "action:1001,move:1001");
		EXPECT(RouteArrive(r, seq, exeFrame, 220) == "arrive:1001,action:1001");
		SrvFeed::Batch f1 = BatchOf({Ev(seq++, SrvFeed::kUnitFortify, 0, 1001, 1)});
		EXPECT(r.step(&f1) == "fortify:1001");
		r.port.units[0] = Rec(0, 1001, 7, 32, 1, cu::kFlagVisible, 0, 100, 10);
		SrvFeed::Batch b8 = RouteBatch(seq, 32, kNoWork, true);
		seq += 2;
		EXPECT(r.step(&b8) == "move:1001");
		EXPECT(RouteArrive(r, seq, exeFrame, 230) == "arrive:1001");
		EXPECT(r.af.counters().routeWorkAgain == 4);
		// the unit removed and created again (an embark's remove + create, a load) keeps nothing of its route
		r.port.units[0] = Rec(0, 1001, 7, 33, 1, cu::kFlagVisible, 0, 100, 11);
		SrvFeed::Batch b9 = RouteBatch(seq, 33, 0, true);
		seq += 2;
		EXPECT(r.step(&b9) == "action:1001,move:1001");
		EXPECT(RouteArrive(r, seq, exeFrame, 240) == "arrive:1001,action:1001");
		SrvFeed::Batch rc = BatchOf({Ev(seq, SrvFeed::kUnitDestroyed, 0, 1001), Ev(seq + 1, SrvFeed::kUnitCreated, 0, 1001, 7, 0, 33)});
		seq += 2;
		EXPECT(r.step(&rc) == "remove:1001,create:1001");
		r.port.units[0] = Rec(0, 1001, 7, 34, 1, cu::kFlagVisible, 0, 100, 12);
		SrvFeed::Batch b10 = RouteBatch(seq, 34, kNoWork, true);
		seq += 2;
		EXPECT(r.step(&b10) == "move:1001");
		EXPECT(RouteArrive(r, seq, exeFrame, 250) == "arrive:1001");
		EXPECT(r.af.counters().routeWorkAgain == 5);
	}
	// a recording made before 5222 (no kind 12 carries the mark): replayed as recorded, idle after the arrive (rule A)
	{
		AfterWalkRig r(true, true);
		uint32_t seq = 2;
		int exeFrame = 1;
		r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
		SrvFeed::Batch b1 = RouteBatch(seq, 25, 0, false);
		seq += 2;
		EXPECT(r.step(&b1) == "action:1001,move:1001");
		EXPECT(RouteArrive(r, seq, exeFrame, 160) == "arrive:1001");
		EXPECT(r.af.counters().routeWorkAgain == 0);
	}
	// an order after a plain move (5065's afterwalk_worker_host: the kind 12 unmarked, then a kind 18 with a build in the
	// same batch), the after-walk hold off: the work plays through the walk and is not given again after the arrive (the
	// first 5222 build did, 2026-12-04 23:5x: the build was kept without a marked walk)
	{
		AfterWalkRig r(true, false);
		uint32_t seq = 2;
		int exeFrame = 1;
		r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
		SrvFeed::Batch b1 = MoveBatch(seq, 0, 1001, 25, {Ev(seq + 1, SrvFeed::kUnitWork, 0, 1001, 0)});
		seq += 2;
		EXPECT(r.step(&b1) == "move:1001,action:1001");
		EXPECT(RouteArrive(r, seq, exeFrame, 160) == "arrive:1001");
		EXPECT(r.af.counters().routeWorkAgain == 0);
	}
	// mode own: the arrive comes with the move; the route's work after it, in the same frame
	{
		AfterWalkRig r(false, true);
		r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
		SrvFeed::Batch b1 = RouteBatch(2, 25, 0, true);
		EXPECT(r.step(&b1) == "action:1001,move:1001,arrive:1001,action:1001" && IsWork(r.f.events[3], false));
		r.port.units[0] = Rec(0, 1001, 7, 26, 1, cu::kFlagVisible, 0, 100, 4);
		SrvFeed::Batch b2 = RouteBatch(4, 26, kNoWork, true);
		EXPECT(r.step(&b2) == "move:1001,arrive:1001,action:1001");
		EXPECT(r.af.counters().routeWorkAgain == 2);
	}
	// Quick Movement (live 2026-12-05, unit-controller.md 21.5): the DLL shows each route step as a teleport (kind 13,
	// CvUnit::move -> SetPosition), and its Place makes the figures again in the default (idle) state. A marked teleport
	// gives the route's work again at once, until the stop; an unmarked one gives nothing and ends the route's keeping
	{
		AfterWalkRig r(true, true);
		auto tele = [](uint32_t s, int plot, bool route) {
			SrvFeed::Event e = Ev(s, SrvFeed::kUnitTeleported, 0, 1001, plot);
			if(route)
				e.flags |= SrvFeed::kEventHeadRoute;
			return e;
		};
		r.port.units[0] = Rec(0, 1001, 7, 25, 1, cu::kFlagVisible, 0, 100, 3);
		SrvFeed::Batch b1 = BatchOf({Ev(2, SrvFeed::kUnitWork, 0, 1001, 0), tele(3, 25, true)});   // the start, then step 1
		EXPECT(r.step(&b1) == "action:1001,place:1001,action:1001");   // failed before (21.5): "action:1001,place:1001"
		EXPECT(IsWork(r.f.events[2], false) && r.f.events[2].argument == "BUILD_UNKNOWN_INDEX_0");
		r.port.units[0] = Rec(0, 1001, 7, 26, 1, cu::kFlagVisible, 0, 100, 4);
		SrvFeed::Batch b2 = BatchOf({tele(4, 26, true)});   // the next plot: a marked teleport alone
		EXPECT(r.step(&b2) == "place:1001,action:1001" && IsWork(r.f.events[1], false));
		r.port.units[0] = Rec(0, 1001, 7, 27, 1, cu::kFlagVisible, 0, 100, 6);
		SrvFeed::Batch b3 = BatchOf({Ev(5, SrvFeed::kUnitWork, 0, 1001, -1), tele(6, 27, true)});   // the last step
		EXPECT(r.step(&b3) == "action:1001,place:1001" && IsWork(r.f.events[0], true));
		EXPECT(r.af.counters().routeWorkAgain == 2);
		r.port.units[0] = Rec(0, 1001, 7, 28, 1, cu::kFlagVisible, 0, 100, 8);
		SrvFeed::Batch b4 = BatchOf({Ev(7, SrvFeed::kUnitWork, 0, 1001, 0), tele(8, 28, true)});   // a new route
		EXPECT(r.step(&b4) == "action:1001,place:1001,action:1001");
		r.port.units[0] = Rec(0, 1001, 7, 29, 1, cu::kFlagVisible, 0, 100, 9);
		SrvFeed::Batch b5 = BatchOf({tele(9, 29, false)});   // a plain move's teleport: no work, the build not kept
		EXPECT(r.step(&b5) == "place:1001");
		r.port.units[0] = Rec(0, 1001, 7, 30, 1, cu::kFlagVisible, 0, 100, 10);
		SrvFeed::Batch b6 = BatchOf({tele(10, 30, true)});
		EXPECT(r.step(&b6) == "place:1001");
		EXPECT(r.af.counters().routeWorkAgain == 3);
	}
	return true;
}

// The product's path (SceneUnits, AnimRunner, the install's worker machine): a worker on Route To walks one plot at the
// route's start (work 0 = BUILD_ROAD, the shovel, then its move), and the next turn one more plot with a kind 12 alone.
// Per frame the clips of its figures after each walk.
struct RouteWalks
{
	std::vector<std::string> after1, after2;
	uint64_t again = 0, animFailed = 0;
};

bool RunRouteWalks(bool mark, RouteWalks& w)
{
	UnitsOptions o;
	o.positionsExe = true;
	Host h(WorkerEnv(), o);
	h.u->poll();
	h.probe->waitPrecheck();
	EXPECT(h.probe->precheckPassed());
	h.port.units = {Rec(0, 1001, 10, 2 * 10 + 2, 1, cu::kFlagVisible, 0, 100, 1)};
	h.u->feed(BatchOf({Ev(1, SrvFeed::kUnitCreated, 0, 1001, 10, 0, 22)}));
	h.u->setDevice(g_dev);
	Target t;
	const c5r::heightfield::HeightGrid g = Grid();
	float x0 = 0, y0 = 0, x1 = 0, y1 = 0, x2 = 0, y2 = 0;
	EXPECT(cu::plotCentre(g, 2, 2, x0, y0).ok() && cu::plotCentre(g, 3, 2, x1, y1).ok() && cu::plotCentre(g, 4, 2, x2, y2).ok());
	UnitsCamera cam = LookAt(x1, y1);
	auto frame = [&](const SrvFeed::Batch* b) {
		if(b)
			h.u->feed(*b);
		h.t += 33;
		cam.frameId++;
		t.clear();
		h.u->drawScene(g_ctx, t.rtv, t.dsv, t.w, t.h, cam, &g);
		const BuiltFrame& bf = h.probe->lastBuilt();
		return bf.copies[1].units.size() == 1 ? LowerClips(bf.copies[1].units[0]) : std::string("-");
	};
	for(int k = 0; k < 3; ++k)
		frame(nullptr);
	uint32_t seq = 2;
	int exeFrame = 1;
	auto walk = [&](float ax, float ay, float bx, float by, std::vector<std::string>& after) {
		const int steps = 30;
		for(int k = 1; k <= steps; ++k)
		{
			const float a = (float)k / steps;
			SrvFeed::Batch p = BatchOf({Mark(seq, exeFrame++, 1), Pos(seq + 1, 0, 1001, ax + (bx - ax) * a, ay + (by - ay) * a, 0, k == steps)});
			seq += 2;
			frame(&p);
		}
		for(int k = 0; k < 75; ++k)   // 2.5 s after the arrival
			after.push_back(frame(nullptr));
	};
	h.port.units = {Rec(0, 1001, 10, 2 * 10 + 3, 0, cu::kFlagVisible, 0, 100, 2)};
	SrvFeed::Batch b1 = BatchOf({Ev(seq, SrvFeed::kUnitWork, 0, 1001, 0), Ev(seq + 1, SrvFeed::kUnitMoved, 0, 1001, 0, 2)});
	SrvFeed::PathEntry pe;
	pe.seq = seq + 1;
	pe.first = 0;
	pe.length = 2;
	b1.paths = {pe};
	b1.pathPlots = {22, 23};
	if(mark)
		b1.events[1].flags |= SrvFeed::kEventHeadRoute;
	seq += 2;
	frame(&b1);
	walk(x0, y0, x1, y1, w.after1);
	h.port.units = {Rec(0, 1001, 10, 2 * 10 + 4, 0, cu::kFlagVisible, 0, 100, 3)};
	SrvFeed::Batch b2 = MoveBatch(seq, 0, 1001, 24);
	if(mark)
		b2.events[0].flags |= SrvFeed::kEventHeadRoute;
	seq += 1;
	frame(&b2);
	walk(x1, y1, x2, y2, w.after2);
	char line[8192];
	h.u->totalsLine(line, sizeof(line));
	const char* rw = strstr(line, " route_work=");   // the totals line's count of the works given again after an arrive
	w.again = rw ? strtoull(rw + 12, nullptr, 10) : 0;
	w.animFailed = h.probe->core().counters().byStatus[(int)Status::kAnimFailed];
	return true;
}

bool CaseRouteWorkHost()
{
	RouteWalks on, old;
	EXPECT(RunRouteWalks(true, on));
	EXPECT(RunRouteWalks(false, old));
	printf("routework_host: marked: after walk 1 shovel %zu of %zu, after walk 2 shovel %zu, again %llu | unmarked: %zu, %zu\n",
	       FramesWith(on.after1, "shovel"), on.after1.size(), FramesWith(on.after2, "shovel"), (unsigned long long)on.again,
	       FramesWith(old.after1, "shovel"), FramesWith(old.after2, "shovel"));
	printf("routework_host: marked after1[last] '%s' after2[last] '%s' | unmarked after1[last] '%s' after2[last] '%s'\n",
	       on.after1.back().c_str(), on.after2.back().c_str(), old.after1.back().c_str(), old.after2.back().c_str());
	// marked (the product from 5222): the worker digs after both walks of its route
	EXPECT(on.animFailed == 0 && on.again == 2);
	EXPECT(on.after1.back().find("shovel") != std::string::npos && on.after2.back().find("shovel") != std::string::npos);
	// unmarked (a recording before 5222, and the product before it): idle after each walk, the fork #51 picture
	EXPECT(old.animFailed == 0 && old.again == 0);
	EXPECT(old.after1.back().find("shovel") == std::string::npos && old.after2.back().find("shovel") == std::string::npos);
	return true;
}
