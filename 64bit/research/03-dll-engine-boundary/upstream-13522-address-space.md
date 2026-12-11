# Upstream #13522 (shared zero block for empty 2D database tables): what it does for our routes, measured

Ticket 0461 (account B, 2026-11-17). Follows `upstream-fix-batch-1.md` section 3 (one-off 9020: the PR read, the
writer check, a measurement plan) and `upstream-fix-batch-2.md` 2.8 item 3 (one-off 9075: "worth a measurement ticket
for i0"). Scope: whether the PR applies to the stock route (the 32-bit `-ia` pin DLL in the 32-bit EXE) and to the
product path (the proxy in the EXE, the DLL in the 64-bit server), one A/B measurement on a test machine, and a
recommendation for the next pin batch.

## 1. What the PR changes [C, PR text and diff read 2026-11-17]

- **State**: open, head `85b2e7bc4` on base `ac3b46ec2` (after 5.4.8), last updated 2026-10-31; two review comments,
  no review decision. Fetched into the fork clone as `refs/pr/13522` (no branch, nothing pushed). The diff
  `ac3b46ec2..85b2e7bc4`: 11 files, +269 lines, SHA-256 `2B6E80B4...58E5` (19,816 B, kept as
  `F:/c5-64bit-work/0461/pr13522-ac3b46ec2-85b2e7bc4.patch`).
- **Mechanism**: `CvDatabaseUtility::Initialize2DArray` gives every database entry a dense `[rows][columns]` block
  for each of 92 yield tables (building, belief, policy, trait, corporation, event choice, improvement, feature,
  terrain, tech, unit). The PR calls a new `CvDatabaseUtility::Share2DArrayIfZero` at the end of the 12
  `CacheResults` functions that fill them: a table whose values are all 0 is freed and pointed at one shared,
  reference-counted all-zero block of the same shape. The shared block is made with `VirtualAlloc` (zeroed pages; only
  the row pointers are written) and then set `PAGE_READONLY` with `VirtualProtect`, so a later write through a shared
  table faults at once instead of changing every entry that shares it. `SafeDelete2DArray` releases one reference;
  the last one frees the block.
- **Values**: the shared block has `Initialize2DArray`'s layout (row pointers, then rows), so every read returns the
  same value as the dense zero block, row-pointer getters included. No save-format change, no game-result change
  expected (the PR's 64-bit check: 0 mismatches over 91.8 million values; reviewer JohnsterID: game state equal to
  master on the turns compared).
- **Upstream's numbers** (not ours): PR author, VP + EUI files: 44.7 MB dense, 41.5 MB freed; VP + 24 mods: 389 MB
  freed. Reviewer JohnsterID on the 32-bit DLL (VC9 Release, huge map, 12 AI, CP + VP only): private bytes about 48 MB
  lower at the first turn after loading a turn-100 save, about 55 MB lower 30 turns later; right after loading a
  turn-150 save free address space +46 to +48 MB, largest free block +53 to +56 MB, committed -42 MB; after 15-30
  turns of play the free address space was the same as master's while committed stayed 45-55 MB lower (the CRT heap
  keeps the freed blocks reserved and reuses them). Reviewer schnetziomi5 proposed a lazy variant (allocate a table only
  on its first non-zero write) and `const` members; not in the PR.

## 2. Does it apply to our routes [C unless marked]

- **Cherry-pick onto the pins**: `git merge-tree --write-tree --merge-base ac3b46ec2 <pin> 85b2e7bc4` (a simulated
  cherry-pick of the single commit) is clean on the i0 pin `26234371e` and on the x64 pin `04b1211b8` (2026-11-17).
  `git apply` of the PR diff onto `git archive 26234371e` + `ia-ee893bc18-440878983.patch` is clean (arm B below).
- **Writer check on the current i0 pin** (the 9020 script's method, on the pin + ia + PR tree): the 55 member names the
  PR shares are written 96 times, all inside a `CacheResults` function, as on 5.4.8 and on the PR's base. So the pin
  batches since 9020 (batch 1, batch 2, the -ia instruments) added no writer [C, regex over `CvGameCoreDLL_Expansion2/
  *.cpp`; writes through a returned row pointer are not covered by the regex; the PR's own check says the 22 row-pointer
  getters only read].
- **Stock route** (the 32-bit DLL in the 32-bit EXE): applies. These tables live in the DLL's heap inside the EXE's
  4 GB (LARGEADDRESSAWARE) address space, which is the stock route's main crash limit (`upstream-fix-batch-2.md` 2.8;
  9074's Marathon T1100 failures, `research/08-performance/marathon-stress-t2000.md` 4.1). Measured in section 3.
- **Product path**: the DLL runs in the 64-bit server, where address space is not short; the PR would still cut the
  server's commit by the freed tables (8-byte row pointers there, so somewhat more than in 32-bit) [I, not measured].
  The proxy in the EXE builds no database tables: `proxy/` has no `CvDatabaseUtility`, `Initialize2DArray` or
  `CacheResults` (grep, 2026-11-17), so the EXE's address space on the product path is unchanged by the PR [C].

## 3. Measurement

**Builds.** Arm A = the pin's instance-aware build `i0ship-26234371-ia` (SHA-256 `3C2F47DA...A06C`, 17,475,584 B,
`deps/i0.lock` `instance`; what the testbed instances carry). Arm B = the same recipe plus the PR: `git archive
26234371e`, `git apply` of `ia-ee893bc18-440878983.patch`, `git apply` of the PR diff, version stub
`Release-5.4.8-39-g26234371e+ia440878983+pr13522-85b2e7bc4 Copy`, `build_vp_clang.py --config release` (clang-cl
19.1.7, LTO; 2026-11-17 02:19-02:27 EST on the workstation under `quietlock.py run`): SHA-256 `692DD774...AA1F`,
17,478,656 B (+3,072 B), kept in `F:/c5-64bit-work/0461/armB/` (with its PDB) (build script
`server/evidence/0461/build_arm_b.py`; not repeatable byte for byte, as every 32-bit build). A was not rebuilt:
the two builds differ also in the embedded source path and build time (`headless-and-parallel-testing.md` 6.1b), which
does not move memory by megabytes.

**Job.** `tools/testbed/jobs/addrspace_ab.py` (new, this ticket): for each arm in an interleaved order, the arm's DLL,
the save `TB-HUGE_0350` (Huge Continents, turn 350, SHA-256 `C499D3C6...88C3`; testbed database `BD9B8AA1...DD6F`), and an address-space trace of the 32-bit
process every second with `shell/tools/addrspace.py` (private bytes, committed, reserved, free, free below 2 GB, the
largest free block). Two modes: in the game (`--headed`: set-dll in the job's instance, launch, in game, snapshots at
load and after each group of AI turns, stop, restore by hash) and `--headless` (the 32-bit headless host c5h through
`hostruns.py`, AI logging off, the save continued to `--to-turn`). Summary: `server/evidence/0461/summarize.py`.

### 3.1 Headless host (c5h), oldpc, 2026-11-17 [L]

oldpc had no logged-on session from at least 02:03 EST, so headed jobs were held; the DLL side was measured first in
the 32-bit headless host, which loads the same DLL, database and save without the EXE. Job `20261117-023038-bbe0`
(02:30-02:41 EST; GPU driver 32.0.16.1088 since 01:40, not relevant to a headless run), order A,B,B,A,A,B, turn 350 ->
360, one sample per second; evidence `server/evidence/0461/headless-20261117-023038-bbe0/`, summary
`server/evidence/0461/headless-summary.txt`. Mean of 3 runs per arm (sd, range):

| point | metric | A (pin -ia) | B (+ #13522) | B - A |
|---|---|---|---|---|
| after load (last sample before play) | private bytes | 271.0 MB (sd 23.9) | 228.1 MB (sd 24.6) | **-42.9 MB** |
| | free address space | 3635.7 MB | 3683.0 MB | **+47.3 MB** |
| turn 360 (10 AI turns later) | private bytes | 339.1 MB (sd 24.5, 322.8-367.3) | 269.1 MB (sd 3.3) | **-70.0 MB** |
| | free address space | 3565.7 MB | 3627.5 MB | **+61.7 MB** |
| whole run | peak private (tbmon, 0.5 s) | 368.0 MB (366.2-369.9) | 315.3 MB (312.9-319.3) | **-52.7 MB** |
| | min free address space | 3535.2 MB (3534.0-3536.2) | 3624.1 MB (3624.1-3624.2) | **+88.9 MB** |
| | seconds per AI turn | 7.3 | 7.3 | 0.0 |

- The saving at load matches upstream's count for CP + VP (41.5 MB) and JohnsterID's EXE numbers at load (+46 to
  +48 MB free) [L]. The "after load" point is noisy (sd 24 MB in both arms): it falls on whatever sample preceded the
  first turn; the ranges of A and B overlap there, the means differ by the expected amount. At turn 360 and over the
  whole run every B run is better than every A run (ranges apart).
- In the headless host the free-space gap did **not** close over 10 turns (+62 MB at turn 360, +89 MB at the run's
  worst point), unlike JohnsterID's EXE runs, where free address space was equal to master's after 15-30 turns. The
  host's heap is not the EXE's, so this does not settle the EXE question [I].
- **50 turns** (job `20261117-024419-e245`, 02:44-03:13 EST, order A,B,B,A, turn 350 -> 400, one sample every 2 s;
  evidence `server/evidence/0461/headless-20261117-024419-e245/`, summary `headless-50turns-summary.txt`) [L]. At each
  ten-turn checkpoint, mean of 2 runs per arm (every run of an arm within 1 MB of the other except B's free space, sd 11):

  | turn | private B - A | free address space B - A |
  |---|---|---|
  | 360 | -43.7 MB | +47.3 MB |
  | 370 | -54.3 MB | +39.4 MB |
  | 380 | -52.1 MB | +39.4 MB |
  | 390 | -51.9 MB | +39.4 MB |
  | 400 | -53.5 MB | +39.4 MB |

  So in the headless host the saving holds for 50 turns: about 52 MB less private memory and 39 MB more free address
  space; the heap did not hand the freed space back to later allocations within that time, contrary to what
  JohnsterID saw in the EXE. Whole-run extremes say little here: B's highest private and lowest free sample came after
  the turn-400 checkpoint, in the host's teardown (s 427 of 429, the moment of the exit crash below), and A's came during play
  (s 155 and 300 of 431); tbmon's 0.5 s peak private is -49.8 MB (A 387.4, B 337.6). The 2 s trace's "load" point
  is not usable in this job (one A sample fell inside the load). Turn time 8.3 s per AI turn in both arms.
- The largest free block in c5h is the untouched region above 2 GB (about 1.9 GB) in both arms: it says nothing here.
  In the EXE the largest block is the number that matters (the stock route's crashes end at 1-3 MB, upstream #13254;
  9074's T1100 probes 32-45 MB above 2 GB): only the game run (3.2) measures it.
- Turn time is unchanged (7.3 s per AI turn in both arms; not a timing claim, the job was not quiet).
- **Side finding [L]: c5h with the `-ia` pin DLL ends every run with host exit 0xC0000005 after the target turn's
  checkpoint** (11 of 11 runs over the three jobs, both arms: `"failed", "error": "host exit 3221225477"` 1-2 s after the turn-360
  checkpoint). All 10 turns were played and timed in every run, so the measurement stands; the testbed's headless series
  use the plain pin DLL, not the `-ia` one. Cause (ticket 0484, 2026-11-17, [C, dump]): MemoryImports of the `-ia` build
  leaves the allocator import slots pointing into the game DLL, and c5h's `FreeLibrary` at shutdown makes the next allocation
  call freed code; the reports written after it are lost, play outputs are not; fixed in `hostruns.py` with
  `--keep-dll-loaded` (`headless-host.md` section 5). *Corrected 2026-11-17; it read "Cause not investigated (the `-ia`
  instruments at the host's teardown are the first suspect [I])".* Each run also logged one assert, `CvGame.cpp:6003 "Failed to generate diplo response query"`, in
  both arms alike.

### 3.2 In the game (the EXE), oldpc

*(2026-11-29, ticket 0929: measured since; the result of this job is in `upstream-fix-batch-4.md` section 5: at load
private -46.0 MB, free +66.3 MB, largest free block +60.3 MB; after 10 turns -42.9 / +48.1 / +26.8 MB. The paragraph
below is the state of 2026-11-17.)* **Not measured yet.** oldpc was restarted by Windows Update at 02:04 EST (MC, 2026-11-17) and nobody was logged on, so
headed jobs were held. The job is queued as `20261117-031426-7498` (submitted 03:14 EST at commit 0b0c33105, `--headed`,
order A,B,B,A, the save loaded, 30 s rest, a snapshot, then 5 AI turns + snapshot twice; the trace every 5 s; the
instance's DLL restored by `set-dll` and the standard files by hash at the end). The first attempt
`20261117-024112-afc6` was cancelled before it started, to keep one job per queue place while the 50-turn headless job
ran. The MC runs it once the owner logs on to oldpc; read its `out/addrspace_ab.json` with
`python -I server/evidence/0461/summarize.py <file>` (labels `load`, `turns-1`, `turns-2`). It answers the two things
the headless host cannot: the largest free block of the EXE (the stock route's real limit) and whether the EXE's heap
gives the freed space to later allocations (JohnsterID: free equal after 15-30 turns, committed still 45-55 MB lower).

## 4. Recommendation for the next pin batch

MC reading, not a decision [I]:

- **Take #13522 into the next i0 pin batch, on both pins** (`i0-ship` and `x64`, one cherry-pick `-x` of `85b2e7bc4`,
  clean on both, section 2), provided the EXE job of 3.2 shows the same direction (no less free address space or largest
  free block with B at load or after 10 turns). It costs nothing in game results (values identical, writer check holds on
  the pin), nothing measurable in turn time, and gives the stock route about 43-54 MB less private memory and 39-47 MB
  more free address space in the DLL's host with CP + VP alone (3.1), more with mod sets (upstream: 389 MB with 25
  mods). The x64 pin takes it for one source (the x64 branch takes every i0 commit) and saves commit in the server; it
  changes nothing for the EXE on the product path.
- **Checks in the batch**: the save test (`run_d10.py`, x86 = x64; values are read identically, so it should pass
  unchanged); one stock-route game of a few turns on a late save in the EXE (the read-only pages fault at once on any
  write we missed); a grep of every new pin commit for writes to the 55 shared names (`writercheck.py`'s regex, kept in
  `server/evidence/0461/`).
- **Risks**: (a) a future commit of ours or upstream's that writes one of these tables crashes at once (by design; the
  writer check in each batch guards it); (b) upstream may merge a different form (schnetziomi5's lazy allocation and
  `const` members): then replace ours with upstream's at the following pin change, which conflicts only in these 11
  files; (c) the PR is open and unreviewed by the maintainers: carrying it is our choice, not upstream's.
- **Not a reason to wait**: the `-ia` DLL's exit crash in c5h (3.1) happens in both arms and is not caused by the PR.

## 5. Not verified

- ~~The EXE (3.2): the largest free block and private bytes of `CivilizationV_DX11.exe` with each arm; queued, not run.~~
  Measured 2026-11-17 by ticket 0497 (`upstream-fix-batch-4.md` section 5; pointer added 2026-11-29, ticket 0929).
- Game results with B: no save test or game-result comparison was run (the values are read identically by construction
  and by upstream's 64-bit check; the turn times matched to 0.1 s).
- The headless numbers rest on 3 runs per arm (10 turns) and 2 runs per arm (50 turns), one save, CP + VP only, AI
  logging off; larger mod sets were not tried.
- ~~The cause of c5h's exit crash with the `-ia` DLL (3.1).~~ Found by ticket 0484 (`headless-host.md` section 5).
- The x64 server's commit with the PR (the product path's only effect) was not measured.

Files: `tools/testbed/jobs/addrspace_ab.py` (the job), `server/evidence/0461/` (results of both headless jobs,
`summarize.py`, the summaries, and the ticket's helper scripts `build_arm_b.py`, `mergecheck.py`, `writercheck.py` with
`members.txt`; they name the workstation's scratch paths of 2026-11-17).

## 6. The revised #13522 (upstream e789f930d, `Lazy2DArray`) against our pinned form (ticket 0929, 2026-11-29)

Ticket 0929 (account A, impl-0929, branch `task-0929-revised-13522-eval`). On upstream PR #13708 schnetziomi5 proposed a
lazy form of #13522 (point each table at a global zero block from the start, allocate on the first non-zero write,
const members); msw1age rewrote #13522 that way the same day. This section compares the rewrite with the form our pins
carry (5.4.8 pick 71381245e of `85b2e7bc4`; on VP 5.5 the i0 commit **9a28b7cf2**, on both 5.5 pins: i0 8f588d2ea,
x64 79e4e8100).

### 6.1 What the revised PR is [C, fetched 2026-11-29 21:30 EST]

- `refs/pull/13522/head` = **e789f930da69b7c082f9d2acbe95aa25d15706b6** (msw1age, 2026-11-29 12:59 -0800), ONE commit
  on upstream's `Release-5.5` b0bce8c2f (the old 5.4.8-based `85b2e7bc4` is no longer the PR head). 22 files, +350
  -475; `git show` SHA-256 `2d4215db...8e13` (95,509 B; kept outside git at
  `C:/c5-64bit-work/0929/inspect/pr13522-rev-e789f930d.patch`).
- **Mechanism.** A class `Lazy2DArray` (declared in `CvInfos.h`, defined in `CvDatabaseUtility.cpp`) replaces the
  `int**` member of each per-entry yield table (93 fill sites, 56 member names, in building, belief, policy, trait,
  corporation, event choice, improvement, feature, terrain, tech and unit entries). `CvDatabaseUtility::Initialize2DArray(Lazy2DArray&, ...)`
  (same call shape as before) calls `Init(rows, cols)`, which points the table at a zero table shared by every table of
  that shape (a `std::map<pair<rows, cols>, int**>`, allocated on first use with the old dense layout,
  `Initialize2DArray(int**&)`, which is now `static`). `Set(i, j, v)` ignores a 0 while the table has no block of its
  own; the first non-zero value allocates the table's own dense block (same layout) and repoints it. `Add` covers the
  `+=` sites. Reads go through `operator const int* const*()`, so `table[i][j]` and the row getters (now returning
  `const int*`) read exactly as before. The destructor frees the own block (the 93 `SafeDelete2DArray` calls and the
  `NULL` initialisers go); `CvGlobals::uninit` frees the zero tables once (`Lazy2DArray::FreeZeroTables`, after the
  last info container). Private copy constructor and assignment (declared, never defined).
- **Differences from the pinned form that matter to us** [C, by reading both]:
  - No dense block is ever made for an all-zero table, so there is no allocate-then-free at load: the pinned form makes
    every table dense first and frees about 92 % of them at the end of each `CacheResults` (0461: about 45 MB made,
    41.5 MB freed on CP + VP 5.4.8). In the 32-bit EXE the freed blocks stay with the CRT heap (section 1, JohnsterID's
    15-30 turn observation); the lazy form never takes them.
  - **Write protection is by the compiler only.** The pinned form's shared blocks are `VirtualAlloc` pages set
    `PAGE_READONLY`: a missed writer faults at once. The revised zero tables are ordinary heap blocks; a write that gets
    past `const` (a `const_cast`, a C cast) would silently change every table of that shape. Today no such write exists
    (6.2), and `Set` is the only way to write.
  - One-row tables are covered too (the pinned form skipped tables of fewer than 2 rows: their row length cannot be read
    back from the layout), and the zero tables are not reference counted but live until `CvGlobals::uninit`.
  - Per table the member grows from one pointer to four words (16 B on x86, 32 B on x64); with the 93 tables of a few
    thousand entries that is well under 1 MB [I, not counted].
  - The read path is unchanged: the conversion operator is inline and returns the one stored pointer, as the `int**`
    member was read [I, codegen not compared]; the x64 release DLL is 5,120 B smaller (6.3).

### 6.2 On our pins: branches and static checks [C, 2026-11-29 21:3x EST]

Own `--shared` fork clone `C:/c5-64bit-work/0929/fork` (`server/evidence/0929/fork_setup.sh`); local branches, handle
identity (D329), **not pushed**:

| Branch | Base | Commits | Result |
|---|---|---|---|
| `zero-lazy-0929-i0` | i0 pin 8f588d2ea | `git revert 9a28b7cf2` (b60ca0255), `git cherry-pick e789f930d` (1e1c52b05) | clean, no hand edit |
| `zero-lazy-0929-x64` | x64 pin 79e4e8100 | the same: revert ccf6d1a08, pick **0823c18f0** | clean (auto-merge in 6 files), no hand edit |

(`server/evidence/0929/make_branches.sh`.) Static checks on both trees (`server/evidence/0929/sitecheck.py`,
`compare_sets.sh`): 93 `Initialize2DArray` calls outside `CvDatabaseUtility`, every one on a `Lazy2DArray` member (56
names); no `Share2DArrayIfZero` left; no `const_cast` in the PR's diff and none on a table or row getter in the tree; no
subscript write (`m_x[i][j] =`, `+=`, `++`) to a `Lazy2DArray` member; the only `int**` members left are the zero/own
pointers inside the class and five game-state tables of `CvTeam` (not database tables). Every member name the pinned form
shares (94 `Share2DArrayIfZero` calls, 84 file/member pairs) is a `Lazy2DArray` now; the revised form adds
`m_ppiGreatPersonExpendedYieldEraScaling`.

### 6.3 Check 1: every value equal over VP 5.5's whole database [L, 2026-11-29 21:51 EST]

Neither 0461 nor upstream left a compare we could run (upstream's 91.8-million-value check is described in the PR, not
published), so this ticket wrote one. Two local scratch branches add a test-only registry and dump to
`CvDatabaseUtility.cpp` (never pushed; the hunks are `server/evidence/0929/dump-0929-pin.patch` and
`dump-0929-lazy.patch`): every 2D table registers when it is initialised (pinned form: both
`Initialize2DArray(int**&)` overloads, keyed by the member's address, removed in `SafeDelete2DArray`; revised form:
`Lazy2DArray::Init`, removed in the destructor), and at the first `CvGame::doTurn` the DLL writes, in fill order, each
table's shape and every non-zero value, read through the member itself (pinned: the `int**`, shared block or not;
revised: the class's `const int* const*` conversion). Equal shapes, order and non-zero values mean every value is equal.
Builds: x64 `fast` (`build.py --unlocked --config fast`), pin + dump `970967d3...`, revised + dump `22845b29...`, each in
the pin's server layout (0939's `srv/bin`, server.exe `8740c8bf...`). Games (`server/evidence/0929/run_dumps.sh`,
`server/run_server.py`, `C5_RELEASE=Release-5.5`, the descriptor's test database `d27ffe6b...` = CP + VP + EUI of the
5.5 tag): a new game (Continents Tiny fixed seed, 1 turn) and the huge save `VP55-HUGE_0350-B` (`87fbdfec...`, 350 ->
351).

| Game | Tables | Values | Non-zero | Null tables | Pinned = revised |
|---|---|---|---|---|---|
| new game | 10,048 | 10,689,365 | 1,991 | 0 | **IDENTICAL** (12,040 lines) |
| huge save | 10,048 | 10,689,365 | 1,991 | 0 | **IDENTICAL** |

All four dump files are byte-equal (SHA-256 `ba721542...bf32`), so the loaded save reads the same tables as the new
game. 443 of the 10,048 tables hold a value (4.4 %); 14 shapes (rows x 17 yields mostly, two x 8);
`server/evidence/0929/out/check1-*.txt` has the outputs and the shape histogram (`dbcount.py`). At 4 B a value the
dense tables are 42.8 MB of values on VP 5.5 (plus row pointers), the size 0461 and upstream gave for 5.4.8.
Negative tests of the compare (`dumpcmp_negative.sh`): one value changed, one table line dropped -> DIFFERENT (exit 1);
no END line -> exit 2.

### 6.4 Check 2: game identity, x64 release against the pin's release [L, 2026-11-29 21:53-21:57 EST]

Builds: the pin = 0939's plain release DLL of 79e4e8100 (`2f55b11b...`, copied by hash into this ticket's folder); the
revised form = `tools/x64-dll/build.py --src <zero-lazy-0929-x64 worktree> --unlocked --config release --shorten`
(release, LTO, link 330.7 s, peak 9.6 GB, narrowing 799 sites, 0 new; **`8f3055d01a4738f21071c58e6b0330def6f0e1b5cc342c488f4201653a5570f6`,
16,674,816 B**, 5,120 B smaller than the pin's 16,679,936 B; version "Release-5.5-43-g0823c18f0a Clean"). Both in a
copy of the pin's server layout. `tools/x64-dll/pgo/identity.py --sets G,L,S --release Release-5.5` (the PGO identity
windows, seeded or fixed saves; `server/evidence/0929/out/check2-identity.log`):

| Window | Rows | pin = revised |
|---|---|---|
| G `VP55-HUGE_0350-B` 350-355 | 56,752 in 15 tables | **IDENTICAL** |
| L `HI-0771-LC21B55-T200` 200-210 | 64,684 in 16 tables | **IDENTICAL** |
| S Continents Standard fixed seed 0-50 (new game) | 20,249 in 16 tables | **IDENTICAL** |

The row counts equal 0939's pin runs (section 15 of `../08-performance/speedup-p1-pgo.md`). Like with like (D164):
headless x64 against headless x64. The 32-bit side's identity is not run separately: the dumps (6.3) show the DLL
reads the same values, and x86 = x64 is the save test's job at the pin move.

### 6.5 Upstream's own numbers agree with ours [C, PR text read 2026-11-29 22:0x EST]

The revised PR's description (state open, base master, `mergeable_state` clean, 1 commit; schnetziomi5's review comment
of 2026-11-30 00:14 UTC: "Now it looks good to me") counts, on VP 5.5 CP + VP, **443 of 10,048 tables** holding a value
(42.1 MB of 45.5 MB in 32-bit never allocated), the same counts as our dump (6.3), and with 24 more mods 1,349 of 31,536
tables (434.8 MB never allocated). Its tests: clang-cl `-m32` release and VC9 compile; a 64-bit dense-copy compare
over 109.7 million values per pass with 25 mods; a seeded-fault check. It says: **"Not tested: the 32-bit DLL in a
game. I have not measured the heap or the address space for this version either."** That gap is what 6.6 measures.

### 6.6 Check 3: memory

**Method.** Like with like, interleaved pin, revised, revised, pin; memory only (MC #23550: on the workstation, each arm
after a quiet `quietlock.py check` until 23:30 EST, then labelled "workstation, not quiet (memory only)"; private bytes,
commit and address space compared, working set only reported).
- *Product route (the server):* `server/evidence/0929/srvmem.py`: `run_server.py --load VP55-HUGE_0350-B --turns 360`
  with each x64 release DLL in the pin's layout, psutil every 0.05 s on server.exe, phases from the server's own time
  stamps ("loaded game at turn", "turn loop: reached turn"): the peak while the database is cached and the save loads,
  the value right after the load, the peak while 10 AI turns play, and the value at the last turn.
- *Stock route (the EXE):* `server/evidence/0929/exe_ab.sh` on a VP 5.5 mods-form instance (hidden launch): the -ia
  pair of 6.7a in the instance's Community Patch mod (`provision.py set-dll`, back by hash), a copy of the save,
  `frontend.py prepare --mods cp,vp,eui --load`, in game, 30 s, `shell/tools/addrspace.py --json` snapshot; then
  `Game.SetAIAutoPlay(5, active player)` on the main thread (`autoplay.lua`) twice, each followed by 30 s and a
  snapshot; a trace every 5 s (`addrspace.py --csv`); `cli.py stop` with the human-turn hook. 0461's points (load,
  +5, +10 turns), autoplay in place of the testbed's turn ends (VP 5.5's leader screens stall `turns.py`, runbook 3.5).

**A crash on the first try** [L, C, 2026-11-29 22:31 EST]: the driver's test run (run 0, the PIN arm, so today's pin,
not the change) on c5h-55-c crashed while the in-game UI loaded the Huge save: "Game Crash" 0xC0000005 at
`CivilizationV_DX11.EXE+<offset, local only (D202)>` (file offset; VA 0x52014D; EXE build 26577625; read of 0xd9c0d318 in free address
space, through an EXE function called from Lua), below-2 GB free 41 MB, private 2,002 MB. Filed as
`tracker/issues/0956-exe-crash-ui-load-huge55.md` (placeholder, COMMON 26); evidence `F:/c5-64bit-work/0929/crash-run0/`
(full dump). Not root-caused here (D185: open, see the bug). At the fault the process was NOT out of address space
(free 1,354 MB, largest free block 1,293 MB), but below 2 GB only 41 MB were free (largest 10.9 MB): an allocation the
EXE needs below 2 GB is the next suspect [I] (MC #23591). The next three loads of the same save (below) reached the map.

**The EXE (stock route)** [L, 2026-11-29 23:00-23:38 EST, c5h-55-c lent by MC-B until 23:50 (#23603), EXE 26577625,
VP 5.5 mods form + EUI, `VP55-HUGE_0350-B` copy, hidden launch; "workstation, not quiet (memory only)": 5-7 heavy jobs
of other teams registered at each arm]. Runs: 1 pin (-ia `c90f8bc6...`), 2 revised (-ia `1045e5af...`), 3 revised; the
fourth (pin) was dropped to keep MC-B's stop, so pin n = 1. Run 1's +5-turn snapshot was taken at once after the
autoplay end (no 30 s rest: the driver had a parse bug, fixed before run 2). In game after 202-238 s; 5 autoplay turns
176-191 s. MB (`server/evidence/0929/out/exe/summary.txt`):

| Point | Metric | pin (run 1) | revised (runs 2, 3) | revised - pin |
|---|---|---|---|---|
| load (turn 350) | private | 2,049.2 | 2,059.6 / 2,030.5 | -4.1 |
| | largest free block | 1,185.4 | 1,167.0 / 1,223.3 | +9.8 |
| | free below 2 GB | 32.0 | 39.4 / 40.8 | +8.1 |
| +5 turns (355) | private | 2,132.8 | 2,127.0 / 2,121.5 | -8.6 |
| | largest free block | 1,065.9 | 1,049.8 / 1,106.0 | +11.9 |
| +10 turns (360) | private | 2,145.3 | 2,140.1 / 2,146.7 | -1.9 |
| | largest free block | 1,033.9 | 1,049.8 / 1,081.8 | +31.8 |
| | free below 2 GB | 33.9 | 38.7 / 39.5 | +5.2 |
| whole trace | peak private | 2,176.7 | 2,171.4 / 2,166.2 | -7.9 |
| | lowest largest free block | 1,033.9 | 1,033.6 / 1,049.8 | +7.7 |

Reading [L for the numbers, I for the reading]: **no difference beyond the noise**: every revised - pin difference
in private bytes and the largest free block is smaller than the spread between the two revised runs themselves (29 MB
private at load, 56 MB largest block at load). So the revised form keeps the saving the pinned form has over the dense
tables (0497: -43 to -46 MB private, +27 to +60 MB largest block against no #13522, on 5.4.8); it does not add a
measurable one in steady state, which is what the design predicts (both end with the same 443 own tables and one zero
table per shape; the pinned form's extra is a transient dense allocation that the heap reuses). Free address space below
2 GB was 5-8 MB higher in every revised sample (37-43 MB against 30-34 MB): a hint, not a result (pin n = 1).

**The server (product route)** [L, 2026-11-29 23:40-23:53 EST, workstation, not quiet, 5 heavy jobs registered],
`srvmem.py`, huge save 350 -> 360, order pin, revised, revised, pin (`server/evidence/0929/out/srvmem/`). MB:

| Metric | pin (2 runs) | revised (2 runs) | revised - pin |
|---|---|---|---|
| peak private while 10 turns play | 288.6 / 289.4 | 289.4 / 289.6 | +0.5 |
| private at the last turn | 277.3 / 273.6 | 276.3 / 287.5 | +6.5 |
| private right after the load | 171.5 / 152.9 | 192.6 / 138.3 | +3.3 |

The load phase was disturbed (the save loaded in 4 s in run 0 and in 44-58 s in runs 1-3 on the loaded machine, so the
load-point values vary by 50 MB inside each arm); the play peaks agree within 1 MB. **No difference in the server**
either [L]; the dense-then-free transient of the pinned form (about 43 MB on x64 at 4 B a value, plus row pointers) does
not raise the process's peak, which comes later in play. Not measured: the instant right after the database caching
(a counter in the DLL would be needed), larger mod sets (upstream: 434.8 MB never allocated with 24 more mods, where
the transient matters most in 32-bit).

### 6.7 Check 4 and 5: const correctness and the builds

- **Const.** The PR turns 23 row getters (`int* Get...Array(int i) const` -> `const int* ...`) and their six callers
  in `CvCity.cpp` (`GetPlotsBoostedByBuilding`) const; no `const_cast` is added (upstream master and our x64 pin both
  have 26, none on a table or getter: 6.2). Nothing our pins add on top of Release-5.5 (the carried i0 commits, the
  x64 layer, 0902/0926's Lua guards) takes a row as `int*`: the x64 release of 0823c18f0 compiled with 0 errors and 0
  new narrowing sites [C, 2026-11-29 21:44]; the 32-bit build: 6.7a.
- **No save-format change**: the tables are rebuilt from the database at every load and never serialised; the huge
  save loads to identical tables and identical games in both forms (6.3, 6.4).
- **"The DLL's unit tests"**: the fork has none (no test target in `CvGameCoreDLL_Expansion2` or `scripts/`); the DLL-side
  tests we have are build_all's smoke run (the DLL's info counts against the database), the identity windows (6.4) and
  the save test (D10) of a pin move. The smoke run: 6.7a.

### 6.7a The builds and the smoke run [L, 2026-11-29 21:38-22:20 EST, workstation, each through quietlock and the link place]

| Build | Tree | SHA-256 | Size | Notes |
|---|---|---|---|---|
| x64 release, revised | zero-lazy-0929-x64 0823c18f0 | `8f3055d01a4738f21071c58e6b0330def6f0e1b5cc342c488f4201653a5570f6` | 16,674,816 | `build.py --unlocked --config release --shorten`, stubs of `keep/pins-5.5`; link 330.7 s; narrowing 799 (0 new); "Release-5.5-43-g0823c18f0a Clean" (pin's 0939 build: 16,679,936) |
| x86 release, revised | zero-lazy-0929-i0 1e1c52b05 | `f0c09d973f5fdf558c8d7d6798228a03a6c20989ab3d3e7282f1dd92e6a47f67` | 13,479,424 | `build_vp_clang.py --config release` (clang-cl, LTO, link 340.6 s, `server/evidence/0929/x86_rel_linkplace.py`); **0 warnings**; "Release-5.5-30-g1e1c52b05e Clean" (pin's: 13,475,840) |
| x86 release -ia, pin | 8f588d2ea + `tools/release/ia/ia-8f588d2ea.patch` | `c90f8bc63bacb4b80bc0beca76c5524930837c1f75064b2369f88c68bb0fbe24` | 13,804,544 | for the EXE A/B only (Lua channel) |
| x86 release -ia, revised | 1e1c52b05 + the same patch | `1045e5af7276ea46fbd2622ca624498e4fdee4e0e1f7b07eb952e841c187aed5` | 13,808,128 | the same; the -ia patch applies unchanged on the revised tree |
| x64 fast + dump hooks | pin / revised | `970967d3...` / `22845b29...` | | check 1 only (6.3) |

Smoke run (`server/evidence/0929/smoke.sh`: `tools/x64-dll/smoke-host/run_smoke.py` with 0939's smoke host and stubs of
79e4e8100 and the 5.5 test database) on the pin's and the revised x64 release: both rc 0, 43 playable civilizations, 120
minor civs, every info count equal; the two outputs differ only in paths and pointer values
(`server/evidence/0929/out/check5-*`). Trap: `run_smoke.py --host` takes the host's folder, not `smoke_host.exe`
(FileNotFoundError otherwise).
Trap (2026-11-29 [L]): 0766's instruments patch `tools/d10/evidence/0766/ia-b0bce8c2f-0766.patch` (runbook 3.5b) does
not apply on the 5.5 i0 pin 8f588d2ea (CvGame.cpp, Lua/CvLuaSupport.cpp/.h; `git apply -3` finds no blobs in a
`--shared` clone and fails on every file, `server/evidence/0929/ia_apply3.sh`); the pin's own -ia patch is
`tools/release/ia/ia-8f588d2ea.patch` (ticket 0825, `tools/release/iapatch.py` picks it), applied with
`git apply --whitespace=nowarn` (MC #23545).

### 6.8 Pin-move proposal for the MC (after beta 6; not done by this ticket)

(2026-12-04: carried out by ticket 0960 on the 0.1b6h1 pins, with more fixes and the speed packages: 6.11.)

Recommendation [I]: move both pins to the revised form at the next pin change. It reads every value the pinned form
reads (6.3), plays identical games (6.4), compiles clean in both toolchains with the stricter const (6.7), needs no save
change, is the form upstream's reviewer has accepted (6.5), and (6.6) does not give back any of the saving. Steps, in the
order the earlier pin moves ran them (0939's for 79e4e8100, `upstream-fix-batch-2.md` section 4.6, and 0914's):

1. **Fork.** Push (MC, after the D329 author check) the two local branches of 6.2 or re-make them on the then-current
   pins with `server/evidence/0929/make_branches.sh` (revert of 9a28b7cf2, pick of e789f930d; both clean today; the
   pick keeps msw1age as author, the revert is ours). Alternatively, when the pins are rebuilt from Release-5.5 anyway,
   carry e789f930d in 9a28b7cf2's place (then no revert). If upstream merges #13522 before the move, take master's
   merge commit instead (D292's credited row becomes a plain upstream base).
2. **Locks.** `deps/i0.lock` and `deps/dll.lock` (commit, describe, the dll fingerprint by `src_fingerprint.py --git`;
   the x64 tree changes 22 files); `tools/release/series/carry.tsv` row 94 (`71381245e ... 85b2e7bc4 #13522`) to the new
   pick and upstream e789f930d; the i0 commit list of `deps/i0.lock` (line "batches 4-5: shared zero block (#13522)").
3. **-ia patch.** `tools/release/ia/ia-8f588d2ea.patch` applies unchanged on the revised i0 tree (6.7a): copy it as
   `ia-<new pin>.patch` with its README row (ticket 0825's rule).
4. **Model, purity, PGO.** `proxy/gen/regen_model.py --write` (the 23 getters are not engine interfaces; expected
   EQUAL [I]); the purity re-audit as 0923 did (the row getters' signatures change); the PGO retrain at the new pin as
   0914/0939 did (runbook 1.8; 22 changed files make the profile stale for the changed functions).
5. **Checks of the move.** The save test (D10, x86 = x64), the identity windows against the old pin (6.4's form),
   the smoke run; the dump compare of 6.3 needs no repeat unless the pick changes.
6. **Export.** Row 17 of `tools/export/evidence/0927/series.tsv` (`17 credit 9a28b7cf2 17-credit-shared-zero-block.txt
   #13522`) names the old pick and its credit text: see 6.9.

### 6.9 Upstream PR #13708 and the note for the owner

- #13708's DLL part (`pr-dll`, D292) carries #13522 as a credited commit, the old form (9a28b7cf2, export row 17). That
  form is no longer #13522: the PR head is now e789f930d, mergeable on master alone, with the reviewer's approval.
  **Recommendation [I]:** at the next pr-dll push (D314, with the x64 push) carry e789f930d in row 17's place with
  its credit text updated (msw1age's PR, schnetziomi5's design), so that #13708 shows the version upstream will review;
  or leave #13522 out through `leave-out.tsv` as D331 did for #13395, since #13522 no longer needs #13708 to land.
  The owner decides (the PR is the owner's, D322). Our pins and pr-dll keep the same tree either way only if the pins
  move as 6.8.
- A note the owner may post (on #13522 or #13708), D95-clean (no internal ids, project names or cherry-pick lines):
  `server/evidence/0929/upstream-note-draft.txt`. Nothing was sent.

### 6.10 Not verified (ticket 0929)

- The EXE A/B has pin n = 1 (run 0 of the pin crashed in the UI load, run 4 dropped for the instance's window) and ran on
  a busy workstation; a quiet n = 2 + 2 (or the testbed's `addrspace_ab.py` on oldpc with the -ia pair of 6.7a) would
  settle the 5-8 MB below-2 GB hint.
- Larger mod sets (where upstream counts 434.8 MB never allocated) and the instant right after the database caching
  were not measured; 0461's pre-#13522 arm was not rerun on 5.5.
- The x86 = x64 save test (D10) on the revised trees, the PGO retrain, the model and purity steps: the pin move's
  (6.8), not run here. The 32-bit identity was not run separately (the dumps of 6.3 are x64).
- The crash of 6.6 (bug placeholder `0956-exe-crash-ui-load-huge55.md`, 0956 at the merge) is not root-caused.
- Nothing pushed to the fork; the branches of 6.2 and the scratch trees live in `C:/c5-64bit-work/0929/fork` (6.8 step 1).

### 6.11 The pin move (ticket 0960, 2026-12-04)

Ticket 0960 (account B, impl-0960, branch `task-0960-pins-revised-13522` from main 2bbb352ae, merged with main 19d56e0fc;
started 2026-12-04 11:58 EST, workstation; beta 7's take ran its heavy stages beside it). 6.8's steps on the pins of
hotfix 0.1b6h1 (x64 d351d20b3, i0 fa720bb48), plus the fixes and speed packages the MC added to the same move.
Scripts: `server/evidence/0960/` (copies of the work folder `C:/c5-64bit-work/0960/`).

#### 6.11.1 The fork branches [C, 2026-12-04 12:06-12:31 EST]

Own `--shared` clone `C:/c5-64bit-work/0960/fork` (`fork_setup.sh`; upstream's master and the PR heads fetched
12:0x). Local branches, **not pushed** (the MC pushes, D322); committer the public handle (D329) on every commit,
upstream authors kept, no cherry-pick lines; `make_branches.sh`, `fix_i0.sh`, `finish_x64.sh`, `pick_infokey.sh`,
`commit_lines.sh`.

Upstream state read 2026-12-04 12:1x (`gh api .../pulls/N`): #13725, #13732, #13733 **merged** into master on 2026-12-02
(squash commits 5475edfaf, 883644a4e, a9343f76b: taken in that form; 5475edfaf and a9343f76b have the PR heads' diffs
byte for byte, 883644a4e differs from head 25d210eaf only in hunk offsets); #13522 (head e789f930d), #13720 (fbf093eed),
#13728 (f967433c1), #13737 (799a725c3, azum4roll's question of 2026-12-01 unanswered) **open**, latest heads taken.
Update 2026-12-04 13:1x [C] (MC #30110): upstream **merged #13522** at 12:50 as master's squash commit e0be729c4 (parent
8f0e709b8); its patch-id `7bbcdd6f...` equals e789f930d's, and the two diffs differ in nothing but index lines and hunk
offsets (`check13522.sh`): the pick stays, and the pins now carry upstream master's form of #13522.

| Branch | Head | Commits on the old pin |
|---|---|---|
| `i0-0960-pin-move` | **bcbb674b1e416f6840023a8e717c3757e5cfa719** (`Release-5.5-40-gbcbb674b1e`, fingerprint v1 5ded03c5...b044 485 files) | fa720bb48 + revert of 9a28b7cf2 (62cd49e91) + e789f930d (a80797f08) + #13725, #13732, #13733 (e6a702786, 271a78219, 517076aaf) + #13720, #13728, #13737 (960d2018b, 0016d58a3, bcbb674b1); every pick clean |
| `x64-0960-pin-move` | **1e0c8d013dbc82b853ffb9f234b66c0023008957** (`Release-5.5-65-g1e0c8d013d`, fingerprint v1 72341adb...2f6f 497 files) | d351d20b3 + the same eight (6fee67cd0 ... 0323ccb64, clean) + 0964's `VP64_SPEED_POLICY` (d5e3cf44a, patch-id = bd553a7af's) + 0976's `VP64_SPEED_MISSIONARY` (43559fea2, re-authored, message without the ticket id; `VP64SpeedVerify.h` conflict below) + a marker header `VP64SpeedMissionary.h` (9b5ac7dd5) + ticket 5181's eight `VP64_SPEED_SMALLHEAP` commits (446a95b9b ... cd46c4752, re-authored, each patch-id equal to 14c410a23 ... 9e5b62b06) + one `#line` fix (1e0c8d013) |

- **The speed packages are on the x64 pin only** [C]: the i0 pin has no `VP64SpeedVerify.h` (bd553a7af's pick on i0
  stopped there: modify/delete), the 32-bit build (`build_vp_clang.py`) never sets a `VP64_SPEED_*` define, and the
  danger package (2b70ae03d) set the pattern (x64 only, D104). Their code is behind defines that the 32-bit build
  never sets, so carrying them on i0 would be dead code.
- **On in the x64 build** by `tools/x64-dll/build.py` `MARKER_DEFINES` (MC #30041): `VP64SpeedSmallHeap.h` ->
  `VP64_SPEED_SMALLHEAP` (after the deferred-diplomacy row), `VP64SpeedPolicy.h` -> `VP64_SPEED_POLICY`,
  `VP64SpeedMissionary.h` -> `VP64_SPEED_MISSIONARY`; a source without those headers keeps its compile line
  (`tools/x64-dll/tests/test_marker_defines.py` 14 passed). 0976's commit has no header of its own, hence the marker
  commit (a header no file includes).
- **`VP64SpeedVerify.h` conflict** [C]: 0964 and 0976 add their four define lines at the same place of `WriteInfo`;
  kept both (policy first), then `#line 211`, so the lines after them keep d351d20b3's numbers (0964's own commit had
  shifted them by 12 with no `#line`).
- **`#line` check** [C] (`linecheck.py`, `out/linecheck.out`): every `#line N` the packages add must be followed by
  line N of the file without them (0323ccb64, the last upstream pick). 44 directives; 2 were wrong before the fix:
  5181's `getInfoTypeForString` block in `CvGlobals.cpp` named 7969/7970, but e789f930d adds one line above it
  (`Lazy2DArray::FreeZeroTables` in `CvGlobals::uninit`); 1e0c8d013 makes them 7970/7971. After it: 44 OK, 0 BAD. A
  package written on one pin and picked onto a pin whose upstream picks change the same file needs this check.
- 6.8 step 2's `carry.tsv` row 94 is the 5.4.8 series' (71381245e on Release-5.4.8) and is left as it is: this move is
  of the 5.5 pins; the 5.4.8 installer's branches keep their own form.

#### 6.11.2 Gates without a build [C/L, 2026-12-04 12:2x-12:4x EST]

- **-ia patch** [L]: `iapatch.py --fork <clone> --commit bcbb674b1 --patch ia-fa720bb48.patch`: 1 of 1 apply, 26
  files; copied as `tools/release/ia/ia-bcbb674b1.patch` (SHA-256 `3b267270...`, the same bytes) with its README row.
- **Purity re-audit** [C/L]: 2 rows dropped and re-audited by hand, both still pure; re-baselined at 1e0c8d013
  (`proxy-design.md` 17.5d).
- **leave-out.tsv**: the 9a28b7cf2 line of `tools/export/evidence/0948/leave-out.tsv` (D339) removed (a comment line
  says so); D344 ended pr-dll pushes, so no branch is rebuilt from it.

#### 6.11.3 Builds and the retrain [L, 2026-12-04, workstation, MC-B's GO #30088/#30192, one link at a time]

| Step | When (EST) | Result |
|---|---|---|
| i0 32-bit release of bcbb674b1 (`build_x86.sh`: 0902's `build_x86.sh` through `quietlock.py run` and the link place) | 13:48-13:54 | compile 119 s, link 264 s, 0 warnings; DLL **`5559a2621624894d1dfe61f0cae6388ecbce55ecadca978d5f093db9ebc5b88d`**, 13,481,984 B (+4,608 B over fa720bb48's 13,477,376), "Release-5.5-40-gbcbb674b1e Clean"; with its PDB in `F:/c5-64bit-work/0960/layouts/i0ship-bcbb674b/` for the MC |
| x64 pgo-instr of 1e0c8d013 (`instr.sh`: `build.py --config pgo-instr --shorten --jobs 8`, stubs of `keep/pins-5.5`) | 13:55-14:04 | marker defines `VP64_HIDDEN_EMBARK, VP64_SPEED_DANGER, VP64_SPEED_DANGER_DG7, VP64_DEFER_AI_DIPLOMACY, VP64_SPEED_SMALLHEAP, VP64_SPEED_POLICY, VP64_SPEED_MISSIONARY`; compile 84 s, 0 errors; narrowing 799 sites / baseline 808, **0 new**; link 343.5 s, peak private 12,157 MB; repeatability OK (188 inputs); DLL `be669e7d54a1220f82d6d0525127e5547b259511bca274b174e45c17f684797b`, 39,107,072 B |
| training G, L, S (`train.sh`: `train.py --release Release-5.5`, saves 0981's copies, template the 0.1b6h1 ship bin `F:/c5-64bit-work/5087/ship/bin`) | 14:06-14:08 | G 350->355 passed (8.09 s/turn instrumented), L 200->210 passed (4.20 s/turn), S 0->50 passed (0.219 s/turn); Lua errors 0 |
| merge | 14:08 | **`vp64-1e0c8d013.profdata`, 11,245,280 B, SHA-256 `6971b8266a4b21ca907c6ab014eadad67dab262e672de8431cc122b06abd2fdd`**, 47,448 functions (126d6de1a's: 47,436); kept in `C:/c5-64bit-work/keep/pgo/` with a README line; deps/dll.lock `profile`/`profile-file` and `tools/x64-dll/pgo/pgo.lock` |
| check_profile | 14:08 | FAILED on the known false positives only (text form `provenance: disassembl` = `CvPlayer::disassembleSpaceship`; binary form `_N@Z.d`/`_N@Z.p`; release-builds.md 14); 0944's private-set scan: 5 terms, **hits none** |

Link 3 (release-pgo) is held (MC-B #30227): ticket 5214 (upstream #13778, a culture-bomb crash) rides on these heads
too, and a profile is bound to the pin commit, so the i0 link, the pgo-instr link and the training run again on the
heads with 5214, then the release-pgo link. (The table above is therefore of superseded heads; its profile
`vp64-1e0c8d013.profdata` stays in `keep/pgo` but is not the locked one.)

#### 6.11.4 The final heads: 5214's #13778 and 5217's #13779 on top [C/L, 2026-12-04 14:2x-15:xx EST]

- **5214** (upstream #13778, culture bombs skipped when no city receives the tiles; CvUnit.cpp +3; author kept) was
  picked by its own implementer onto these heads and pushed as `x64-5214-culture-bomb-no-city-0960` 496cba85a /
  `i0-5214-culture-bomb-no-city-0960` 577716785, both fast-forwards; taken by fast-forward (`take5214.sh`). Then **5217**
  (upstream #13779, fallout restored when a nuclear blast hits an empty area; CvUnitCombat.cpp +4/-6; author kept) the
  same way: `x64-5217-nuke-fallout-empty-area` **e52cc6540e69730972e738fde4252a1913360424** (`Release-5.5-67-ge52cc6540e`,
  fingerprint v1 3c0272b1...2a34 497 files) and `i0-5217-nuke-fallout-empty-area` **91b71e458089f9d661794cc2ccdca86a6bed9e70**
  (`Release-5.5-42-g91b71e4580`, v1 45519642...cf01 485 files) (`take5217.sh`). These are the heads the locks name.
- At each new head [C]: the `#line` check 44 / 0 wrong; purity derive 169 kept / 0 dropped (AUDITED_AT moved to
  e52cc6540, baseline 0 unresolved, identical to 496cba85a's in all 169 entries); the -ia patch applies (renamed
  `ia-91b71e458.patch`, the same bytes).
- The i0 link of 577716785 (14:30-14:36, `445a0132...`) was made before 5217 came and is superseded too.

| Step | When (EST) | Result |
|---|---|---|
| i0 32-bit release of 91b71e458 | 14:43-14:51 | compile 85 s, link 365 s, 0 warnings; **`020f32cc8ab67b47af389efea5d4e8d45f263aa8a0bb42b54d1271890886ed9b`**, 13,481,984 B, "Release-5.5-42-g91b71e4580 Clean"; `F:/c5-64bit-work/0960/layouts/i0ship-91b71e45/` with its PDB |
| x64 pgo-instr of e52cc6540 | 14:52-14:58 | the seven marker defines; 0 errors; narrowing 799 / 808, **0 new**; link 320.9 s, peak private 12,153 MB; repeatability OK; `6a3fa6b8f771ab73f16ee113f8d34d60b352e7ce46347ea8ff691b67114f4dc9`, 39,107,584 B |
| training G, L, S (after 5097's live journey arm ended, MC-B #30308/#30334; beside 5097's headless D10) | 15:34-15:35 | all passed, Lua errors 0 |
| merge | 15:35 | **`vp64-e52cc6540.profdata`, 11,245,280 B, SHA-256 `710bc2763fbb72055daa9f5202ecbe30d88a2ba0ba920305a8826532fd2efb33`**, 47,448 functions; kept in `keep/pgo` with a README line; deps/dll.lock and `pgo.lock`. check_profile: the same known false positives only; private-set scan: hits none |
| x64 release-pgo (`relpgo.sh`: `build_all.py --config release-pgo --offline`, the take's form) | 15:37-15:44 | build_all OK in 401 s (dll 341 s, link 286.7 s, peak private 10,935 MB); PGO diagnostics all 0; **retrain rule current (0 of 47,448 unmatched)**; narrowing 0 new; smoke "Supporting 22 major civilizations", "Release-5.5-67-ge52cc6540e Copy"; DLL **`9ffe8f9bc3096171da8721cce5d75ef2fe1f65f9281ca681f761baf34cb32706`**, 19,173,888 B (+34,816 B over 126d6de1a's release-pgo 19,139,072) |
| `build_server.py` over it, with the proxy | 15:44-15:51 | proxy step 7 (the full purity test at the source): **98/98 passed in 300 s**; build_proxy OK, proxy `a51eed30...`, 1,846,784 B; server.exe `b7badd53...`; bin `F:/c5-64bit-work/0960/srv-pgo/bin` |
| the take's PGO gates (`server/evidence/0960/pgo_gates.py`: 0981's script with the descriptor field `pgo_commit_override` that `pgo_plan` reads since 5087) | 15:5x | `pgo_plan` e52cc6540 no stop, `pgo_check_built` no stop; 496cba85a, 1e0c8d013, d351d20b3 stop ("the locked profile was trained on e52cc6540"): **PGO GATES OK** (`out/pgo_gates.txt`) |

**Identity against the old pin** [L] (`ident.sh`, `tools/x64-dll/pgo/identity.py --release Release-5.5 --sets G,L,S`,
15:52-15:55; arms old = the 0.1b6h1 x64 DLL of d351d20b3 (`F:/c5-64bit-work/5087/ship/bin`, `250d5509...`, release-pgo
with 126d6de1a's profile), pgo = `9ffe8f9b...`, instr = `6a3fa6b8...` with its training runs; the same template bin;
evidence `F:/c5-64bit-work/0960/ident/`, log `F:/c5-64bit-work/0960/logs/ident.log`; every build and run log of this
ticket is in `F:/c5-64bit-work/0960/logs/`, not committed: they hold machine paths):

| Window | Rows | old = pgo | old = instr | pgo = instr |
|---|---|---|---|---|
| G 350-355 | 56,752 in 15 tables | **IDENTICAL** | **IDENTICAL** | IDENTICAL |
| L 200-210 | 64,684 in 16 tables | **IDENTICAL** | **IDENTICAL** | IDENTICAL |
| S 0-50 | 20,249 in 16 tables | **IDENTICAL** | **IDENTICAL** | IDENTICAL |

The row counts equal 0981's (16.2) and 0929's (6.4) on every window: the revised #13522, the six upstream fixes,
#13778, #13779 and the three speed packages change no play of these windows [L]. #13720's thread rule does not change
these headless games either: the server answers `IsGameCoreThread` true only inside `Update` (server-host.md), and
nothing in these windows rebuilt the danger plots outside it [I: inferred from the identical rows]. The autoplay times
the identity runs print (old / pgo: G 7.09 / 6.12 s per turn, L 2.96 / 2.42, S 0.171 / 0.119) are an indication from
one run each on a busy workstation, not a timing result (PERFORMANCE.md, COMMON 23); the speed packages' own
measurements are `../08-performance/turn-time-0964.md`, `turn-time-0976.md` and ticket 5181's.

**D24 save test (D10)** [L] (`d24.sh v1`: `tools/d10/run_d10.py --games tiny,standard --allow-subset --jobs 4`,
`C5_RELEASE=Release-5.5`, x86 = the i0 release `020f32cc...` of 91b71e458, x64 = `srv-pgo/bin` with `9ffe8f9b...`;
15:56-16:12, beside other teams' work; report `F:/c5-64bit-work/0960/d24-v1/report.txt`): **PASS**, tiny and standard,
parts 1, 2 and 3 each (part 1: writer identity, IDENTICAL UNDER EXCEPTIONS (the version string) on every pair and
IDENTICAL on all four round trips per game; part 2: x86 direct = x64 direct, tiny 32,901 rows, standard 364,463 rows in 16
tables; part 3: each side continues the other's save identically). Huge not run (as 0939, 0981). So #13720's thread
rule, which the 32-bit headless host does not see (it answers `IsGameCoreThread` true always), makes no x86/x64
difference in these games either [L].

#### 6.11.5 The other gates, and what is not verified [L/C, 2026-12-04 16:1x-16:25 EST]

- **Proxy model** [L] (`model.sh`: `proxy/gen/regen_model.py --src <plain copy of e52cc6540> --lock deps/dll.lock
  --write`, 204 s): `interfaces.json` EQUAL, `slot-proof.json` EQUAL, `policy-table.tsv` EQUAL, generated runtime EQUAL;
  `lua.json`/`model.json` differ only in source line numbers (one line more in `Lua/CvLuaCity.cpp` from #13732) and the
  source commit: with `line`, the commit and the path-dependent counts removed, the two `lua.json` are equal (checked by a
  JSON walk). The written model files are committed.
- **test_proxy_rt** on the new build (`--build F:/c5-64bit-work/0960/srv-pgo`): **245/245** in 183 s.
- **Tool tests** (`tests.sh`): `tools/x64-dll/tests` 195 passed (with `test_marker_defines.py`'s new case),
  `test_take_release_pgo.py` 15, `test_iapatch.py` 21, `test_purity_drops.py` 19, `tools/d10/tests` 74, `proxy/gen/tests`
  34. The export check of the two locks (`tools/export/check.py --tree`, as 0774): PASS, 0 findings.
- **K57** in `../06-tooling-and-workflows/known-crash-causes.md`: #13728 and #13732 (as the ticket asked for #13728).
- **Not verified.** No live game on the product path (the gates are headless, as 0939's and 0981's were); the huge D24
  game; the 43-civ build of these pins; the speed packages' combined speed (each was measured alone on an older pin;
  the identity runs' times above are indications); #13720 under a real UI thread (the EXE's path preview and tooltips
  now read the last danger plots until the next `Update`: upstream's stated behaviour, not observed here); #13737's
  turn-0 city screen gain (upstream's numbers only). The lock's `tools`/`verified`/`release` keys still describe
  a2627c8ac's take, as after every pin move since 0854: the next take writes them. Nothing pushed by 0960: the
  local branches `x64-0960-pin-move` / `i0-0960-pin-move` equal 5217's pushed `x64-5217-nuke-fallout-empty-area` /
  `i0-5217-nuke-fallout-empty-area`, so the MC can fast-forward `x64-vp55-defer-render-events` (now 126d6de1a) and
  `i0-vp55` (77812123a) to e52cc6540 / 91b71e458, or push the 0960 names at those SHAs (D322). The release layout of
  the x64 DLL is the take's job; the i0 release layout is in `F:/c5-64bit-work/0960/layouts/i0ship-91b71e45/`.

### 6.12 The pin move rebuilt on beta 7's released pins (ticket 0960's successor, 2026-12-05)

**Why [C].** MC #30774 (2026-12-05 00:0x) held 6.11's branch: its heads sat on 0.1b6h1's pins (x64 d351d20b3, i0
fa720bb48), and by patch id they carried only 4 of the 17 commits of beta 7's released line d351d20b3..35ed84e90
(x64) / fa720bb48..74b8a6bf1 (i0, 18 commits with #13754's i0-only EBP walk). D346 makes the released line the base
of every later pin. So 6.11's heads e52cc6540 / 91b71e458 were never locked on main; this section's heads replace them.
Successor impl-0960r, branch `task-0960-pins-on-release-line` (from 6.11's 429d90ce7, merged with main 5b2daf8f2,
then 80b55984d). Scripts: `server/evidence/0960/rebuild/` (copies of `C:/c5-64bit-work/0960/r2/`).

#### 6.12.1 Per-commit table: the released line against upstream [C, 2026-12-05 00:3x-00:5x EST]

Upstream (VoxPopuliTeam/Vox-Populi, D378) fetched read only into 0960's own clone at 00:3x (`fetch.sh`; master
e0be729c4, unchanged since 6.11's update) and every pull request's state read with `gh api` (`prstate.sh`,
`prstate.txt`). `pids.sh` takes `git patch-id --stable` of every commit of the released lines, of 6.11's heads, of each
PR's commits over its merge base and of master's squash commits; `table.py` lists, per commit, every other commit with
the same patch id (`patch-id-table.txt`).

| Released x64 commit (i0 twin) | Upstream | Same patch id as | In the rebuilt pins |
|---|---|---|---|
| 9e76bea9b (768c48256) embarked sight refresh | #13740 open | PR head da9a5c952 | kept |
| a6a934c7d (09cdbd0d1) no-missionary civilizations | #13757 open | PR head 0d67060af | kept |
| - (fcb96e4c3, i0 only) crash handler EBP walk | #13754 open | PR head c09e26dba | kept (i0) |
| f84c263d0 (5eb924b25) | #13731 merged | master c1dcb6ba7 | kept |
| a97e5eb0a (cd4b7f345) | #13725 merged | master 5475edfaf, 6.11's 1a63b1da2 | kept; 6.11's pick dropped |
| 52f500fb2 (4bd0027c0) | #13732 merged | master 883644a4e, 6.11's 68309d426 | kept; 6.11's pick dropped |
| 26da8bfd5 (825dd8bae) | #13733 merged | master a9343f76b, 6.11's 4aa979486 | kept; 6.11's pick dropped |
| 0b61a791c (35c4ed874) | #13722 merged | master b765f9d20 | kept |
| 9e1c90083 (ff3a98a40) | #13719 merged | master 00833805b | kept |
| 293268179 (62fb16d79) | #13746 merged | master 8f0e709b8, PR head 4120e9fff | kept |
| abab951c2 (6e27faf10) | #13747 open | PR head c5997bc52 | kept |
| 691d75577 (d501a19a0) net-message guards (K51) | ours (5132) | - | kept |
| 93d733ba9 (02d0f7e20) | #13761 open | PR head bc7817fc7 | kept |
| c56d45f3a (a520dbfe7) | #13763 merged | master 3537ba4bf | kept |
| 59478fe41 (0026402b5) | #13764 merged | master 00af66c14 | kept |
| 85dd5e8ca (85780a8d4) | #13765 merged | master f0209e59c | kept |
| 9455eae6c (ded1ba2c5) | #13766 open (no merge commit) | none: head e272c8b08 differs in one context line only (#13763's rename of `GAMEEVENT_CityFlipRecipientChance` sits above the hunk; `git range-diff`, `diff13766.sh`) | kept |
| 35ed84e90 (74b8a6bf1) | #13778 open | PR head 6e6002e42, 6.11's 496cba85a | kept; 6.11's pick dropped |

**Result: every released commit is kept; none is replaced by an upstream form.** Each merged one has the patch id of
master's squash commit exactly, and each open one has the patch id of its current head (no head moved since it was
taken). 6.11's picks of #13725, #13732, #13733 and #13778 are dropped as duplicates (the same patch id is already on the
line).

#### 6.12.2 The fork branches [C, 2026-12-05 00:4x-00:53 EST]

`make_branches.sh` in 0960's clone: plain `git cherry-pick` of 6.11's own commits onto the released pins, in 6.11's
order, without the four duplicates (authors and author dates kept, committer the public handle, D329; 0 cherry-pick
lines). Every pick clean. Local branches, **not pushed** (the MC: push under new names after the identity passes,
#30839).

| Branch | Head | Commits on the released pin |
|---|---|---|
| `x64-0960-on-0.1b7` | **bc9f5dde3b4ca9f491ebb0734a93fa21ce3e2e06** (`Release-5.5-81-gbc9f5dde3b`, fingerprint v1 4a7329b5...00c0 497 files) | 35ed84e90 + revert of 9a28b7cf2 (8644b9894) + #13522 (6e0d33605) + #13720, #13728, #13737 heads (fc5a02a31, d56f880ae, 76ffde2e3) + policy (917d4dfba), missionary (319856080) and its marker (8236b9755) + 5181's eight (2d3258f5c ... 6a24df0a5) + the CvGlobals.cpp `#line` fix (daa83faf4) + #13779 (b5d43bce7) + **a new `#line` fix in CvCity.cpp (bc9f5dde3)** |
| `i0-0960-on-0.1b7` | **536ab00f14d56567078b1e9738582f3824621e64** (`Release-5.5-56-g536ab00f14`, v1 7a5bba67...5980 485 files) | 74b8a6bf1 + revert (74edbb97e) + #13522 (e665816e5) + #13720, #13728, #13737 (046e4b8b7, 3493c8d8d, 401a6ad54) + #13779 (536ab00f1) |

- **The new `#line` fix** [C] (`linecheck.sh`, the 6.11.1 check against 76ffde2e3, the last upstream pick): 4 of 44
  directives were wrong after the picks: the released #13757 pick (a6a934c7d) adds four lines to `CvCity.cpp` above
  two of 5181's blocks (`HasAccessToArea`, `getYieldRateTimes100`), so `#line 16254/16255/23107/23108` became
  16258/16259/23111/23112 (`fix_lines.py`, commit bc9f5dde3, public handle). After it: 44 directives, 0 wrong. The
  rule of 6.11.1 holds again: a package with `#line` directives picked onto a line whose other commits change the same
  file needs this check.
- **Tree check** [C] (`treecheck.sh`): the x64 head's tree equals `git merge-tree --merge-base d351d20b3 e52cc6540
  35ed84e90` (6.11's head merged with the released pin, rc 0) except that `#line` fix (CvCity.cpp, 4 lines); the i0
  head's tree equals the same merge of 91b71e458 with 74b8a6bf1 exactly. Both heads have the released pins as
  ancestors. The x64 diff over the released pin names the i0 diff's 27 files plus the speed packages' 16.
- **Purity** [C/L] (`purity.sh`): derive at bc9f5dde3 against beta 7's baseline (AUDITED_AT 35ed84e90): 167 kept, 2
  dropped, the same two rows and cause as 6.11.2 (`IsOption`, `CountNumHumanGameTurnActive`: callee `GetGameOption`
  changed by #13737). 6.11's hand audit holds: `CvPreGame.cpp/.h`, `CvGame.cpp` and `CvDllGame.cpp` are byte-equal
  between e52cc6540 and bc9f5dde3, and no hunk of the release line touches `isHuman`, `isPitBoss` or `GetGameOption`
  (`auditcheck.sh`). AUDITED_AT = bc9f5dde3; `--make-baseline`: 169 entries, 0 unresolved; `cmp_baselines.py` against
  beta 7's baseline: 167 identical (66 with moved lines), the 2 re-audited rows differ; derive again: 169 kept, 0
  dropped; `gen_pure_list.py --check` holds; `test_purity_drops.py` 19 passed, with `C5_VP_RELEASE=5.4.8` 18 + 1 skipped.
- **Proxy model** [L] (`model.sh`: `regen_model.py --src <plain copy of bc9f5dde3> --lock deps/dll.lock --write`, 512 s
  on a loaded machine): **EQUAL in every file** (interfaces, slot proof, lua, model, policy table, generated runtime);
  only the source commit and the path-dependent counts change. (6.11's lua.json moved lines for #13732; that line is
  now beta 7's already.)
- **-ia patch** [L]: `iapatch.py --fork <clone> --commit 536ab00f1 --patch ia-74b8a6bf1.patch`: 1 of 1 apply, 26
  files; copied as `tools/release/ia/ia-536ab00f1.patch` (SHA-256 `3b267270...`, the same bytes) with its README row.

#### 6.12.3 Builds and the retrain [L, 2026-12-05, workstation, MC-B's GO #30978 after 5097s2b's journey, one link at a time, LTO START/END posts on 0136]

| Step | When (EST) | Result |
|---|---|---|
| i0 32-bit release of 536ab00f1 (`build_x86.sh`: 0902's `build_x86.sh` in the clean fork worktree, through `quietlock.py run` and the link place) | 03:12-03:20 | cpps 139 s, link 284 s, 0 warnings; DLL **`24bd72df0fea0179f1e33ee0b7b10be84af1464f4f34162e1f155c88670fad61`**, 13,487,104 B (+5,120 B over 6.11's 91b71e458 build), "Release-5.5-56-g536ab00f14 Clean"; with its PDB in `F:/c5-64bit-work/0960/r2/layouts/i0ship-536ab00f/` for the MC |
| x64 pgo-instr of bc9f5dde3 (`instr_train.sh`: `build.py --config pgo-instr --shorten --jobs 8`, stubs of `keep/pins-5.5`) | 03:21-03:30 | the seven marker defines (`VP64_HIDDEN_EMBARK, VP64_SPEED_DANGER, VP64_SPEED_DANGER_DG7, VP64_DEFER_AI_DIPLOMACY, VP64_SPEED_SMALLHEAP, VP64_SPEED_POLICY, VP64_SPEED_MISSIONARY`); compile 73 s, 0 errors; narrowing 799 / 808, **0 new**; link 360.5 s, peak private 12,141 MB; repeatability OK (188 inputs); DLL `cfae28a31438e25429e82bca79697b451021fbfadf2f11cc74a446bd75535077`, 39,110,144 B |
| training G, L, S (`train.py --release Release-5.5`, saves 0981's copies, template beta 7's released bin, copied from 5083r's cut3 take to `F:/c5-64bit-work/0960/r2/b7bin`, DLL b6246f42..., server.exe 65035121...) | 03:30-03:32 | G 350->355 passed (9.50 s/turn instrumented), L 200->210 passed (4.89 s/turn), S 0->50 passed (0.269 s/turn); Lua errors 0 |
| merge | 03:32 | **`vp64-bc9f5dde3.profdata`, 11,245,856 B, SHA-256 `9766958fb7d40d8990d426e3b78e682336261f3b29dd1a969812a90633b91708`**, 47,450 functions; kept in `C:/c5-64bit-work/keep/pgo/` with a README line; deps/dll.lock `profile`/`profile-file` (`lockprofile.py`) and `tools/x64-dll/pgo/pgo.lock` |
| check_profile | 03:32 | FAILED on the known false positives only (`provenance: disassembl`; binary `_N@Z.d`/`_N@Z.p`; release-builds.md 14); 0944's private-set scan (author file `keep/fork-author.txt`; `0759/author.txt` is gone): 5 terms, **hits none** |
| x64 release-pgo (`relpgo.sh`: `build_all.py --config release-pgo --offline`, the take's form) | 03:34-03:44 | build_all OK in 606 s (dll 417 s, link 311.7 s, peak private 10,927 MB); PGO diagnostics all 0; **retrain rule current (0 of 47,450 unmatched)**; narrowing 0 new; smoke "Supporting 22 major civilizations", "Release-5.5-81-gbc9f5dde3b Copy"; DLL **`343333930c620979d6c38d73a30f0734c975aa584dc2f1267eebaf8e7a1cf77f`**, 19,171,840 B |
| `build_server.py` over it, with the proxy | 03:44-03:51 | server OK in 164 s; proxy step 7 (the full purity test at the source): **98/98 passed in 160 s**; build_proxy OK, proxy `0b3af025...`, 1,846,784 B; server.exe `ee255619...`; bin `F:/c5-64bit-work/0960/r2/srv-pgo/bin` |

#### 6.12.4 Identity against beta 7's released x64 DLL, the D24 save test, the tool tests [L, 2026-12-05]

(Account B stopped on its usage limit at about 04:00 and came back at 11:3x; the headless steps ran after MC-B's GO
#31238 behind 5226's rule A END, one at a time through `quietlock.py run`.)

**Identity** (`ident.sh`, `tools/x64-dll/pgo/identity.py --release Release-5.5 --sets G,L,S`, 12:00-12:05; arms old =
**beta 7's released x64 DLL of 35ed84e90**, `b6246f42...` (the cut3 take's bin `C:/c5-64bit-work/5083r/std/hot/build/
x64-35ed84e9/bin`, named by MC #30839, copied to `F:/c5-64bit-work/0960/r2/b7bin` and its hash checked; release-pgo with
126d6de1a's profile under the override), pgo = `34333393...`, instr = `cfae28a3...` with its training runs; template
bin the same beta 7 bin; evidence `F:/c5-64bit-work/0960/r2/ident/`):

| Window | Rows | old = pgo | old = instr | pgo = instr |
|---|---|---|---|---|
| G 350-355 | 56,752 in 15 tables | **IDENTICAL** | **IDENTICAL** | IDENTICAL |
| L 200-210 | 64,693 in 16 tables | **IDENTICAL** | **IDENTICAL** | IDENTICAL |
| S 0-50 | 20,249 in 16 tables | **IDENTICAL** | **IDENTICAL** | IDENTICAL |

The revised #13522, #13720, #13728, #13737, #13779 and the three speed packages change no play of these windows on top of
beta 7 [L]. L has 64,693 rows where 6.11 (on d351d20b3) had 64,684: beta 7's own commits change that window (its old arm
is beta 7 too, so the comparison is like with like). Times printed by the runs are indications on a busy machine, not a
timing result.

**D24 save test (D10)** [L] (`d24.sh v1`: `tools/d10/run_d10.py --games tiny,standard --allow-subset --jobs 4`,
`C5_RELEASE=Release-5.5`, x86 = the i0 release `24bd72df...` of 536ab00f1, x64 = `srv-pgo/bin` with `34333393...`;
12:05-12:27; report `F:/c5-64bit-work/0960/r2/d24-v1/report.txt`): **PASS**, tiny (693 s) and standard (1,310 s),
parts 1, 2 and 3 each (part 1: writer identity, IDENTICAL or IDENTICAL UNDER EXCEPTIONS (the version string) on every
pair; part 2: x86 direct = x64 direct, tiny 32,901 rows, standard 364,228 rows in 16 tables; part 3: each side continues
the other's save identically). Huge not run (as 0939, 0981 and 6.11).

**Tool tests** [L] (`tests.sh`, 12:28-12:33): `tools/x64-dll/tests` 195 passed, `test_take_release_pgo.py` 15,
`test_iapatch.py` 21, `test_purity_drops.py` 19, `tools/d10/tests` 74, `proxy/gen/tests` 34. **PGO gates** (6.11's
`server/evidence/0960/pgo_gates.py`): `pgo_plan` bc9f5dde3 no stop, `pgo_check_built` no stop; 35ed84e90 and e52cc6540
stop ("the locked profile was trained on bc9f5dde3"): PGO GATES OK. Export check of the two locks
(`tools/export/check.py --tree` on a copy holding only them): PASS, 0 findings.

#### 6.12.5 Push, and what is not verified

- **Pushed** 2026-12-05 12:3x (MC #30839: after the identity, under new names; `push.sh`, no `--force`, no existing
  branch changed; the commit messages over the released pins carry no internal id and no cherry-pick line):
  `x64-0960-on-0.1b7` = bc9f5dde3, `i0-0960-on-0.1b7` = 536ab00f1 (`git ls-remote` shows both). The MC fast-forwards
  `x64-vp55-defer-render-events` / `i0-vp55` to them at its judgement (each is a descendant of beta 7's released pin).
- 6.11's local branches `x64-0960-pin-move` / `i0-0960-pin-move` (e52cc6540 / 91b71e458, on d351d20b3 / fa720bb48) are
  superseded; they stay in 0960's clone only. Their profile `vp64-e52cc6540` and i0 build `020f32cc...` were never locked.
- **Not verified**: a live product-path game; the Huge D24 game; the 43-civ build of these pins; the speed packages'
  combined speed; #13720 under a real UI thread (as 6.11.5). The lock's `tools`/`verified`/`release` keys still describe
  an older take, as after every pin move: the next take writes them. The x64 release layout is the take's job; the i0
  release layout is `F:/c5-64bit-work/0960/r2/layouts/i0ship-536ab00f/`.

#### 6.12.6 The merge gate: rule A, the full run_all [L, 2026-12-06 06:34-07:41 EST]

MC #31272 / MC-B #31273: `run_all.py` WITHOUT `--only` plus `tools/d10/tests/test_pin_defaults.py`, alone in the rule A
queue (MC-B's GO after impl-5320's LTO END), `rulea.sh` (through `quietlock.py run`, below-normal priority, output on C:
`C:/c5-64bit-work/0960/r2/rulea/`), head 2190d39d6 = 78808bb37's tree + main fb71d34dc (0960 changes nothing under
`server/` but its evidence, nor `render/`, `shell/`, `models/`). 14 suites (unchanged-vs-main needs `--main`): **12 PASS**
(render-host 321, cut-tap 1, decal-tap 14, ice-reader 11, overlay-reader 41, shadow-reader 40, fow-scene 3, overlay-scene 3,
shadow-ice-scene 6, water-scene 29, scenebundle-programs 5, scenebundle-py 42); **2 FAIL, both main's**:
- offline-equals-live 17 passed, 1 failed: only `C5H-0742-OVERTAKE_0009` (frame 1497 equal, 1547-1897 differ); its 9
  COMPARE lines equal main's recorded ones over every recorded character (`cmp_overtake.py` against
  `perf/evidence/5239/rulea-main-oel.txt`): clean under the OVERTAKE rule (5262).
- forest-scene 2 passed, 1 failed: `test_forest_scene_every_case_is_listed_here` [C]: main's `test_forest_scene.cpp`
  lists 5226's two new cases `shadow_async` and `shadow_async_off_fails` (both PASS in this run), main's
  `test_forest_scene.py` `CASES` does not (at fb71d34dc and at 194410d77). A main defect from 5226's merge 7772d2e72, not
  0960's.
`test_pin_defaults.py`: 6 passed.
