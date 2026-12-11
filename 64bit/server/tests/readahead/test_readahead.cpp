// test_readahead.cpp - ticket 5252: unit test of server/src/remote/srv_save_readahead.cpp (the read-ahead of a save
// load's engine stream, bounded by the save file's body). Built by run_readahead_test.py (clang-cl x64 /W3 /WX, and MSVC
// /fsanitize=address with --asan). A fake engine stream (no size, throws past its end, as the EXE's) and a fake DLL that
// reads it scalar by scalar through sessions, as the server's PullStream does. One "PASS name" or "FAIL name -- why"
// line per check, then "RESULT passed/total"; exit 0 when every check passes.
#include "srv_save_readahead.h"
#include <stdio.h>
#include <string.h>
#include <chrono>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace SrvReadAhead;

namespace
{
int g_pass = 0, g_total = 0;
void Check(const char* name, bool ok, const std::string& why = std::string())
{
	++g_total;
	if(ok)
	{
		++g_pass;
		printf("PASS %s\n", name);
	}
	else
		printf("FAIL %s -- %s\n", name, why.c_str());
}

std::string Body(size_t n, unsigned seed)
{
	std::string b(n, '\0');
	unsigned x = seed;
	for(size_t i = 0; i < n; ++i)
	{
		x = x * 1103515245u + 12345u;
		b[i] = (char)(x >> 16);
	}
	return b;
}

struct PastEnd : std::runtime_error
{
	PastEnd() : std::runtime_error("read past the end of the engine stream") {}
};

// The engine's save stream: no size; a read past its end throws (and moves nothing), as the EXE's stream.
struct Engine
{
	std::string b;
	size_t pos = 0, maxPos = 0;
	int reads = 0;
	void Read(uint32_t n, std::string& out)
	{
		++reads;
		if(pos + n > b.size())
			throw PastEnd();
		out.append(b, pos, n);
		pos += n;
		maxPos = std::max(maxPos, pos);
	}
};

// A session of the fake DLL: its own bytes, from absolute position abs.
struct Sess
{
	uint32_t abs;
	std::string buf;
	size_t pos = 0;
};

// The DLL's reads of `count` bytes in scalars of 1, 2, 4, 1, 4, 2, 8 bytes, from session s; appends what it read.
void DllRead(Load& load, Engine& e, Sess& s, size_t count, std::string& got, int* nReads)
{
	static const size_t kSizes[] = {1, 2, 4, 1, 4, 2, 8};
	size_t i = 0;
	while(count)
	{
		size_t n = kSizes[i++ % 7];
		if(n > count)
			n = count;
		load.Fill(s.abs, s.buf, s.pos + n, [&e](uint32_t want, uint32_t ahead, std::string& out) { e.Read(want + ahead, out); });
		got.append(s.buf, s.pos, n);
		s.pos += n;
		count -= n;
		if(nReads)
			++*nReads;
	}
}

FindFn Finder(const std::string& fileBody, bool* called = NULL, int delayMs = 0)
{
	return [fileBody, called, delayMs](const std::string& prefix) {
		if(called)
			*called = true;
		if(delayMs)
			std::this_thread::sleep_for(std::chrono::milliseconds(delayMs));
		Found f;
		if(fileBody.size() >= prefix.size() && fileBody.compare(0, prefix.size(), prefix) == 0)
		{
			f.ok = true;
			f.file = "RA-5252.Civ5Save";
			f.body = fileBody;
		}
		else
			f.why = "no save under ModdedSaves or Saves begins with the loaded body";
		return f;
	};
}

// A whole load: sessions of the given sizes (the game, the map, ... as the EXE's reader calls Read), each a new session
// at the position the last one ended (the proxy's count), all through one Load. Returns the bytes the DLL read.
struct Run
{
	std::string read;
	int dllReads = 0;
	bool threw = false;
	std::string summary;
	State state = kOff;
	uint64_t pulls = 0, blocks = 0, consumed = 0;
};
Run LoadAll(const std::string& stream, const std::vector<size_t>& sessions, bool allowed, FindFn find, bool sync,
            Engine* pe = NULL, int waitMsAfterFirst = 0)
{
	Engine local;
	Engine& e = pe ? *pe : local;
	e.b = stream;
	Run r;
	Load load(7, 1000, allowed, find, sync);
	uint32_t abs = 1000;
	try
	{
		for(size_t i = 0; i < sessions.size(); ++i)
		{
			Check(i ? "load: each next session is contiguous" : "load: the first session is contiguous",
			      load.Contiguous(7, abs));
			Sess s;
			s.abs = abs;
			DllRead(load, e, s, sessions[i], r.read, &r.dllReads);
			load.SessionEnd(s.abs, s.buf, s.pos);
			if(s.buf.size() != s.pos)
				Check("load: a session's bytes are what it consumed after its end", false);
			abs += (uint32_t)s.pos;
			if(i == 0 && waitMsAfterFirst)
				std::this_thread::sleep_for(std::chrono::milliseconds(waitMsAfterFirst));
		}
	}
	catch(const PastEnd&)
	{
		r.threw = true;
	}
	r.state = load.GetState();
	r.summary = load.Summary();
	r.pulls = load.Pulls();
	r.blocks = load.Blocks();
	r.consumed = load.Consumed();
	return r;
}

std::vector<size_t> Split(size_t total)
{
	// the game, the map, teams and players of different sizes, a tiny one, the supporting classes
	std::vector<size_t> v;
	const size_t parts[] = {9000, 300000, 3, 70000, 1, 250001, 12};
	size_t left = total;
	for(size_t i = 0; i < sizeof(parts) / sizeof(parts[0]) && left; ++i)
	{
		const size_t n = std::min(parts[i], left);
		v.push_back(n);
		left -= n;
	}
	if(left)
		v.push_back(left);
	return v;
}
}  // namespace

int main()
{
	const std::string body = Body(700000, 5252);
	const std::vector<size_t> sessions = Split(body.size());

	// 1. off: exact pulls (one per DLL read), today's behaviour
	{
		bool called = false;
		Engine e;
		Run r = LoadAll(body, sessions, false, Finder(body, &called), true, &e);
		Check("off: the DLL reads the stream's bytes", r.read == body);
		Check("off: one pull per DLL read, no block", r.pulls == (uint64_t)r.dllReads && r.blocks == 0,
		      std::to_string(r.pulls) + " pulls, " + std::to_string(r.dllReads) + " reads");
		Check("off: no search", !called);
		Check("off: state off, summary says so", r.state == kOff && r.summary.find("read-ahead off") != std::string::npos,
		      r.summary);
		Check("off: the engine stream ends where the DLL stopped", e.pos == body.size());
	}
	// 2. bound found (search inline): blocks, the same bytes, the engine never past L
	{
		Engine e;
		Run r = LoadAll(body, sessions, true, Finder(body), true, &e);
		Check("bound: the DLL reads the stream's bytes", r.read == body);
		Check("bound: state bound, used up exactly", r.state == kBound && r.consumed == body.size() &&
		      r.summary.find("bound held; the load used the file's body up exactly") != std::string::npos, r.summary);
		const uint64_t minBlocks = (body.size() - kSearchAfter) / kBlockBytes;
		Check("bound: blocks carry the body, few pulls", r.blocks >= minBlocks && r.pulls < 3000,
		      std::to_string(r.pulls) + " pulls, " + std::to_string(r.blocks) + " blocks; " + r.summary);
		Check("bound: the engine stream was never read past the body", e.maxPos == body.size() && !r.threw);
		Check("bound: every engine read is at most a block", e.reads == (int)r.pulls);
		Check("bound: the summary names the file and L", r.summary.find("'RA-5252.Civ5Save' L=700000") != std::string::npos,
		      r.summary);
	}
	// 3. the search on its own thread (it answers later): the same bytes, bound once it answered
	{
		Engine e;
		Run r = LoadAll(body, sessions, true, Finder(body, NULL, 30), false, &e, 200);
		Check("async: the DLL reads the stream's bytes", r.read == body);
		Check("async: bound after the search answered, blocks", r.state == kBound && r.blocks > 0, r.summary);
		Check("async: the engine stream was never read past the body", e.maxPos == body.size() && !r.threw);
	}
	// 4. a file whose body differs at byte k: bound dropped at k, the DLL still reads the stream's bytes
	{
		const size_t k = 400000;
		std::string wrong = body;
		wrong[k] ^= 0x5A;
		Engine e;
		Run r = LoadAll(body, sessions, true, Finder(wrong), true, &e);
		Check("wrong: the DLL reads the stream's bytes", r.read == body);
		Check("wrong: bound dropped at byte k", r.state == kDropped &&
		      r.summary.find("bound dropped at byte 400000: the stream differs from the file's body") != std::string::npos,
		      r.summary);
		Check("wrong: no throw, the engine stream ends at its end", !r.threw && e.pos == body.size());
	}
	// 5. a file that differs before the search answered (byte 5000, async): the taken bytes are checked on adoption
	{
		std::string wrong = body;
		wrong[5000] ^= 1;
		Engine e;
		Run r = LoadAll(body, sessions, true, Finder(wrong, NULL, 30), false, &e, 200);
		Check("early: the DLL reads the stream's bytes", r.read == body);
		Check("early: dropped at 5000 with no block", r.state == kDropped && r.blocks == 0 &&
		      r.summary.find("bound dropped at byte 5000") != std::string::npos, r.summary);
	}
	// 6. a file longer than the stream with an equal prefix: the last block crosses the stream's end and the engine
	// throws (the residual case; in the product the proxy's catch, ticket 0359, ends the load with the report)
	{
		Engine e;
		Run r = LoadAll(body, sessions, true, Finder(body + Body(100000, 1)), true, &e);
		Check("longer: the engine stream's throw comes in a block", r.threw && r.blocks > 0, r.summary);
	}
	// 7. a file shorter than the stream (equal prefix): blocks to its end, then exact pulls past it; dropped there
	{
		Engine e;
		Run r = LoadAll(body, sessions, true, Finder(body.substr(0, 500000)), true, &e);
		Check("shorter: the DLL reads the stream's bytes", r.read == body && !r.threw);
		Check("shorter: dropped at the file's end", r.state == kDropped &&
		      r.summary.find("bound dropped at byte 500000: the stream goes on past the file's body") != std::string::npos,
		      r.summary);
	}
	// 8. no file: exact pulls, the summary names why
	{
		Engine e;
		Run r = LoadAll(body, sessions, true, Finder(Body(700000, 1)), true, &e);
		Check("nofile: the DLL reads the stream's bytes", r.read == body);
		Check("nofile: exact pulls", r.blocks == 0 && r.pulls == (uint64_t)r.dllReads, r.summary);
		Check("nofile: the summary says why", r.state == kNoFile && r.summary.find("no bound: no save under") != std::string::npos,
		      r.summary);
	}
	// 9. a session reused across two calls (the proxy reuses a session whose engine position matches): the carry returns
	// to it, and a session of another stream or at another position does not continue the load
	{
		Engine e;
		e.b = body;
		Load load(7, 0, true, Finder(body), true);
		Sess s;
		s.abs = 0;
		std::string got;
		DllRead(load, e, s, 20000, got, NULL);
		load.SessionEnd(s.abs, s.buf, s.pos);
		Check("reuse: after the call the session holds what it consumed", s.buf.size() == 20000);
		Check("reuse: contiguity", load.Contiguous(7, 20000) && !load.Contiguous(8, 20000) && !load.Contiguous(7, 19999));
		DllRead(load, e, s, 30000, got, NULL);
		load.SessionEnd(s.abs, s.buf, s.pos);
		Sess t;
		t.abs = 50000;
		DllRead(load, e, t, body.size() - 50000, got, NULL);
		load.SessionEnd(t.abs, t.buf, t.pos);
		Check("reuse: the bytes are the stream's", got == body && e.maxPos == body.size(), load.Summary());
	}
	// 10. a read inside a session that goes back (the server's save-variant check reads ahead, then SetPosition back)
	{
		Engine e;
		e.b = body;
		Load load(7, 0, true, Finder(body), true);
		Sess s;
		s.abs = 0;
		std::string peek, got;
		DllRead(load, e, s, 9000, peek, NULL);  // the check's pieces
		s.pos = 0;                              // SetPosition(start)
		DllRead(load, e, s, body.size(), got, NULL);
		load.SessionEnd(s.abs, s.buf, s.pos);
		Check("back: the DLL reads the stream's bytes after the check's own reads", got == body && peek == body.substr(0, 9000),
		      load.Summary());
	}
	// 11. a search that never answers within the bytes kept: exact pulls (simulated with a tiny body: nothing to do)
	{
		Engine e;
		Run r = LoadAll(body.substr(0, 3000), std::vector<size_t>(1, 3000), true, Finder(body), true, &e);
		Check("short: under 4096 bytes no search, exact pulls", r.read == body.substr(0, 3000) && r.blocks == 0 &&
		      r.state == kSearching, r.summary);
	}
	// 12. ticket 5269: one DLL read of 1 MiB + 3 bytes (as a DLL reads one large block) between scalar reads, key off and
	// bound: Fill pulls it in pieces of at most kBlockBytes (want + ahead, the proxy's limit vpw::kStreamReadPiece), each
	// piece one pull of the engine stream and one count; the DLL gets the stream's bytes; the bound holds.
	for(int allowed = 0; allowed < 2; ++allowed)
	{
		const size_t big = 1048579, head = 5000, tail = 7000;
		const std::string b = Body(head + big + tail, 5269);
		Engine e;
		e.b = b;
		Load load(7, 0, allowed != 0, Finder(b), true);
		Sess s;
		s.abs = 0;
		std::string got;
		uint64_t fetches = 0, largest = 0;
		const FetchFn fetch = [&](uint32_t want, uint32_t ahead, std::string& out) {
			++fetches;
			largest = std::max<uint64_t>(largest, (uint64_t)want + ahead);
			e.Read(want + ahead, out);
		};
		DllRead(load, e, s, head, got, NULL);
		// the large read: as PullStream::Ensure for a ReadIt of `big` bytes
		const uint64_t before = fetches;
		load.Fill(s.abs, s.buf, s.pos + big, fetch);
		const uint64_t bigPulls = fetches - before;
		got.append(s.buf, s.pos, big);
		s.pos += big;
		DllRead(load, e, s, tail, got, NULL);
		load.SessionEnd(s.abs, s.buf, s.pos);
		const char* name = allowed ? "large read (bound)" : "large read (key off)";
		char why[256];
		snprintf(why, sizeof(why), "%s: %llu fetches, largest %llu, big read %llu pulls; %s", name, (unsigned long long)fetches,
		         (unsigned long long)largest, (unsigned long long)bigPulls, load.Summary().c_str());
		Check(allowed ? "large read (bound): the DLL reads the stream's bytes" : "large read (key off): the DLL reads the stream's bytes",
		      got == b && e.maxPos == b.size(), why);
		Check(allowed ? "large read (bound): no pull above a block" : "large read (key off): no pull above a block",
		      largest <= kBlockBytes, why);
		Check(allowed ? "large read (bound): the load counts every piece as a pull" : "large read (key off): the load counts every piece as a pull",
		      load.Pulls() == (uint64_t)e.reads && load.Taken() == b.size() && load.Consumed() == b.size(), why);
		if(allowed)
			Check("large read (bound): the bound holds through the pieces", load.GetState() == kBound && bigPulls >= 1, why);
		else
			Check("large read (key off): the read takes ceil(n / block) pulls", bigPulls == (big + kBlockBytes - 1) / kBlockBytes,
			      why);
	}
	printf("RESULT %d/%d\n", g_pass, g_total);
	return g_pass == g_total ? 0 : 1;
}
