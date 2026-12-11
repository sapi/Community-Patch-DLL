// srv_save_readahead.cpp - ticket 5252: the read-ahead of a save load's engine stream (see the header). The idea of
// serving a load's pulls with the help of the save file's body comes from YANYVDU's fork (fork issue #47, their commit
// d6414840 of 2026-12-03); this is our own form: the DLL gets the engine stream's own bytes, the file only bounds and
// checks them (research/03-dll-engine-boundary/save-load-time.md 4 and 5).
#include "srv_save_readahead.h"
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <chrono>
#include <thread>

namespace SrvReadAhead
{
struct Search
{
	std::atomic<bool> done{false};
	Found result;
	double seconds = 0.0;
};

namespace
{
double SecondsSince(const std::chrono::steady_clock::time_point& t0)
{
	return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

// The first index in [0, n) where a and b differ, or n.
size_t FirstDiff(const char* a, const char* b, size_t n)
{
	if(memcmp(a, b, n) == 0)
		return n;
	size_t i = 0;
	while(i < n && a[i] == b[i])
		++i;
	return i;
}
}  // namespace

Load::Load(uint32_t key, uint32_t base, bool allowed, FindFn find, bool sync, const std::string& first)
    : m_key(key), m_base(base), m_state(allowed ? kSearching : kOff), m_find(std::move(find)), m_sync(sync)
{
	m_taken = first.size();
	if(m_state == kSearching)
	{
		m_early = first;
		if(m_early.size() >= kSearchAfter)
			StartSearch();
	}
}

Load::~Load() {}

bool Load::Contiguous(uint32_t key, uint32_t abs) const
{
	return key == m_key && (uint32_t)(abs - m_base) == (uint32_t)m_consumed;
}

void Load::StartSearch()
{
	std::shared_ptr<Search> s = std::make_shared<Search>();
	m_search = s;
	const std::string prefix = m_early.substr(0, kSearchAfter);
	if(!m_find)
	{
		m_state = kNoFile;
		m_why = "no search function";
		std::string().swap(m_early);
		return;
	}
	if(m_sync)
	{
		const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
		s->result = m_find(prefix);
		s->seconds = SecondsSince(t0);
		s->done.store(true, std::memory_order_release);
		Poll();
		return;
	}
	FindFn find = m_find;
	try
	{
		std::thread([s, find, prefix]() {
			const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
			Found f;
			try
			{
				f = find(prefix);
			}
			catch(...)
			{
				f = Found();
				f.why = "the search threw an exception";
			}
			s->result = std::move(f);
			s->seconds = SecondsSince(t0);
			s->done.store(true, std::memory_order_release);
		}).detach();
	}
	catch(...)
	{
		m_state = kNoFile;
		m_why = "the search thread could not be started";
		std::string().swap(m_early);
	}
}

void Load::Poll()
{
	if(m_state == kSearching && m_search && m_search->done.load(std::memory_order_acquire))
		Adopt(m_search->result, m_search->seconds);
}

void Load::Adopt(Found& f, double seconds)
{
	m_searchSeconds = seconds;
	if(!f.ok)
	{
		m_state = kNoFile;
		m_why = f.why.empty() ? std::string("no save file found") : f.why;
		std::string().swap(m_early);
		return;
	}
	m_file = f.file;
	m_L = f.body.size();
	// every byte taken so far (kept while searching) against the file's body
	const size_t n = std::min<size_t>(m_early.size(), (size_t)m_L);
	const size_t k = FirstDiff(m_early.data(), f.body.data(), n);
	if(k < n)
		Drop(k, "the stream differs from the file's body");
	else if(m_early.size() > m_L)
		Drop(m_L, "the stream is longer than the file's body");
	else
	{
		m_state = kBound;
		m_body.swap(f.body);
	}
	std::string().swap(f.body);
	std::string().swap(m_early);
}

void Load::Drop(uint64_t at, const char* why)
{
	m_state = kDropped;
	m_dropAt = at;
	m_why = why;
	std::string().swap(m_body);
	std::string().swap(m_early);
}

State Load::GetState()
{
	Poll();
	return m_state;
}

uint32_t Load::Ahead(uint64_t rel, uint32_t want)
{
	if(m_state == kSearching)
		Poll();
	if(m_state != kBound || rel != m_taken || want >= kBlockBytes)
		return 0;
	const uint64_t end = rel + want;
	if(end >= m_L)
		return 0;
	return (uint32_t)std::min<uint64_t>(kBlockBytes - want, m_L - end);
}

void Load::Took(uint64_t rel, const char* p, size_t n)
{
	if(rel != m_taken)
	{
		// a pull that does not continue the engine stream's position (not seen; the load's sessions read in order)
		++m_outOfStep;
		if(m_state == kSearching || m_state == kBound)
			Drop(rel, "a pull out of step with the engine stream");
		m_taken = rel + n;
		return;
	}
	m_taken += n;
	if(m_state == kSearching)
	{
		if(m_early.size() + n > kEarlyMax)
		{
			m_state = kNoFile;
			m_why = "the save file search did not answer within the first 64 MiB";
			std::string().swap(m_early);
			return;
		}
		m_early.append(p, n);
		if(!m_search && m_early.size() >= kSearchAfter)
			StartSearch();
	}
	else if(m_state == kBound)
	{
		const size_t limit = rel < m_L ? (size_t)std::min<uint64_t>(n, m_L - rel) : 0;
		const size_t k = limit ? FirstDiff(p, m_body.data() + rel, limit) : 0;
		if(k < limit)
			Drop(rel + k, "the stream differs from the file's body");
		else if(n > limit)
			Drop(rel + limit, "the stream goes on past the file's body");
	}
}

void Load::Fill(uint32_t sessAbs, std::string& buf, size_t needEnd, const FetchFn& fetch)
{
	const uint64_t sessRel = (uint32_t)(sessAbs - m_base);
	if(!m_carry.empty() && m_carryRel == sessRel + buf.size())
	{
		buf += m_carry;
		m_carryRel += m_carry.size();
		std::string().swap(m_carry);
	}
	while(buf.size() < needEnd)
	{
		const uint64_t rel = sessRel + buf.size();
		// ticket 5269: a DLL read above a block is pulled in pieces of at most a block (vpw::kStreamReadPiece, the proxy's
		// limit for n + ahead); each piece is one pull, counted and checked by Took as any other
		const uint32_t want = (uint32_t)std::min<size_t>(needEnd - buf.size(), kBlockBytes);
		const uint32_t ahead = Ahead(rel, want);
		const size_t at = buf.size();
		fetch(want, ahead, buf);
		++m_pulls;
		if(ahead)
			++m_blocks;
		const size_t got = buf.size() - at;
		Took(rel, buf.data() + at, got);
		if(got < want)
			break;  // the engine gave fewer bytes (a failed call): the stream reads what it has, as before
	}
}

void Load::SessionEnd(uint32_t sessAbs, std::string& buf, size_t pos)
{
	const uint64_t sessRel = (uint32_t)(sessAbs - m_base);
	if(pos > buf.size())
		pos = buf.size();
	// the session's bytes past pos are the engine stream's next bytes when the session ends where the stream (or the
	// carry it did not take) begins
	const uint64_t next = m_carry.empty() ? m_taken : m_carryRel;
	if(sessRel + buf.size() == next && pos < buf.size())
	{
		m_carry = buf.substr(pos) + m_carry;
		m_carryRel = sessRel + pos;
		buf.resize(pos);
	}
	m_consumed = sessRel + pos;
	if(m_state == kBound && m_consumed >= m_L)
		std::string().swap(m_body);  // used up: keep L and the counts, free the copy
}

std::string Load::Summary()
{
	Poll();
	std::string state;
	char sz[160];
	switch(m_state)
	{
	case kOff:
		state = "off (the proxy's flag is 0: [Performance] SaveStreamReadAhead off or not in this build)";
		break;
	case kSearching:
		state = m_search ? "no bound (the save file search had not answered)"
		                 : "no bound (the load read fewer bytes than the save file search needs)";
		break;
	case kBound:
		state = m_consumed == m_L ? "bound held; the load used the file's body up exactly" : "bound held";
		break;
	case kNoFile:
		state = "no bound: " + m_why;
		break;
	case kDropped:
		snprintf(sz, sizeof(sz), "bound dropped at byte %llu: ", (unsigned long long)m_dropAt);
		state = sz + m_why;
		break;
	}
	if(m_outOfStep)
	{
		snprintf(sz, sizeof(sz), "; %llu pulls out of step", (unsigned long long)m_outOfStep);
		state += sz;
	}
	char search[48] = "";
	if(m_searchSeconds >= 0.0)
		snprintf(search, sizeof(search), "; search %.2f s", m_searchSeconds);
	char line[1024];
	snprintf(line, sizeof(line),
	         "save stream: '%s' L=%llu: %llu pulls (%llu blocks, %llu exact), %llu bytes taken, %llu consumed%s; "
	         "read-ahead %s (ticket 5252)",
	         m_file.empty() ? "-" : m_file.c_str(), (unsigned long long)m_L, (unsigned long long)m_pulls,
	         (unsigned long long)m_blocks, (unsigned long long)(m_pulls - m_blocks), (unsigned long long)m_taken,
	         (unsigned long long)m_consumed, search, state.c_str());
	return line;
}
}  // namespace SrvReadAhead
