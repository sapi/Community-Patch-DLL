// srv_save_readahead.h - ticket 5252 (F1 of ticket 5209; the idea from YANYVDU's fork, fork issue #47, D376): the
// read-ahead of a save load's engine stream, bounded by the save file's body.
//
// Under the patch the DLL reads the save body through a pull session (issue 2500): one cross-process round trip per
// scalar read, 14,237,811 for the huge save VP55-HUGE_0350-B (research/03-dll-engine-boundary/save-load-time.md 3.2).
// The engine stream has no size (GetSizeLeft 0x7FFFFFFF) and throws on a read past its end, so a read-ahead needs a
// bound. The EXE's save-body reader reads the body only through the DLL, back to back, and the DLL uses it up exactly
// (server-host.md 3 and 17.1), so the body's length L is that bound: the save file whose inflated body begins with the
// stream's first bytes gives L, and its bytes check every block.
//
// A Load covers one save load: every pull session of the engine stream that continues exactly where the load's
// sessions stopped. It holds no byte the DLL has consumed: each session keeps its own bytes (as before); bytes a block
// brought past a session's end are a carry handed to the next session. Pure: no IPC, no file access of its own (the
// find function is given), so server/tests/readahead tests it alone.
//
// States: kOff (the options key is 0: exact pulls, counted), kSearching (exact pulls; the search runs on its own thread
// once kSearchAfter bytes are in, and the bytes taken meanwhile are kept), kBound (pulls carry up to a block; every
// byte the engine gives is compared with the file's body), kNoFile (no save begins with those bytes, or it did not
// inflate: exact pulls), kDropped (the stream differed from the file's body, or went past its length: exact pulls for
// the rest of the load). The DLL is always served the engine stream's own bytes, never the file's.
#pragma once
#include <stdint.h>
#include <atomic>
#include <functional>
#include <memory>
#include <string>

namespace SrvReadAhead
{
// want + ahead of one pull: within the channel's 256 KiB data area (vpipc ChannelConfig::dataBytes), so the proxy's
// answer never spills into a buffer of its own in the EXE's address space. Ticket 5269: also the most a pull's want is
// (Fill cuts a larger DLL read into pulls of at most this size); equal to vpw::kStreamReadPiece (vp_wire.h, the proxy's
// limit; srv_rt.cpp checks it at compile time; this header stays free of the proxy's headers for its unit test).
const uint32_t kBlockBytes = 240u * 1024u;
const uint32_t kSearchAfter = 4096;          // the bytes the file is looked for by (FindSaveByBody's prefix)
const size_t kEarlyMax = 64u << 20;          // bytes kept for the check while the search runs; past it: no bound

struct Found
{
	bool ok = false;
	std::string file;  // the save's name (UTF-8), for the log
	std::string body;  // its whole inflated body
	std::string why;   // why nothing was found (ok false)
};
// Looks for the save whose inflated body begins with `prefix` (runs on the search thread, or inline when sync).
typedef std::function<Found(const std::string& prefix)> FindFn;
// One pull: asks the engine stream for `want` bytes and up to `ahead` more in one read; appends what came to `out`.
typedef std::function<void(uint32_t want, uint32_t ahead, std::string& out)> FetchFn;

enum State
{
	kOff = 0,
	kSearching = 1,
	kBound = 2,
	kNoFile = 3,
	kDropped = 4
};

struct Search;  // the search thread's result (srv_save_readahead.cpp)

class Load
{
public:
	// key: the proxy's name of the engine stream; base: the absolute position (the proxy's count of bytes consumed from
	// that stream) where the load begins; allowed: the options key; sync: search inline (tests); first: bytes the
	// load's first session already holds (they count as taken).
	Load(uint32_t key, uint32_t base, bool allowed, FindFn find, bool sync, const std::string& first = std::string());
	~Load();
	Load(const Load&) = delete;
	Load& operator=(const Load&) = delete;

	// True when a session of stream `key` starting at absolute position `abs` continues exactly where the load's sessions
	// stopped (the next one of the load).
	bool Contiguous(uint32_t key, uint32_t abs) const;
	// Fills `buf` (the bytes of a session that begins at absolute position sessAbs) to at least needEnd bytes: the carry
	// first, then pulls through `fetch`. Stops early only when the engine gave fewer bytes than asked (as before).
	void Fill(uint32_t sessAbs, std::string& buf, size_t needEnd, const FetchFn& fetch);
	// The end of a served call on a session: it consumed up to `pos` of `buf`. Bytes past pos become the carry; buf is cut
	// to pos (the session's bytes are then exactly what the DLL consumed, as without read-ahead).
	void SessionEnd(uint32_t sessAbs, std::string& buf, size_t pos);

	State GetState();                  // polls the search
	uint64_t Pulls() const { return m_pulls; }
	uint64_t Blocks() const { return m_blocks; }   // pulls that asked for more than the DLL's read
	uint64_t Taken() const { return m_taken; }     // bytes the engine stream gave since the load began
	uint64_t Consumed() const { return m_consumed; }
	uint64_t BodyLength() const { return m_L; }    // the file's body length (0: none)
	uint64_t DropAt() const { return m_dropAt; }   // kDropped: the first byte that differed (or the length crossed)
	const std::string& File() const { return m_file; }
	// One line for the log: "save stream: 'X.Civ5Save' L=...: P pulls (B blocks, E exact), T bytes taken, C consumed;
	// read-ahead <state> (ticket 5252)"
	std::string Summary();

private:
	uint32_t Ahead(uint64_t rel, uint32_t want);
	void Took(uint64_t rel, const char* p, size_t n);
	void StartSearch();
	void Poll();
	void Adopt(Found& f, double seconds);
	void Drop(uint64_t at, const char* why);

	uint32_t m_key, m_base;
	State m_state;
	FindFn m_find;
	bool m_sync;
	std::shared_ptr<Search> m_search;   // set once the search started
	std::string m_early;                // bytes taken while searching (from the load's start)
	std::string m_body;                 // the file's body while kBound (freed once the load consumed all of it)
	uint64_t m_L = 0;
	std::string m_file, m_why;
	double m_searchSeconds = -1.0;
	uint64_t m_taken = 0, m_consumed = 0, m_pulls = 0, m_blocks = 0, m_dropAt = 0, m_outOfStep = 0;
	std::string m_carry;                // bytes past the last finished session's end
	uint64_t m_carryRel = 0;            // their position, relative to the load's start
};
}  // namespace SrvReadAhead
