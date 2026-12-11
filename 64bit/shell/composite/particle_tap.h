// particle_tap.h - the compositor's particle tap (epic 0042, ticket 4788 E3a, route S stage B; design and facts:
// research/05-graphics-composition/effects-server.md section 5). Written 2026-12-06 for this repository (GPL-3.0-or-later).
//
// What it does. While the key particle_tap=1 (TEST ONLY, default 0; shell_composite.ini [composite] or VPSHELL_PARTICLE_TAP)
// and path 2 resolved the twelve Fork programs (unit_filter.cpp's third group, shell/common/fork_programs.h), at every draw
// whose bound VS and PS are a Fork pair it reads the draw's state (IAGet*, VSGetConstantBuffers(1), PSGetShaderResources(0,
// 2), OMGetBlendState: each reference released) and copies, on the drawing context and in command order, the draw's index
// range, its vertex range and VS cb1 into its own STAGING ring (three frames; route G: the GPU copies exactly the bytes the
// draw reads, whatever context or frame the EXE wrote them in). The draw itself always passes unchanged. Deferred contexts:
// the records go with the command list at FinishCommandList and take their place at ExecuteCommandList. At the Present that
// ends frame F + 2 the staging of frame F is mapped (READ) and frame F is published to the ring section
// Local\VPShellParticleTap.<pid> (shell/common/shell_particle_tap.h).
// Version 2 (4788 a3): each record carries t0's and t1's session key (VPPTAP_KEY_*: one key per texture object, given at
// its first use, (frame << 8) | order), from a table that holds no reference; counters tex_keys, key_reuse, key_full.
//
// Off costs nothing: with particle_tap=0 nothing of this file runs past a flag test: no path 2 for the Fork group (so no
// Fork object is marked and every Fork draw takes today's path, unrecognised), no staging, no section. A refusal (path 2,
// the section, an exception) turns the tap alone off, LOUD, never the unit or the model filter. The tap reads; it never
// writes the EXE's code or data (D228).
// Log lines "particle_tap: ...", stats "particletap 1s:" / "particletap totals:".
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <stdint.h>

struct PtDraw
{
	ID3D11DeviceContext* c;
	uint32_t indexCount, instanceCount, startIndex, startInstance;
	int32_t baseVertex;
	int indexed;              // 1 = DrawIndexed / DrawIndexedInstanced (else no arguments: counted, not recorded)
	uint8_t vs, ps;           // Fork program indices (0..11), 0xFF = not a Fork program
	uint8_t trackOk;          // the bound shaders read back equal the track
};

// Render thread, every Present before the unit filter's: the key (once; the first value holds for the process)
void ParticleTap_Configure(int key, void (*log)(const char* fmt, ...));
bool ParticleTap_Wanted(void);          // the key is 1 and the tap is not off: path 2 may run the Fork group
bool ParticleTap_Active(void);          // ... and path 2 resolved it: the tap records
void ParticleTap_Resolved(void);        // path 2 marked the twelve programs
void ParticleTap_TurnOff(const char* why);   // LOUD once; the tap alone is off for the process (no-op while the key is 0)
// A draw with a Fork program bound (unit_filter.cpp DrawSlow); never changes whether the draw passes (it always does)
void ParticleTap_OnDraw(const PtDraw& d);
void ParticleTap_OnFinishList(ID3D11DeviceContext* c, ID3D11CommandList* cl);
void ParticleTap_OnExecuteList(ID3D11DeviceContext* c, ID3D11CommandList* cl);
// Render thread, at the end of the unit filter's Present: the staging two frames back, the publication, the slot switch
void ParticleTap_OnPresent(ID3D11Device* dev, int64_t presentCount);
void ParticleTap_StatsLine(void (*log)(const char* fmt, ...), double elapsedMs);

// unit_filter.cpp: a texture's content hash from the model tap's creation hook (false = none known)
bool UnitFilter_TexIdentity(const void* res, uint64_t* h);
