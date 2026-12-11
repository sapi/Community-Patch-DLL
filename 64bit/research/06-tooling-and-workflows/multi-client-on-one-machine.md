# Several game clients on one machine with Valve's steam_api.dll (ticket 0934, D332, D333, D334)

Step 1 of ticket 0934, written 2026-11-29 (about 13:45-14:05 EST) by impl-0934 (account B). **Offline only**: no game
instance was started; nothing touched the owner's Steam install, the owner's Steam client, oldpc or the laptop. Sources
are the knowledge base (cited by file and section), the repository's code (cited by path), and Valve's public Steamworks
pages (read 2026-11-29). Confidence: `[C]` decompile, dump, source or file listing; `[L]` seen live; `[I]` inferred,
still to be checked live. Addresses are VAs of DX11 build 4390913 unless marked. Steps 2 and 3 (sections 9.1-9.4) are
the live results.

Goal (the owner, D332): run several game clients on one machine, each test instance keeping the game's own
`steam_api.dll`. Hard limits (ticket 0934, D65, D228, D332, D333): nothing answers, patches, skips or emulates the
Steam check, nothing touches CEG; the real Steam client is running and signed in by the owner; no code write to the EXE
(an import-slot or system-DLL hook in a test-only DLL is allowed); never the workstation's Steam install or Steam
client; tooling only from official sources or written here.

## 0. Result in short

**Step 2 result (2026-11-29, section 9.3) [L]:** design (ii) works on the laptop: three copies with Valve's own
`steam_api.dll` and `steam_appid.txt` ran at once next to one real Steam client (one account), one PID each (no Steam
relaunch), each with its own renamed mutex, one of them in game; the pending Steam update was not triggered and the
Steam install was unchanged. Tooling: `provision.py set-steam` (section 9.1).

**Step 3 result (2026-11-30, section 9.4) [L]:** L7: the HI runner (`hi.py replay` of `release-basic`, in-game part) on
a copy with Valve's `steam_api.dll` reached the game, passed steps 9-11 and stopped at step 12 for a reason unrelated
to Steam. **No D162 journey can pass on the laptop today, for reasons unrelated to Steam:** the laptop's 250 % display
scaling against the DPI-unaware game (the HI tools scale by the physical client), no numpy and no front-end picture
references for the laptop in the HI tools, and tb1/tb2's own `config.ini` (D33's River/Arrows = 1 crash any load on the
`-ia` DLL at VA 0x8CD492). `provision.py create --steam-api valve` makes copies with Valve's file; the testbed default
(commission.py, bases) and the workstation stay open; multiplayer waits for Q4.

1. **The single-copy restriction is the EXE's own gate**, the mutex `Local\Civ5App`, already renamed per instance by
   our own from-scratch shim (section 2), written in this repository. What a copy outside the Steam install needs on
   top of that: (a) `SteamAPI_RestartAppIfNecessary` returns false, so the copy starts at all, (b) `SteamAPI_Init`
   succeeds against a running Steam client signed in to an account that owns the game.
2. **Recommended design: (ii)**, copies of the install that keep **Valve's own `steam_api.dll`** (the 120,616-byte file
   the game ships, SHA-256 `b0fd893e...`), plus a `steam_appid.txt` with `8930`, launched directly by the harness with
   our shim (mutex rename, user-folder redirect) as today, next to the real Steam client signed in to an account that
   owns the game. `steam_appid.txt` is Valve's documented development switch (section 4.2); the ownership check in
   `SteamAPI_Init` and, on build 4390913, the CEG handshake with `steam.exe` run unchanged. Whether that counts as
   "answering the Steam check" is **for the MC to rule against D65** (section 4.2 gives both readings; D334 ruled yes).
3. Under D333 design (ii) can only run on **oldpc and the laptop** (the owner's account, the owner's Steam client
   there), never on the workstation, because every copy with Valve's `steam_api.dll` connects to the Steam client of
   the logged-on Windows user. **The workstation has no multi-client route under today's rules** (section 4.3, 4.4)
   for its six game places (D226), unless the owner allows a second Windows user with its own Steam account there
   (design iii) or allows copies to connect to the owner's workstation Steam client. Owner questions Q1-Q3.
4. **Multiplayer between two clients of one Steam account is probably impossible** `[I]`: Civ V's LAN and Internet
   games run over Steam's game-server, matchmaking and P2P networking interfaces, which identify a peer by Steam ID,
   and both clients would carry the same ID. The earlier two-client joins on one machine (0864, 0915) ran with two
   different Steam IDs (section 5.3). With the real Steam client a second Steam ID means a **second Steam account that
   owns the game and its DLC**, one per machine or per Windows user. Owner question Q4.
5. Live plan (section 6): first check on the laptop, then oldpc, one Steam account, up to 3 clients on one machine,
   then the multiplayer pair if Q4 is answered. Post to dispatcher-B before the first launch (D333).

## 1. What stops or confuses a second copy

Every item, with where it is documented and how design (ii) handles it.

| # | Obstacle | Where | With Valve's `steam_api.dll` (design ii) |
|---|---|---|---|
| 1 | **The EXE's single-instance mutex** `Local\Civ5App`: `CreateMutexA` at 0x006023CC in main FUN_00602380, after `SteamAPI_RestartAppIfNecessary(8930)` and the CEG handshake; `ERROR_ALREADY_EXISTS` makes the second process return 0 silently, before any window `[C]` | `headless-and-parallel-testing.md` 4.5 | our shim renames it to `Local\Civ5App_<id>` (section 2) `[L]` (two at once, 1109; three at once on the laptop, 9.3) |
| 2 | **Steam's relaunch**: `SteamAPI_RestartAppIfNecessary(8930)` returns true when the process was not started by Steam; the EXE then returns 0 and Steam starts **its own** install's EXE, not the copy (Valve: "starts the Steam client if required and launches your game again through it") `[C]` doc, `[L]` relaunches seen with the Steam install (`run-and-drive-the-game.md` "Launching the EXE directly normally makes Steam kill it and start its own copy") | 4.5 item 1; Valve `steam_api` page | Valve's own `steam_api.dll` returns false when `steam_appid.txt` is next to the EXE ("this will return false regardless") `[C]` doc; seen in copies on the laptop 2026-11-29: one PID, no relaunch `[L]` (9.3) |
| 3 | **Steam's "already running" handling** for launches *through* Steam (library Play, `steam://run/8930`): Steam tracks one running app per id and does not start a second through its UI `[I]` (general Steam behaviour; never tried in this project) | none before this file | not used: direct launch by the harness only; design (i) needs it and is rejected (4.1) |
| 4 | **`SteamAPI_Init` with two processes of one app id** on one Steam client: each process opens its own pipe to the client; nothing in Valve's documentation forbids it `[I]`. Failure reasons Valve lists: no running client, no app id (`steam_appid.txt` missing when not started by Steam), the active account does not own the app id, the app not in the library, "not running under the same OS user context as the Steam client, such as a different user or administration access level" `[C]` doc | Valve `steam_api` and SDK pages | live check L2 (section 6): three at once worked on the laptop `[L]` (9.3) |
| 5 | **One account, two machines**: Steam lets one account play on one computer at a time; a second computer's launch asks to end the first session `[I]` (D65 left "whether two machines signed in to one account can run test games at the same time" open). D333: one game per account at a time across machines unless shown otherwise | D65, D333 | binding: oldpc and the laptop may not run clients of the owner's account at the same time until L5 shows Steam allows it |
| 6 | **The per-user `My Games` folder**: the EXE takes Documents and LocalAppData from `SHGetSpecialFolderPathW` only; no switch or ini key moves it; cache, Lua channel files, stats.db, logs, config, saves and `MODS` all live there `[C]` | 4.2, 4.8 | shim redirects CSIDL 5 and 0x1C per instance (`C5_DOCUMENTS`, `C5_LOCALAPPDATA`) `[L]` |
| 7 | **Files relative to the install folder** (`crashlogs\`, `CvAssert.log`, `RendererStats.csv`, the DLL's instrument markers) `[C]` | 4.3 | one install copy per instance; a problem only for design (i) |
| 8 | **Fixed kernel-object names**: the DLL's `Local\VPLuaExec*`, `Local\VPMemSnapshot*`, `TurnByTurn`; the compositor's `Local\VPShellSection` `[C]` | 4.6 | per-instance suffix from `VP_INSTANCE` (1107) `[L]` |
| 9 | **The CEG IPC objects** `STEAM_DRM_IPC`, `STEAM_DIPC_CONSUME`, `SREAM_DIPC_PRODUCE` (build 4390913 only): session-wide by design, held and answered by `steam.exe`; two starts serialise on the PRODUCE semaphore (up to ~30 s each) `[C]`, `[L]` (1108, 1109: handshake <= 0.44 s, harness gate `Local\C5HarnessLaunchGate` keeps starts apart) | 4.6, section 5 | answered by `steam.exe` `[L]`; never renamed; CEG does not depend on which `steam_api.dll` is loaded. Build 26577625 has **no CEG** (`02-exe-internals/new-exe-build-26577625.md` B.3: the names and the IPC imports are gone) `[C]` |
| 10 | **The Steam start request** `Local\SteamStart_SharedMemLock` / `...MemFile` and the `<exe>.<pid>.STEAMSTART` file the EXE writes when no Steam client answers (`quiet-testbed.md` 11.1, 12,564 B) `[C]`, `[L]` | 4.6, quiet-testbed 11.1 | not reached with Steam running |
| 11 | **Windows session**: unprefixed and `Local\` names live in the session's own namespace, so `steam.exe` in session N answers only games in session N (a session-0 game ended after 30 s, quiet-testbed 11.1) `[L]`, `[C]` | quiet-testbed 11.1 | the harness runs in the logged-on session; design (iii) relies on this (4.4) |
| 13 | **New with Valve's `steam_api.dll` and the owner's account** `[I]`, each to be checked in L2-L4: the Steam overlay (`GameOverlayRenderer.dll` loaded into the game; toasts), Steam presence ("playing Civilization V" seen by friends), playtime, achievements and stats (`SteamUserStats`), Steam Cloud saves (`SteamRemoteStorage`; a save with the cloud box ticked goes to the owner's cloud and reaches every machine of the account), Workshop subscriptions (the EXE's `SteamRemoteStorage` mod path unpacks into `%TEMP%\Civ5ModInstaller\` and the user `MODS`, 4.3), `SteamAPI_WriteMiniDump` crash dumps | EXE imports (`research/sources/exe-world-subsystems/imports.txt`, 25 `steam_api` functions) | each a test confounder or a write to the owner's account: see 5.2 |

## 2. Where our launch renames the mutex (exact)

Not in `proxy_session.cpp` (the ticket's guess): `proxy_session.cpp` only reads `g_Civ5App` for the session kind. The
rename is in the **harness's focus guard DLL**, a from-scratch file of this repository `[C, source read 2026-11-29]`:

- `tools/harness/native/src/focus_guard.cpp`, the "c5 shim" (issue 1105), installed when the environment variable
  `C5_ISOLATE_SINGLE_INSTANCE=<id>` is set (`[A-Za-z0-9_-]{1,32}`, otherwise the guard fails closed).
  `g_mutexes` holds exactly `L"Local\\Civ5App"`; `isolatedMutexW()` compares case-insensitively and appends `_<id>`;
  every other name, explicitly the three CEG objects, passes through unchanged and unlogged.
- Detours `d_CreateMutexA/W`, `d_CreateMutexExA/W`, `d_OpenMutexW` (in `kernelbase.dll`) and `d_OpenMutexA` (in
  `kernel32.dll`): **inline `JMP` patches of the process's own copies of the system DLLs**, never of the EXE image
  (the self-test checks `p[0] == 0xE9` jumping to each detour; "mutex hooks 6/6"). That is within D228 (no EXE code
  write); strictly it is a system-DLL inline hook, not an import-slot hook, and is test-only.
- The self-test creates nothing: creating `Local\Civ5App_<id>` early would make the EXE's own `CreateMutexA` see
  `ERROR_ALREADY_EXISTS` and exit. It opens the renamed name through the hooked `OpenMutex` (must not exist: a live
  instance with the same id is refused) and logs whether the shared `Local\Civ5App` exists.
- It runs before the EXE's first instruction: the harness starts the EXE `CREATE_SUSPENDED` and loads the guard
  (import route, 1114/1118), so it is in place before main reaches 0x006023CC.
- The id comes from `tools/harness/instance.py` `Instance.env()`: `C5_ISOLATE_SINGLE_INSTANCE = self.name`, next to
  `C5_DOCUMENTS`, `C5_LOCALAPPDATA`, `C5_SHIM_LOG`, `VP_INSTANCE`, `CIVBG_GUARD`, `CIVBG_CLOAK`.
- Tests: `tools/harness/native/tests/test_shim.py` (stand-in EXE `stand_in.cpp` with `--mutex Local\Civ5App`;
  same id twice refused), `tools/harness/tests/test_core_standin.py`. Live: `Local\Civ5App_c5h-a` and
  `Local\Civ5App_c5h-b` existed at once and no legacy name (1109) `[L]`.

So the owner's suggestion "write something from scratch that does nothing except shim the check for another process"
already exists and needs no change.

## 4. Candidate designs

### 4.1 (i) One install launched through Steam several times

Each start through the Steam client (`steam://run/8930` or the library), each process with the mutex renamed by the
shim, user folders separated.

Needs: Steam to start a second copy of a running app (item 3: not expected `[I]`); our shim and folder redirect in a
process Steam starts, i.e. injected from the first instruction, which a Steam-started process does not allow without
Steam launch options (a setting in the Steam client) or late injection (the nofocus README's residual case 1: a
relaunched process has no guard, the focus can be lost); one install for all clients, so `crashlogs\`, `CvAssert.log`,
`RendererStats.csv` and the installed DLL and patch are shared (no stock-against-main pairs, no A/B of DLLs; item 7).
On the workstation it would be the owner's own Steam install and client (forbidden).

Verdict: **rejected**. Kept only as an L-check on the laptop if (ii) fails for a Steam reason, to learn what Steam
does with a second launch.

### 4.2 (ii) Copies with Valve's own `steam_api.dll` next to the running Steam client (recommended)

What it is: today's instance layout (an install copy and a user-folder copy per instance; shim; `VP_INSTANCE`; the
harness launches the EXE directly), with `steam_api.dll` and `steamclient.dll` left as the game ships them and a
`steam_appid.txt` with `8930` next to the EXE. The Steam client runs in the same Windows session, signed in by the owner
to an account that owns Civilization V (and the DLC VP needs).

What makes `RestartAppIfNecessary` return false for a copy `[C, Valve docs 2026-11-29]`: "One exception is if a
`steam_appid.txt` file is present then this will return false regardless. This allows you to develop and test without
launching your game through the Steam client." `SteamAPI_Init` then needs the running client and "a license for the App
ID on the currently active Steam account". Valve's SDK page: "Create a text file called `steam_appid.txt` next to your
executable containing just the App ID ... This overrides the value that Steam provides. You should not ship this with
your builds."

Does it count as answering the Steam check (D65)? **The MC rules; arguments for both readings:** (D334, 2026-11-29: yes,
test copies may use it; section 9.)

- *Not answering* (impl-0934's reading): the check D65 protects is Steam's copy protection: CEG's start-up handshake
  (answered by `steam.exe`, unchanged) and the ownership check (`SteamAPI_Init` against the signed-in account,
  unchanged). Nothing is patched, emulated or replaced: Valve's unmodified library follows its own documented switch.
  The game still runs only for an account that owns it, on a machine where that account's Steam client runs. The
  project and the owner already use this switch: the owner's Steam install has had a `steam_appid.txt` (6 B) in its root
  since 2026-07-07 16:27 UTC (file listing in `tools/harness/evidence/1106/art-tree-before-summary.txt`, snapshot
  2026-11-10) `[C]`, the `pure_vp` copy carries one (3.1), the civ5-headless host launches "with `steam_appid.txt` in
  the game folder ... (a Steam SDK development launch)" (`research/sources/civ5-headless/user-guide.md`), and earlier
  direct launches of the DX9/Tablet EXEs relied on it (`run-and-drive-the-game.md`).
- *Answering*: `RestartAppIfNecessary` is what makes a game start through Steam; Valve's DRM page offers it as the
  alternative to its DRM wrapper ("Instead of using the DRM wrapper, use SteamAPI_RestartAppIfNecessary"), whose job it
  describes as "verifies game ownership and ensures that Steamworks features work properly by launching Steam before
  launching the game". A file that makes it return false skips the "launched through Steam" part. Counter-point: the
  ownership part still runs in `SteamAPI_Init`, and Valve says "you should not ship this", not "you must not use it".

If the MC rules it out, (ii) has no other way to start a copy outside the Steam install (Steam relaunches into its own
install), and no design remains except (iii) with each client being a Steam install of its own (4.4).

What it needs:
- Ruling R1 (MC) on `steam_appid.txt`; the owner's answers Q1, Q5. (Q6 settled by the MC, #22795, 2026-11-29: the
  copies come from the workstation's golden copy.)
- Provisioning: `tools/instances/provision.py` keeps the source install's own `steam_api.dll`/`steamclient.dll`
  (verified by hash against the source) and writes `steam_appid.txt` (done in 9.1 and 9.4). The copy's source: **the
  workstation's golden copy** (MC ruling #22795, 2026-11-29), never the test machine's own Steam install (same build,
  CEG data generated for the owner's account on build 4390913). The golden copy's `steam_api.dll` is Valve's
  (`headless-and-parallel-testing.md` 3.8a/3.8b record it as `b0fd893e...`).
- Build: the copy's EXE must be the build the machine's Steam has for the owner's account; on build 4390913 the per-copy
  CEG data was generated for that account (3.2), so copies of another account's EXE would fail CEG `[I]`. On build
  26577625 there is no CEG and every copy is the same file (3.8b).
- Off-switches for item 13 where the EXE offers them (5.2), checked live.

Open `[I]`, for the live checks: two processes of one app id on one client (L2), the overlay (L3), what Steam records
(playtime, presence) (L3), Workshop and cloud traffic (L3), stop and crash behaviour (`SteamAPI_Shutdown` of one client
while another runs) (L2).

### 4.3 (ii-w) The same on the workstation

Identical to 4.2 but the copies would connect to the owner's workstation Steam client. D333 and the ticket forbid it
("never the workstation's Steam install or client"). Listed so that the owner can decide it knowingly (Q2): it is the only
way to keep the workstation's six game places (D226) without a second account. Its effect on the owner's
client: the owner's profile shows the game running while tests run, playtime accrues, and a test client and the owner's
own game would both be attached to one client (the owner's game is unaffected as far as known `[I]`).

### 4.4 (iii) Separate Windows logon sessions (a second local user)

A second local Windows user, logged on through fast user switching (Windows 11 Home has fast user switching but no
Remote Desktop host). Its session has its own `Local\` and unprefixed namespace (item 11), so the `Local\Civ5App`
mutex, the CEG objects and the DLL's names never collide with the first session's, without any hook; the shim is still
needed for a second client *inside* that session.

Needs: administrator rights to create the user (ask the owner: AGENTS.md section 4); a Steam client in that session,
signed in to a **second Steam account that owns the game and the DLC** (Valve: `SteamAPI_Init` fails when the process is
"not running under the same OS user context as the Steam client"); a Steam install for that user (sharing the owner's
Steam install folder would touch it, so a separate install); and three things not known `[I]`: whether two Steam
clients run at once in two sessions of one machine; whether D3D11 renders in a session that is not attached to the
console (a disconnected fast-user-switching session); whether our harness can start and drive processes in another
user's session (it would need a helper running in that session, as D64's helper on the test machines).

Use: this is the only route that keeps game clients on the workstation without touching the owner's Steam client, and
it gives the second Steam ID that multiplayer needs. Cost: a second game licence (Civilization V with G&K and BNW) and
the admin step. Verdict: **second choice; needed for the workstation and for single-machine multiplayer** if the owner
wants either.

### 4.5 (iv) Other routes considered

- **AppContainer launch** (process/environment trick, no hook): a process in an AppContainer gets its own named-object
  namespace, so `Local\Civ5App` would not collide. Rejected `[I]`: the same isolation hides the CEG objects from
  `steam.exe` (build 4390913) and the client IPC that `SteamAPI_Init` needs; file access to the install and user copies
  would need ACL grants. Only useful with no Steam contact at all, which the rules exclude.
- **A second user in the same session** (`CreateProcessWithLogonW`, no new logon session): `Local\` is per session, not
  per user, so the mutex still collides; and Valve's `SteamAPI_Init` fails for a process of another user than the Steam
  client's. Running a copy *on purpose* with Init failing would let the game run with no ownership check: rejected as
  skipping the Steam check (D65), whatever the EXE then does.
- **VM, Windows Sandbox, server silos**: not on Windows 11 Home (no Hyper-V, no Sandbox), no GPU in a VM, and one
  Steam account still plays on one computer at a time (the nofocus README's VM rejection, section 2 of the headless
  file). Rejected.
- **Linux machine with Proton** (`remote-test-machines.md`, the Linux box with Steam and Proton): each Proton prefix is
  a Wine session of its own, but all go through the one Steam client and one account; the same questions as (ii) plus
  Proton's own CEG path (`remote-test-machines.md`, "CEG behaviour"). Not pursued now.
- **A stub or wrapper `steam_api.dll` of our own** that forwards to Valve's but returns false from
  `RestartAppIfNecessary`, or anything that answers Steam calls: emulation of the check. Excluded by D65/D332.
- **The `-Nexus` switch** skips the mutex but switches the EXE into the Nexus tool mode (4.5): not a game. Excluded.

### 4.6 Summary table

| Design | Steam check and CEG untouched | Mutex | Machines | New needs | Multiplayer pair | Verdict |
|---|---|---|---|---|---|---|
| (i) one install via Steam | yes | shim (late) | test machines only | Steam to allow a second launch; launch options | no (one ID) | rejected |
| (ii) copies + Valve `steam_api.dll` + `steam_appid.txt` | yes, if R1 says so | shim | oldpc, laptop (D333) | R1; provisioning with Valve's file; item-13 off-switches | no on one account; yes across two accounts | **recommended** |
| (ii-w) same on the workstation | as (ii) | shim | workstation | the owner's word (Q2) | no | owner's call |
| (iii) second Windows user | yes | session namespace + shim | any, incl. workstation | admin, second account and licence, harness helper | **yes** (two IDs) | second choice |
| (iv) AppContainer, same-session other user, VM, stub DLL | no or impractical | | | | | rejected |

## 5. Facts the live step must settle, and how the item-13 effects are contained

### 5.1 Build and CEG

- Build 4390913 (still on oldpc's and the laptop's Steam installs as of 2026-11-19, update only on launch, D200
  note): CEG handshake per process, answered by `steam.exe`; with two clients the starts serialise on the PRODUCE
  semaphore; keep the harness launch gate (one start at a time). The test instances have always depended on
  `steam.exe` for CEG (`headless-and-parallel-testing.md` 4.6) `[L]`.
- Build 26577625 (no CEG `[C]`): no handshake; only `RestartAppIfNecessary`, `SteamAPI_Init` and the mutex remain.
- D333: record the installed EXE build and hashes before and after each session; report any Steam update of the game at
  once. A direct launch does not update the game `[I]`; the Steam client may still download one in the background
  unless the game is set to update only when launched (the MC set that on both machines, D200 note).

### 5.2 Containing the owner's-account effects (item 13)

| Effect | How to contain | Check |
|---|---|---|
| Steam Cloud saves | never tick the cloud box on a save; the HI runner's deny list gets the cloud check box (`human-input-testing.md` deny regions); saves go to the instance's redirected `Saves\` | L3: `userdata\<id>\8930\remote` unchanged on the machine (read-only listing, before and after) |
| Workshop mods | the instances' mod sets come from the user-folder copy; confirm the account has no Civ V Workshop subscriptions, or see whether the EXE downloads them into the instance `MODS` | L3: instance `MODS` and `%TEMP%\Civ5ModInstaller\` before/after |
| Achievements, stats | Civ V turns achievements off while mods are active `[I]`; stock-against-main runs without mods could unlock some on the owner's account | owner's answer Q5; L3 notes any `SteamUserStats` store (the overlay toast) |
| Overlay | Steam settings are the owner's; do not change them. Off-workstation no focus rule applies (D63), so a toast is harmless; it may change frame timings (overlay hooks in the swap chain) | L3: module list (`GameOverlayRenderer.dll` loaded or not); a frame-rate sample (not a timing run) |
| Presence, playtime | unavoidable with the owner's account; tell the owner | Q5 |
| Crash dumps | `SteamAPI_WriteMiniDump` may upload crash reports to Valve with the real client `[I]` | L4: where the dump lands |

### 5.3 Multiplayer `[I]`

The EXE imports `SteamMatchmaking`, `SteamMatchmakingServers`, `SteamNetworking`, `SteamGameServer_Init`,
`SteamGameServerNetworking` (imports list): its LAN and Internet games use Steam's game-server (LAN mode), lobby and P2P
interfaces, which address peers by Steam ID. Civ V has no direct-IP join `[I]`. Two clients of one account have one ID,
so a join between them is not expected to work; two accounts on two machines (or two Windows sessions, 4.4) are.

The earlier two-client joins on the workstation (c5h-55-mpk host, c5h-55-mpk2 joiner, EXE 26577625) ran with a
**different Steam ID on each client** `[L]`: the LOCAL NETWORK join failed (0864, 2026-11-28,
`03-dll-engine-boundary/multiplayer-missing-dlc.md` 5; cause not established) and the INTERNET join worked (0915,
2026-11-29, `03-dll-engine-boundary/multiplayer-host-fog.md` 4a; runbook 3.20a). A join with the same ID on both was
not tried.

What a multiplayer test needs now: two clients with **two different Steam IDs**, each signed in to its own real Steam
client (two accounts; the same machine only through two Windows sessions, 4.4), joining through the INTERNET path
(Valve's lobby servers; L6 checks it) and, as a second check, LOCAL NETWORK (its earlier failure is not explained).
0910's LAN case and the 3.20a recipe move to that setup.

## 6. Live-check plan (step 2; only on the owner's yes (MC #22795) and after R1; post to dispatcher-B before the first launch, D333)

All on test machines through the harness's machine route (`machines`, D105) as START-REQUESTs to dispatcher-B. The
laptop only after 0817 posts "laptop ENDED"; oldpc not while 0895 holds RTSS for timing (no timing in these checks
anyway, D106). Each session: build id from the app manifest and SHA-256 of the three EXEs, `steam_api.dll`,
`steamclient.dll` before and after; a read-only listing of `userdata\<id>\8930` before and after; Steam signed in (if
signed out: post and wait, never enter credentials); never the owner's saves (save copies under their own names).

| Step | Machine | Account | Clients | What | Pass |
|---|---|---|---|---|---|
| L0 | laptop | owner's | 0 | offline: provision one instance with Valve's `steam_api.dll` (from the workstation's golden copy, MC #22795), hash checks; no launch | instance verifies; Steam install unchanged |
| L1 | laptop | owner's | 1 | launch one copy with Valve's `steam_api.dll` + `steam_appid.txt` through the harness (shim on, focus guard as usual) | one process from launch to front end, no Steam relaunch (same PID), `SteamAPI_Init` true (the game reaches the main menu with the account's persona), CEG passes (build 4390913) |
| L2 | laptop | owner's | 2, then 3 | second and third copy started through the launch gate; then stop one while the others run | all reach in game on a VP save copy, mutex names `Local\Civ5App_<id>` only, each `SteamAPI_Init` true, the others unaffected by one client's stop |
| L3 | laptop | owner's | 2 | item-13 audit: modules (overlay), `userdata` diff, Workshop/MODS diff, `%TEMP%\Civ5ModInstaller`, presence as shown in the client's friends list (read by the owner or a screenshot of the client window on the laptop) | no write to the account's cloud or MODS; effects listed |
| L4 | laptop | owner's | 1 | forced crash path not provoked; note where `SteamAPI_WriteMiniDump` would write (static) and, if a crash happens in L1-L3, where the dump went | recorded |
| L5 | laptop + oldpc | owner's on both | 1 + 1 | only if the MC wants it: does Steam allow one account's clients on two machines at once (D333's "unless you show Steam allows more") | recorded; if Steam ends one session, the rule stays one machine at a time |
| L6 | laptop + oldpc | owner's + a second account (Q4) | 1 + 1 | INTERNET game as runbook 3.20a (host INTERNET > Host Game, joiner INTERNET > Refresh > Join), then LOCAL NETWORK (failed before, 5.3); then the same with two copies on one machine and two accounts if (iii) exists | join succeeds, both in one game for 5 turns |
| L7 | laptop | owner's | 2 | the HI runner and one D162 journey on a copy with Valve's `steam_api.dll` | the journey passes |

Then step 2's tooling: `provision.py` with Valve's file (as the default), the harness's preflight checks Steam is running
and signed in on that machine, the pool and `machines` know which machines may run such clients, the runbook gets the
commands, and 0937 can start once the MC confirms the D162 journeys and 0910 run on it.

## 7. Questions for the owner and rulings for the MC

- **R1 (MC, against D65):** may test copies use Valve's own `steam_api.dll` with a `steam_appid.txt` (Valve's
  documented development switch) so that `RestartAppIfNecessary` returns false, with the ownership check and CEG
  unchanged? Recommendation: yes; without it no copy can start outside the Steam install. (Answered yes by D334.)
- **Q1:** confirm design (ii) on oldpc and the laptop under your account (D333 allows the live checks; this asks for
  standing use in the test instances afterwards), with the effects in 5.2: your profile shows Civ V running during tests,
  playtime accrues, the overlay may appear on those machines.
- **Q2:** design (ii) gives the workstation's six game places (D226) no route. Choose: (a) accept it (game clients only
  on oldpc and the laptop; workstation keeps headless and server-only work); (b) let copies with Valve's file connect to
  your workstation Steam client (4.3); (c) a second Windows user with a second Steam account on the workstation (4.4;
  needs admin rights once and a second licence). Recommendation: (a) now, (c) if capacity is short.
- **Q3:** may the project create a second local Windows user (admin rights, AGENTS.md section 4) on a test machine or
  the workstation for design (iii)?
- **Q4:** for the multiplayer join (0934 step 2, 0910): is there, or may we get, a second Steam account that owns
  Civilization V with Gods & Kings and Brave New World? Without it a two-client join is not expected to work on any
  design.
- **Q5:** achievements and stats: tests without mods (stock-against-main) may unlock achievements on your account. Is
  that acceptable, or should those runs keep mods active?
- ~~**Q6:** may an instance be provisioned from the test machine's own Steam install, or from the workstation's golden
  copy?~~ *Settled by the MC (#22795, 2026-11-29): from the workstation's golden copy. Step 2 runs only on the owner's yes.*

## 9. Step 2 (D334, 2026-11-29): the tooling and the laptop plan

Rulings: D334 (the owner, 2026-11-29 14:4x) answered R1 yes (test copies may use Valve's own `steam_api.dll` with
`steam_appid.txt`); MC #22795: the Valve file comes from the workstation's golden copy; L5 not now; L6 waits for Q4.

### 9.1 Tooling (offline, branch `task-0934-step2`, 2026-11-29) [C, unit tests]

- `tools/instances/provision.py set-steam NAME --api valve [--valve-dir D]` puts an existing instance on Valve's
  file: `install\steam_api.dll` from `D` (default the golden copy of the instance's build, `exe_build.golden_install`),
  refused unless its SHA-256 is in `VALVE_STEAM_API_SHA256` (= `b0fd893e...10f`, the same file in both golden copies,
  120,616 B; read 2026-11-29 from `F:\c5-64bit-work\golden\civ5-steam-build{4390913,26577625}-ws.sha256.json`);
  `install\steam_appid.txt` = `8930`; the copy's earlier Steam files and any earlier `steam_appid.txt` move to a folder
  inside the instance (nothing deleted), and their variable leaves the recorded env; `instance.json` gets
  `"steam": {"api": "valve", ...}` with the moved rows, files and env, and `install.manifest.tsv` is rewritten. The
  reverse call moves everything back, each file checked against its recorded hash. Refused while a process runs from
  the instance, and while 1113's import wrapper sits under `steam_api.dll`: nothing of ours stands between the EXE and
  Valve's library, so such an instance launches by the route `"early"` (the guard injected at the loader break, 1105)
  unless a wrapper is put on another DLL later.
- `verify` checks such an instance: Valve's hash, `steam_appid.txt`, none of the moved files back in `install\`.
- `tools/harness/instance.py`: `Instance.steam_api`; `env()` (called only by `launch.py` at launch) refuses an instance
  on Valve's file on the workstation (`winapi.child_guard_wanted()`: the workstation or an unreadable host name) and
  when no `steam.exe` runs in the current Windows session (`tasklist`, read only), before any process exists.
- Tests: `tools/instances/tests/test_set_steam_0934.py` (4 tests: valve and back byte-identical, refusals, verify,
  the env refusals); the whole `tools/instances/tests` (158) and `tools/harness/tests/test_core_instance.py` (25) and
  `test_safety_static.py` (55) pass, 2026-11-29 15:4x.
- The golden copies **do** hold a `steam_appid.txt` (6 B, `8930\n\0`, SHA-256 `5386be5a...`), like the owner's Steam
  install (section 4.2) [C, golden manifests, 2026-11-29]; `headless-and-parallel-testing.md` 3.8a is corrected
  accordingly.

### 9.2 The laptop plan (posted to the MC through dispatcher-B before the first launch, D333)

Machine: the laptop only (0817 posted 'laptop ENDED' 15:23); the owner's account, Steam running and signed in by the
owner (if signed out: post and wait). Route: `tb.py --host laptop submit --headed --slots 2` (the whole host: laptop
`slots` 2), jobs in the owner's session through the session helper (9033). Instances: new copies `tbv1`, `tbv2`, `tbv3`
(`commission.py create-instances --profile mods55 --names ...`; that includes `set-exe`, the laptop's own Steam EXE,
as for every laptop copy since 9033), then `provision.py set-steam tbvN --api valve --valve-dir <job>/valve` with the
golden copy's `steam_api.dll` shipped by `--file`. Never the laptop's saves or Steam folder (read-only listings only).

| Job | What | Pass / record |
|---|---|---|
| J0 | read only: the laptop Steam app manifest's build id; SHA-256 of the three EXEs and `steam_api.dll` of the laptop's Steam install; a listing of `userdata\*\8930`; `steam.exe` in the session. Create and convert `tbv1..3`; verify | instances verify; nothing in the Steam folder changed |
| J1 (L1) | one client `tbv1` to the main menu, then load `REL55-TINY_0008` (copy) and stop by the gated stop | one PID throughout (no Steam relaunch), `Local\Civ5App_tbv1` only, the module list (is `GameOverlayRenderer.dll` loaded), the shim log, the game's own logs |
| J2 (L2) | `tbv1` and `tbv2` through the launch gate, both in game; then `tbv3`; stop one while the others run | all reach the game; each its own mutex; the others unaffected |
| J3 (L3) | after J2: `userdata\*\8930` again, the copies' `MODS` and `%TEMP%\Civ5ModInstaller\`, the module lists | no cloud or Workshop write; effects listed |
| end | J0's read-only records again; the copies kept for L7 (HI runner, one D162 journey) | build and hashes unchanged, or reported at once (D333) |

About 1.5-2 h of laptop time, no timing (D106). Stop at once and post on: a Steam update or download of the game, any
Steam dialog over the game, Steam signed out, a client that exits at start.

*Changed on the day (MC-B #23057, 16:1x): `create-instances` refused (the laptop had 13.0 GB free; a copy needs 8.2 GB
and the floor is 30 GB), so the existing copies `tb1-55` (VP 5.5), `tb1`, `tb2` (VP 5.4.8) were converted and set back.*

### 9.3 Live results on the laptop (2026-11-29 16:01-16:59 EST) [L]

Setup: laptop (Windows 10 Pro 22H2, 16 GB), Steam running in session 1 and signed in to the owner's account; branch
`task-0934-step2` (8e695ad55 and later); jobs `tb.py --host laptop submit --headed --slots 2`, evidence fetched to
`C:\c5-64bit-work\0934\laptop\` (not in git). Every client started directly by the harness (`cli.py launch`, route
`"early"`, the guard and shim from the first instruction), never through Steam.

- **Steam state** (job `20261129-160126-a570` before, `...-165035-dd51` after, and `steam_guard` before every launch):
  app manifest `buildid` 4390913, `StateFlags` 6, `TargetBuildID` 26577625, `BytesToDownload` 10,028,400,
  `AutoUpdateBehavior` 1: **an update to 26577625 is pending on the laptop and was not triggered** by direct launches;
  SHA-256 of `CivilizationV.exe` `56f578be...`, `CivilizationV_DX11.exe` `ba0c491b...` (the laptop's per-copy CEG EXE,
  16,982,584 B), `CivilizationV_Tablet.exe` `567f8239...`, `steam_api.dll` `b0fd893e...` (Valve's, the same as the golden
  copies): unchanged before and after every launch. The laptop's Steam install has no `steam_appid.txt`.
- **L1 (one client, `tb1-55`, job `...-160734-33a1`)**: launched in 10.3 s, **one PID from launch to stop (no Steam
  relaunch)**, `Local\Civ5App_tb1-55` present and `Local\Civ5App` absent, main menu reached (`MainMenu: Restoring
  MainMenu UI`), stopped at the idle front end by the gated stop. Loaded modules: the instance's Valve `steam_api.dll`,
  **Steam's own `steamclient.dll` and `GameOverlayRenderer.dll` from the Steam folder** (so the overlay is injected into
  directly started copies), `focus_guard.dll`. `SteamAPI_Init` ran against the owner's account: the game wrote
  `Logs\achievements_debug.log` (303 achievements with the account's locked/unlocked state). Memory 1 min after start:
  965 MB private, 635 MB working set.
- **L2**: three clients at once at the menu (`tb1-55`, `tb1`, `tb2`, job `...-162804-2fec`): each launched in 11-12 s,
  each its own PID throughout and its own renamed mutex, no shared `Local\Civ5App`; 1,022-1,172 MB private each,
  system memory 65 %; the first stopped while the other two kept running (same PIDs after 30 s). One in game beside one
  at the menu (job `...-164308-1896`): `tb1-55` loaded `REL55-TINY_0008` (copy `C0934-REL55-TINY_0008`, removed after)
  in 119 s, 1,647 MB private, beside `tb2` at the menu; `tb2` stopped first, `tb1-55` kept running. A second client in
  game (`tb1` on its huge save, job `...-163714-21a7`) was **refused by the harness's own memory gate** ("free commit 4.8
  GB is below the floor of 6 GB"): a 16 GB laptop holds three clients at the menu or one Tiny game plus one menu client,
  a capacity limit, not a Steam one.
- **L3** (job `...-164933-29bb` and the records): the account's Steam Cloud files under `userdata\<acct>\8930\remote`
  unchanged; only `remotecache.vdf` got a new mtime (16:48, same size; it had also moved at 11:56 the same day, before
  any of these runs); the copies' `MODS` unchanged; no `%TEMP%\Civ5ModInstaller`. No Steam dialog or download was
  observed (the jobs ran unattended; the Steam window itself was not watched).
- **The copies set back** (job `...-165150-020b`, MC-B #23057): `tb1` and `tb2` came back byte-identical:
  `instance.json` and `install.manifest.tsv` equal to the copies saved before the conversion (hash-checked by
  set-steam), and a SHA-256 list of every file of both copies (job `...-161841-8b45`) equal afterwards except run
  outputs (`Logs\`, the cache databases, `run\`, the three `install\*.lnk` the game rewrites at every start) and the new
  `Logs\achievements_debug.log`. `tb1-55` (converted at 16:06 by the first version of set-steam, before the byte-identity
  copies existed): all 70 moved files back with their recorded hashes, `verify --full` ok; its `instance.json` and
  tsv were rebuilt (rows and format as sealed, `create()`'s key order reconstructed), so those two files are not proven
  byte-identical [I].

Result: **design (ii) works on a test machine**: several copies of one install, each with Valve's own `steam_api.dll`
and `steam_appid.txt`, run at once next to one real Steam client signed in to one account, with the shim's mutex rename
and folder redirect, CEG answered by `steam.exe` as before (build 4390913), and nothing written to the Steam install.
Effects of the real client to keep in mind: the overlay DLL is loaded into every client; the account's achievement
state is read; `remotecache.vdf` is touched.

*Step 2 left open L7, default provisioning, the workstation and L6; step 3 (section 9.4) did L7 and the provisioning
option.*

### 9.4 Step 3: L7 on the laptop and provisioning with Valve's file (2026-11-30 00:07-00:57 EST)

Grant: MC-B #23660/#23682 through dispatcher-B: the whole laptop host, copy **`tb2`** (VP 5.4.8, not `tb1-55`), about
1.5 h, D333/D334 rules. Branch `task-0934-step3`. Evidence fetched to `C:\c5-64bit-work\0934\laptop3\` (not in git).

**Tooling [C, unit tests 2026-11-30]:**
- `server/evidence/0934/job0934.py --phase journey --names N --journey release-basic --vp 5.4.8|5.5 [--start
  menu|ingame] [--from S] [--until S] [--window WxH] [--park none]`: one HI release journey replayed by `tools/hi/hi.py
  replay` (stock route, posted lane) on a testbed copy the way `tools/release/stages/hi_journey.py` plays one replay:
  the start save from the journey index by SHA-256 (searched in `TESTBED_SAVES`, `<job>/bin/saves`, `base/saves55`,
  `base/saves`) made the newest file of `ModdedSaves\single`, `frontend.py prepare --mods`, the job-local pool claim
  `hi-<ticket>-job` (realinput.py job's form), the launch, mod activation (`turns.py frontend` "activation done") or,
  with `--start ingame`, the save loaded by the harness and the load screen dismissed, `hi.py replay`, the journey's
  own exit, the harness stop. Settings files backed up by SHA-256 first and restored by hash; for the run
  `SinglePlayerAutoEndTurnEnabled = 0`, `AutoUnitCycle = 1` (the stage's values) and the stock `[DisableSystems]`
  values (below). A fatal box is closed by the claim owner (`cli.py dismiss --button OK --fatal`, then `stop
  --after-fatal`, D155 part 3); any other box leaves the game for a coordinator (exit 6). `--phase recover --from-job
  JOB` puts an exit-6 job's changes back from that job's own record and pool. Exits: 0 replay passed and restored, 5 the
  game crashed (fatal box closed, restored), 4 the replay failed (restored), 3 not started, 6 a stop refused, 7 a restore
  failed. Tests `server/evidence/0934/test_job0934.py` (8).
- `tools/instances/provision.py create NAME ... --steam-api valve [--valve-dir D]`: the new instance is put on Valve's
  `steam_api.dll` and `steam_appid.txt` right after the copy (`set-steam --api valve`); the default comes from
  `--steam-api`, else env `C5_INSTANCES_STEAM_API` (two values accepted; anything else refused), else the `--like`
  instance's own api (`like_params` now returns `steam_api`), else the earlier default. `--import-wrapper` with valve is
  refused before anything is copied (D65, D334). Tests: `test_set_steam_0934.py` 8 (3 new); `tools/instances/tests` 162
  and `test_safety_static.py` 55 pass (2026-11-30 00:0x).
- **Not done here (outside this ticket's files):** `tools/testbed/commission.py create-instances` passes no
  `--steam-api` and the hosts' bases hold no Valve `steam_api.dll` (step 2 shipped it per job with `--file`); making
  copies with Valve's file the testbed default needs a `bases.json` item for that file and the pass-through (or the env
  value in the runner's environment), plus the pool and `machines` knowing which hosts run such copies.

**Results on the laptop `[L]`** (tb2: VP 5.4.8 mods548, cp,vp,eui, its own DLL `i0ship-26234371-ia`, the laptop's own
Steam EXE `ba0c491b...` (build 4390913), stock route, client 3825 x 2087 physical px, UI 1530 x 835; journey
`release-basic` VP 5.4.8, start save `HI-4506-BASIC-T0` `68ed61e6...` shipped with the job). The jobs before the
conversion (J2) ran on tb2 as it was; the findings in them do not depend on Steam:

| Job | What | Result |
|---|---|---|
| `20261130-000808-74c1`, `-000909-6e15` | J0: SHA-256 of every file of tb2 (15,587 files); Steam records | buildid 4390913, StateFlags 6, TargetBuildID 26577625 (update still pending, not triggered), EXE/`steam_api.dll` hashes as on 2026-11-29 |
| `-001014-c094` | journey from the menu, launch `--mode cloak` | replay exit 3 at session start: "flat frame (std 0.5)": PrintWindow of a cloaked window on the laptop is black. Launch since then on screen (`--mode offscreen --park none`, live_session.py's form) |
| `-001452-42c9` | journey from the menu, on screen | replay exit 5 at step 1 (`front_end single_player`): `ModuleNotFoundError: numpy` in the laptop's runner Python (`runtime\py312-host`), and `frontend_screen.py`'s picture references exist only for the workstation's client sizes (`F:\c5-64bit-work\0392\hi\frontend-refs\<W>x<H>`, not on the hosts). **The journey's front-end steps (1-8, 58, 63-65) cannot be judged on the laptop** |
| `-002156-5d20` | `--start ingame`: the start save loaded by the harness | **the game crashed at the end of the load**: Game Crash box, `CivilizationV_DX11.exe+0x4cc892` (file offset; VA 0x8CD492, RenderBatch::Reset on a NULL batch, the known River/Arrows crash of `disable-systems-and-masks.md`), "write to 0x0000000c", Sub2G 112 MB free. Root cause `[C]`: **tb2's `config.ini` carries D33's `[DisableSystems]` values (River = 1, Arrows = 1, also Decal, Forest, FOW, FluidFOW, YieldIcons, DistanceFog, OverlayDebug, ColorKeyEdit = 1)**, and its `-ia` DLL has no ViewMaskSync. tb2's `crashes.log` holds the same crash on 2026-11-14 00:21 and 2026-11-25 01:43. Not a Steam effect |
| `-003404-59da` | recover, first form | exit 1: `pool.claim` refuses an instance a process runs from; recover now reads the earlier job's pool |
| `-003618-784d` | recover | the box closed by the claim owner (`dismiss --fatal`, crash.collect), `stop --after-fatal` rc 0, frontend restore 0, the save copy removed, settings by hash, `verify` 0 |
| `-003922-8cb9` | `--start ingame --from 9 --until 55`, stock `[DisableSystems]` for the run, before the conversion | in game 114.8 s after launch; steps 9-11 passed (the settler selected by plot, B founded Moscow, the city screen opened); **step 12 stopped (exit 6): "control /InGame/CityView/ReturnToMapButton not found on this client (3825x2087)"**; restored, `verify` 0 |
| `-004422-ef7d` | J2: `set-steam --api valve` with the golden copy's file (`b0fd893e...`), verify | rc 0, 0 |
| `-004520-21d4` | **on Valve's file**: the same journey part as `-003922-8cb9` | in game 112.9 s; **steps 9-11 passed, step 12 stopped with the same reason**; judge at the stop: turn 0, Moscow, city screen open, gold 0, UI 1530 x 835; restored, `verify` 0 |
| `-005015-0aaa`, `-005107-44c7` | J4: `set-steam` back, `verify --full`, hash list; Steam records | rc 0, 0; Steam records as in J0 |
| `-005442-0011` | `--phase autosaves-back --from-job 20261130-000808-74c1` | the game's own two autosaves of the two loads (`ModdedSaves\single\auto\AutoSave_Initial_0000 BC-4000.Civ5Save` and `prev\0ldAutoSave_...`), absent from J0's list, removed; `verify` 0 |

**L7 result `[L]`: the HI runner works on a copy with Valve's `steam_api.dll`** up to step 12, where it stops for a
reason that has nothing to do with Steam; no run reached a journey pass:
- One PID from launch to stop (no Steam relaunch), `Local\Civ5App_tb2` only, `GameOverlayRenderer.dll` and Steam's
  `steamclient.dll` loaded, 1,656 MB private in game; launch 9.0 s (not a timing, D106). The Steam state (build id,
  flags, DX11 EXE hash) was the same before each launch and at the end of the jobs.
- **Why no D162 journey can pass on the laptop today** (each `[L]` above, reasons `[C]` from the code): (1) the front
  end is judged by pictures calibrated per client size, none for 3825 x 2087, and by numpy, absent from the hosts'
  runner Python; (2) the laptop runs at 250 % display scaling and the game is DPI-unaware: the game draws and takes
  input in a 1530 x 835 logical client (the judge's `ui_w`/`ui_h`; PrintWindow returns that back buffer in the top-left
  40 % of a black 3825 x 2087 frame), while `hi.py`'s re-resolution scales the recorded control points by the physical
  client height (seeds at 1054,948 ... 2966,1984 for a button drawn at about 804,733 of the frame), so the control
  search misses; plot and pixel hits that are read back through the judge still worked (steps 9-11). (3) tb1/tb2 crash on
  any load with their own `config.ini` (River/Arrows, above). The real-input lane's laptop runs (human-input-testing.md
  10.2, 15) used traces recorded on the laptop itself, which is why they passed.
- What would make a D162 journey pass there (none of it in this ticket's files): `tools/hi` taking the client size in
  the game's own (logical) pixels, or the copies' EXE run DPI-aware or the laptop at 100 % (a system setting: the
  owner's call); numpy in the hosts' runner Python (a `bases.json` change) and front-end references for the laptop's
  client size; tb1/tb2 re-made or their `[DisableSystems]` set to the stock values (0766's `stock_disable_systems` for
  the 5.5 copies). oldpc (1080p screen, 100 %?) was not tried: the grant was the laptop only.

**tb2 set back `[L]`** (MC-B's condition: byte-identical by hash): `set-steam` proved `instance.json` and
`install.manifest.tsv` equal to the copies it saved before the conversion; `verify --full` 0; the SHA-256 list of all
tb2 files after the clean-up (15,624 files) equals J0's (15,587) except run outputs: 37 new and 33 changed files, all
under `Documents\...\Logs\`, the cache databases, `run\`, `install\crashlogs\` (the crash's minidump and `crashes.log`)
or the `install\*.lnk` files; nothing gone. **Trap:** a journey that loads a game leaves the game's autosave in
`ModdedSaves\single\auto\` (the stage and `verify` do not track it); remove it by the before-list, as `autosaves-back`
does. Laptop Steam: `buildid` 4390913, `StateFlags` 6, `TargetBuildID` 26577625 (pending, not triggered), the three
EXEs and `steam_api.dll` unchanged; `userdata\<acct>\8930`: only `remotecache.vdf`'s mtime moved (same size), as in
step 2. "laptop ENDED" posted to MC-B 2026-11-30 00:57.

## 10. Not verified

Step 3 (2026-11-30): a whole D162 journey on a copy with Valve's file (blocked on the laptop by the three causes of
9.4); the journey on oldpc (not granted); `create --steam-api valve` on a test machine (unit tests only); whether the
laptop's DPI scaling or the HI tools' client-size handling is the better fix.

Everything marked `[I]`: Valve's `steam_api.dll` behaviour in a copy, two processes of one app id on one client, the
overlay, cloud and Workshop behaviour, achievements with mods, one account on two machines, Steam in two Windows
sessions, D3D11 in a disconnected session, multiplayer identity. Valve's statements are quoted from
partner.steamgames.com (`doc/api/steam_api`, `doc/sdk/api`, `doc/features/drm`) as read 2026-11-29; the pages are not in
`research/sources/` (public, Valve's).

## 11. D404: the second Steam account's sign-in on oldpc (one-off, 2026-12-08)

Written 2026-12-08 21:4x-22:4x EST by the D404 sign-in one-off (account A, branch `oneoff-d404-signin`). Purpose: the
second Steam account (D404) for real-Steam multiplayer between the two test machines (epic 5393 T12, this ticket's L6).
No agent types, stores or reads a user name, password or Steam Guard code; the owner signs in personally; no agent
switches, signs out, starts or restarts a Steam client. Records are read-only ssh reads (`steamstate.ps1`, in the MC's
side-session notes folder with the raw JSON; account folders by position, the signed-in account only as zero/non-zero
and its folder position; account folders compared across hosts only by a per-run salted hash; no account id or name left
the hosts).

### 11.1 Layout and time

- **Layout (MC #37403/#37417, 2026-12-08 21:5x-22:2x; the owner's own proposal to the Architect at 22:05; **confirmed by the
  owner in words 2026-12-08 22:37 EST, "Yes, confirmed", to the one-off's question on the layout and the time**):** **oldpc holds the second account for good** (routine work too); **the laptop keeps the owner's
  account and is not touched**. Both machines stay online. No account switching by agents (asked, then withdrawn, not
  granted). So the appointment is **one sign-in: the second account on oldpc, "Remember me"**.
  *Replaced 2026-12-08 22:2x: "new account on the laptop, the owner's on oldpc" (MC #37387). Why it changed: oldpc's
  copies start with no Steam client (11.3) and the laptop's copies run beside the owner's signed-in client, so the laptop
  keeps its account and no laptop copy changes.*
- **Time: Thu 2026-12-10 21:00 EST** (inside the owner's 20:00-24:00 window), fallback Fri 2026-12-11 21:00 if a beta 8
  hotfix pass runs then. lead-5381 #37392 (21:47): beta 8's testbed use (laptop: tb1-551 sweep and flash; oldpc:
  tb1-551/tb2-551 game jobs; Wed about 14:00 to Thu about 06:00) ends Thu 08:00 with the installers; nothing planned
  Thu 20:00-24:00 or later that night. lead-5381 confirms by Thu 12:00 on thread 5381.

### 11.2 Before: both machines' Steam state, 2026-12-08 21:48 EST [L, read-only ssh]

| | oldpc | laptop |
|---|---|---|
| `steam.exe` | **not running**; Steam's `logs\*.txt` last written **2026-11-19 20:42** (closed on D200's day); last boot 2026-11-17 02:04 | running, session 4, since 2026-12-04 17:17 |
| signed in (HKCU `ActiveProcess\ActiveUser`) | 0 | non-zero, the only account folder (position 0) |
| `userdata` account folders | 4 (folder dates 2020-11-09, 2021-12-28, 2022-05-04, 2026-11-12); `8930` data only in **position 2 = the laptop's account, i.e. the owner's** (salted-hash comparison 2026-12-08 22:2x); 6 files, 4,811 KB, newest 2026-05-09 20:07 | 1 (the owner's); `8930` 6 files, 4,811 KB, newest 2026-12-08 01:31 |
| app manifest 8930 | `buildid` **4390913**, `StateFlags` 4, `AutoUpdateBehavior` 1, `LastUpdated` 1623617353 (2021-06-13); **no pending update recorded** (Steam has not run since the update shipped) | `buildid` 4390913, `StateFlags` 6, `TargetBuildID` 26577625, `BytesToDownload` 10,028,400, `BytesDownloaded` 0, `AutoUpdateBehavior` 1: the pending update of 2026-11-29 (9.3), still not triggered |
| installed depots | 23 (8931-8933, 16860-16863, 16865-16868, 99610-99613, 16870, 16871, 235580, 235581, 235584, 235585, 266720, 16873); 19 DLC entries | the same 23 and 19 |
| `CivilizationV_DX11.exe` | `d2ccb491...` 16,982,840 B, 2023-02-18 | `ba0c491b...` 16,982,584 B, 2026-11-11 |
| `CivilizationV.exe` / `_Tablet.exe` | `0d4fe1e3...` 10,602,296 B / `05769301...` 16,991,032 B | `56f578be...` / `567f8239...` |
| `steam_api.dll` in the Steam install | **`a29eee16...`, 18,752,936 B, 2026-04-25: not Valve's** (Valve's is 120,616 B `b0fd893e...`); plus `steam_appid.txt` (4 B, 2026-03-25). It predates this project; not ours [I]; left untouched (MC #37403) | Valve's `b0fd893e...`; no `steam_appid.txt` |
| `Assets\DLC` extra folders | `MP_AUTOPLAY_VP_5_2_3`, `VPUI`, `VT`, `UI_bc1` (besides the stock ones) | stock only |
| free space | C: 28.3 GB, D: 202, E: 104, F: 680 | C: 241.8 GB |

Every test copy on both machines (oldpc `tb1`, `tb2`, `tb1-55`, `tb2-55`, `tb1-551`, `tb2-551`; laptop `tb1`, `tb2`,
`tb1-55`, `tb1-551`) runs **the host's own Steam EXE of build 4390913** (`set-exe`; oldpc `d2ccb491...`, laptop
`ba0c491b...`) with **the test copies' own `steam_api.dll` `665bb50b...`** (16,379,904 B); **none uses Valve's** [L, the
copies' files hashed 2026-12-08 21:5x].

### 11.3 What on oldpc depends on the owner's account (MC #37417 item 1)

- **With no Steam client: nothing** [L]. Steam's logs end 2026-11-19 20:42 and no `steam.exe` runs, yet headed game
  jobs passed on oldpc since (e.g. `20261208-102843-4af5` 5378 J2, the 5384 load-and-turn jobs on `tb1-551`/`tb2-551`
  2026-12-08 16:1x, rc 0). A CEG copy of build 4390913 with the test copies' own `steam_api.dll` starts when no Steam client runs at all.
  headless-and-parallel-testing.md 4.6 ("the test instances therefore need Steam running") holds only where a Steam
  client runs and answers the handshake (1108) [I: the EXE's path without a responder is not decompiled].
- **No oldpc copy uses Valve's `steam_api.dll`** (11.2), so no copy calls `SteamAPI_Init` against oldpc's client.
- **The intermediate tier's `oldexe` stage does not run on oldpc**: it runs on the workstation instance `c5h-a`
  (validation-tiers.md, the stage table).
- **Open, the one real risk [I]:** after the sign-in a `steam.exe` signed in to the **second** account will run on oldpc
  and answer the CEG handshake for EXEs whose CEG data Steam made for the owner's account (oldpc's EXE of 2023-02-18;
  the only account with Civ V data there is the owner's). CEG is at least machine-bound (the workstation's copy failed on
  the laptop with `0x8000DEAD`, quiet-testbed 15.2 try 2); whether it is also account-bound is not known. So oldpc's copies
  may stop starting once the client runs. **Check at the appointment, with the owner still there:** one front-end launch
  of `tb1-551` on oldpc (testbed job, MC-B's grant, about 3 min) right after the sign-in.
  - If it starts: nothing on oldpc depends on the owner's account; done.
  - If it fails: (a) build 26577625 copies on oldpc (no CEG, every copy the same file, headless-and-parallel 3.8b): the
    two builds' golden copies differ in 11 files, **114.8 MB** (the three EXEs, `lua51_Win32.dll`, `Launcher.exe`, the
    database and localization DLLs, the three stock game-core DLLs, `ConquestDeluxeTextures.fpk`; measured from
    `F:/c5-64bit-work/golden/*.sha256.json` 2026-12-08); `commission.py set-exe` only takes the host's own Steam EXE
    today, so a `bases.json` item and a `set-exe --build 26577625` form are needed: about 1-2 h of agent work plus about
    30 min of oldpc time; or (b) the mirror layout (second account on the laptop), which carries the same risk for the
    laptop's copies. (a) is the lasting cure and also what T12 needs (Valve's `steam_api.dll` with the second account
    needs an EXE not tied to the owner). The MC decides.
- **The laptop is unchanged**: owner's client, owner-made CEG EXEs, as since 2026-11-11.

### 11.4 oldpc's build and what Steam does with a new account (item 2) [I until the after-record]

oldpc's Steam install is build **4390913** (manifest and EXE hashes above). Started again after three weeks, Steam will
update its own client (not the game) and learn of build 26577625; with `AutoUpdateBehavior` 1 it should mark the update
pending without downloading, as on the laptop since 2026-11-29. A new account does not by itself re-fetch the game; Steam
re-makes a CEG EXE only when a user launches the game through Steam, which nobody does (D200). If the second account
lacks a DLC the install carries, Steam may drop that depot at the next update of the game. The after-record repeats
11.2 (manifest fields, depots, EXE and `steam_api.dll` hashes) to show what changed. Also: a running Steam client (and its
web helper) adds background CPU on oldpc; the first quiet jobs afterwards should be read against
`quiet_foreign_cores_max` 0.10 [I].

### 11.5 DLC (item 3)

Both installs carry the same 19 DLC entries (both expansions: 16870 Gods & Kings, 235580 Brave New World; the civ, map
and scenario packs). The routine copies use the test copies' own `steam_api.dll` and their own files, so they do not depend on
the second account's licences [I]. T12 (Valve's `steam_api.dll`, real Steam) does: a DLC the account lacks is not
active for it, and the multiplayer staging room refuses Ready when players' DLC differ ("another player is using a DLC
that is not installed", multiplayer-missing-dlc.md). The Complete Edition covers all of it. The owner checks the
account's DLC list in the Steam client at the sign-in.

### 11.6 The owner's checklist (proposed 2026-12-08)

oldpc only (Steam is closed there; the laptop is not touched): 1. start Steam; 2. sign in to the **second account**,
tick **Remember me**, enter its Steam Guard code; 3. if Steam updates itself, let it; 4. Library > Civilization V >
Properties > DLC: all owned; 5. do not press Play or Update on Civilization V; 6. leave Steam running and online
(minimised); 7. optional, the owner's own setting: Settings > Interface > "Run Steam when my computer starts", so it comes
back signed in after a Windows Update restart; 8. tell the one-off "done" and stay about 5 min for the smoke launch;
9. close any VNC viewer to oldpc when done (quiet jobs, 0975).

Not verified, for the owner: how long Steam keeps a remembered sign-in valid without the owner (Steam may ask again after
a long time or a Steam Guard event).

### 11.7 After

(To be written after the sign-in: the same read-only record, the smoke launch, and what changed.)
