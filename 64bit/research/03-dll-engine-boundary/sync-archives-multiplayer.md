# Multiplayer sync archives: what the patch answers, and the Next Turn crash of fork #68 (ticket 5366)

Ticket 5366 (2026-12-08, impl-5366, account B; branch `task-5366-mp-sync-archive-av` from main dd393d943). Read only:
the product source on main, the DLL fork's source at local checkout `Community-Patch-DLL-x64`
(e9d0c4837), the interface catalogue's evidence (`tools/ifcat/evidence/5301`-`5305`), the player's report text on fork
issue #68, `tools/exebuild/addr_match.py` between the two EXE builds, and a headless Ghidra read of build 4390913
(section 3.1; nothing of its output is committed, D83). Draft reply for the MC: `server/evidence/5366/draft-reply.txt`. No game, no build, no testbed. Marks: `[C]` source, dump or
static read; `[L]` seen live; `[I]` inferred. Addresses are DX11 VAs of build 4390913; no address of build 26577625 is
written here (D202); the player's own module offsets are not repeated.

## 1. The mechanism in the DLL [C]

Every `CvPlayer`, `CvCity`, `CvPlot` and `CvUnit` owns a `CvSyncArchive<T>` (`CvSerialize.h`), a subclass of
FireWorks' `FAutoArchive` (`FirePlace/include/FireWorks/FAutoArchive.h`). `FAutoArchive` is a polymorphic class: a
vtable of five slots (the destructor, `getVariableName`, `setVariableName`, `debugDump`, `stackTraceRemark`), a
`std::vector<FAutoVariableBase*>` of the archived variables and a `std::set<FAutoVariableBase*>` of the changed ones;
its other methods (`save`, `saveDelta`, `loadDelta`, `findMismatchedVariables`, `findVariable`, ...) are not virtual
and are compiled into every module that links FireWorks, the EXE included. The archive is filled (`initSyncVars`) only
in a network multiplayer game.

The out-of-sync check runs in two halves:

- **Sending (DLL -> EXE).** The EXE calls `ICvNetworkSyncronization1::Sync{Players,Cities,Plots,Units}`; the DLL's
  `FSerialization::Sync*` (`CvPlayer.cpp:76`, `CvCity.cpp:62`, `CvPlot.cpp:47`, `CvUnit.cpp:74`) return at once unless
  `isNetworkMultiPlayer()`; then, for the active player's objects (and, on the host, the AI players'), each archive with
  changes writes its delta into an `FMemoryStream` and calls `gDLL->send{Player,City,Plot,Unit}SyncCheck(owner, id,
  stream, callStacks)`. The EXE sends that to the other machines.
- **Receiving (EXE -> DLL).** On a peer's sync-check message the EXE looks up its own copy of the object and calls
  `ICvPlayer1/ICvCity1/ICvPlot1/ICvUnit1::GetSyncArchive()`, which returns a reference to the DLL's live archive
  (`CvDllCity.cpp:204` etc.), and runs its own compiled `FAutoArchive` code on it to compare the peer's values with
  the local ones (section 3 for what that code does).

`ICvNetworkSyncronization1::Clear*Deltas` run at every turn end and once at a load [L, interface catalogue S8,
`interfaces-and-traffic.md`].

## 2. What the patch answers today [C]

- **The server never sends.** `send{Unit,Plot,City,Player}SyncCheck` take an `FMemoryStream&` and a vector of string
  pairs, so the generator calls them not mechanical; the server's `RemoteGen_ICvEngineUtility*` bodies are loud
  defaults that call `SrvRt::Unserved` (`proxy/gen/gen_runtime.py:1506`, `server/src/remote/srv_rt.cpp:1235`: one
  `remote: UNSERVED (first call)` line, then counted) and return. Nothing reaches the EXE, so a machine on the 64-bit
  path sends no sync checks to its peers. `server-host.md` 11.2 lists them as "stub, not allow-listed: no response;
  multiplayer"; `proxy/model/policy-table.tsv:292-296` has the target policy `post` that was never generated.
- **The proxy answers GetSyncArchive with a zeroed dummy.** (Corrected 2026-12-08 by ticket 5367: on its branch the four
  have a hand-written hook that ends the game with the error report on the first call, route R2, section 7; the text
  below describes main before 5367.) The four `GetSyncArchive()` have no hand-written hook; the
  generated loud default (`proxy_hook_defaults.gen.cpp`, emitted by `gen_runtime.py:1364-1375`) calls
  `ProxyRt::Unimplemented` (`proxy/src/proxy_rt.cpp:3459`: one `UNIMPLEMENTED <key> (0x...)` line, then counted; fatal
  only under `strict=1`) and returns `default_ret` (`gen_runtime.py:1009`), which for `FAutoArchive&` is
  `VpGenDummyRef<FAutoArchive>::Get()` (`gen_runtime.py:136`, `:1186-1189`): a reference to a static block of zeros the
  size of `FAutoArchive`, one block shared by all four interfaces and all objects. Its vtable pointer is NULL and its
  vector and set are all-zero (a VC9 `std::set` with a NULL head node is not even a valid empty set). Any virtual call
  on it reads its function pointer from address 0 + 4 x slot; walking the set reads through its NULL head.
- **Both were known and left for later:** `proxy-design.md` 4 (the Streams row: "the proxy owns one archive per object
  and refreshes it from the server when the EXE asks (multiplayer sync only)"; the three hardest cases, item 2); `civ5map-format.md` 10
  (the four `GetSyncArchive` are the last generated loud defaults; `proxy/tools/test_proxy_rt.py:278-284` uses
  `ICvPlayer1::GetSyncArchive` as the strict checks' target, so a hook for it must move that test to another method);
  `multiplayer-missing-dlc.md` 4.4 and `idea-0458-third-extras-category.md` ("network multiplayer does not run on the
  product today").

**When the EXE asks [L/I].** Two two-human internet games with the patch on both machines never called
`GetSyncArchive`: the interface catalogue's S8 (5303 runs `local:5303-s8h`/`s8j`, 3 turns, build 26577625; `seen.tsv`
rows for all four: not seen) and ticket 5125's r2 (5 turns, `multiplayer-missing-dlc.md` 4) [L]. In both the servers
logged the `send*SyncCheck` UNSERVED lines at the first turn end and no out-of-sync line. With no machine sending,
no machine receives, and the receive half never runs [I, consistent with section 3]. So an all-patched game does not
call it; a game in which some peer's EXE does send sync checks (a peer on Vox Populi's own 32-bit DLL: no patch, or
the patch switched off with `mode=off` / `vp64helper off`) makes every patched machine call it at the first turn end at
which that peer has deltas, which in a new game is turn 1 [I].

## 3. The player's crash frames (fork #68) [C for the mapping]

The report (fork #68, opened 2026-12-08 06:10 UTC; 0.1b7h1, repo 7345445b8, dll_pin 35ed84e90, EXE 26577625, VP 5.5v2
BigPack modpack, RTX 3080; the RX 7900 XT machine of the same lobby never crashes): access violation on Next Turn on
the proxy's boot thread (the EXE's main thread), read of 0x0 and in another run 0x44; `vpproxy.log` has
`UNIMPLEMENTED ICvCity1::GetSyncArchive() (0x00070019)` 5 ms before; `server.log` the UNSERVED
`sendCitySyncCheck` / `sendUnitSyncCheck` / `sendPlayerSyncCheck`. The same player's stock 32-bit VP 5.4.8 and 5.5
`crashes.log` (2026-12-06 to 07) has faults in the same EXE function at four nearby instructions (wild reads, one
execute at a wild address) with Sub2G address space nearly used up.

The player's frames carried from 26577625 to 4390913 by `tools/exebuild/addr_match.py` (2026-12-08; every match
`bytes16` or `callers 2/2`, confidence high; one return address unmatched; map kept local at
`C:/c5-64bit-work/5366/map_new_to_old.csv`):

| Frame | 4390913 | What it is |
|---|---|---|
| top (all four stock offsets and VP64's) | 0x83BA1F-0x83BA30 | one function, section 3.1 |
| caller, VP64 run | 0x52BA30, in 0x52B8F0 | the EXE's only call site of `ICvCity1::GetSyncArchive` is 0x52BA01 in the same function (`tools/ifcat/evidence/5302/call-sites.tsv:109`) |
| caller, stock runs | 0x698EEC, in 0x698E80 | the EXE's only call site of `ICvPlayer1::GetSyncArchive` is 0x698EBD in the same function (`call-sites.tsv:1489`) |
| the four below, both | 0x422F29 (in 0x422ED0, callers 2/2), one unmatched, 0x7FE4E9, 0x7FE4A2 (0x7FE4A2 is in the net receive function 0x7FE280) | the EXE's net receive and main loop; a frame list from a stack scan, so the order is not proven [I] |

So **both** crashes are on the receive half of the sync check: the VP64 one in the city handler, right after the call
that returned the zeroed dummy; the stock ones in the player handler, in the same shared function below it. Neither is
on a graphics path. The fork reply's first guess (a graphics-related path, because only the NVIDIA machine crashes)
is not supported.

### 3.1 What the EXE does with the archive [C, headless Ghidra read of 4390913, 2026-12-08 01:35-01:36 EST]

Read with the runbook's form (own copy of the analysed project, `Dec.java`, desk GAP #35896-#35899), behaviour in own
words (D83):

- **The receive chain.** The net layer's receive function (0x7FE280; it writes the `Net RECV` lines of
  `net_message_debug.log`) hands each message to its class's execute method. The city sync-check message's execute
  method is 0x52B8F0 and the player one's 0x698E80; both are reached only through vtable slots of their message
  classes (the only references to them are data words at 0xA9082C and 0xA90868). (0x422ED0, a frame below, looks
  like a step of the EXE's main loop [I].)
- **The city handler (0x52B8F0).** Opens `net_message_debug.log`; resolves the message's player, then that player's
  city by the message's id. A city that does not exist locally logs `Received a sync request for City (<id>) which does
  not exist locally!` and sets the EXE's force-resync flag (the flag of `multiplayer-missing-dlc.md` 4). Otherwise it
  calls `ICvCity1::GetSyncArchive()` (0x52BA01), sets up a read stream (a copy of the message's payload; [C] since 3.2,
  2026-12-08, was [I]) and calls the compare (below). If any variable differs it writes a `City out of sync. Player=...,
  Name=..., id=...` line and, per variable, the variable's own description (a virtual of the variable, vtable +0x28),
  **and then applies the sender's values** (corrected 2026-12-08 by ticket 5380, section 3.2: this read had stopped at
  the log lines). The player handler (0x698E80) is the same without the "does not exist" branch:
  `ICvPlayer1::GetSyncArchive()` at 0x698EBD, the compare, one line per differing variable, the apply.
- **The compare (0x83B9D0, the top frame).** The EXE's own compiled copy of FireWorks' `FAutoArchive` method that
  finds mismatched variables (the `findMismatchedVariables(FDataStream&)` of the header): it clears the output vector,
  reads a count from the stream, and per entry reads a variable index, takes **`m_contents[index]` with no check
  against the vector's size** (the vector's first-element pointer is the archive's word at +8, after the vtable
  pointer and the VC9 vector's proxy word), then calls that variable's virtual compare (vtable +0x18) on the stream and
  keeps the variable when it returns false. Instruction by instruction: 0x83BA18 loads the list pointer, **0x83BA1F
  reads the element**, 0x83BA22 the element's vtable, 0x83BA24 the compare's address, 0x83BA2E calls it (returns to
  0x83BA30).

**What that means for the player's records:**

- **VP64** [C]: the dummy archive's list pointer is 0, so the element read at 0x83BA1F is at 4 x index: the read of
  0x0 is the peer's first changed variable with index 0, the read of 0x44 one with index 17. The crash follows from
  the proxy's answer, directly and every time a city sync check arrives; the `UNIMPLEMENTED` line 5 ms before is the same
  call.
- **Stock 32-bit VP** [C for where, I for why]: the faults are at the same four instructions: the element read itself
  at an unreadable address (0x83BA1F), a NULL or wild element (0x83BA22: 0, 0x45C, and 0x2235305F, which is four bytes of
  text), a wild vtable (0x83BA24), and a call to a wild address (execute at 0x83000000, return 0x83BA30). Each is an
  index from the peer's message outside the local player's variable list, read past the vector's end: the EXE does not
  check it. Why the index is out of range is not in the report. Ranked [I]: (a) the two machines' DLLs do not register
  the same sync variables for a player (two different DLL builds or Vox Populi versions in one lobby); (b) the stream is read out of step after a variable
  whose compare consumed a different number of bytes than the sender wrote (the same cause seen from the other side);
  (c) heap damage from the 32-bit address-space exhaustion the player's `crashes.log` shows (25-35 MB free below 2 GB).
  The low memory is real but nothing in this read links it to the index: it would at most decide what garbage lies past
  the vector. What would settle it: both machines' `net_message_debug.log` of a stock session (`City/Player out of
  sync` lines before the crash) and the DLL file hashes of both machines.

None of this is on a graphics path; the NVIDIA-only pattern is explained by section 4.

### 3.2 The send half, the four receive handlers and the apply [C, headless Ghidra read of 4390913, 2026-12-08 17:28-17:31 EST]

Ticket 5380 (impl-5380, account A), the static read M1, M2 and M5 of
`research/07-architecture-decisions/design-2026-12-08-mp-real-sync-checks.md` section 8. Method: two read-only calls
(`analyzeHeadless ... -process CivilizationV_DX11.exe -readOnly -noanalysis`, the runbook's form) on an own copy of the
analysed 4390913 project, post script `Sync.java` (own code, from the scratch `Dec.java`; it adds a pointer-run item and
a vtable-neighbour item), desk GAP 0136 #36973 to #36977, about 20 s per call. Decompiles and listings were read in
scratch and deleted; nothing of them is here (D83). Interface slot names from `proxy/model/policy-table.tsv` (x86 slots);
the four `GetSyncArchive` call sites agree with `tools/ifcat/evidence/5302/call-sites.tsv`. Every `[C]` below is this
read, unless a source is named.

**The send half (answers M1) [C].**

- Engine utility vftable 0x9EA718, slots 84-88: `sendUnitSyncCheck` 0x773370, `sendPlotSyncCheck` 0x59DBD0,
  `sendCitySyncCheck` 0x63B6F0, `sendRandomNumberGeneratorSyncCheck` 0x6F16F0, `sendPlayerSyncCheck` 0x434B10. None of the
  four uses its `this` (the engine utility object).
- Each builds a net message object on its own stack: constructor (message type id, class vtable) unit 0x57B540 (0x6C,
  0xA90830), plot 0x4049E0 (0x6D, 0xA90844), city 0x710F30 (0x6B, 0xA9081C), player 0x732F70 (0x6E, 0xA90858). The
  object holds the ids (player at +0x30; city or unit id at +0x34; plot x and y as two 16-bit values at +0x34/+0x36), its
  own `FMemoryStream` with a **copy** of the archive bytes (at +0x38; player +0x34) and a **copy** of the call-stack
  vector (at +0x68; player +0x64).
- **From the DLL's stream the EXE reads exactly two things:** the buffer pointer, read directly from the stream's word at
  +0x14 (the non-virtual `GetBuf()` inlined: `m_pStart` in the EXE's layout, below), and the byte count through the
  virtual `GetEOF()` (vtable +0x30). No other member, no `GetSizeLeft`, no read position.
- **The call-stack vector is read** (its first and last element pointers, the VC9 words at +4 and +8; elements of 0x38
  bytes, two VC9 `std::string`) and copied element by element; an empty vector (first = last) copies nothing. It travels
  with the message: the message's serializer writes the ids, the call-stack pairs, then the archive bytes.
- The message is handed to the EXE's net object at `[0x2DE0454]` (0x5E88C0: that object's virtual +0x4C with a
  broadcast flag 1; the same send path as the deal messages in `proxy-design.md`, the 0x445E30 note) and destroyed when
  the call returns. So the DLL's stream and vector are borrowed for the duration of the call only.
- **No call into the DLL** in the four send functions or in any of their callees to depth 2 (constructors, the stream
  copy, the vector copy, the hand-off, the destructors). The net layer below the hand-off (+0x4C) was not read [not
  verified]. The fifth slot, `sendRandomNumberGeneratorSyncCheck`, does call the DLL (its message constructor asks the
  game context for the random generator's state); the DLL never calls it (catalogue: unused).

**The message classes [C].** Each sync-check class has a five-slot vtable: destructor, a description (city:
`NetCitySyncCheck(Player=%d, City=%d, ArchiveDataSize=%u)`, the size through `GetEOF`), the serializer, the
deserializer, and the execute method (the handler: city 0x52B8F0 at 0xA9082C, unit 0x43DE90 at 0xA90840, plot 0x6B7BA0
at 0xA90854, player 0x698E80 at 0xA90868). The deserializer reads the ids and the call-stack pairs and then moves
**every byte left in the net message** into the message's stream, one byte at a time while the net stream's
`GetSizeLeft` is not 0: the archive payload is "the rest of the message", so its size is exact and nothing follows it.

**The read stream (M2) [C].** Each handler builds a fresh `FMemoryStream` of the EXE's class (vtable 0xB89728, 48
bytes; copy constructor 0x830C10, which copies the message stream's bytes into a buffer of its own) and rewinds it
(0x830FF0). Its layout in the EXE: read counters at +0x0C/+0x10, buffer start +0x14, current position +0x18, end of data
+0x1C, end of buffer +0x20, owns-buffer flag +0x24. Its virtuals: `ReadIt` (+0x04) copies and advances, and **raises a
C++ exception** (through `RaiseException`, +0x3C, which throws) when asked to read past the end of the data; `Skip`
(+0x0C) throws the same way past the end; `Rewind` (+0x10); `GetPosition` (+0x20) the bytes read; `SetPosition` (+0x24)
= `Rewind` then `Skip`; `GetEOF` (+0x30) end of data minus start; **`GetSizeLeft` (+0x34) = `GetEOF` - `GetPosition`,
a real value**. The archive code reads each 4-byte count and index through `ReadIt` with the stream's endianness check
(no swap for these streams).

**The four handlers (M2) [C].** All four have one shape; each runs on the thread that executes the received message:

1. Resolve the object: the player through the DLL's game context (`GetGame`, `ICvGame1::GetPlayer`), then the city
   (`ICvPlayer1::GetCity`, slot 36), the unit (`ICvPlayer1::GetUnit`, slot 39) or the plot (`ICvMap1::GetPlot`, slot 15,
   at the two 16-bit values). The player handler has no existence check.
2. A city, unit or plot that does not exist locally: a `Received a sync request for <kind> (...) which does not exist
   locally!` line (only while the log is open, below) and `Civ5NetMessage_s_wantForceResync` = 1. Nothing else.
3. Otherwise `GetSyncArchive()` (city slot 25 at 0x52BA01, player 52 at 0x698EBD, unit 44 at 0x43DFA4, plot 55 at
   0x6B7CBF), the stream copy, the rewind, and at once, on the same thread, the compare 0x83B9D0 with the returned
   archive as `this` (3.1).
4. If the compare returned at least one variable: a header line (`City out of sync. Player=..., Name=..., id=...` with
   `ICvCity1::GetName`/`GetX`/`GetY`; the unit's with `ICvUnit1::GetName`/`GetX`/`GetY`; `Plot out of sync. Player=...,
   loc=(x,y)`) and one line per differing variable: that element's `debugDump` (+0x28) **called with the sender's
   call-stack vector from the message** (+0x68, player +0x64). Header and per-variable lines only when
   `net_message_debug.log` is open: the log object comes back NULL otherwise and the loop is skipped [C for the test;
   that the game's logging setting decides it is I].
5. Then, **logged or not, the apply**: rewind the stream and run the EXE's compiled `FAutoArchive::loadDelta`
   (0x83B980) on the same archive. City, player and unit apply always after a difference; the plot handler applies only
   when the message's player equals an id the EXE reads from its net object (0x6CA4E0, a virtual +0x124 of that object,
   then its word +4) [C for the test, I for its meaning]. Plot checks are never sent (2.1 of the design note), so this
   branch does not run.
6. Destroy the stream copy and release the interface wrappers (their slot +4).

A difference sets nothing else in the EXE: no force-resync flag, no chat line, no counter. VP's own desync log and chat
warning come from the DLL's `compare` (`CvSyncVarLogDesync`, design note 2.2), not from the EXE.

**The apply, `FAutoArchive::loadDelta` 0x83B980 (M5) [C].** Reads the count; per entry reads the index, takes the
archive's list (word +8) at that index **with no bound check** (a NULL element is skipped; the compare does not skip
one), and calls the element's `loadDelta` (+0x08) on the stream. It walks **every entry of the message**, not only the
differing ones. Its only callers are the four handlers (0x43E202, 0x52BBAC, 0x698F9D, 0x6B7E4C); the compare's only
callers are the same four. With VP's `CvSyncVar::loadDelta` (`CvSerialize.h` at the pin: it takes the peer's value
unless the variable is `SYNC_ARCHIVE_VAR_COMPARE_ONLY` [C, source]) **a received check that differs writes the sender's
values into the receiver's live state**, every listed variable at once. Upstream #13627's statement (design note 1)
holds for the EXE half [C] and the DLL half [C, source]; no live run.

**The unit handler's extra steps [C, decompile].**

- Before the apply it asks each differing variable's `name()` (+0x20) and compares it with `CvUnit::m_iX` and
  `CvUnit::m_iY`. This test sits inside the logged loop of step 4, so it happens only while `net_message_debug.log` is
  open. If it hit: the unit's plot before the apply (`ICvUnit1::GetX`/`GetY` slots 23/24, `ICvMap1::GetPlot`), the
  apply, the plot after it; if `ICvPlot1::GetPlotIndex` (slot 53) differs, `RemoveUnit` (slot 49) on the old plot and
  `AddUnit` (slot 48) on the new one, with an `Updating plots, moving unit from ...` line. With the log closed a healed
  position is written without moving the unit between the plots' unit lists [C for the code path; whether stock games
  suffer from it is not known].
- After the apply, for every unit message with a difference: the EXE's own engine utility object
  (`[[0xCC8E74]+0x1460]`, vftable 0x9EA718) slot 149 `GameplayUnitDestroyed` then slot 146 `GameplayUnitCreated` on the
  unit, so the EXE rebuilds the unit's graphic.

**What the receive path touches [C].** Element virtuals: `loadDelta` (+0x08), `compare` (+0x18), `name` (+0x20, unit
handler, log open), `debugDump(callStacks)` (+0x28, log open). Archive: only the list word at +8; none of the five
archive virtuals is called by the handlers, the compare or the apply. The read stream: `ReadIt` (through the archive
code and the element), and whatever the element itself calls.

**Not verified.** The net layer below the send hand-off; whether a C++ exception thrown by `ReadIt` past the end is
caught, and where; the meaning of the plot apply's player test; which setting makes the log object NULL; anything live.
What this changes for R1 is in the design note's section 8 (M1, M2, M5 answered).

## 4. Cause, ranked

1. **VP64 crash: the proxy's zeroed `GetSyncArchive` answer, reached because a peer sends sync checks.** [C for the
   crash given a city sync-check message; I for who sent it.] The RTX 3080 machine received a city sync-check message
   from the other machine and crashed in the compare on the dummy. A machine on the 64-bit path never sends one
   (section 2), so the sender is a machine whose EXE gets the DLL's `send*SyncCheck`: **[I] the AMD machine runs Vox
   Populi's own 32-bit DLL** (no VP64, or VP64 switched off with `vpproxy.ini mode=off` / `vp64helper off`), which also
   explains why it never crashes: it receives nothing to compare. The report's "identical modded setup" names the mod
   pack, not the patch. What would confirm it: on the AMD machine, `Documents\My Games\Sid Meier's Civilization 5\VP64`
   holds a `vpproxy.log` of that session (with its `mode=` line) or none; or the RTX machine's `net_message_debug.log`
   shows `Net RECV` of the sync-check messages from the other player. If both machines do run the 64-bit path, something
   else sends sync checks and this rank is wrong: then the report folder's `net_message_debug.log` is the next read.
2. **Stock crash: an out-of-range variable index in a received player sync check** (section 3.1; the why ranked there).
   A stock EXE bug (no bounds check), the K-list's "EXE bugs" class; not caused by the patch.

## 5. Fix routes (for the Architect, through the MC; nothing is built in ticket 5366)

What constrains a fix [C]: the compare is the EXE's own code (D228: no code write in the base product), it indexes the
returned archive's list without a bound, and it calls each element's compare, which must consume exactly the bytes the
sender wrote for that variable or the next index is read from value bytes.

- **A well-formed empty archive does NOT fix it.** An archive with a valid vtable and an empty vector still has a NULL
  (or valid but zero-length) list, and the compare reads `list[index]` regardless: the same crash. Any answer must hold
  an element at every index the peer can send.
- **Serving `send*SyncCheck` alone would make it worse.** If the server posted its sync checks to the EXE (the model's
  `post` target), every machine of an all-VP64 game would receive them and crash on the dummy: all-VP64 multiplayer
  works today only because neither half runs. The two halves must land together.
- **R1, the real answer (design).** The proxy returns, per object, an archive look-alike in the EXE's VC9 layout whose
  list holds one proxy element per variable of the DLL's archive (the server says how many, in the DLL's order); an
  element's compare pulls the peer's bytes from the EXE's stream through the stream's own read method, as many as the
  server's real variable decodes (a pull session like the save body's, `save-load-time.md`), and the server runs the
  DLL's real compare on its live variable and answers equal or not; the description method (used for the log lines)
  asks the server for the variable's text. Together with serving `send*SyncCheck` (the delta bytes and call-stack
  strings to the EXE's net layer), multiplayer would get real out-of-sync checks, mixed lobbies included. Cost: the
  four handlers run at every turn end per changed object of the peer, each element a round trip or a batched pull.
  **Design note (ticket 5368, 2026-12-08): `research/07-architecture-decisions/design-2026-12-08-mp-real-sync-checks.md`**
  (form A, one round trip per received message; mixed lobbies stay unsupported, stopped by a lobby marker; measurements M1-M7 first).
- **R2, a clean stop (mitigation, small).** A hand-written hook for the four `GetSyncArchive` that, on the first call,
  ends the game through the D118 popup and report with the reason "a player in this game is not on the 64-bit patch;
  mixed lobbies are not supported yet" instead of an access violation, and writes it to `vpproxy.log`. It does not
  make the mixed game playable, and `test_proxy_rt.py`'s strict checks (which call this hook as the last generated
  loud default) need a new target. **Built in ticket 5367 (2026-12-08), section 7.** R1 is ticket 5368.
- **R3, an index-proof dummy (not recommended).** A list of sentinel elements as long as the largest index a peer can
  send, each compare returning "equal": it cannot know how many bytes a variable takes, so the next index is read from
  value bytes and lands outside any list. It only moves the crash.
- **Player-side workaround today:** all players on the 64-bit path, or none.

Open question for the MC and the Architect: whether mixed lobbies (one VP64 player, others on stock 32-bit VP) are a
supported setup at all; R2 is enough if not, R1 is needed if so.

## 6. The reporter's follow-up (fork #68, 2026-12-08 01:38-01:43 EST) [R]

- Turn 1 goes on after the first city is settled while no client is connected; once a client connects, Next Turn crashes. That fits section 4's rank 1: the crash needs a peer that sends sync checks [I, consistent].
- The reporter is asking the connecting client for its `vpproxy.log` (whether that machine runs the 64-bit path); not in yet. Eleven loose files of the crashing machine's own VP64 report were attached (not downloaded: the cause is in section 3; they would add nothing on the sender).

## 7. R2 built: the clean stop (ticket 5367, 2026-12-08, impl-5367a, account A)

Branch `task-5367-mp-sync-archive-clean-stop` from main c3c5f5d43; pin b2690b0e1 (the lock), builds
`server/build_server.py --config release --offline --deps <the shared release-pgo pin folder>` of main and of the branch.
No game run (none needed: the hook's caller is the EXE's receive handler, reproduced by a stand-in).

**What the proxy does now [C, source].**

- `proxy/src/proxy_sync_archive.cpp`: hand-written hooks for the four (the generator names them by the newest interface of
  each chain: `ProxyHook_ICvCity1_`, `ProxyHook_ICvPlayer3_`, `ProxyHook_ICvPlot1_`, `ProxyHook_ICvUnit2_GetSyncArchive`;
  the same four in the VP 5.4.8 model). The generator's hook scan drops them from `proxy_hook_defaults.gen.cpp` by itself
  (build log: proxy loud defaults 32 -> 28, hand-written hooks 87 -> 91); nothing in `proxy/gen/` changed.
- Each calls `ProxyRtInt::MixedLobbyStop(key, kind, handle)` (`proxy_rt.cpp` `MixedLobbyRoute`, declared noreturn): on the
  first call (a second thread waits for the end) one LOUD `vpproxy.log` line `multiplayer: <key> called for the <city|player|
  plot|unit> of handle (type 0x.., id N): ...`; `SetFail("multiplayer", "mixed-lobby", <the call, the object>)`; the
  popup's summary line (`popup-summary.txt`) in the player's words: "A player in this multiplayer game is not running the
  64-bit patch, and games that mix players with and without the patch are not supported yet, so the game was ended. Play
  with the 64-bit patch on every machine or on none."; `ReportFailure` with the D33 kind whatever the session's kind (the
  game ends either way, so `vp64helper failed --pid` waits for the EXE's end and shows the popup with the D240 Remove
  button; a stock session's `popup` verb would have said "This game goes on as the normal (32-bit) game"); then
  `Fatal(3, "a player in this multiplayer game is not on the 64-bit patch, so the game was ended")`. Nothing is ever returned
  to the EXE's compare. `pack=0` layouts report too (as the boot's no-play routes do).
- `proxy_report.cpp`: report.txt's paragraph for stage `multiplayer` (the same reason, the remedy, the patch stays on, send
  the folder in only if every player does run the patch).
- The popup's first line: since ticket 5371 (2026-12-08) a head of its own, see "The popup since 5371" below. (Replaced:
  "vp64helper's generic line for a failed stage, followed by the summary line", true for 5367's build.)
- All-VP64 games are unchanged: the EXE never calls these there (section 2) [I from the two live runs of section 2; not
  re-run].

**Tests [L, workstation, 2026-12-08].** `proxy/tests/sync_archive/test_sync_archive.py --build <build_server out> --scratch
<dir>` (the command is in `research/06-tooling-and-workflows/runbook.md`, next to the proxy runtime suite): a static part (the four are no generated loud default; each wrapper's
vtable slot from the generated code holds that wrapper's `GetSyncArchive`, read from the PDB's publics and the relocated
vtable word) and a receive part: `sync_archive_standin.cpp` loads the built proxy as the EXE does, boots the real server,
makes an object with the proxy's own wrapper vtable and a handle, and calls the `GetSyncArchive` slot as the EXE's receive
handler does, then (if the call returned) reads the archive's word at +8 as the compare would. On a hidden desktop, reports
under `--scratch`.

| Build | Result |
|---|---|
| main c3c5f5d43 (failing first, 06:13) | 14/50, exit 1: each of the four returns the same static block (0x6E95FB50 in that run), vtable pointer 0 and variable list (+8) 0, `UNIMPLEMENTED ICvCity1::GetSyncArchive() (0x00070019)` etc.; the stand-in ends with exit 7 ("returned to the compare") |
| the branch (06:15) | 50/50, exit 0, 3 s for all four: exit code 3 in 0.4-0.5 s each, the call never returns, one `multiplayer:` line, no UNIMPLEMENTED line, one report (stage multiplayer, code mixed-lobby, the call in [failure]), the summary line, "starting vp64helper failed", the FATAL line, the server gone |

`proxy/tools/test_proxy_rt.py`'s strict checks lost their target (they called `ICvPlayer1::GetSyncArchive`'s loud default at
its RVA): no engine -> DLL method is a loud default any more, so the target is now the DLL -> engine loud default
`FILogFile::Msg` (variadic, never mechanical), still called at its RVA by `rt_tests/loader.cpp` `unimpl-rva`, which now
passes zeroed stand-ins for the hook's Reader, Writer and Channel (a zeroed Writer drops the message as an overflow; a
Channel over a zeroed implementation logs "set_return_status outside a call handler" to stderr) [C, ipc source]. Full suite
result on the branch: section 7 table below.

Not verified: a live mixed lobby (two machines, one without the patch) [not run; not required by the ticket]; the popup's
look (5367 did not change the helper; its generic line plus the summary was [C] from its source; 5371 below replaced it).

**The popup since 5371 (2026-12-08, impl-5371, account B; branch `task-5371-helper-popup-head-mixed-lobby`) [C, source].**
`proxy/helper/vp64helper.cpp`, `kStageMultiplayer` / `kMixedLobbyHead`:

- `failed` verb, the EXE ended (the proxy's route): first line "A player in this multiplayer game is not running the
  64-bit patch, so the game was ended before it could crash. Games that mix players with and without the patch are not
  supported yet: play with the 64-bit patch on every machine or on none. This is not a failure of the patch on this
  machine.", then the D240 choice in this case's words: the patch stays on; "Close" keeps it on, for a game in which every
  player runs it; "Remove 64bit patch" switches it off on this machine (config.ini and VP64Options.ini back, mode=off), for
  a game with players who do not run the patch. Then the report path, the hand-in and public lines.
- The Remove button stays offered (decision in the ticket): the patch is not at fault, but "on none" needs the patch off on
  this machine, the button is exactly that switch, and 5367's report.txt paragraph already names it. Close changes nothing.
- `popup-summary.txt` (the proxy's `kMixedLobbyWords`) is not shown for this stage: it says what the head says. Without
  the file the default summary (what the report holds) follows the head, as for every stage. A server reason in report.txt
  (none is written for this stage) would still come first, with the summary as "Details:".
- The EXE did not end within the deadline: the head, then "The patch stays on ... To play with players who do not run the
  patch, close the game, then run "vp64helper off"", no Remove button (as every stage, D240).
- `popup` verb (not reached by the proxy's route, which always uses `failed`): the head alone, then the lines as above.
- Look-alike stages (`multiplayerx`, `xmultiplayer`) keep the generic lines.

Tests: `proxy/tools/test_vp64helper.py` (stage cases of the popup verb; failed cases close, remove, no summary, deadline;
`multiplayerx` in the generic-stage negatives). Command (runbook, the helper's suite):
`python -I -X utf8 proxy/tools/test_vp64helper.py --scratch <dir> [--asan]` through `quietlock.py run`. Do not pass
`--outside` under `C:/c5-64bit-work` (a copy tree: the copy cases would refuse the installed layouts [I]; the default,
the system temp folder, is right) and the folder given must exist [L].

| Helper source (workstation, 2026-12-08) [L] | Result |
|---|---|
| main fd1c46dca + the new checks (failing first, 06:31) | exit 1, 430/439: the 9 new checks fail (the generic "failed" head, the summary repeated under the popup verb's boot line) |
| the branch, `--asan` (06:33) | exit 0, 873/873 (clang and ASan builds; the 15 new checks pass on both) |

Not verified: the windowed popup's look (only the `--no-ui` lines are tested, as for every stage); a live mixed lobby.

