# Upstream #13810 (free the EXE's terrain memory) under VP64: what it does in each DLL line, and the route to the shell

Ticket 5296, account A, 2026-12-07 07:26-07:5x EST. Reading only: no build, no game run, no product code. Marks: `[C]`
read in the pull request, in the fork's source at the pins or in this repository's code; `[L]` seen live (cited, not
re-run); `[I]` inferred. Addresses are DX11 VAs at ImageBase 0x400000 of build 4390913 (D263). No address of EXE build
26577625 is written here, and the EXE symbols the pull request adds to `CvExeAddresses.h` are described by role, not
listed (D202: the pull request is open, so its symbols are not yet in upstream's header). No decompiler text (D83).

## 0. In short

1. **What it does** `[C]`: in the EXE's process, the DLL (a) frees the terrain texel pools the EXE reserves at startup
   for the largest supported map (152 x 96 plots, 243,200 blocks, 178 MiB) before a game is set up or loaded, by
   calling the EXE's own pool resize with 0; and (b) after the EXE has built the map, turns every 16 x 16 block whose
   texels all hold one value into an inline directory entry, packs the remaining blocks and shrinks both pools with the
   same EXE resize, keeping spare blocks for the marsh stamp. No code byte is written; it writes heap fields of the EXE's
   terrain object and calls two EXE functions by address. Upstream claims ~134 MB less on Huge.
2. **x64 line (the server)** `[C]`: the x64 DLL is built with `VP_OUT_OF_PROCESS`, under which the PR's code compiles to
   nothing, but the four new `Exe::` functions get **no definition** in the out-of-process branch while `CvDllGame.cpp`
   and `CvDllContext.cpp` call them unconditionally: a straight take **does not link** `[C reading; I: not built]`. With
   stubs it would do nothing: the server has no EXE image and no terrain sampler, so nothing could be read or written
   at an EXE address in the server's process. There is nothing to save in the server.
3. **i0 line (32-bit, in the EXE)** `[C]`: the PR applies cleanly and would run as upstream intends on build 26577625
   (the only build the i0 table knows) and refuse on 4390913. But the i0 DLL does not reach players, it is the stock
   reference for the tests, and its compaction changes the EXE field that this project's stock-route tools assume.
4. **The shell still holds this memory under VP64** `[C]`: the EXE reserves the pools at startup and builds the field on
   every load (the composite taps it after `CreateTerrain`, the server's live terrain writes into it). The saving can
   reach the shell only through the proxy, the one VP64 module inside the EXE's process, as #13406 (0487) and the resync
   flag (5125) did.
5. **Recommendation**: leave #13810 out of the x64 line and out of the i0 line now. Add four out-of-process stubs only if
   the pins later move onto an upstream master that contains it. Take its first half (free the startup reserve) into
   the proxy as a follow-up ticket, after the MC's word under D170/D136; draft in section 6. Its second half (inline
   blocks) conflicts with VP64's live terrain writer, which refuses inline tiles, and waits until that writer can handle
   them.

## 1. The pull request `[C]`

- VoxPopuliTeam/Vox-Populi #13810, "Free the terrain memory the engine reserves or does not use", author JohnsterID
  (trusted, D358), opened 2026-12-07 10:55 UTC, **open, not merged** when read (2026-12-07 07:3x EST). Branch
  `terrain-pool-reservoir`, **head `359122734367abd35b547727eafa92fd0633cdf3`**, two commits on upstream master
  `525c91ea3e6a` (2026-12-05):
  - `8b16605dfd57` "Free the engine's unused terrain reserve before a game" (2026-12-06);
  - `359122734367` "Free the memory of terrain blocks that hold one value" (2026-12-07).
- Seven files, +881 -0: `CvDllContext.cpp` +8, `CvDllGame.cpp` +4, `Exe/CvExe.cpp` +466, `Exe/CvExe.h` +21,
  `Exe/CvExeAddresses.h` +290, `Exe/CvExeApi.cpp` +76, `Exe/CvExeApi.h` +16.
- Fetched read-only (`gh pr view` / `gh pr diff`, and `git fetch <upstream> pull/13810/head` into a scratch clone of the
  fork under `C:/c5-64bit-work/5296/`). Nothing was pushed or posted upstream. Notes: `server/evidence/5296/`.

### 1.1 The call sites

| Where | When | Call |
|---|---|---|
| `CvDllGame::Init` | before `m_pGame->init` (new game) | `Exe::TryReleaseTerrainReserve()` |
| `CvDllGame::Read` | before `m_pGame->Read` (load) | `Exe::TryReleaseTerrainReserve()` |
| `CvDllGameContext::SetGraphicsInitialized(true)` | the EXE sets it on its main thread after building the map's terrain, before play | `Exe::TryCompactTerrain()` |

### 1.2 What the two functions do

- **The object.** The PR's terrain sampler global holds two block pools (2 bytes per texel for heights, 1 byte for
  terrain kinds), each `{ block array, size, capacity }` and each the tail of a block grid with an 8-byte directory
  entry per 16 x 16 block (`{ WORD state, WORD, DWORD }`; state 1 = inline, the DWORD is every texel's value; state 0 =
  the DWORD indexes a pool block), a free chain head and a live count. This is the object this knowledge base calls
  **GridHeightmap** (0xD91270 on 4390913; `../02-exe-internals/camera-and-picking.md`, the dump of 2026-11-11):
  the same 8-byte directory with "word +0 != 0 -> constant tile", u16 and u8 layers, and the capacity field +0x9C set at
  app startup from `MAX_SUPPORTED_MAP_X/Y` (`../02-exe-internals/allocations-and-memory-map.md` 6) `[C: the PR's
  startup function stores its block count at +0x9C; the layouts agree]`.
- **Live facts already here that agree with the PR** `[L, 2026-11-11, camera-and-picking.md]`: capacity +0x9C =
  **243,200** on a Huge save (128 x 80) and on a Tiny one, and "every tile was a pool tile on both maps (0 constant
  tiles)". 243,200 = (4 x 152) x (4 x (96 + 4)) blocks; at 512 + 256 bytes per block that is 186,777,600 B = 178.1 MiB
  `[C arithmetic]`.
- **`TryReleaseTerrainReserve`** `[C]`: refuses without `MOD_BIN_HOOKS` or the verified symbols; refuses `busy` while a
  pool still holds blocks (size != 0, the last game not shut down); else resizes both pools to 0 with the EXE's own
  resize (frees the arrays) and logs `Exe: TryReleaseTerrainReserve: freed ...` to `CustomMods.log`. The EXE then
  allocates exactly what the next map needs when it builds it (the grid init grows the pool to the map's block count).
  No thread check.
- **`TryCompactTerrain`** `[C]`: refuses without `MOD_BIN_HOOKS` or the symbols, and `not_ui_thread` on the core
  thread. Then for the height grid, then the kind grid: only on a grid exactly as the EXE's map build leaves it (every
  entry in the pool, one block each, none free, live = size), else `unavailable` and nothing changed. Each block whose
  texels are all equal becomes inline; the others are moved to the front in order; size and live are set; the pool is
  shrunk with the EXE's resize to kept + spare (heights: max(256, 2 %); kinds: one spare per inline block whose height
  lets the marsh stamp write it, because the EXE grows a full pool by doubling during play and an allocation failure
  there writes past the old array). If the resize could not allocate, the old capacity is written back. Debug builds
  hash every texel before and after. One log line with blocks, capacities, KB freed and ms.
- **The address table** `[C]`: one data symbol, nine offsets, two pool resize functions, the grid init, the byte texel
  setter and the marsh stamp site, with 21 run-time checks; columns for build 26577625 (DX11, DX9, Tablet) only, as all
  of upstream's table (`multiplayer-missing-dlc.md` 4.1). Build 4390913 is an unknown EXE to it.
- **D228** `[C]`: no write to `.text` or `.rdata`; heap fields of the EXE's object, the EXE's own allocator through its
  resize function. It is a data-write-plus-EXE-call feature, the D136/D144 class, not a code write.

## 2. The x64 line: what the code does in the server `[C unless marked]`

- **The define.** `tools/x64-dll/build.py` line 101 puts `VP_OUT_OF_PROCESS` in `SHARED_PREDEFS`, so every x64
  configuration (debug, release, fast, pgo-instr, release-pgo) has it. The x64 build compiles `Exe/CvExe.cpp`,
  `Exe/CvExeApi.cpp`, `Exe/CvExeBuild.cpp` and `Exe/CvExeSymbols.cpp` (the fork's `build_vp_clang.py` lines 152-155 at
  the pin, read by `build.py` `read_cpp_list`).
- **The guards at the x64 pin `b2690b0e1`** (deps/dll.lock; the release pin `x64-vp55-0.1b7` `35ed84e90` has the same
  `Exe/`, `CvDllGame.cpp` and `CvDllContext.cpp`, `git diff --stat` empty): `CvExeApi.cpp`, `CvExeBuild.cpp`,
  `CvExeSymbols.cpp` are wrapped whole in `#if !defined(VP_OUT_OF_PROCESS)` (line 5 of each). `CvExe.cpp` has three
  regions: the in-process helpers inside the anonymous namespace (lines 46-273), an out-of-process branch of `Exe::`
  stubs (lines 287-378: "Every feature answers as for an unknown EXE, and nothing reads or writes another module's
  memory", each `Can*` = `MOD_BIN_HOOKS ? unsupported_exe : bin_hooks_off`, each `Try*` = `Refuse(...)`, one
  `CustomMods.log` line), and the in-process definitions (`#else`, lines 378-1230). Port commit 47c6a3ce6
  (`x64-dll-port.md`, the master port table).
- **`MOD_BIN_HOOKS`** is a run-time option, not a macro switch: `CustomMods.h` line 42 `gCustomMods.isBIN_HOOKS()`,
  default `BIN_HOOKS` = 1 in `(1) Community Patch/Database Changes/NewCustomModOptions.xml` line 32. So in the server the
  stubs answer `unsupported_exe`.
- **The PR on the pin.** Cherry-picked with `--no-commit` onto `b2690b0e1` in a scratch worktree: both commits apply
  with no conflict. Every hunk of `CvExe.cpp` lands in an in-process region: the two symbol lists (patched lines 144,
  155) and `CanMarshWriteBlock` / `CompactTerrainGrid` (359, 405) inside the namespace's `#if !defined(...)` that ends
  at 601; the four `Exe::` definitions (946-1035) in the `#else` branch after 706. `CvExeApi.cpp`'s accessors fall inside
  its whole-file guard (lines 202-272 of 491). The out-of-process branch (615-706) gains nothing.
- **So a straight take does not link** `[C reading; I: not built]`: `CvExe.h` declares `CanReleaseTerrainReserve`,
  `TryReleaseTerrainReserve`, `CanCompactTerrain`, `TryCompactTerrain` unguarded; `CvDllGame.cpp` lines 301 and 514 and
  `CvDllContext.cpp` line 986 (patched) call two of them unconditionally; no out-of-process definition exists, so
  lld-link reports unresolved externals. A take needs four stubs in the out-of-process branch.
- **Would it touch EXE addresses in the server?** No. With the define, none of the PR's address code is compiled. It
  could not be compiled for x64 without the define either: it casts pointers to `DWORD` and calls `__thiscall`
  function pointers, x86-only constructs. The out-of-process `GetBuildName()` is "Unknown" and nothing resolves
  `ExeSymbols` in the server; there is no EXE image in `server.exe` to read. No wrong-process write is possible.
- **Would the calls run in the server?** Yes, through the stubs: `ICvGame1::Init`, `ICvGame1::Read` and
  `ICvGameContext1::SetGraphicsInitialized` are engine-to-DLL calls the proxy forwards to the server
  (`proxy/model/policy-table.tsv` line 957, `sync`; `proxy/model/exe-call-verdicts.tsv` lines 617, 654, 807, verdict A,
  seen in live journeys), and the server calls `SetGraphicsInitialized(true)` itself in its headless set-up
  (`server/src/srv_main.cpp` line 856). With `Refuse`-style stubs each new game or load writes two
  `Exe: ... refused: unsupported_exe (Unknown EXE)` lines to `CustomMods.log`; silent stubs write none.
- **Benefit in the server: none.** The server holds no copy of the EXE's pools; its own height field is the composite's
  C5HF copy in 64-bit memory (`../05-graphics-composition/live-terrain.md` P1).

## 3. The i0 line `[C unless marked]`

- The i0 pin `536ab00f1` (deps/i0.lock; release pin `i0-vp55-0.1b7` `74b8a6bf1`, same files) has the in-process
  `Exe/` module without out-of-process guards (its four `Exe/` files differ from x64's only by them). Both PR commits
  cherry-pick onto it with no conflict, and the helpers they use exist there (`IsReadable`, `ReadDword`,
  `ExeSymbols::IsResolved`, `ThisCall`, the reasons `busy`, `not_ui_thread`, `unavailable`).
- Its `CvExeBuild.cpp` knows only build 26577625's three PE stamps (6AF3837D, 6AF3818F, 6AF385BA). On 26577625 the code
  would run in the EXE as upstream tested it; on 4390913 it refuses as an unknown EXE.
- **The i0 DLL does not reach players**: with the patch off the player runs Vox Populi's own 32-bit DLL, and the i0 pin
  serves the release take's tests (stock arms, parity, save tests) (`../06-tooling-and-workflows/known-crash-causes.md`,
  fact 1). Its value is to behave as stock with known fixes. Compaction would change the EXE field the stock-route
  live-terrain tools assume (every tile pooled; `fieldwrite.py` and the 4905 writer refuse constant tiles,
  `live-terrain.md` 2.4, 8.13), and both halves change the stock memory baseline of the reference arms `[I]`.
- When the x64 line next merges i0 (as every x64 pin does), anything taken into i0 arrives in x64 and needs the stubs of
  section 2 anyway.

## 4. Does the shell keep these arrays under VP64, and can the saving reach it?

- **Yes, the shell keeps them** `[C]`. The reserve is made at app startup before any DLL is loaded (PR comment;
  `allocations-and-memory-map.md` 6), so the proxy changes nothing about it. The EXE still builds the field on every
  load: the composite DLL copies it once per load after `CreateTerrain` into the C5HF section the server draws from
  (`shell/composite/shell_composite.cpp` lines 2771-2780), and the EXE's own readers (`HexToWorld`, flags, picking,
  unit placement) use it, which is why rule R4 (D132) keeps it as the placement reference. D80 moved the drawing to the
  server, not this data.
- **Size of the waste, by map** `[I: arithmetic from the layout above, assuming the map build grows a freed pool to
  exactly the map's blocks, as the PR describes]`. Blocks = 4W x 4(H + 4); 768 B per block:

  | Map (plots) | Blocks | Pools for the map | Freed by part (a) alone |
  |---|---|---|---|
  | Duel 40 x 24 | 17,920 | 13.1 MiB | 165.0 MiB |
  | Tiny 56 x 36 | 35,840 | 26.3 MiB | 151.9 MiB |
  | Small 66 x 42 | 48,576 | 35.6 MiB | 142.5 MiB |
  | Standard 80 x 52 | 71,680 | 52.5 MiB | 125.6 MiB |
  | Large 104 x 64 | 113,152 | 82.9 MiB | 95.2 MiB |
  | Huge 128 x 80 | 172,032 | 126.0 MiB | 52.1 MiB |

  Part (b) then frees the single-value blocks (open sea, flat land); upstream's total on Huge is ~134 MB, so about
  80 MB of it is part (b) `[I]`. Maps above 152 x 96 grow the pools past the reserve; part (a) saves nothing there.
- **The only route is the proxy** `[C]`: on the product route the proxy is the one VP64 module inside the EXE's process
  (`upstream-13406-product.md` 0 item 3). It sees all three triggers: `ICvGame1::Init` and `ICvGame1::Read` before it
  forwards them, and `SetGraphicsInitialized(true)` (the proxy already has local hooks on `ICvGameContext3`,
  `proxy/src/proxy_hooks_local.cpp` line 190). Precedents: #13406 as `[Renderer] UiDrawListGrowth` (0487: EXE allocator
  calls by address, heap fields written) and the force-resync flag (5125: a `.data` byte through the build table).
- **Within the rules**: D228, no code byte: met by the design (heap fields and the EXE's own resize). D136/D144 allow an
  EXE call by address with the word given for it; D170 says any EXE height-field write or EXE call goes to the MC first:
  **this port needs the MC's word before code**. D202: the addresses come from the local build table for both builds
  (4390913 and 26577625), checked by pattern and PE stamp; the proxy reads none of upstream's columns. D83: written from
  this description, not from the PR's code; its GPL source may be read for behaviour (D332's clean-room rules apply to
  closed libraries, not to the DLL source), but our proxy is our own code.
- **Part (b) conflicts with VP64 today** `[C]`:
  - The server's live terrain writer (D170/D173, always on) writes windows into this field and **refuses any window that
    touches an inline tile**: `server/src/render/srv_liveterrain_exefield.cpp` lines 527-530 ("a constant tile is never
    written"), called from `srv_liveterrain_scene.cpp` line 748. After a compaction most sea and flat tiles are inline,
    so most live changes (every coast change) would wait for a reload. The writer would have to give an inline tile a
    pool block (free chain or append within capacity) from a spare the marsh stamp does not count on, or the byte pool
    can be forced to grow during play, the failure the PR's spare rule exists to avoid.
  - The composite's tap reads inline entries correctly (`shell_composite.cpp` lines 2919-2929, 2847) but refuses a layer
    with pool size 0 (line 2913), which an all-uniform layer after compaction would have `[I: possible on a tiny
    all-water map only]`. It runs on a worker thread some frames after the ready byte; a compaction on the main thread
    must finish before it copies, or the tap's change check must catch it `[I]`.
- **Part (a) has no such conflict** `[I]`: it changes only capacities while no map exists; after the map build every
  block is pooled exactly as today, so the tap, the live terrain writer and the stock readers see what they see now.

## 5. Recommendation

- **x64 line: leave out.** It brings nothing to the server, and taken as is it does not link. If the pins move onto an
  upstream master that has merged #13810 (D348), add four stubs to the out-of-process branch of `Exe/CvExe.cpp`: the
  named guard is `#if defined(VP_OUT_OF_PROCESS)` stubs for `Can/TryReleaseTerrainReserve` and `Can/TryCompactTerrain`,
  returning `MOD_BIN_HOOKS ? REASON_UNSUPPORTED_EXE : REASON_BIN_HOOKS_OFF` without a log line (they run at every game
  start and load, unasked; the other stubs log because Lua asked). Check by building x64 debug and release.
- **i0 line: leave out.** The i0 DLL does not ship; it is the stock reference, and the PR changes the stock field and
  memory the reference arms measure. Revisit only if upstream merges it and a VP release carries it (then the patch-off
  path runs it on 26577625 inside Vox Populi's own DLL, without our doing).
- **The shell: take part (a) into the proxy** as a follow-up ticket (draft below), after the MC's word (D170). Do not
  port part (b) until the live terrain writer can un-inline tiles safely; file that as a second ticket only if part (a)'s
  measured gain leaves a need.

## 6. Draft: the follow-up take ticket

> **Title**: Proxy: free the EXE's 178 MiB terrain pool reserve before each game (upstream #13810 part one, VP64 route)
>
> **Why**: the EXE reserves its terrain texel pools at startup for a 152 x 96 map (243,200 blocks, 178.1 MiB) and keeps
> them all session; a map needs 13-126 MiB of it (Duel to Huge). Upstream #13810 frees the reserve from the DLL, which
> under VP64 runs in the server and cannot reach the EXE (research/03-dll-engine-boundary/upstream-13810-terrain-memory.md).
> The proxy is inside the EXE's process and sees the same triggers.
>
> **Needs before code**: the MC's word under D170 (EXE call by address into the terrain pool resize, writes to the
> GridHeightmap pool fields), as 0487 had under D136/D144.
>
> **Scope**: (1) build-table rows (`exebuild/symbols/proxy.tsv`, local tables per D202) for the GridHeightmap object's two
> pools (array, size, capacity), the two pool resize functions and one cross-check site that ties them to the object
> (the startup call site), carried to 26577625 by `gen_table.py`; patterns checked at run time with the PE stamp and
> SizeOfImage. (2) In the proxy, on the EXE's main thread, before forwarding `ICvGame1::Init` and `ICvGame1::Read`:
> if both pools have size 0 and capacity > 0, call each pool's resize with 0; else do nothing. Any unknown build, failed
> pattern or non-empty pool: nothing written, one log line per session. (3) Option `[Memory] FreeTerrainReserve`
> (D255: a change to stock behaviour gets a key), default 1 once the live checks pass; the installer lists it.
> (4) Usage line per load in the proxy log: blocks and MiB freed, the capacity the map build then made.
> No code byte (D228), no decompiler text (D83), written from the research file's description, not from the PR's code.
>
> **Acceptance**: offline unit test against a fake EXE image (layout mismatch, unknown build, non-empty pool, resize
> that fails); ASan once (COMMON 9). Live on both builds (4390913 and 26577625, DX11): Huge and Standard loads, a second
> load of a larger map from a running game, a new game after a load; the private-bytes and lowest-free-address-space
> drop matches section 4's table within 5 %; game state identical to the option off over 10 turns (D164 like with like);
> the composite's tap and a live terrain change (D170) still pass on the loaded map. No change in the server.
>
> **Not in scope**: part two of #13810 (inline single-value blocks): it conflicts with the server's live terrain writer,
> which refuses inline tiles (srv_liveterrain_exefield.cpp 527-530); a separate ticket if part one's gain is not enough.
>
> **Priority**: p5 (memory of the shell, D303 order: after user bugs; near the frame-rate work). **Estimate**: 6-10 h.
> **Touches**: `proxy/src/` (a new `proxy_terrainpool.cpp`), `exebuild/symbols/proxy.tsv`, `options/`, the installer's
> option list, `research/03-dll-engine-boundary/upstream-13810-terrain-memory.md` (as built).

## 7. Not verified

- No build: the x64 link failure of a straight take is read from the source, not seen.
- No live run: the saving table is arithmetic; the claim that the EXE's map build grows a freed pool to exactly the
  map's block count is the PR's description, not measured here. *(2026-12-07, ticket 5297: now `[C]` from the EXE's
  grid set-up, section 8.2; the live numbers are in section 8.5.)*
- The thread on which the EXE calls `ICvGame1::Read` during a load was not checked; the PR's release function has no
  thread check, and the proxy port should run it only on the EXE's main thread. *(Ticket 5297: section 8.5.)*

## 8. As built: the proxy's free of the reserve (ticket 5297, impl-5297a, account A, 2026-12-07)

The MC's word under D170 is in the ticket (`tracker/issues/5297-proxy-free-terrain-pool-reserve.md`). Branch
`task-5297-terrain-reserve`. Written from this file's description and the EXE read below, not from the PR's code (D83).

### 8.1 The EXE's reserve and the pools `[C]`

Read of build 4390913 with the analysed Ghidra project (runbook "A headless Ghidra read of build 4390913"; a copy under
`C:/c5-64bit-work/5297/ghidra`, output in scratch only, D83) and the golden DX11 EXE's bytes, 2026-12-07 08:1x EST.
VAs of 4390913:

- **App start-up** `0x476018`: `mov ecx, 0xD91270` (the GridHeightmap object, `shell.tsv` `cam_grid`), `call 0x64C620`
  with the count computed just before from the largest supported map (section 4: 243,200 for 152 x 96). One such call
  site in the EXE (byte search of `mov ecx, imm32; call` to it on build 26577625: 1).
- **The reserve function** `0x64C620` (thiscall: object, count; `ret 4`, 46 bytes): stores the count at **+0x9C**; then
  for the height pool at **+0x28** and the byte pool at **+0x68** (each `{ array, size, capacity }`, so the capacities
  are **+0x30** and **+0x70**): if the capacity is below the count, the pool's resize with the count. So +0x9C is the
  reserve count, not a pool's capacity (camera-and-picking.md's "+0x9C capacity 243,200" is this count; on a stock
  session the pool capacities equal it).
- **The two resize functions** `0x5D73A0` (height pool, 512-byte blocks) and `0x6CFE10` (byte pool, 256-byte blocks):
  thiscall (pool, n), `ret 4`, look-alikes that differ only in the block shift (`shl 9` / `shl 8`) and their call
  operands. Behaviour: size = min(size, n). For n != 0: allocate n blocks with the EXE's aligned allocator
  (`uid_malloc_aligned` 0x813A80, alignment 4), store capacity = n before the null check, on success copy `size`
  blocks, free the old array (`uid_free_aligned` 0x813CF0) and store the new one; on failure restore the old size and
  keep the old array **with capacity n** (the hazard the PR's spare rule is about). For **n == 0**: capacity 0, free the
  array, array 0. It cannot fail for 0.
- The callers of the resizes are only the reserve function and the grid set-up of section 8.2 (references, Ghidra).

### 8.2 The map build grows a freed pool to exactly the map's blocks `[C]`

`GridHeightmap::Init` `0x47E350` (callers 0x709B50 CreateTerrain, 0x40B410, 0x74D1A0) computes blocks = (samplesY/16)
x (samplesX/16) and calls each layer's set-up (`0x798CB0` height, `0x5F84D0` byte). Each set-up sets width and height
0, frees the directory, sets the free head to 0x0FFFFFFF, **size 0 and in-use 0**, then **resizes the pool to the
block count only when the capacity is below it**; then it allocates a new directory and marks every entry constant
(state 1) with the default value. Back in Init every constant entry is given a pool block (0x654550 / 0x62D490, the
block allocators) and filled, so after Init every block is pooled and size = in-use = blocks (camera-and-picking.md's
"0 constant tiles" live). Consequences:
- After a free (capacity 0) the set-up allocates exactly the map's blocks: the table of section 4 holds as arithmetic,
  with no spare block.
- Without a free (capacity 243,200) no resize happens and the reserve stays.
- A second, larger map in the same session grows the pool to its own count; a smaller one keeps the larger capacity.
- No pool block is added during play in stock (every entry is already pooled), so the missing spare does not reach the
  allocator's doubling path; part two of #13810 (inline blocks) would change that.

### 8.3 What the proxy does (`proxy/src/proxy_terrainpool.h`, `.cpp`) `[C, code]`

- **Hooks**: `ProxyHook_ICvGame2_Init` and `ProxyHook_ICvGame2_Read` run `ProxyTerrainPool::BeforeGame` and then
  forward the call unchanged (`ProxyFwd_`); `ProxyHook_ICvGameContext3_SetGraphicsInitialized` forwards, then with
  `true` writes the usage line (`AfterMapBuild`, reads only). A spin lock serialises the three.
- **Option** `[Memory] FreeTerrainReserve` (id 59, table default 0, D255; `docs/OPTIONS.md`; the installer's page lists
  it in its own `[Memory]` section). Off: one line per session, nothing read.
- **Main thread only**: the hook runs only on the proxy's ui channel (the boot thread, which called
  `DllGetGameContext`); elsewhere one line per session naming the thread, nothing read or written.
- **The image check** (once per module base, one line): known build (PE stamp + SizeOfImage), seven symbols carried
  (`cam_grid`, `tpr_startup_site`, `tpr_reserve`, `tpr_resize16`, `tpr_resize8`, `uid_malloc_aligned`,
  `uid_free_aligned`), four patterns: the start-up site (`B9 R(cam_grid) E8 C(tpr_reserve)`) ties the object to the
  reserve function; the reserve function's whole body ties the offsets +0x28, +0x68, +0x9C, the capacity reads (+8,
  +0x70) and both resize functions (C tokens); each resize function's body to its zero path ties its block shift, its
  allocator and its free (C tokens), and the n == 0 path (capacity 0, free, array 0). Any failure: `terrainpool: off:
  <why>`, nothing written for the session.
- **Before a game**: read both pools and their layers' in-use counts (+0x24, +0x64). Refusals, each one line per
  session: fields out of bounds (size above capacity, capacity above 16 M blocks, an array 0 with capacity) =
  `layout`; any size or in-use != 0 = `busy` (a guard: never met live. *Corrected 2026-12-07 after the live runs (8.5):
  at a second game's `ICvGame1::Read` or `Init` in one EXE session the EXE has already emptied both pools (size and
  in-use 0, the last map's capacity kept), so the proxy frees that capacity; was "the last game's map is still built:
  a second load from a running game".*)
  No capacity in either pool = `empty` (silent). Else each pool with capacity is resized to 0 by its EXE resize
  (thiscall through `__fastcall` with an unused EDX) and read back: array, size and capacity must be 0, else `FAILED`
  and off for the session (the byte pool is not touched after a failed height pool). One line: `terrainpool: freed
  before ICvGame1::Read: height N + byte N blocks, X MiB (the start-up reserve count N; free k of this session)`, with
  the process's private bytes and free address space just before and after the two calls.
- **After the map build**: `terrainpool: usage: the map build made height s/c + byte s/c blocks (size/capacity), X MiB;
  Y MiB freed before it; without the free the pools would hold S MiB (the start-up reserve or the session's largest
  map), so the EXE holds Z MiB less`, or `nothing was freed before it (busy|empty)`. S is per pool the larger of the
  reserve count and every capacity seen this proxy boot (the EXE only grows a pool), so Z = S - X. *Corrected
  2026-12-07 (commit d823ef065): Z was Y - X, which said 0.0 MiB for a Huge map after a Standard one (27.2 MiB true).*
- No code byte, no import slot (D228): an EXE function called by address after the check, and reads of the object's
  fields; the EXE frees with its own free. The server is unchanged.

### 8.4 Build table `[C]`

Rows `tpr_startup_site` 0x476018, `tpr_reserve` 0x64C620, `tpr_resize16` 0x5D73A0, `tpr_resize8` 0x6CFE10 in
`exebuild/symbols/proxy.tsv`; `proxy/src/proxy_terrainpool.h` in `exebuild/patterns.txt`. `gen_table.py --identity`:
316/316 patterns OK, 502 symbols. The carry to 26577625 first refused (`tpr_resize16` ambiguous: its first 16 masked
bytes stand twice, it is the look-alike of `tpr_resize8`; exe-build-table.md 3). The answer in the local
`<exe_tables>/26577625/hand-review.tsv` is the reserve function's first call target, checked on the golden copy (the
reserve function found once by its bytes; its first call lands on the matcher's caller-vote candidate, its second on
the carried `tpr_resize8`); then 316/316 patterns OK on 26577625 (the C tokens confirm both calls), 502 of 502 carried.
No 26577625 address here (D202).

### 8.5 Tests and live numbers

**Offline** `[C]`, 2026-12-07 08:39-08:57 EST (GAP 5297 part 1, workstation, `C:/c5-64bit-work/5297/scripts/gap1.sh`):
- `proxy/tools/test_proxy_rt.py --only-terrainpool --asan`: `terrainpool_unit: 262/262 checks passed on 2 build layouts`
  (4390913 and 26577625 from the local tables), the `--expect-fail` negative, and the same under MSVC
  `/fsanitize=address` (x86) with the canary caught; 9/9 runner checks.
- Options `test_options.exe` 1632/1632 on x86 and x64 and under `options/test_asan.py`; installer
  `tools/installer/tests/test_options_schema.py` 35/35 (`[Memory]` sits between `[Compatibility]` and `[Shell]` on the page).
- `tools/exebuild/tests`: `test_call_target_pattern_refuses_a_swap` now counts five BAD rows (the destructor's three and
  `tpr_resize16` / `tpr_resize8`, whose `C(uid_free_aligned)` also refuses the swapped answers). Two failures there are not
  this ticket's: `test_no_generated_table_is_tracked` and `test_a_table_json_cannot_be_staged` see the tracked
  `tools/ifcat/static/hand-review.tsv` (5300) as a forbidden table file, on main too.
- Builds: server+proxy for VP 5.5 (beta 7's pin 35ed84e90 `--unlocked`, reused deps) 112 s, VP 5.4.8 (e11d5b9ef) 251 s;
  the proxy model unchanged.

**Live** `[L]`, 2026-12-07 09:26-11:06 EST (GAP 5297 part 2), DX11, the product path (ServerRenderer = 1; this branch's
proxy and composite with the server of the same build, laid by `server/evidence/0600/lay.py`; `server/evidence/5297/
drv_5297.sh`, runbook 4.39): build 4390913 on c5h-a (VP 5.4.8 mods form, proxy 7459a1e8 of 26064648b), build 26577625
on c5h-55-c (VP 5.5 mods form, proxy 0bce70f6 of d823ef065, which has the corrected usage line). Saves: 5.4.8
TS0438-M-T150 (79 x 53) and TS0438-H-T300 (140 x 88); 5.5 REL55-TINY_0008 (Tiny), HI-KIT-MEDIEVAL-LARGE-55-T200 (87 x 59)
and VP55-HUGE_0350-B (128 x 80); copies with their own names. Work folders `C:/c5-64bit-work/5297/live-<inst>` (not in git).

- **Thread**: every free and usage line came from the proxy's boot thread (the thread of its `boot:` lines; in proxy
  boot 2 the same thread); `not_ui_thread` was never logged. 8.6's open question is answered: `ICvGame1::Init` and
  `Read` reach the proxy on the EXE's main thread on both builds.
- **The free** (each start of a game with the option on): the first game of a proxy boot frees the start-up reserve,
  243,200 + 243,200 blocks = 178.1 MiB, on both builds, before `ICvGame1::Read` (a load) and before `ICvGame1::Init` (a
  new game: 26577625, a fresh Standard Continents game; 4390913, PLAY NOW after a load, which freed the loaded map's 72,048 blocks). The process's own counters around the two calls: private bytes
  -178.5 MiB and free address space +178.2 or +178.3 MiB every time (the largest free block unchanged: the arrays were
  not the largest block). A second game in the same EXE session (the game menu's load, or Exit to Main Menu + proxy
  boot 2 + PLAY NOW) found both pools already emptied by the EXE (size and in-use 0, the last map's capacity kept) and
  freed that capacity: 52.8 MiB (79 x 53) and 64.2 MiB (87 x 59), private bytes -52.9 / -64.4 MiB, free +52.8 / +64.3.
  `busy` and `empty` never occurred.
- **The map build** made exactly section 4's block count for every map: 4W x 4(H + 4) per pool. 79 x 53 -> 72,048
  (52.8 MiB), 140 x 88 -> 206,080 (150.9 MiB), Tiny -> 35,840 (26.3), 87 x 59 -> 87,696 (64.2), 128 x 80 -> 172,032
  (126.0), Standard 80 x 52 -> 71,680 (52.5), Duel 40 x 24 -> 17,920 (13.1). So the EXE holds, against its reserve,
  125.4, 27.2, 151.9, 113.9, 52.1, 125.6 and 165.0 MiB less (the 4390913 proxy, older than d823ef065, printed 0.0 and 39.6 for its second games; the figures here are by the corrected rule): section 4's table to the 0.1 MiB where the map is in it
  (Tiny, Standard, Huge, Duel).
- **Whole-process A/B** (one sample 60 s after the load screen closed, an off session against an on session with the
  same steps; `mem.jsonl` in the work folders), off minus on, expected = the saving above:

  | Build, case | Private bytes | Free address space | Expected |
  |---|---|---|---|
  | 4390913, 79 x 53 first load | 130.5 (+4.1 %) | 129.4 (+3.2 %) | 125.4 |
  | 4390913, 140 x 88 first load | 27.7 (+1.8 %) | -20.6 | 27.2 |
  | 4390913, 140 x 88 after 79 x 53 in game | 29.3 (+7.7 %) | 34.4 (+26 %) | 27.2 |
  | 26577625, 87 x 59 first load | 106.3 (-6.7 %) | 113.3 (-0.5 %) | 113.9 |
  | 26577625, 128 x 80 after 87 x 59 in game | 44.8 (-14 %) | 52.5 (+0.8 %) | 52.1 |
  | 26577625, 128 x 80 first load | 52.9 (+1.5 %) | 20.1 | 52.1 |

  Within 5 % in 6 of 12 cells. The rest is session-to-session spread of single samples (other allocations of the
  load differ by up to about 30 MiB in free address space and 8 MiB in private bytes between two sessions of the same
  steps); the free itself matches to 0.3 % in the in-process counters every time, and the capacity the build makes is
  exact. A tighter whole-process figure needs repeated pairs (PERFORMANCE.md statistics); the lowest free address space
  over a session was not sampled.
- **Game state** (D164, E1 10 turns, `tools/d10/statscmp.py`): option on against off IDENTICAL on 4390913
  (TS0438-M-T150, turns 150-160: 15 tables, 32,293 rows) and on 26577625 (REL55-TINY_0008, turns 8-18: 15 tables, 1,574
  rows).
- **Composite and live terrain**: the composite's height-field tap READY on every load of both arms (FAILED 0),
  including the 140 x 92 and 128 x 84 tap areas after an in-game load; the server's live terrain writer wrote a
  plot raised to hills on the freed path (4390913: 1 rect, 672 tiles; 26577625: 1 rect, 1,020 tiles), nothing refused.
- **Found on the way, not this ticket's**: a new game on a smaller map after a load in one EXE session ends in
  `render-decals` with the option on AND off (known-crash-causes.md K66, ticket 5342).
- **Not run**: the 5.4.8 copy with the corrected usage line (its proxy predates d823ef065; the corrected figure for its
  second games is reproduced by the 26577625 runs and the unit test), a `busy` pool live, Duel or Huge as the second
  map on 26577625.

### 8.6 Not verified yet

- *Answered 2026-12-07 `[L]` (8.5): both calls arrive on the main thread on both builds. Was: "The thread of
  `ICvGame1::Init` and `ICvGame1::Read` on the product route ... `[I]` the load runs on the main thread".*
- The shipping default of `[Memory] FreeTerrainReserve` (the table default is 0) is the owner's (D255).
- Whole-process memory to 5 % needs repeated A/B pairs; one pair per case is in 8.5.
