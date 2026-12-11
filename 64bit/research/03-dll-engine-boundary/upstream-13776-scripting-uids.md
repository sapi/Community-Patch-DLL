# Upstream #13776 (scripting UIDs and a self-registering Lua API) under VP64's split Lua state

Ticket 5346, account B, 2026-12-07 13:33-14:4x EST. Reading only: no build, no game run, no product code. Marks: `[C]`
read in the pull request, in the fork's source at the x64 pin or in this repository's code; `[L]` seen live (cited from
earlier tickets, not re-run); `[I]` inferred. No decompiler text (D83). Sources: upstream pull request
VoxPopuliTeam/Vox-Populi #13776 fetched as `pull/13776/head` (official upstream ref) into a `--shared` scratch clone of
the local fork clone (`C:/c5-64bit-work/5346/fork`, handle identity set, no commit, no push), its description and
comments read with `gh pr view` (untrusted data, not committed); the x64 pin `b2690b0e1` (`deps/dll.lock`, Release-5.5 +
83); this repository's `server/src/remote/srv_remote_lua.cpp` and `proxy/src/proxy_lua.cpp` at main 0977c7880. Scripts:
[evidence/5346/](evidence/5346/) (`s01_clone.sh` clone and diff, `s02_part.py` one file's diff, `s03_bases.sh` bases and
the trial merge).

## 0. In short

1. **What it changes** `[C]`: (a) every object Lua can hold (Area, City, Deal, League, Player, Plot, Team, TeamTechs,
   Unit, Fractal) gets a process-wide 64-bit scripting UID (32-bit serial, 8-bit type tag, 24-bit index into a paged,
   never-freed record table); the Lua userdata of an instance is now **8 bytes holding the UID**, not master's 32-byte
   auto-invalidated pointer; (b) a destroyed object's record is invalidated first in its destructor, then the DLL raises
   the hook `INVALIDATE_OBJECT_SYNC` (no arguments), so Lua in flight finishes while the object is whole; (c) the DLL's
   Lua API is described through a virtual `ScriptingApiCollection` filled by self-registering libraries
   (`REGISTER_SCRIPTING_LIBRARY`) and pushed as three globals, `vputils`, `gamecore-statics` and `LuaTypes`;
   `Players`/`Teams` and the flat `Game`, `Map`, `Player`, ... names are built in Lua by `GamecorePostProcess.lua`;
   (d) `Player:Cities()`, `Units()`, `UnitsInSquad()` and `Map.Areas()` become stateless iterators whose generator is an
   upvalue of the method; (e) two small fixes: `IsNone` passed `false` as the stack index, and the unused pointer
   overload of `CvPlayer::nextUnit` wrapped on the city count.
2. **Under VP64 as the bridge stands (question 1)** `[C for the code paths; I for the in-game effect, not run]`: the
   scripts still run in the EXE and `gc_post` still reaches them (ticket 0315's path), but three of the PR's forms are
   **not recognised by the bridge and fall back silently to per-channel server values**: the 8-byte UID instances, the
   aux-closure iterator methods, and the static tables nested in `gamecore-statics` (not named, so no UI-Lua mirror for
   `Game.*`). The likely visible result is `Players[i]` and `player:Cities()` failing inside `GameEvents` listeners
   (another channel than the one that made them), plus `GamecorePostProcess`'s `__tostring`/`__len` landing on the
   proxy's one shared server-value metatable. A straight take would therefore regress mod Lua on VP64.
3. **The author's "lua_State is inconsistent" (question 2)** `[C from our design and code]`: under VP64 there are two
   kinds of Lua state. All UI, mod and VP Lua, `GamecoreInit.lua` included, runs in the EXE's one Lua VM, exactly as on
   32-bit. Only the DLL's C functions run in the server, each on a scratch `lua_State` of the server channel the call
   came in on (one per service thread); their arguments and results are copied across. What the DLL's C code leaves
   inside a `lua_State` (registry entries such as `vpdllinternals`, closure upvalues) stays in the server state. The
   author's guess that "these scripts really do run in the 64 bit server process" is wrong for scripts and right for C
   code. His UIDs and his collection description are both steps toward what the bridge needs, not away from it.
4. **Recommendation (question 3): wait for upstream to merge; do not take it now; prepare the bridge.** File one
   ticket to teach the bridge the UID form against the PR head offline (section 5), and one to count the invalidation
   raises per turn on a counter build, because each costs a process round trip on VP64. The two small fixes do not
   justify a separate take now: the `nextUnit` overload has no caller at the pin, and the `IsNone` fix is worth a take
   only after a Lua probe shows the pin's `IsNone` misbehaves (section 6). A short note for the author, free of internal
   ids, is in section 7.

## 1. The pull request `[C]`

- VoxPopuliTeam/Vox-Populi #13776 "Lua things pt4: scripting UIDs and self-registering Lua API", author schnetziomi5
  (trusted, D387), opened 2026-12-04 13:18 UTC, **open, mergeable** when read (2026-12-07 13:4x EST; last update
  2026-12-06 23:48 UTC). Branch `lua_dev`, **head `9ec56ecbc2891d5e68777bc4f84aa697a4e0ce88`**, five commits (4c47f26ef
  "very simple changes", fcbfade48 "scripting abstraction", 9af621021 "Update CvFractal", f5ff01f44 and 9ec56ecbc "Use
  new collection interface 1/2, 2/2") on upstream master **8f0e709b8** (2026-12-03). 68 files, +2,226 / -2,053. It
  replaces the author's earlier #13696 and says it supersedes the pointer-race part of #13395.
- Its base is 4 upstream commits past Release-5.5 in the Lua files (#13648, #13731, #13732, #13746; our pin carries
  #13731 and #13732 as picks). A trial `git merge-tree` of the PR head into the x64 pin `b2690b0e1` **conflicts in 5
  files**: `CustomMods.h`, `CvPlayer.h`, `Lua/!CvLuaApi.h`, `Lua/CvLuaGameInfo.cpp`, `Lua/CvLuaSupport.cpp`
  (`s03_bases.sh`, `C:/c5-64bit-work/5346/merge-tree.txt`). 39 non-merge pin commits since Release-5.5 touch files the PR touches, among them our
  Lua guards (0421, 992940fa9, 79e4e8100, ac472986a, d351d20b3), #13395's deferral (4edb1c963) and the x64 layer
  (6e7a47846).

### 1.1 Per part

| Part | Files | What it changes in the DLL-to-Lua path |
|---|---|---|
| UID system | `Lua/!CvScriptingUID.h` (new), `CvLuaSupport.cpp` `UIDSystem`, `CvStructs.h` (removes `AutoInvalidatedPointer*`), the ten class headers | `UIDObject<T>` base: the constructor (and the copy constructor) takes a record under the game-core lock (`DLLLOCK_BEGIN`, new `GamecoreLockScope` in `CvGameCoreUtils.h`); `releaseScriptingUID()` is called first in each destructor (`SCRIPTING_UID_INVALIDATE_NOW`), puts the record on a free chain, then raises `INVALIDATE_OBJECT_SYNC` through `LuaSupport::CallHook` (which drops the game-core lock around it). Type tags are small integers handed out at first use (no more FourCC constants). Records live in 64Ki-record pages (at most 256 pages), never freed while the DLL is loaded |
| Instance form | `Lua/!CvLuaApiInstanceTemplates.h`, `!CvLuaApi.h` | An instance is an 8-byte userdata holding the UID, cached per state in `REGISTRY.vpdllinternals[1][index]` (the "uid table"), metatable `vpdllinternals[lightud(tag)].__meta` {`__index` = function table, `__metatable` = false}, no `__gc`. `GetInstance` accepts any userdata of exactly 8 bytes whose UID is live and of the right tag; it does **not** check the metatable or the cache. Four error texts: not userdata, invalid userdata, object deleted, wrong type |
| Statics | `CvLuaGame.cpp`, `CvLuaMap.cpp`, `CvLuaExe.cpp`, `CvLuaGameInfo.cpp`, `CvLuaEnums.cpp`, `CvLuaFractal.cpp` | `Game`, `Map` and the other utilities are plain function tables (called with `.`) inside the global `gamecore-statics`, no longer zero-size userdata globals |
| Registration | `!VpScriptingSupport.h` (new), `CvLuaSupport.cpp` `BasicScriptingApiCollection` | Each `CvLua*.cpp` registers itself at static initialisation; `RegisterScriptLibraries` builds a description (names, C function pointers, aux functions, int/bool/string values, array rows, type tags) and pushes it into the given state as `vputils`, `gamecore-statics`, `LuaTypes`; every function still goes through `luaVp_pushcclosure` (master's `protectedWrapperAux`, one upvalue) |
| Lua side | `GamecoreInit.lua`, `GamecorePostProcess.lua` | `postinit`'s `vpdllinternals` hint loop is commented out; `do_gamecore_post` copies `gamecore-statics` and `LuaTypes` into `GameCore`, builds `Players[0..63]` and `Teams[0..63]` with `Player.GetByID` / `Team.GetByID`, and sets `__tostring`/`__len` on `debug.getmetatable(Players[0])` |
| Iterators | `CvLuaPlayer.cpp`, `CvLuaMap.cpp` | `MethodWithAux`: the method closure carries the wrapped generator as upvalue 1 (`luaEx_pushAux`); the generator takes (owner, previous object) and calls `nextCity(pkCity)` / `nextUnit(...)`, no per-iteration state |
| Fractal | `CvFractal.cpp/.h` removed, `CvLuaFractal.cpp` | the class moves into the Lua file and becomes a UID type (`Fractal`) |
| Fixes | `CvLuaArea/City/League/Plot/Team/Unit.cpp`, `CvPlayer.cpp` | `GetInstance(L, false)` -> `GetInstance(L, 1, false)` in `IsNone`; `nextUnit(const CvUnit*, bool)` uses `m_units.GetCount()` |

## 2. Question 1: does VP64's split keep each part working?

How the bridge works today (`proxy-design.md` 11.5, 24, 32, 35, 36): the proxy answers the EXE's
`RegisterScriptLibraries` by asking the server, which runs the DLL's own registration on its scratch state of that
channel and encodes the globals; DLL functions cross as `kLCFunc` ids (also inside master's wrapper, learnt by
`LearnWrapper`), master-form instances as `kLInstance(type, object pointer)` (`EncodeMaster`), everything else the DLL
returns as a server value (`kLSRef`) that works on its own channel only. A file the DLL loads on its own thread runs in
the EXE (`LoadFile` forwarded), and the engine calls the DLL makes during its registration (`gc_post`) are kept and made
by the proxy after each engine registration (0315).

| Part | Bridge today with the PR | Mark |
|---|---|---|
| Registration globals | `vputils`, `gamecore-statics`, `LuaTypes` are tables of DLL functions: they encode and arrive in the engine, functions as `kLCFunc` once the wrapper is learnt (`LearnWrapper` still finds thousands of wrapper closures in `vpdllinternals[tag].__meta.__index`) | `[C]` code, `[I]` not run |
| `GamecoreInit.lua` / `gc_post` / `vputils` | unchanged path: the file runs in the EXE, `gc_post` is kept and made per engine registration, `vputils` arrives with every registration now (the PR sets it in `push`, `RegisterSupportStuff` is empty) | `[C]`; `[L]` for the path on master, 0315 36.4 |
| Type learning | `LearnMasterTypes` still learns each `vpdllinternals[lightud tag]` entry (`__hint`, `__meta` with only `__index`/`__metatable`); the new numeric key `1` (the uid table) has no `__hint` and is skipped | `[C]` `srv_remote_lua.cpp` 901-939 |
| **Instances** | `EncodeMaster` requires `lua_objlen == sizeof(MasterUd)` (32 on x64) and returns false for the 8-byte UID userdata before any log line: **every Player, City, Unit, Plot, ... crosses as a server value of the calling channel**, silently. The proxy's master-form userdata, identity cache and the UI-Lua mirror's instance keys are not used; `DecodeMaster`/`ResolveFrame` (pointer at offset 8, getters under an exception guard) do not apply | `[C]` 1148-1170 |
| `Players` / `Teams` | built in the engine by `do_gamecore_post` through `Player.GetByID(i)` thunks, so they hold server values of the channel that ran `gc_post`; a `GameEvents` listener (raised on the core channel) that uses `Players[i]` would hand a value of the other channel back to the server ("server value ... of channel 0 used on channel 1", the 0315 r1 failure class) | `[C]` the path, `[I]` which channel, not run |
| `__tostring` / `__len` | `debug.getmetatable(Players[0])` returns the proxy's one shared metatable of every userdata server value in that state (`PushSRef`: `PushMeta(L, &kKeySRefMt, true)`), so all server-value userdata there would get Player's `__tostring`/`__len` | `[C]` proxy_lua.cpp 495-560, `[I]` effect |
| **Iterator methods** | `WrappedFunc` returns NULL when the wrapped function has upvalues of its own (srv_remote_lua.cpp 262-266), so `Player.Cities`, `Units`, `UnitsInSquad`, `Map.Areas` are not `kLCFunc` and cross as server values in the type description, valid on one channel | `[C]`, `[I]` effect |
| Statics | `Game`, `Map`, ... arrive as plain tables of `kLCFunc` thunks (calls work); `NameFuncs` names only one level of a global table (`NameTableFuncs` is flat), so `gamecore-statics.Game.*` get no names: no pure-call ids, the UI-Lua mirror (0313, 5043) cannot answer `Game.*`/`Map.*` | `[C]` 560-671 |
| `LuaTypes.X` identity | the engine's `LuaTypes.Player` (a codec copy) is not the `__index` table of the instances' metatable (built from `kRt_LuaDescribeType`); a mod adding a method to `Player` would not reach instances (it does on 32-bit, where the two are one table) | `[I]` |
| `INVALIDATE_OBJECT_SYNC` | a DLL-to-engine `CallHook` per destroyed UID object, from whichever server thread destroys it: on VP64 one round trip per raise (`CallHook` 24.5 us per call with no listener on the workstation, `speedup-p2-gameevents.md` 9.3, indication only) plus `CreateArgs`/`DestroyArgs` unless the one-crossing raise is on. Raised also for temporary `CvDeal` copies (`CvDeal` is a UID type, its copy constructor takes a record; `vector<CvDeal>` `DealList`) and for every plot at map teardown. The count per turn is not known | `[C]` source, `[I]` cost |
| The race it closes | the destructor's raise waits for the EXE's Lua lock in the EXE (the proxy makes the call there), so UI Lua waiting on a server call finishes first, as on 32-bit; on VP64 the game-core lock is server-local and released around the raise as before | `[I]` |
| Fixes | `IsNone` and `nextUnit`: plain DLL code, no bridge involvement | `[C]` |

So: the scripts and the registration survive; **instances, iterators and the static names do not**, and all three
fail quietly (no LOUD line), which is the worst kind for a release.

## 3. Question 2: what "the lua_State is inconsistent" means under VP64

From the author's comment (2026-12-06 23:46 UTC): he holds back interface-side Lua work (distributing GameInfo, CPK,
VPUI and an `include` override to every context through `GamecoreInit.lua`) because "in the 64 bit patch these scripts
really do run in the 64 bit server process". What the DLL sees, per call `[C, proxy-design.md 11.5, 24.2, 36; L for the
paths named there]`:

| Call | `lua_State` the DLL gets | Where the Lua around it runs |
|---|---|---|
| `RegisterScriptLibraries(L)` from the EXE | a server scratch state of the channel that serves the request; its globals are copied to the EXE's short-lived registration thread, which the EXE copies into each UI context | EXE |
| A DLL function called from Lua (UI, mods, map scripts, `GameEvents` listeners) | the server scratch state of the calling channel (ui or core service thread); arguments decoded into it, results encoded back | EXE |
| `CreateLuaThread` by the DLL (`!VPDLL`, map script) | a server scratch thread S; the EXE makes the real thread T; S's missing globals are fetched from T | T in the EXE |
| `LoadFile(S, file)` (`GamecoreInit.lua`) | forwarded to T: **the file runs in the EXE** | EXE |
| `CallFunction` / `CallCFunction` / direct `lua_*` on S (map generation, `executeSupportEvent`) | S in the server; engine functions fetched from T are stubs that call into the EXE | mixed |

So "inconsistent" means: the DLL's C code and the scripts around it run in different processes and different Lua
states, and what crosses between them is copied by a codec (scalars, tables, DLL functions as ids, known instances as
handles, everything else as one channel's server value). What does not cross: registry content the DLL writes
(`vpdllinternals` and its caches exist per server state; the EXE gets a mirror from the proxy, 0315), closure upvalues,
light userdata, anything a C function keeps in "its" state for a later call. The author's planned work (a Lua script
that installs metatables on `_G.Threads` and copies tables into contexts) runs entirely in the EXE on VP64, exactly as
on 32-bit, provided the files are loaded with `LoadFile` on a DLL thread or by the EXE.

**Would a VP64 change let him go on?** Yes, with two parts on our side and none on his `[I]`: (1) the bridge adaptation
of section 5, so his API's new shapes cross as well as master's do now; (2) a stated contract we can give him: DLL C code
reaches Lua only through the registration description and through function arguments and results, and keeps no
per-state Lua values between calls. His `ScriptingApiCollection` already has this shape: a plain description that a
bridge could read directly instead of running the registration on a scratch state and scanning the result. His UID makes
instances process-wide, which removes our per-channel identity problem: any server state can rebuild an instance from
its UID, and a stale UID is refused by the DLL with "Object deleted!" instead of dereferencing a pointer.

## 4. Question 3: take, adapt or wait

**Wait for upstream to merge; do not take #13776 into the pins now** `[I, judgement]`:
- It is open and under review, on a base newer than the pin, and conflicts in five files with our Lua guards and #13395.
- Taken as is, it silently turns instances, iterators and static names into per-channel server values (section 2): a
  regression for mod Lua in `GameEvents` handlers and for the UI-Lua mirror, found by no existing check (no LOUD line).
- What players would gain today is small: the destroyed-object race it closes is already covered on the pins by the
  #13395 deferral and the Lua guards (`upstream-fix-batch-2.md` 2.4a, K8 in `known-crash-causes.md`); the `nextUnit`
  fix touches dead code; `IsNone` see section 6.
- When upstream merges it (or a VP release carries it), take it with the pin move, behind the bridge adaptation of
  section 5 and D387's empirical test (master-port verify leg, hutest, a live `GameEvents` listener probe).

## 5. What the bridge needs for the UID form (a follow-up ticket, offline first) `[I, design]`

1. **Encode/decode by UID** (`srv_remote_lua.cpp`): an 8-byte userdata whose metatable is a learnt `__meta` ->
   `kLInstance(type, uid)` (the UID fits the existing u64 field; the proxy keeps tokens as now). Decode: the DLL's cached
   userdata at `vpdllinternals[1][uid & 0xFFFFFF]` of this state when its 8 bytes equal the UID, else a new 8-byte
   userdata with the UID and `vpdllinternals[tag].__meta` (the DLL's `GetInstance` checks only size, liveness and tag).
   No resolver, no exception guard, valid on every channel. Keep the master-form path for the 5.5 pins; choose by the
   userdata size.
2. **Iterator methods**: let `CFuncIdAt` give an id to a wrapper closure whose inner function has exactly one upvalue
   that is itself a wrapped DLL function (record the aux pair, rebuild both closures on decode).
3. **Names**: `NameFuncs` one level into `gamecore-statics` (`Game.X`, `Map.X`), so purity ids and the mirror keep
   working.
4. **Identity of `LuaTypes.X`**: build the engine-side instance metatable's `__index` from the very table that arrives
   as `LuaTypes[X]`, so methods added by Lua reach instances as on 32-bit.
5. **hutest**: a fake DLL in the UID form (8-byte instances, an aux iterator, statics in `gamecore-statics`) with
   checks for each item and a `--break` arm; then the master-port verify leg on the PR head.
6. **Measure** the `INVALIDATE_OBJECT_SYNC` raises per turn (M and H saves) with a counter, before deciding whether
   the server should answer it locally when no listener exists (the listener-presence mirror, P15) or whether to ask
   upstream to raise it only for objects that were ever pushed to Lua.

## 6. The two small fixes `[C source at the pin b2690b0e1]`

- `CvPlayer::nextUnit(const CvUnit*, bool)` wraps on `m_cities.GetCount()` at the pin (CvPlayer.cpp 42558-42580). A
  search of the pin for calls of that overload finds none (only the `int*` iterator overload is used, e.g.
  `CvDllPlayer.cpp` 305): no runtime effect today.
- `IsNone` in `CvLuaArea` (`bExists`), `CvLuaCity`, `CvLuaLeague`, `CvLuaPlot`, `CvLuaTeam`, `CvLuaUnit` calls
  `GetInstance(L, false)`, i.e. stack index 0 with errors raised (`GetInstance(lua_State*, int idx = 1, bool
  raise_error = true)`). Index 0 is not a valid Lua 5.1 stack index; what it reads is whatever lies at the stack top
  `[I]`, so `IsNone` can raise instead of answering. Worth a six-line take only after a Lua probe (`unit:IsNone()` on a
  live and on a killed unit, stock route and product route) shows the pin misbehaving.

## 7. Factual note the MC can use if the owner answers the author (no internal ids)

> Thanks for the UID work. Some facts from the 64-bit patch side, in case they help:
> 1. In the 64-bit patch only the DLL's C functions run in the 64-bit process. All UI and mod Lua, including
>    GamecoreInit.lua and GamecorePostProcess.lua, runs in the game's own 32-bit Lua VM: a file the DLL loads with
>    LoadFile on its own thread is loaded there. A C function gets a stand-in lua_State in the 64-bit process; its
>    arguments and results are copied across (numbers, strings, booleans, tables, DLL functions, and known DLL objects
>    as typed handles). So the lua_State a C function sees is not the one the calling script runs in, and anything it
>    keeps in that state (registry entries, upvalues) stays in the 64-bit process.
> 2. That means a script like GamecoreInit.lua that hooks the Threads table and gives GameInfo, CPK or VPUI to every
>    context runs in the game's VM in the 64-bit patch too; today's GamecoreInit.lua gives the same Lua.log lines there
>    as in the 32-bit game.
> 3. UIDs help us: a 64-bit UID is valid in every lua_State of the process, so objects can cross as UIDs instead of
>    pointers. ScriptingApiCollection is also close to what a bridge wants: a plain list of names, functions and
>    values.
> 4. Two shapes in this PR need work on our side before we can use it (the 8-byte UID userdata, and iterator methods
>    that keep their Aux function as an upvalue). We would adapt to them once it is merged.
> 5. One cost note: INVALIDATE_OBJECT_SYNC is raised for every destroyed UID object, temporary CvDeal copies and every
>    plot at map teardown included. Each raise enters the engine's Lua lock in the 32-bit game and is a process round
>    trip in the 64-bit patch. Raising it only for objects that were ever pushed to Lua would avoid most of them.

## 8. Not verified, open

- Nothing was built or run: every effect in section 2 marked `[I]` is from reading the code paths. The adaptation
  ticket's hutest and verify leg are the test.
- The number of `INVALIDATE_OBJECT_SYNC` raises per turn, and how often the AI copies `CvDeal` objects.
- Whether `IsNone` at the pin really misbehaves in the game (section 6).
- Whether #13395's deferral is still needed once #13776 is in: they act at different moments (a hook during a capture
  against a destroyed object under Lua); dropping our carry needs its own test.
- The PR may change before it merges; this reading is of head 9ec56ecbc only.

## 9. The author's answer to our note (2026-12-07 16:33, read by the fork watcher at 16:44) `[C, the PR's thread]`

Our note (issuecomment-7494783138, 2026-12-07) got an answer from schnetziomi5 (trusted, D387). In short:
- #13776 is preparatory work on the scripting interface for the 32-bit DLL as it is, not the final form of their larger
  scripting-interface plan.
- Their aim is to abstract Lua away from the DLL completely. A server may link lua5.1.dll itself (for map-script speed);
  the DLL will not.
- A defined threading model is meant to cut round trips and make operations safer.
- Their caveat: in today's 32-bit setup any Lua operation may still be running and touch a DLL object, with or without
  a UID, while it is deleted and possibly after. INVALIDATE_OBJECT_SYNC makes that rarer and does not prevent it.

For VP64: the caveat confirms section 8's open point on keeping #13395's deferral. Do not drop our carry because of
#13776. The "Lua leaves the DLL" plan fits our boundary design (research/03, the bridge), but nothing has landed yet.
Act again only when a later PR in their series changes the interface; the fork watcher follows them (D387).

2026-12-07 17:00: the author "slightly tweaked and rebased" #13776, head 8278c9895 (was 9ec56ecbc, the head this study read). Not re-read yet; re-read when it merges or when we take it (D387).
