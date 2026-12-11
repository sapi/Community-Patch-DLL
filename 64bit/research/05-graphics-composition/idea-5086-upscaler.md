# Idea 5086 (fork #25): an upscaler (DLSS, FSR, XeSS) for the world the server draws: stage 1 study

Ticket 5086, stage 1 under D275 (an idea is a task at priority 1): research only, a recommendation, no code. Written
2026-12-06 09:15-09:30 EST by the 5086 implementer (account B), branch `task-5086-upscaler-research` from main f4d64d881.
No game, test instance or new measurement was run; every number below is a recorded one, cited with its file, date and
mark. Marks: `[C]` read in this repository's code or in a vendor's published header or licence text, `[L]` a recorded live
measurement (cited), `[I]` inferred here. Vendor material was read on 2026-12-06 from the vendors' own repositories
(GitHub API and raw files; no SDK binary was downloaded); each is named where used.

The question (fork #25, 2026-12-01): "Since the game graphics are rendered inside DLL now", is DLSS possible? The world
(terrain, water, units, cities, landmarks, fog, effects) is drawn by the 64-bit server, not the DLL; the interface stays
the EXE's. An upscaler could act on the server's world pass only.

## 1. What an upscaler needs, and what the server's world pass gives today

### 1.1 The inputs each upscaler takes `[C]` (vendor headers, read 2026-12-06)

| Input | DLSS SR, D3D11 (`NVSDK_NGX_D3D11_DLSS_Eval_Params`, `include/nvsdk_ngx_helpers_d3d.h`, NVIDIA/DLSS v310.9.16 of 2026-10-16) | FSR 2 (`FfxFsr2DispatchDescription`, `src/ffx-fsr2-api/ffx_fsr2.h`, GPUOpen-Effects/FidelityFX-FSR2, last commit 2023-05-31) | XeSS, D3D11 (`xess_d3d11_execute_params_t`, `inc/xess/xess_d3d11.h`, intel/xess v3.0.2 of 2026-07-24) | FSR 1 (`ffx_fsr1.h`, GPUOpen-Effects/FidelityFX-FSR) |
|---|---|---|---|---|
| colour at the lower render size | `pInColor` | `color` | `pColorTexture` | yes (the only input) |
| depth | `pInDepth` | `depth` (32-bit) | `pDepthTexture` (needed unless high-res motion vectors) | no |
| 2D motion vectors per pixel (camera and moving objects) | `pInMotionVectors` (+ `InMVScaleX/Y`) | `motionVectors` (+ `motionVectorScale`) | `pVelocityTexture` | no |
| sub-pixel jitter of the projection, per frame | `InJitterOffsetX/Y` (render-pixel space) | `jitterOffset` | `jitterOffsetX/Y` in [-0.5, 0.5] | no |
| exposure | optional (`pInExposureTexture`, `InPreExposure`, `InExposureScale`) | optional 1x1 `exposure`, `preExposure` | optional (`pExposureScaleTexture`, `exposureScale`) | no |
| history reset on a camera cut | `InReset` | `reset` | `resetHistory` | no |
| masks for transparent or animated content | `pInIsParticleMask`, `pInAnimatedTextureMask`, `pInBiasCurrentColorMask` (optional) | `reactive`, `transparencyAndComposition` (optional) | `pResponsivePixelMaskTexture` (optional) | no |
| camera terms | none required | `cameraNear`, `cameraFar`, `cameraFovAngleVertical`, `frameTimeDelta` | none required | no |

FSR 1 is spatial (one frame, an edge-adaptive upscale plus a sharpening pass); the other three are temporal: they
accumulate jittered frames, so they also replace the anti-aliasing.

### 1.2 What the world pass gives today

- **Device and API** `[C]`: the server draws on a D3D11 device, feature level 11.1 or 11.0
  (`server/src/render/srv_render_host.cpp`, `D3D11CreateDevice` with `fls[] = {11_1, 11_0}`); no D3D12 device exists in
  the server.
- **Size** `[C]`: the world is drawn at the EXE's back-buffer size. The composite asks for it (`reqWidth`, `reqHeight`,
  `reqSeq`; `shell/composite/shell_composite.cpp` `request_resize`), and the ring sink makes its slots at that size
  (`shared-texture-and-compositor.md` 16.15). There is no render scale: internal size = output size.
- **Colour** `[C]`: `B8G8R8A8_UNORM`, already display-ready (LDR; no HDR target, no tone mapper after it, no exposure
  value). The slots are `B8G8R8A8_UNORM` + `R32_FLOAT` (`shared-texture-and-compositor.md` 16.15; the v3 sink the same,
  `server/src/render/srv_v3_sink.cpp` `createTextures`). An upscaler would take LDR input with exposure 1, which all three
  accept.
- **Depth** `[C]`: `D32_FLOAT` on an `R32_TYPELESS` texture, NDC z of the camera the frame was drawn with, 1.0 where the
  server drew nothing; the frame's `proj22`, `proj32`, `nearZ`, `farZ` are published with it (`srv_v3_sink.cpp`
  `publishDepthBlock`; the ring the same). Usable as the upscaler's depth as it is.
- **Anti-aliasing** `[C]`: the server draws at the game's own `MSAASamples` (up to 8, `render_msaa_max`) and resolves into
  the single-sampled slot (ticket 0809, `shared-texture-and-compositor.md` 16.15). A temporal upscaler would take the place
  of MSAA (drawn at 1 sample with jitter).
- **Motion vectors** `[C]`: none. No pass writes a velocity target, and no previous-frame state is kept for it (a search
  of `server/src` and `render/src` on 2026-12-06 for previous view-projection or previous bone palettes found nothing).
  What would have to be added:
  - the camera's motion: computable for every opaque pixel in one full-screen pass from the depth and the previous and
    current view-projection, both of which the server has every frame (the camera block it draws with; up to 3 wrap views,
    `srv_render_scene.h` `OverlayCopiesFromFrame`) `[I]`;
  - object motion on top of it: animated units (the skinned unit shader takes 32 bone matrices per mesh instance per
    frame, `unit-draws.md`; the previous palette and the previous world matrix per instance would be kept), moving units
    and projectiles (`effects-server.md`), combat effects and particles;
  - masks for what has no usable vector: the fog of war's clouds (transparent, animated: `fog-of-war.md`), the water's
    animated surface (`water-system.md`), particles. Without them a temporal upscaler ghosts or smears exactly these.
- **Jitter** `[C]`: none. The server draws with the EXE's own projection, read every frame (`../02-exe-internals/camera-and-picking.md`;
  `shell/common/exe_camera.h`); a jitter would be the server's own offset added to that projection, and must stay out of the depth the
  EXE receives (1.3).
- **History and cuts** `[I]`: under exact lockstep (D242) every EXE frame is a new server picture
  (`frame-rate-1440p-vsync.md` 3.2: 60 new pictures a second at 60 Hz), so the history is continuous. Cuts the server would
  have to flag as a reset: a load, a camera jump (`fog-after-camera-jump.md`), the strategic view, the leader screens
  (`shared-texture-and-compositor.md` 16.12-16.17: frames without the map camera), a resize (new ring generation).
- **Recorder and offline harness** `[C]`: the recorder draws single-sampled (Rule A, 16.15); an upscaler would need the
  same rule (off while recording), or bundles and live frames would differ by design.

## 2. Where the upscaled world meets the EXE's interface and the compositor's copy

- **The upscaler must run in the server** `[C]`. The composite runs inside the 32-bit EXE; NVIDIA's DLSS package ships
  Windows libraries for x86_64, arm64ec and aarch64 only (`lib/` of NVIDIA/DLSS: `Windows_x86_64`, `Windows_arm64ec`,
  `Windows_aarch64`), and intel/xess's `bin/` and `lib/` hold one build of `libxess.dll`, `libxess_dx11.dll` and their
  import libraries, with no x86 folder (that it is x64 is `[I]` from its samples, not read). The server is x64 and owns
  the world's targets.
- **The hand-over stays as it is** `[I]`. The server would draw at the lower size into its own targets, run the upscaler
  into a target at the back-buffer size, and publish that into the ring slot. The slot's size, format and the composite's
  draw (`PSComposite` / `PSCompositeDepth` in `shell/common/shaders.hlsl`: one full-screen triangle, the slot sampled at
  the same size) need no change. The EXE's interface is drawn by the EXE after the composite, at full size, over the world
  (`insertion-point-and-frame-structure.md`, `README.md` of this section): it is never upscaled. This is the case
  upscalers are designed for (UI at native size).
- **Depth is the seam** `[C]` for the mechanism, `[I]` for the consequence. With `depth_write=1` (default since 0490) the
  composite writes the server's depth of the same frame into the EXE's scene depth view (`PSCompositeDepth`, point sampled,
  "the texel at (x, y) covers the target's pixel (x, y)"). The EXE's own later world draws test against it: with the
  shipped option set `ServerArc = 0` and `ServerPath = 0` (`frame-rate-1440p-vsync.md` 2.2) the movement arrows and path
  line are the EXE's, and so is every model the EXE still draws (`path-models.md`, `trees.md`). Upscalers output colour
  only; the slot's depth must still be full size and unjittered. Options: (a) up-sample the low-size depth with the
  jitter removed (nearest or the nearest-to-camera of the footprint, as 0809's resolve does for MSAA), which leaves the
  EXE's arrows and path line cut against the world along a stepped edge at the lower resolution; (b) a depth-only
  pre-pass at full size and no jitter, which costs a second submission of the scene's geometry on the server's CPU (1.3
  says why that is the expensive resource). Neither is pixel-faithful at those edges.
- **MSAA** `[I]`: with an upscaler on, `render_msaa_max` would be forced to 1 for the world; the EXE's own target keeps
  its samples (0804's path is unchanged).
- **Pixel-faithful rule (D66, COMMON rule 25)** `[C]`: an upscaled world is by construction not the stock picture. It can
  only be an extra behind its own `[Extras]` key, default off (D169-D173, D255: a change to stock graphics needs an `.ini`
  key in the installer), described to the player as an approximation.

## 3. Licences

Read from each vendor's own published text on 2026-12-06. This is a reading of the texts for the owner's decision, not
legal advice (D336: no legal assurances).

**This repository** `[C]` (`LICENSE`): GPL-3.0-or-later with an additional permission under GPL section 7 that names
exactly three works that may be combined and conveyed without falling under the GPL: (a) Civilization V, (b) the
Civilization V SDK, (c) the Community Patch DLL and the Vox Populi DLL. No GPU vendor's runtime is in that list. The
permission is "given only for the copyright that VP64's contributors hold".

**Vox Populi** `[C]` (`License.rtf` of VoxPopuliTeam/Vox-Populi, read through the GitHub API): the Community Patch
Project's own EULA ("never to be distributed for resale", use at own risk) followed by the text of the GNU GPL version 3,
with no additional permission. The VP DLL runs inside `server.exe`, the process an upscaler would run in.

| Upscaler | Licence (source read, date) | Terms that matter here | Fit with GPL-3.0 + this repository's section 7 |
|---|---|---|---|
| **NVIDIA DLSS SDK** (incl. the runtime `nvngx_dlss.dll`) | "NVIDIA RTX SDKs LICENSE" v. March 14, 2024, with the "NVIDIA RTX Supplement" of the same date (`LICENSE.txt` of NVIDIA/DLSS, read 2026-12-06) | 1(c) distribution allowed in object code "into a software application"; 2(a) the application must have "material additional functionality"; 2(c) distribute "subject to the terms at least as protective as the terms of this license"; **4(e) "You may not use the SDK in any manner that would cause it to become subject to an open source software license"**; Supplement 7.1(b) attribution and NVIDIA marks on splash screen, about box and credits; Supplement 4 notify NVIDIA "prior to commercial release"; 12 termination on breach | Proprietary runtime. Shipping it with a GPL program needs a section 7 permission naming it (the owner and contributors would extend `LICENSE`; code of other GPL authors in the same program, such as the VP DLL in `server.exe`, has no such permission), and 4(e) asks the integrator to keep the SDK clear of the GPL. Not compatible as things stand `[I]`. |
| **NVIDIA Streamline** (the integration layer NVIDIA recommends) | `license.txt` of NVIDIA-RTX/Streamline (v2.14.16 on the README, read 2026-12-06): an MIT-style grant "Copyright (c) 2023 NVIDIA CORPORATION", plus the NSight Perf SDK License 2023.3 for `sl_nvperf.h` / `sl_nvperf.dll` | The core is permissive; the README says plugins are also "provided as prebuilt DLLs (signed)", DLSS-G "as prebuilt DLLs only"; the DLSS plugin still drives NVIDIA's DLSS runtime, which is under the RTX SDK licence above `[I]` (the README does not name the runtime's licence) | The core is GPL-compatible; it does not remove the DLSS runtime's terms. Same answer as DLSS. |
| **AMD FSR 1** | MIT (GitHub licence of GPUOpen-Effects/FidelityFX-FSR: `MIT`, read 2026-12-06) | notice kept | Compatible: the HLSL header can be compiled into this repository's own D3D11 pass. |
| **AMD FSR 2.2** | MIT (`LICENSE.txt` of GPUOpen-Effects/FidelityFX-FSR2: "FidelityFX Super Resolution 2.2 ... Permission is hereby granted, free of charge ...") | notice kept | Compatible. Its official back-ends are D3D12 and Vulkan only (`src/ffx-fsr2-api/dx12`, `vk`); a D3D11 back-end would be this project's own port of the MIT shader source. |
| **AMD FSR SDK 2.4.0 "Redstone"** (FSR 3.1 upscaler, FSR 4 ML upscaler) | `docs/license.md` of GPUOpen-LibrariesAndSDKs/FidelityFX-SDK (release v2.4.0 of 2026-10-28): a binary-only default licence ("in binary form only", "No reverse engineering, decompilation, or disassembly"), and MIT for a listed set of files | The MIT list includes the FSR 3 upscaler's and FSR 2's headers and GPU shader sources (`Kits\FidelityFX\upscalers\fsr3\include\...`, `gpu\fsr1`, `gpu\fsr2`) and the signed `amd_fidelityfx_upscaler_dx12.dll` / `_vk.dll`; the FSR 4 parts are not in the list found by a search for "upscal" `[C]`; the README names "DirectX 12 or Vulkan" only | The MIT parts (FSR 1-3 source) are compatible; the binary-only parts (FSR 4) are not, as DLSS. No D3D11 back-end is published. |
| **Intel XeSS** | Intel Simplified Software License, Version October 2022 (`LICENSE.txt` of intel/xess, read 2026-12-06); the headers carry `SPDX-License-Identifier: MIT` | "provided in binary form only"; redistribution "without modification", notice and terms reproduced; "No reverse engineering, decompilation, or disassembly"; no modification "including during execution". The D3D11 header says: "XeSS D3D11 version only works on Intel Hardware" | Proprietary runtime: same section 7 gap as DLSS. Its D3D11 path would reach Intel GPUs only, none of which the project or any report so far has. |

Also bound by this project's own rules: nothing from a vendor runtime is reverse engineered (all three forbid it; D83 for
the game in any case); no prebuilt binary is taken into the build without the owner's word (AGENTS.md section 4 "only
official sources", the owner's legal review D332). A user-supplied runtime (the player puts NVIDIA's DLL in place, the
patch does not ship it) would avoid conveying it, but the program would still be built to call it; whether that is
acceptable under the GPL and VP's licence is the owner's call, not settled here `[I]`.

## 4. The gain to expect: the world pass's GPU share at 1440p and 4K

What is recorded (no new measurement was taken):

| Machine, size, content | What was measured | Value | Source, date, mark |
|---|---|---|---|
| workstation RTX 4080, 2554 x 1411, VP 5.5 standard map T19, 1x MSAA, 30 fps cap | the server's timed passes per second, p50 / p90 | terrain 0.32 / 2.39 ms, fog 0.13 / 0.49 ms; water, trees, units and models have no GPU timer | `shared-texture-and-compositor.md` 16.15.2 (ticket 0809, 2026-11-30), `[L]` indication (D106), not a PERFORMANCE.md result |
| oldpc RTX 2080, 1914 x 1051 (1080p panel; the 1440p window did not fit), every option High, huge T350, beta 5, vsync on | the hand-over forced to CPU sync, so the server waits for its own GPU per frame | `handover` 0.23 -> 3.03 ms per drawn frame: the server's GPU time still outstanding after its CPU submission, about 2.8 ms | `frame-rate-1440p-vsync.md` 3.2 (2026-11-28), `[L]` n = 1 |
| a player's RX 9070 XT, 2560 x 1440, Proton/DXVK (CPU sync in force) | the same `handover` stage from the player's render.log | 1.02 ms per drawn frame (0.17 ms on the fence path) | `proton-dxvk-frame-rate.md` (ticket 0924, 2026-11-29), `[L]` the player's logs |
| workstation RTX 4080, 2554 x 1411, every option High, at rest | the product's frame and the server's CPU per drawn frame | frame 6.90 ms (huge T350) and 9.04 ms (Large T200); server busy (CPU) 5.89 and 7.61 ms per drawn frame (`units` 2.90 ms CPU on Large); 79-85 % of presents wait for the server | `frame-rate-1440p-vsync.md` 4.2 (2026-11-28), `[L]` grade B |
| a player's RX 9070 XT, 2560 x 1440, Windows | the in-game overlay | patch 33 fps at GPU 18 %, stock 140 fps at GPU 31 % | `frame-rate-triage.md` (the player's figures), `[L]` reporter |
| any machine at 3840 x 2160 | the world pass's GPU time | **not recorded** anywhere in `research/` or `perf/` (searched 2026-12-06 for 3840, 2160, 4K) | - |

Reading:

1. **At 1440p the product's frame is not limited by the world's GPU work** `[L]` for the machines above. The serial chain
   of an exact-lockstep frame waits on the server's CPU (busy 5.9-7.6 ms per drawn frame on the RTX 4080; units, models,
   draw submission), while the server's GPU work after submission is about 0.2 ms on the fence path and 1-3 ms where it
   was forced onto the chain. The 9070 XT player's GPU was at 18 %. An upscaler lowers GPU pixel work; it does not touch
   the server's CPU submission, the EXE's work or the hand-over, so on the fence path **the expected frame-rate gain at
   1440p is about zero** `[I]`. Only where the hand-over runs CPU sync (Proton, any driver that falls back: ticket 0875's
   LOUD line) does the server's GPU time sit on the chain: there the most an upscaler could save is part of that 1.0 ms
   (9070 XT) to 2.8 ms (RTX 2080, at 1080p-class size), minus its own cost.
2. **The upscaler's own cost is the same order** `[C]` (AMD's own table, FSR 2 README "Performance", DX12): at 2560 x 1440
   Quality 0.3 ms (RX 7900 XTX) to 0.9 ms (RX 6700 XT) and 2.3 ms (RX 590); at 3840 x 2160 Quality 0.7 ms (RX 7900 XTX),
   1.2 ms (RX 6800 XT), 2.0 ms (RX 6700 XT), 5.4 ms (RX 590). On the 1440p numbers above it would roughly cancel what it
   saves `[I]`.
3. **4K is not measured** `[I]`. 3840 x 2160 has 2.25 times the pixels of 2560 x 1440 and 4.1 times those of oldpc's
   1914 x 1051. Upper bound only: if all of oldpc's 2.8 ms scaled with pixels, the server's GPU time at 4K would be about
   11.6 ms on an RTX 2080, which would then be above the server's CPU time and limit the frame; Quality mode (2560 x 1440
   internal) would bring the pixel-bound part to about 5.1 ms plus the upscaler's 1-2 ms. How much of the 2.8 ms is
   pixel-bound is unknown: the terrain is a tessellated draw and the units are many small draws, both less tied to the
   pixel count. Stock draws the same world at 4K natively, so a 4K player with a mid-range card may be GPU-bound on stock
   too; the parity question there is open.

## 5. Recommendation

1. **Do not start a DLSS or XeSS integration now.** Both runtimes are proprietary and outside `LICENSE`'s section 7
   permission; DLSS adds NVIDIA's open-source clause 4(e), attribution on splash screen, about box and credits, and a
   notice to NVIDIA before a commercial release; XeSS on D3D11 reaches Intel GPUs only. Taking either is the owner's
   decision on the licence before any engineering.
2. **The frame-rate case is weak at 1440p** `[L]`/`[I]`: the frame is held by the server's CPU and the lockstep chain
   (epic 0686's findings), not by the world's GPU time. User-reported bugs and the CPU-side frame work stay first (D303,
   D327).
3. **Measure 4K first (a small ticket, ~2-3 h, no product change)**: a timestamp pair around the server's whole drawn
   frame (today only terrain, fog, the MSAA resolve and the bake have GPU timers), logged as `pass 1s: gpu_ms=`, then one
   run at 2554 x 1411 and one at 3840 x 2160 (a hidden instance window at that size, or the laptop's 4K panel), each with
   the stock arm. If the world's GPU time at 4K stays below the server's CPU time, close 5086 here.
4. **If 4K shows a GPU-bound world, the path with no licence question is AMD's MIT source on the server's D3D11 device**,
   as an extra behind one `[Extras]` key (for example `WorldUpscaler = 0 | fsr1 | fsr2`), default off, described as an
   approximation (D66, D255):
   - stage A, FSR 1 (spatial, MIT, one D3D11 compute pass pair, no motion vectors): a render scale for the world, the
     slot and the composite unchanged, depth up-sampled as 2 (a). About 8-12 h with tests `[I]`. It gives speed but no
     temporal anti-aliasing, and it softens the picture.
   - stage B, FSR 2 / FSR 3's upscaler from the MIT shader source on a D3D11 back-end of this project's own: projection
     jitter, camera motion vectors from depth, per-instance previous transforms and bone palettes for units, reactive
     masks for fog, water and particles, reset on cuts, the recorder kept at native size. About 40-80 h `[I]`, most of it
     the motion vectors and masks and the acceptance of ghosting on fog and water.
   DLSS could be added later on the same inputs (stage B produces everything it needs) if the owner settles the licence.

## 6. Not verified

- Every 4K statement (no recorded measurement exists); the pixel-bound share of the server's GPU time at any size.
- The whole server frame's GPU time on the fence path at 1440p (only terrain and fog are timed there).
- Whether FSR 2's shaders compile for shader model 5.0 on a feature-level 11.0 device without changes (the official
  back-ends target D3D12 and Vulkan).
- The licence readings: a reading of the published texts on 2026-12-06, not legal advice. The vendors' texts change with
  their releases.

Sources: vendor repositories read 2026-12-06 through the GitHub API: NVIDIA/DLSS (`LICENSE.txt`, `include/`, `lib/`;
release v310.9.16), NVIDIA-RTX/Streamline (`license.txt`, README v2.14.16), GPUOpen-Effects/FidelityFX-FSR (licence),
GPUOpen-Effects/FidelityFX-FSR2 (`LICENSE.txt`, `ffx_fsr2.h`, README performance table),
GPUOpen-LibrariesAndSDKs/FidelityFX-SDK (`docs/license.md`, README; release v2.4.0), intel/xess (`LICENSE.txt`,
`inc/xess/xess_d3d11.h`, `lib/`, `bin/`; release v3.0.2), VoxPopuliTeam/Vox-Populi (`License.rtf`). This repository:
`LICENSE`; `server/src/render/srv_render_host.cpp`, `srv_v3_sink.cpp`, `srv_v3_sink.h`; `shell/common/shaders.hlsl`;
`shell/composite/shell_composite.cpp`; `shell/frame/ring_sink.cpp`; this section's `shared-texture-and-compositor.md`
(16.15), `insertion-point-and-frame-structure.md`, `unit-draws.md`, `effects-server.md`, `fog-of-war.md`,
`path-models.md`, `trees.md`; `../08-performance/frame-rate-1440p-vsync.md`, `frame-rate-triage.md`,
`proton-dxvk-frame-rate.md`; `../sources/REVIEW.md` (the 2026-11-10 note that frame generation needs motion vectors,
depth and the swap chain, which is the EXE's).
