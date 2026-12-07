// ui_art_pipeline.h - the bounded, ordered decode pipeline of a UI art switch (Task 24).
// SPDX-License-Identifier: GPL-3.0-or-later
// Header-only, C++14, Windows Vista and later (SRWLOCK, CONDITION_VARIABLE). Used by ui_art.cpp (UiArt_Tick and the single-texture
// load) and by the offline decode timing harness; no build list changes.
//
// A Run prepares items 0..n-1 (for a switch: read a texture's file, check it, decode it) on up to `workers` threads, and hands
// them to the calling thread strictly in order (Wait(i), then Done(i)), so everything the caller does with an item (the D3D
// creations, the log lines, the counts) happens on its own thread, in the same order as a serial loop. With 0 workers, Wait(i)
// prepares item i on the calling thread itself: the serial path runs the same code.
// - Memory, by reservation: each item has a cost the caller states up front (for a texture: its file buffer and its decode
//   scratch). A worker claims the next item only when the reserved costs plus its own stay within `budget`, or when nothing is
//   reserved (an item larger than the budget runs alone). A prepare gives part of its reservation back with Release (the scratch,
//   once decoded); the rest goes at Done. Items are claimed in order and the one the caller waits for is always claimable once
//   the items before it are done, so the run never deadlocks.
// - Buffers (Take, Give) are uninitialised (nothing is zero-filled) and pooled for later items of the same run: a free buffer is
//   reused for a request of at least 4/5 of its size. Free buffers are dropped before the pool would pass the budget. So the pool
//   holds at most 5/4 of max(budget, the largest cost) plus 64 KiB per buffer, and every buffer is freed when the Run ends
//   (FreeAll, or the destructor): nothing persists between switches.
// - Stop (the caller stopping early, out of video memory): no item is claimed after it, Take returns null, the workers finish
//   the item they hold and are joined. Items prepared but not consumed are dropped (their buffers belong to the pool).
#pragma once
#include <windows.h>
#include <stdint.h>
#include <new>

namespace UiArtPipe
{
	class Run
	{
	public:
		// prepare(ctx, run, item, slot): fills the caller's own result for item. It must not throw: on a worker an exception is
		// swallowed (the item is handed over as left), inline it reaches the caller of Wait. slot: the worker's own pointer (null at first, kept
		// between that worker's items: its decompressor handle); fini(ctx, slot) is called once per worker (and once for the
		// inline slot) when it ends.
		typedef void (*PrepareFn)(void* ctx, Run& run, size_t item, void** slot);
		typedef void (*FiniFn)(void* ctx, void* slot);

		Run() : m_n(0), m_workers(0), m_budget(0), m_cost(nullptr), m_prepare(nullptr), m_fini(nullptr), m_ctx(nullptr), m_next(0),
		        m_reserved(0), m_stop(false), m_stopped(false), m_done(nullptr), m_held(nullptr), m_threads(nullptr),
		        m_inlineSlot(nullptr), m_bufs(nullptr), m_bufCount(0), m_bufCap(0), m_total(0), m_peak(0)
		{
			InitializeSRWLock(&m_lock);
			InitializeConditionVariable(&m_cv);
		}
		~Run() { Stop(); FreeAll(); }

		// Starts the run. cost: n bytes counts (read during the run; the caller keeps it). Threads that cannot be made (or their
		// bookkeeping) leave fewer workers; with none, every item is prepared inline by Wait. One item never starts a thread.
		void Start(size_t n, unsigned workers, size_t budget, const size_t* cost, PrepareFn prepare, FiniFn fini, void* ctx)
		{
			m_n = n; m_budget = budget; m_cost = cost; m_prepare = prepare; m_fini = fini; m_ctx = ctx;
			if (workers > n) workers = (unsigned)n;
			if (n < 2) workers = 0;
			if (workers)
			{
				m_done = new (std::nothrow) volatile LONG[n];
				m_held = new (std::nothrow) size_t[n];
				m_threads = new (std::nothrow) HANDLE[workers];
				if (!m_done || !m_held || !m_threads) { FreeBookkeeping(); workers = 0; }
				else for (size_t i = 0; i < n; ++i) { m_done[i] = 0; m_held[i] = 0; }
			}
			for (unsigned w = 0; w < workers; ++w)
			{
				// 256 KiB of stack reserved (the x86 address space): the work is a file read, Cabinet's decompressor and a loop
				HANDLE h = CreateThread(nullptr, 256 * 1024, &Run::ThreadProc, this, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
				if (!h) break;
				m_threads[m_workers++] = h;
			}
			if (!m_workers) FreeBookkeeping();
		}

		unsigned Workers() const { return m_workers; }

		// The caller: item i (the next in order) is prepared. With no workers it is prepared here. False only after Stop.
		bool Wait(size_t i)
		{
			if (!m_workers)
			{
				if (m_stop) return false;
				m_prepare(m_ctx, *this, i, &m_inlineSlot);
				return true;
			}
			AcquireSRWLockExclusive(&m_lock);
			while (!m_done[i] && !m_stop) SleepConditionVariableSRW(&m_cv, &m_lock, INFINITE, 0);
			const bool ok = m_done[i] != 0;
			ReleaseSRWLockExclusive(&m_lock);
			return ok;
		}
		// The caller is finished with item i (its buffers given back): the rest of its reservation goes.
		void Done(size_t i)
		{
			if (!m_workers) return;
			AcquireSRWLockExclusive(&m_lock);
			m_reserved -= m_held[i];
			m_held[i] = 0;
			ReleaseSRWLockExclusive(&m_lock);
			WakeAllConditionVariable(&m_cv);
		}
		// A prepare gives back bytes of item's reservation (its scratch, once decoded), so later items may start.
		void Release(size_t item, size_t bytes)
		{
			if (!m_workers) return;
			AcquireSRWLockExclusive(&m_lock);
			if (bytes > m_held[item]) bytes = m_held[item];
			m_held[item] -= bytes;
			m_reserved -= bytes;
			ReleaseSRWLockExclusive(&m_lock);
			WakeAllConditionVariable(&m_cv);
		}
		// No more items: the workers finish what they hold and are joined; the pool stays until FreeAll or the destructor.
		void Stop()
		{
			if (m_stopped) return;
			m_stopped = true;
			AcquireSRWLockExclusive(&m_lock);
			m_stop = true;
			ReleaseSRWLockExclusive(&m_lock);
			WakeAllConditionVariable(&m_cv);
			if (m_workers)
			{
				for (unsigned done = 0; done < m_workers;)
				{
					const unsigned k = m_workers - done < MAXIMUM_WAIT_OBJECTS ? m_workers - done : MAXIMUM_WAIT_OBJECTS;
					WaitForMultipleObjects(k, m_threads + done, TRUE, INFINITE);
					done += k;
				}
				for (unsigned w = 0; w < m_workers; ++w) CloseHandle(m_threads[w]);
			}
			if (m_fini && m_inlineSlot) m_fini(m_ctx, m_inlineSlot);
			m_inlineSlot = nullptr;
			FreeBookkeeping();
		}

		// A buffer of at least bytes bytes (uninitialised): a free one of the pool that fits, or a new one. Never waits (the item's
		// reservation covers it). Null when out of memory, or after Stop.
		uint8_t* Take(size_t bytes)
		{
			if (!bytes) bytes = 1;
			AcquireSRWLockExclusive(&m_lock);
			uint8_t* p = nullptr;
			if (!m_stop)
			{
				size_t best = (size_t)-1;
				for (size_t b = 0; b < m_bufCount; ++b)
					if (!m_bufs[b].inUse && m_bufs[b].cap >= bytes && m_bufs[b].cap - bytes <= bytes / 4 + (64u << 10) &&
					    (best == (size_t)-1 || m_bufs[b].cap < m_bufs[best].cap)) best = b;
				if (best != (size_t)-1)
				{
					m_bufs[best].inUse = true;
					p = m_bufs[best].p;
				}
				else
				{
					while (m_total + bytes > m_budget && DropOneFree()) {}
					if (m_bufCount < m_bufCap || GrowBufs())
					{
						p = new (std::nothrow) uint8_t[bytes];
						if (p)
						{
							Buf nb = { p, bytes, true };
							m_bufs[m_bufCount++] = nb;
							m_total += bytes;
							if (m_total > m_peak) m_peak = m_total;
						}
					}
				}
			}
			ReleaseSRWLockExclusive(&m_lock);
			return p;
		}
		// back to the pool for later items (any thread); null does nothing
		void Give(uint8_t* p)
		{
			if (!p) return;
			AcquireSRWLockExclusive(&m_lock);
			for (size_t b = 0; b < m_bufCount; ++b)
				if (m_bufs[b].p == p) { m_bufs[b].inUse = false; break; }
			ReleaseSRWLockExclusive(&m_lock);
		}

		size_t PoolBytes() const { return m_total; }   // in use and free, now
		size_t PeakBytes() const { return m_peak; }    // the most the pool held at once
		// every buffer freed (after Stop: nothing may be in use any more)
		void FreeAll()
		{
			for (size_t b = 0; b < m_bufCount; ++b) delete[] m_bufs[b].p;
			delete[] m_bufs;
			m_bufs = nullptr; m_bufCount = m_bufCap = 0; m_total = 0;
		}

	private:
		struct Buf { uint8_t* p; size_t cap; bool inUse; };
		Run(const Run&);
		Run& operator=(const Run&);

		void FreeBookkeeping()
		{
			delete[] m_threads; m_threads = nullptr;
			delete[] m_done; m_done = nullptr;
			delete[] m_held; m_held = nullptr;
		}
		// under m_lock: frees the largest free buffer; false when none is free
		bool DropOneFree()
		{
			size_t big = (size_t)-1;
			for (size_t b = 0; b < m_bufCount; ++b)
				if (!m_bufs[b].inUse && (big == (size_t)-1 || m_bufs[b].cap > m_bufs[big].cap)) big = b;
			if (big == (size_t)-1) return false;
			delete[] m_bufs[big].p;
			m_total -= m_bufs[big].cap;
			m_bufs[big] = m_bufs[--m_bufCount];
			return true;
		}
		bool GrowBufs()
		{
			const size_t cap = m_bufCap ? m_bufCap * 2 : 16;
			Buf* nb = new (std::nothrow) Buf[cap];
			if (!nb) return false;
			for (size_t b = 0; b < m_bufCount; ++b) nb[b] = m_bufs[b];
			delete[] m_bufs;
			m_bufs = nb; m_bufCap = cap;
			return true;
		}

		static DWORD WINAPI ThreadProc(void* p)
		{
			Run& r = *(Run*)p;
			void* slot = nullptr;
			AcquireSRWLockExclusive(&r.m_lock);
			for (;;)
			{
				// the next item, once its cost fits beside what is reserved (or nothing is: an item over the budget runs alone)
				while (!r.m_stop && r.m_next < r.m_n && r.m_reserved && r.m_reserved + r.m_cost[r.m_next] > r.m_budget)
					SleepConditionVariableSRW(&r.m_cv, &r.m_lock, INFINITE, 0);
				if (r.m_stop || r.m_next >= r.m_n) break;
				const size_t i = r.m_next++;
				r.m_held[i] = r.m_cost[i];
				r.m_reserved += r.m_cost[i];
				ReleaseSRWLockExclusive(&r.m_lock);
				// a prepare must not throw (ui_art.cpp's catches everything); should one escape anyway, it must not end the process
				// (std::terminate): the item is handed over as the prepare left it
				try { r.m_prepare(r.m_ctx, r, i, &slot); }
				catch (...) {}
				AcquireSRWLockExclusive(&r.m_lock);
				r.m_done[i] = 1;
				WakeAllConditionVariable(&r.m_cv);
			}
			ReleaseSRWLockExclusive(&r.m_lock);
			if (r.m_fini && slot) r.m_fini(r.m_ctx, slot);
			return 0;
		}

		size_t m_n;
		unsigned m_workers;
		size_t m_budget;
		const size_t* m_cost;
		PrepareFn m_prepare;
		FiniFn m_fini;
		void* m_ctx;
		SRWLOCK m_lock;
		CONDITION_VARIABLE m_cv;
		size_t m_next, m_reserved;               // under m_lock
		bool m_stop;                             // under m_lock
		bool m_stopped;                          // the caller's thread only
		volatile LONG* m_done;                   // under m_lock
		size_t* m_held;                          // under m_lock: each item's reservation still held
		HANDLE* m_threads;
		void* m_inlineSlot;
		Buf* m_bufs;                             // under m_lock
		size_t m_bufCount, m_bufCap, m_total, m_peak;
	};

	// the decode threads for a machine: min(4, logical processors - 1), 0 on one processor
	inline unsigned DefaultWorkers()
	{
		SYSTEM_INFO si;
		GetSystemInfo(&si);
		const unsigned n = si.dwNumberOfProcessors > 1 ? (unsigned)si.dwNumberOfProcessors - 1 : 0;
		return n < 4 ? n : 4;
	}
}
