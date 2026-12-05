# Which DLL interface methods the EXE calls: the static pass over build 4390913

Ticket 5302 (epic 5300, W1), worker A, 2026-12-02 02:15-04:45 EST, on a private copy of the analysed project at
`C:/c5-64bit-work/5302/civ5` (the functions IfcatPrep adds live only there). The static half of the question "which of the
interface methods the DLL offers does the EXE really call": every place the DX11 EXE (build 4390913, SHA-256
`b2ce96ae...`, the copy of `../06-tooling-and-workflows/reverse-engineering-setup.md` section 2) holds a DLL interface
pointer, and every indirect call it makes through a vtable slot of one. The recipe and the scripts:
`../06-tooling-and-workflows/exe-interface-static-pass.md`, `tools/ifcat/static/`. The tables (addresses of build
4390913 and the model's names only, schema ifcat-1): `tools/ifcat/evidence/5302/`. The live half is W0
(`tools/ifcat/evidence/5301/seen.tsv`); the verdicts are W4's. Marks: `[C]` read from the project copy, the scripts'
output or a local decompile; `[I]` inferred. Model and pin: `proxy/model/interfaces.json` of 2026-12-01, DLL pin
`d351d20b3`. Addresses are 4390913 VAs; build 26577625 appears only as counts (D363).

## 1. Result

| | Count | Mark |
|---|---|---|
| EXE-to-DLL methods at the pin (63 interfaces) | 999 | `[C]` |
| methods with at least one call site in the EXE | **794** (775 by the typing, 19 more by hand) | `[C]` typed, hand rows `[C]` or `[I]` |
| call-site rows (`call-sites.tsv`; one row per site and pointer type) | 4,073 (4,044 typed, 10 inside QueryInterface helpers, 19 by hand) | |
| methods W0 saw called by the real EXE (stored runs; `seen.tsv` at 4b770a420 and again at a18dc25e4 on main, same 479) | 479 | W0 |
| **recall**: of those, found statically | **464/479 = 96.9 %** (445 by the typing alone = 92.9 %) | 2026-12-02 |
| misses | 15: 1 called by the patch itself, not by the EXE; 14 not found in the time box (section 6) | |
| methods with a call site that no stored run saw (verdict B candidates) | 330 | `[C]` |
| methods with neither (verdict C or D candidates) | 190 | `[C]` |

Every one of the 63 interfaces has at least one method with a call site. Per interface (methods / with a call site /
seen live / call site but not seen): `ICvPreGame1` 205/159/79/81, `ICvGameContext1` 139/115/71/44, `ICvGame1`
79/67/47/20, `ICvPlayer1` 62/56/40/16, `ICvPlot1` 54/40/29/11, `ICvUnit1` 43/37/33/5, `ICvNetMessageHandler1`
35/35/4/31, `ICvNetMessageHandler2` 15/15/2/13, `ICvNetMessageHandler3` 14/14/1/13, `ICvWorldBuilderMapLoader1`
23/8/1/7; the full table is `method-static.tsv` (column `seen_w0` is W0's flag at the commit above). The net message
handlers are the clearest gap between the two kinds of evidence: the EXE has a call site for every one of their 64
methods, the stored single-player runs saw 7 `[C]`.

## 2. Interface GUIDs in the image (W1 a)

- **68 of the 69 GUIDs** of the DLL's interface headers at the pin lie in the image, each 23 to 29 times: one copy per
  compiled file that includes the header, in header order `[C]` (`guids.tsv`, column `copies`).
- **`ICvBuildingInfo1`'s GUID is absent.** In each compiled file's block of GUIDs the EXE's copy of
  `CvDllInterfaces.h` goes straight from `ICvUnitInfo1` to `ICvImprovementInfo1`: the EXE was built against a header
  without that GUID, while the original SDK header and the pin both have it (unchanged since the SDK's first commit)
  `[C]`. The EXE never asks for the interface by GUID; it gets `ICvBuildingInfo1` only as the return value of
  `ICvGameContext1::GetBuildingInfo` `[C]` (W0 saw 8 of its 10 methods called).
- **Only 21 GUIDs are referenced by code** (79 references) `[C]`: `ICvUnknown` 5, `ICvEnumerator` 2,
  `ICvDlcPackageInfo1` 7, `ICvGame2` 4, `ICvGameAsynch1` 2, `ICvGameContext2` 2, `ICvGameContext3` 1,
  `ICvNetMessageHandler2` 15, `ICvNetMessageHandler3` 14, `ICvPathFinderUpdate1` 1, `ICvPlayer2` 5, `ICvPlayer3` 1,
  `ICvPreGame2` 12, `ICvUnit2` 1, `ICvWorldBuilderMapLoader2` 1, and the EXE-side interfaces `ICvEngineUtility1-4`
  1 each, `ICvUserInterface1/2` 1 each. A reference is either a `QueryInterface` the EXE makes on a DLL object (the
  GUID copied to the stack, passed by value) or the EXE's own `QueryInterface` of an object it implements (a compare).
- **The EXE implements four of the DLL's EXE-to-DLL interfaces itself** `[C]`: besides the engine utility (vtable
  0x9EA718, QI 0x5688B0) and the UI object (0xA04240, QI 0x56BD90), objects with vtables 0x9FBE5C (QI 0x46E100:
  `ICvUnknown`, `ICvDlcPackageInfo1`), 0xA0B0E0 (QI 0x4FD410: `ICvUnknown`, `ICvEnumerator`) and 0x9E5228 (QI 0x585CA0:
  `ICvUnknown`, `ICvEnumerator`). These are the DLC list the EXE hands to the DLL (`ICvPreGame1::SetDLCAvailable` takes
  an `ICvEnumerator` of `ICvDlcPackageInfo1`, `proxy/src/proxy_hooks_human.cpp`) and its enumerators `[I]`.

## 3. Where the EXE gets its interface pointers (W1 b)

`pointer-sources.tsv`, 562 rows `[C]`:

- **The export.** The DLL loader 0x481730 loads the DLL with `LoadLibraryW` and asks for `DllGetGameContext` by name;
  the pointer stays in the global 0x02DD201C. The EXE keeps **no context pointer of its own**: 17 call instructions in
  12 small accessor functions call the export each time (correction 2026-12-02 04:30: a FINDING post of 03:10 said
  "at hundreds of sites"; it is 17 sites in accessors that hundreds of functions call). The usual accessor calls the
  export, asks the context for one interface, Destroys the context and returns the interface in a cell of its
  caller (an interface smart pointer returned through a hidden pointer), e.g. 0x42C640 (`GetGame`), 0x5D1DE0
  (`GetMap`).
- **Methods returning an interface**: 412 sites, 74 methods whose model return type is an interface pointer.
- **QueryInterface**: 69 sites, through small helpers (one GUID each, e.g. 0x5A7920 for `ICvUnit2`, 0x5AA9E0
  `ICvGame2`, 0x736A20 `ICvPlayer2`, 0x4623C0 `ICvPlayer3`, 0x590530 `ICvPreGame2`, 0x59C5C0
  `ICvPathFinderUpdate1`) or inline (the net message handlers: each handler function asks the handler object for
  `ICvNetMessageHandler2` or 3 before its call).
- **Arguments of the EXE's own handlers**: 64 parameters of the EXE's implementations of `ICvEngineUtility4` and
  `ICvUserInterface2` receive DLL objects (`ICvUnit1`, `ICvCity1`, `ICvPlot1`, `ICvCombatInfo1`, `ICvDeal1`, ...),
  typed by the model's parameter types; `proxy-design.md` 17.4 lists what the EXE does with them.

## 4. The call-site table (W1 c)

`call-sites.tsv`: per row the method and the call instruction (the row key: interface, method, x86 slot,
`site_va_4390913`), the pointer type the call went through (`via`), the containing function (`function_va_4390913`), a name the
knowledge base already uses for that function (here: the EXE implementation of a DLL-to-EXE method, from the model),
`how` (typed, helper, hand) and a mark. The containing function's VA is the stable key ticket 5307 can attach a
native-build symbol name to. `I` marks 560 rows: 212 rows at sites where the pointer may be of several types (one row per
type), and every site whose pushed argument bytes differ from the method's (section 5).

The known single cases agree `[C]`: `GameplayUnitCreated` 0x5579C0 calls `ICvUnit2::IsTrade` (slot 45) on the
result of the helper 0x5A7920 at 0x557D0B (addresses.md "Engine objects"); the EXE's handlers of 17.4 call the getters
listed there.

## 5. Precision

A call through a DLL interface is `__stdcall` with `this` pushed first (`DLLCALL`), so the bytes pushed for it should
be 4 + the method's parameter bytes. `prec_check.py` compares that with the pushes counted before each call
instruction `[C]`: sites of methods seen live agree in 3,185 of 3,516 (90.6 %), sites of methods not seen live in 450
of 528 (85.2 %). Most differences are the counter's: a GUID passed by value is copied with `SUB ESP` and moves, not
pushed (84 `QueryInterface` sites read 4 bytes for 20), and pushes for a nested call are counted with the outer one.
60 methods have only differing sites, 37 of them not seen live: those are the static pass's weakest B candidates and
are flagged `I` in `call-sites.tsv`. Not checked one by one.

## 6. Misses, one by one (W1 d; hand review 03:40-04:25, 45 minutes of the 6-hour box)

`misses.tsv` (15) and `tools/ifcat/static/hand-review.tsv` (34 rows: the 19 found by hand and the 15 misses).

- **Found by hand, 19 methods** (rows `how=hand`). Causes: the decompiler loses a pointer kept in a stack slot of a
  large frame (13: the six river getters of `ICvPlot1` and `GetPlotType` on plots from `ICvMap1::GetPlot` in the
  map passes 0x60ABB0 and 0x549DF0; `ICvImprovementInfo1::IsDestroyedWhenPillaged` and `GetArtDefineTag` in the
  plot-state handler 0x7AAB90; `ICvGameContext1::Init` in the DLL setup 0x47B1D0; `GetLAST_UNIT_ART_ERA` in
  0x591930; `ICvGame1::GetMaxTurns`/`GetElapsedGameTurns` in the record builder 0x418C30; `IsOption` in 0x5A0040);
  the EXE calls its own UI object, whose primary vtable 0xA3FE68 is ordered differently from
  `CvDLLInterfaceIFaceBase` (the DLL-facing slot k is primary slot k+2), and calls the head selected unit it returns
  (2: `ICvUnit1::ReadyToSelect`, `CanDoInterfaceMode`); a parameter reached only through calls the summary does not
  link (2: `ICvGame1::WriteSupportingClassData` in the save writer, `ICvDeal1::GetOtherPlayer`); code the import's
  analysis left outside any function (1: `ICvGame1::UnitIsMoving` 0x45B9CF, the only call instruction of that slot
  and size in the image).
- **Called by the patch, not by the EXE, 1**: `ICvPreGame1::quickMovement`, from the proxy's pacing glue
  (`proxy/src/proxy_pacing.cpp`, `GlueQuickInner`) `[C]`. **W0's live set therefore holds calls the patch makes
  itself**: the proxy's own code calls 50 EXE-to-DLL methods (`patch-callers.tsv`, read in the proxy source
  2026-12-02 `[C]`, generated by `tools/ifcat/static/patch_callers.py`): the move-path markers of the server renderer
  (`proxy_ui_bridge_rt.cpp` `PathTests`, 23 methods on every path query of a human turn), the leader scenes above 21
  (`proxy_leaderscene.cpp`, 10), the pacing glue (`proxy_pacing.cpp`, 9) and the test knob `test_slot_poll`
  (`proxy_update.cpp` `PollPass`, 28). 46 of the 50 also have an EXE call site; four have none:
  `ICvPreGame1::quickMovement` (seen by W0, so a patch-only call in the live set) and `ICvUnit1::CanSwapWithUnitHere`,
  `CanEmbarkOnto`, `CanDisembarkOnto` (not seen by W0). W4 moves a method out of verdict A when the patch is its only
  caller.
- **Not found in the time box, 14** `[I]`: `ICvBuildingInfo1::GetWonderSplashAudio`, `ICvCity1::GetCitySizeType`,
  `ICvDealAI1::DoHumanOfferDealToThisAI`, `ICvGameDeals1::GetCurrentDeal`, `GetNumCurrentDeals`,
  `ICvImprovementInfo1::IsGoody`, `ICvResourceInfo1::GetArtDefineTagHeavy`, `GetAltArtDefineTag`,
  `GetAltArtDefineTagHeavy`, `ICvScriptSystemUtility1::PushCvCityInstance`, `PushCvDealInstance`,
  `PushCvUnitInstance`, `ICvTechInfo1::GetSound`, `ICvUnit1::IsInvisible`. Each has 11 to 146 call instructions in
  the image with its slot and argument size; their objects are mostly pointers loaded from memory, call results and
  parameters of functions with no direct caller (counts per method in `hand-review.tsv`). Several are called often
  (`IsInvisible` 16,674 times, `PushCvUnitInstance` 19,649, `IsGoody` 14,713 in W0's runs), so the sites exist; they
  sit in code where the typing does not reach the object (Lua bindings and UI code that receive objects through
  callbacks) `[I]`.

What the misses mean for verdict C: the typing's recall is 92.9 % and the full pass's 96.9 % on the live set; a
method without a call site is therefore not proof of absence, and the 14 misses show where such a method can hide.
The tripwire (W4) is the check that remains.

## 7. Outside the interfaces (W1 e)

`outside.tsv` `[C]`: the DLL loader 0x481730 (`LoadLibraryW` 0x48177C, `GetProcAddress("DllGetGameContext")`
0x4817AC; handle in 0x02DD2018, pointer in 0x02DD201C); `GetModuleFileNameW` of the handle (0x4BA650, from the DLL
setup); `FreeLibrary` through 0x40B350 on a failed load, before another DLL is loaded and at application shutdown. No
other `GetProcAddress` of the image takes the DLL's handle; no lookup by ordinal. No read or write of DLL memory
outside its vtables was confirmed: 93 loads at an offset from a typed DLL pointer appear in the summary (52 at offset 4
of a pre-game pointer, also inside the EXE's unit and city handlers), read as typing artefacts (union typing of
shared helper parameters) and not checked one by one `[I]`. The other direction (the 22 functions the DLL looks up in
the EXE by name) is the model's `exports`.

## 8. Carried to build 26577625 (W1 f)

Carried 2026-12-02 with `tools/exebuild/addr_match.py` unchanged (the golden copy of build 26577625 on F:) and joined
by `tools/ifcat/static/carry.py`; the table `call-sites-26577625.tsv` and the matcher's map stay in
`C:/c5-64bit-work/5300/private/W1/` (D363); here only counts `[C]`:

| | high | medium | ambiguous | low | unmatched |
|---|---|---|---|---|---|
| 4,073 call sites | 3,686 | 120 | 201 | 0 | 66 |
| their containing functions (rows) | 3,114 | 0 | 758 | 128 | 73 |

3,806 of 4,073 sites (93.4 %) carry at high or medium confidence, and **785 of the 794 methods** keep at least one
carried site. Function entries carry worse than sites (many share their first bytes); 5307 or a later pass that needs
26577625 function VAs should carry each function by a site inside it rather than by its entry `[I]`.

## 9. Not verified

- The 330 methods with a call site but no live sighting are not each read; 37 of them have only sites whose argument
  size differs (section 5).
- The hand review's `I` rows rest on the slot, the argument size and the neighbouring calls, not on a full read of the
  object's origin.
- Union typing over all callers can type a pointer wrongly where a helper is shared; the size check bounds it but does
  not exclude it.
- The decompiler-derived prototypes (pass 1) and the call-site prototypes from counted pushes (pass 0) are not
  reviewed one by one; 36 functions do not decompile with them.
