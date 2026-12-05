# Windows 11 on ARM: the installer, and what is not known (ticket 5084, fork #24, 2026-12-02)

Fork issue #24 (2026-12-01, an outside reporter, VP 5.5.0 non-EUI): "Will not launch installer." on Windows 11 on ARM.
The reporter adds that stock Civilization V and Vox Populi already run on that machine (device not named; not
verified here). There is no ARM machine in the project: nothing below has run on ARM, and nothing is claimed to work
there. Marks: `[C]` from a document, the source or a run here, `[I]` inferred, `[R]` the reporter's word.

## 1. Why the installer did not start [C]

- `tools/installer/patch64.iss` had `ArchitecturesAllowed=x64`. The installer is built with Inno Setup **6.2.2**, pinned by
  SHA-256 in `tools/installer/build_installer.py` (`ISCC_SHA256`).
- Inno Setup 6.2.2's own help (`ISetup.chm` of the installed compiler, topics `topic_setup_architecturesallowed.htm` and
  `topic_isxfunc_processorarchitecture.htm`, read 2026-12-02): the valid values are `x86`, `x64`, `arm64`, `ia64`; "if a
  user's processor architecture is not one of those specified in this directive, Setup will display an error message
  and exit"; the architecture is the **native** processor architecture (`ProcessorArchitecture`, `paARM64` on ARM64
  Windows). So `x64` alone refuses ARM64 Windows with `Default.isl`'s `OnlyOnTheseArchitectures` message ("This program
  can only be installed on versions of Windows designed for the following processor architectures: x64") before
  the first page. That matches the report `[R]`.
- **Correction to the ticket's wording:** `x64compatible` (and `x64os`) are Inno Setup **6.3** names; 6.2.2 does not
  have them. In 6.2.2 the form is `ArchitecturesAllowed=x64 arm64`. Moving to 6.3 would change the pinned compiler
  (its hash, the reproducible-build record) and was not done.

## 2. What changed (ticket 5084, 2026-12-02) [C: source; hermetic tests]

- `ArchitecturesAllowed=x64 arm64`. No `ArchitecturesInstallIn64BitMode`: the installer stays in 32-bit install mode,
  as before (the runtime check names `HKLM64` itself; nothing else depends on the mode).
- On ARM64 (Inno's `IsARM64`) a page right after the welcome, "Windows on ARM: an untested platform", says in one
  sentence what is unknown, how to report a failure (the error report's "Open folder", or `vp64helper.exe`'s
  diagnostic report, attached to an issue at the fork's issues page) and that Remove gives the game without the patch;
  Next goes on, Cancel stops before anything is changed (exit 2). The sentence:
  > The 64-bit patch was never tested on Windows on ARM: Civilization V and Vox Populi are known to run there, but
  > whether the patch's 64-bit program (run by Windows' x64 emulation) and the picture it shares with the game work on
  > this computer is not known.
- Every run on ARM64, silent or not, logs `WARNING: untested platform: Windows on ARM (ARM64). <the sentence>` followed
  by `(Silent install: going on.)` or `(The page after the welcome asks whether to go on.)`. A silent run goes on.
- x64 Windows: no page, no line; every other step unchanged.
- Test switches (test mode `/P64TEST=1` only): `/P64ARCH=arm64` fakes the native ARM64 check; `/P64ARMPAGETEST=<file>`
  writes `skip|0|1` and the page's text (`text|<line>`), at InitializeWizard, without a window.
- Tests: `tools/installer/tests/test_arm64.py` (static checks of the script; silent stub-installer runs with and without
  the fake: the line, the install going on, a refusal still refusing, the page text and its skip). Run on the
  workstation 2026-12-02 23:55-23:59 EST (stub installers built by `build_installer.py --test-build` with the pinned
  ISCC 6.2.2, so the script compiles with `x64 arm64`; hidden silent test-mode runs), each through `quietlock.py run`:
  `test_arm64.py` 11 passed, `test_ignore_running.py` 3, `tools/installer/tests/test_both_forms.py` 16,
  `tools/harness/tests/test_installer.py` 67 (the x64 paths unchanged); no skips `[C]`.

## 3. What else on that path assumes an x64 Windows (none of it run on ARM)

| Part | What it does | On Windows 11 on ARM |
|---|---|---|
| The installer itself | Inno Setup's 32-bit x86 setup program | runs under Windows' x86 emulation `[I]`; it reached its architecture refusal for the reporter `[R]` |
| `IsWin64` in `RuntimeState` | the runtime check reads nothing when it is False | 6.2.2's help: True on "a 64-bit version of Windows" `[C: help]`; True on ARM64 `[I]` |
| The VC++ runtime check | reads `HKLM64\SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64` (`Installed`, `Major`, `Minor`, `Bld`); missing or old: interactive Continue/Stop, silent exit 7 | Microsoft: "The X64 Redistributable package contains both ARM64 and X64 binaries ... when the X64 Redistributable is installed on an ARM64 device" (learn.microsoft.com, *Latest supported Visual C++ Redistributable downloads*, page updated 2026-08-04, read 2026-12-02) `[C: Microsoft's page]`, so the installer's link (`vc_redist.x64.exe`) is the right download there. Whether that package writes the `Runtimes\x64` key on ARM64, and whether a 32-bit process's `HKLM64` view is the view x64-emulated programs use, are `[I]` (expected yes): if not, the check says "missing" although the runtime is present, and an interactive player can still choose Continue |
| The game (`CivilizationV_DX11.exe`, 32-bit) and VP's 32-bit DLL | run under x86 emulation | run there `[R]` |
| The proxy DLL (32-bit, inside the EXE) | hooks in the EXE, the Lua channel, starts `server.exe` and `vp64helper.exe` with `CreateProcessW` (`proxy/src/proxy_rt.cpp`, `proxy/src/proxy_session.cpp`) | x86 code hooking x86 code inside the emulated process: expected to work as on x64 `[I]`; an x86 process starting an x64 program on ARM64 is normal Windows 11 behaviour `[I]` |
| `server.exe` and the 64-bit DLL (x64) | the game state, AI and world renderer | under Windows 11's x64 emulation (Windows 10 on ARM has none) `[I]`. No AVX flags in the project's build scripts (grep of 2026-12-02 for `/arch:`, `-mavx`, `-march`: none; the DLL's flags carry `-msse3`, `proxy/gen/toolchain.py`) `[C]`, so the emulator's instruction set should suffice `[I]`. Speed under emulation is unknown |
| The shared picture | the server draws into a D3D11 texture created `SHARED_NTHANDLE \| SHARED_KEYEDMUTEX` (`server/src/render/srv_v3_sink.cpp`); the compositor in the EXE opens it; a `Local\VPShellSection` header (`research/05-graphics-composition/shared-texture-and-compositor.md`) | the least known part: a texture shared between an x64-emulated and an x86-emulated process through an ARM GPU's D3D11 driver was never tried `[I]`. The notice names it |
| `vp64helper.exe` (x86, `/MACHINE:X86`, `proxy/build_proxy.py`) | the off switch, status, reports | under x86 emulation `[I]` |
| The reports | `proxy/src/proxy_report.cpp` and `proxy/helper/vp64helper.cpp` write `processors: N (native architecture <n>)` from `GetNativeSystemInfo` | from an emulated process this value may read 9 (AMD64) or 0 (x86) instead of 12 (ARM64) `[I]`; a report from ARM may not show ARM. A later change could add `IsWow64Process2`'s native machine (not done here: outside 5084) |

## 4. If the reporter tries it

What a failure would look like and what to send is the page's second paragraph: the error report (the popup after a
failure of the 64-bit path, "Open folder": `Documents\My Games\Sid Meier's Civilization 5\VP64\reports\<time>\`) or a
diagnostic report on demand (close the game, double-click `vp64helper.exe` in Vox Populi's `(1) Community Patch`
folder, answer Yes; it writes a zip and opens Explorer on it), attached to the fork's issue. Removal: run the installer,
choose Remove. `tools/installer/README.md`, "Where players find the reports".
