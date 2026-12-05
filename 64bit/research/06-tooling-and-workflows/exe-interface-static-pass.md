# The static pass over the EXE: which DLL interface methods it calls (recipe)

Ticket 5302 (epic 5300, W1), worker A, 2026-12-02. How to list, for build 4390913 of the DX11 EXE, every indirect call
the EXE makes through a vtable slot of one of the DLL's interfaces, and every place it obtains such a pointer. The
findings are in `../02-exe-internals/dll-interface-call-sites.md`; the scripts in `tools/ifcat/static/`; the committed
tables (addresses of build 4390913 and the model's names only) in `tools/ifcat/evidence/5302/`. Marks: `[C]` read
from the project copy or the scripts' output, `[L]` live, `[I]` inferred.

## 1. What it needs

- Ghidra 12.1.4, the Temurin JDK and the analysed project `civ5` of `reverse-engineering-setup.md` sections 1 and 2.
  **Never the shared project in place**: copy it (249 MB, seconds) to your own folder and check the EXE copy's SHA-256
  (`b2ce96ae...`, section 2) first:
  `cp -r "$USERPROFILE/tools/ghidra-projects/civ5" C:/c5-64bit-work/<t>/` and
  `sha256sum "$USERPROFILE/tools/ghidra-projects/bin/CivilizationV_DX11.exe"`.
- The interface headers of the DLL at the pin of `deps/dll.lock`, for the GUID values: from a local fork clone,
  `git archive -o <dir>/inc.tar <pin> CvGameCoreDLLUtil/include` run inside the clone, then `tar -xf`.
- The model `proxy/model/interfaces.json` (x86 slots, return and parameter types) and W0's
  `tools/ifcat/evidence/5301/seen.tsv` for the recall.
- One Ghidra process at a time, heap 8 GB (`IFCAT_HEAP`), started through `quietlock.py run` (EFFECTIVENESS rule 3).
  `tools/ifcat/static/headless.sh` wraps `analyzeHeadless` (`IFCAT_PROJ` = the folder holding your `civ5.gpr`;
  `IFCAT_WRITE=1` only for IfcatPrep on your own copy).
- The worktree guard refuses Bash commands with `$(...)`, `$?` or pipes into loops next to a long command line; put
  each Ghidra run into a small script file and run `bash <file>` (2026-12-02).

## 2. Steps and timings (workstation, 2026-12-02)

| Step | Command (from the worktree root; `H=tools/ifcat/static/headless.sh`) | Time | Output (local only unless named) |
|---|---|---|---|
| 1 GUID table | `python -I tools/ifcat/static/guids.py --src <headers dir> --out <work>/guids-src.tsv` | 1 s | 69 GUIDs: name, text form, 16 bytes, Data1 |
| 2 GUID scan | `IFCAT_PROJ=<copy> bash $H IfcatGuids.java <work>/guids-src.tsv <work>/guids-scan.tsv` | 40 s | every copy of each GUID in the image, the references to each copy, Data1 immediates, the export strings and the loader's imports, signature statistics |
| 3 coverage | `IFCAT_WRITE=1 IFCAT_PROJ=<copy> bash $H IfcatPrep.java <work>/prep.txt <list of VAs outside functions>`, run three times: with the GUID references outside functions, then (single code pointers), then with the call instructions step 7 finds outside functions | 60 s each | creates a function at every plausible code pointer of the data blocks (runs of two or more; single pointers only when 16-byte aligned and after padding) and at the start of each listed run of code outside functions; saves the copy. 20,199 -> 24,939 functions |
| 2 again | the GUID scan after step 3 | 40 s | the references now carry their function |
| 4 summary | `IFCAT_PROJ=<copy> bash $H IfcatIR.java <work>/ir.jsonl 60` | 5 min | pass 0 gives every indirect call a prototype from its pushed bytes (17,378 calls; 2,897 caller-popped), pass 1 commits each function's decompiler prototype in memory, pass 2 writes one data-flow summary per function (decompiler-derived: **never committed**, D83); 23,706 functions, 36 fail to decompile |
| 5 tables | `IFCAT_PROJ=<copy> bash $H IfcatTables.java <work>/tables.tsv vt:ICvEngineUtility4:9ea718:260 vt:ICvUserInterface2:a04240:152 ptrs:<QI impl>...` | 60 s | thunks, import slots, the EXE's vtables of the DLL-to-EXE interfaces, every run of code pointers (`vtrun`, class-keyed fields) |
| 6 typing | `python -I tools/ifcat/static/propagate.py --ir ... --scan ... --tables ... --seen <seen.tsv> --local <work>/prop --maxit 6` | 15 s | typed call sites, untyped vtable calls, the EXE handlers' names, recall |
| 7 calls | `IFCAT_PROJ=<copy> bash $H IfcatCalls.java <work>/calls.tsv` | 40 s | every `CALL [reg+d]` and `CALL reg` (with the slot load before it), its function and the bytes pushed: the raw candidates of the hand review and the size check |
| 8 size check | `python -I tools/ifcat/static/prec_check.py --local <work>/prop --calls <work>/calls.tsv` | 2 s | pushed bytes against the method's `__stdcall` bytes per typed site (`precision-differ.tsv`) |
| 9 hand review | `IFCAT_PROJ=<copy> bash $H IfcatIR.java <work>/dec.txt 120 dec <function VA>... [ops:<function>:<stack offset>]` | 1-2 min | a decompile of the listed functions with pass 0's prototypes, each line led by its lowest instruction address, to read a candidate site (local only, D83); results go into `tools/ifcat/static/hand-review.tsv` in words |
| 10 tables | `python -I tools/ifcat/static/emit.py --local <work>/prop --scan <work>/guids-scan.tsv --seen <seen.tsv> --w0 <W0 commit>` | 2 s | `tools/ifcat/evidence/5302/` (call-sites with the row key interface, method, x86_slot, site_va_4390913; method-static, misses, guids, pointer-sources, meta); `outside.tsv` is written by hand; `python -I tools/ifcat/static/patch_callers.py` writes `patch-callers.tsv` (the methods the proxy's own code calls, from a hand-kept list) |
| 11 carry | `python -I tools/exebuild/addr_match.py <4390913 copy> <26577625 golden copy> <private>/vas-4390913.txt --out <private>/map-26577625.csv`, then `python -I tools/ifcat/static/carry.py --map <private>/map-26577625.csv --out <private>/call-sites-26577625.tsv` | 6 min | private folder only (D363): `C:/c5-64bit-work/5300/private/W1/` |

Checks: `ifcat_schema.py` (W3) on `method-static.tsv` (`--universe e2d`), `misses.tsv`, `call-sites.tsv` and
`meta.json`; the only findings on `call-sites.tsv` are key repeats, because that table has one row per call site, not
one per method (reported to the epic's lead, 2026-12-02).

## 3. Traps met (2026-12-02)

- **The project's functions miss code reached only through tables** `[C]`: 32 of the 74 code references to interface
  GUIDs lay outside any function in the import's analysis (the net message handlers among them). Step 3's first run
  adds 3,494 functions (20,199 -> 24,520 with the callees it discovers); afterwards every GUID reference is inside a
  function. Re-run the GUID scan after it: propagate.py places a QueryInterface's GUID by the reference's function.
- **Call-site arguments disagree with the callee without committed prototypes** `[C]`: with Ghidra's default
  (unknown) prototypes, 60 % of direct calls passed a different number of arguments than the callee's own decompile
  showed (ECX `this` missing at the caller). Pass 1 of IfcatIR commits every function's decompiler-derived parameters
  and return with `HighFunctionDBUtil.commitParamsToDatabase(hf, true, COMMIT, ANALYSIS)` (with `false`, 13,844 of
  23,263 commits failed on "Storage size does not match data type size"); afterwards 78,848 of 78,853 calls agree.
- **Stack slots and globals written without a STORE** `[C]`: the decompiler writes address-taken locals and globals as
  varnodes; the summary records those writes too, also when the value is a call's result.
- **Interface smart pointers returned through a hidden pointer** `[C]`: the EXE's getters of the form "call the export,
  call one method, Destroy the context, return the result in a cell" look to the decompiler like a function that
  stores into a stack cell and returns the cell's address; propagate.py treats such a return as a box of the stored
  type.
- **Ghidra assumes the caller cleans the arguments of an unknown indirect call** `[C]`: the DLL's interface methods
  are `__stdcall` (`DLLCALL`, `CvDllInterfaces.h` line 7) and the EXE's own virtual methods `__thiscall`, both
  callee-cleaned, so after every vtable call the decompiler's stack offsets were off by the pushed bytes (a getter's
  hidden result pointer read as the return-address slot). Pass 0 writes a call-site prototype (`writeOverride`) at
  each indirect call with as many stack arguments as bytes were pushed for it (counted back to the previous call or
  join; `__cdecl` when an `ADD ESP` follows). The `CallDepthChangeInfo` property does not help here: the decompiler
  reads it only for calls with a known target (`DecompileCallback.getExtraPopOverride`).
- **A prototype committed as void cuts a helper's result** `[C]`: a QueryInterface helper's own decompile does not use
  EAX after its tail call, so committing its return as void made every caller lose the result. Pass 1 commits returns
  with `COMMIT_NO_VOID`.
- **Code fragments outside functions** `[C]`: after the table pass, 693 indirect calls still lay in code outside any
  function; the third IfcatPrep run makes a function of each run (156 new). One recall miss (`ICvGame1::UnitIsMoving`)
  had its only call site there.
- **The EXE's own UI object is not laid out like `CvDLLInterfaceIFaceBase`** `[C]`: the DLL-facing vtable 0xA04240
  slot k forwards to the primary vtable 0xA3FE68 slot k+2 (59 of 61 resolved thunks), and the EXE's own calls through
  the primary table use the class's own slots. Do not seed `[g_Civ5App+0xD0]` with the model's slot numbers.
- **The worktree guard** refuses Bash lines with `$(...)`, `$?`, loops around commands or `git -C`-like forms; put each
  Ghidra run in a script file. Python one-liners that read the local files are fine (2026-12-02).

## 4. What the typing does (propagate.py)

Sources of interface pointers: the export `DllGetGameContext` (its pointer from `GetProcAddress` by name, kept in a
global), every method whose model return type is an interface pointer, every `QueryInterface` (slot 0) with the
nearest GUID reference before the call in the same function, the small QueryInterface helper functions (one GUID,
one slot-0 call on a parameter), and the DLL objects the DLL hands to the EXE's own implementations of
`ICvEngineUtility4` and `ICvUserInterface2` (their parameters, by the model's types and stack offsets). Values flow
through parameters (union over all callers), return values, globals, fields of objects reached from globals,
parameters, heap allocations of the engine's `operator new` and stack slots, to a fixpoint. A call site is listed
when its target is a slot read from the vtable of a typed pointer: interface, slot, method from the model.

## 5. Not verified

- The decompiler-derived prototypes are committed in memory only and never reviewed one by one; a wrong one can put a
  type on a wrong parameter (precision) or lose one (recall). Precision is measured in the findings file.
