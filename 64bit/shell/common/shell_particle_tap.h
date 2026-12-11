// shell_particle_tap.h - the particle tap's shared section: what the compositor copied of every Fork (particle) draw of the
// EXE (epic 0042, ticket 4788 E3a, route S stage B; research/05-graphics-composition/effects-server.md section 5). Written
// 2026-12-06 for this repository (GPL-3.0-or-later). Plain C layout only (stdint): shell_composite.dll (x86) writes it, a
// reader (the stand-in host, the recorder of 4788 a3, x86 or x64) reads it. TEST ONLY: the section exists only while the
// key particle_tap=1.
//
// One section, Local\VPShellParticleTap.<EXE pid>, created by the compositor (pagefile-backed):
//   [0, VPPTAP_CONTROL_REGION)              the control block (VPParticleTapControl), mapped for the process's life
//   [VPPTAP_CONTROL_REGION + k * slotBytes)  slot k of `slots`: one frame image each (VPParticleTapFrame, the draws, the
//                                            bytes), written through a short-lived view at the Present that publishes it
// Frame n goes to slot n % slots; the producer never waits for a reader, it overwrites the oldest slot.
//
// What a frame holds (effects-server.md 5.1, route G): every draw of the tap's frame F (from the Present before F to F's
// Present) whose bound VS and PS are a Fork pair (fork_programs.h), in execution order (a deferred context's draws take
// their place at their list's ExecuteCommandList): the draw's arguments, its state (blend, textures' identities), and the
// bytes it read, as copied by the GPU in command order on the drawing context into the tap's staging: the draw's index
// range, its vertex range (the quads' range: see VPPTAP_F_*) and VS cb1. The staging of frame F is read (Map READ) at the
// Present of frame F + 2, so frame F is published at that Present (two frames late, no stall).
//
// Producer protocol (the model tap's, shell_model_tap.h): the slot is written in full, then the control block under its
// seqlock (seq odd while writing) with frameSeq, slot, frameBytes and fnv1a64. Reader protocol: read the control block
// (seq even and unchanged around the copy), map the slot, copy frameBytes, check magic, version, headerBytes, the slot's
// frameSeq equal to the control block's, every count and offset inside frameBytes, and the hash; use the copy whole or not
// at all; read again while seq or frameSeq moved.
//
// Nothing of the EXE or the game's files is written to disk by the compositor or committed (D83): the bytes are the
// player's own, in memory; a recorder writes them only under its ticket's folder outside git.
#pragma once
#include <stdint.h>
#include <stddef.h>

#define VPPTAP_SECTION_FMT L"Local\\VPShellParticleTap.%u"   /* EXE pid */
#define VPPTAP_MAGIC 0x54503543u          /* 'C5PT' (control block and frame image) */
#define VPPTAP_VERSION 2u                 /* 2 (4788 a3, 2026-12-06): the textures' session keys (texKey); the layout and the
                                             sizes are those of version 1, whose texKey (then reserved) is 0 */

// The texture session key (version 2; effects-server.md 5.10). The game's particle textures are created before the
// compositor's hooks, so their content hash is 0 and equal sizes cannot tell them apart (5.9.1). The tap gives every texture
// OBJECT (the resource behind the view) a key at its first use by a Fork draw: (the tap frame of that first use << 8) | n, n
// = 1..255 its order among the textures first used in that frame. A key is unique for the process's session, stays the same
// over frames, and carries its first-use frame. A seen object that shows another size, format, mips or content hash (an
// object freed and its address reused) gets a new key (counted key_reuse); a reuse with all of them equal keeps the old key.
#define VPPTAP_KEY_NONE 0u                /* no texture bound in the slot */
#define VPPTAP_KEY_FULL 0xFFFFFFFFu       /* the key table is full, or more than 255 new textures in one frame (counted key_full) */
#define VPPTAP_KEY_FRAME(k) ((k) >> 8)
#define VPPTAP_CONTROL_REGION 65536u      /* the slots start at the allocation granularity */
#define VPPTAP_SLOTS 3u
#define VPPTAP_SLOT_BYTES (8u << 20)      /* 8 MB per frame image (a Fork frame of the 2026-11-15 captures: at most 42 draws) */
#define VPPTAP_MAX_DRAWS 1024u            /* per frame; more are counted (truncated), never recorded */

enum VPParticleTapState { VPPTAP_STATE_NONE = 0, VPPTAP_STATE_RUNNING = 1, VPPTAP_STATE_OFF = 2 };

typedef struct VPParticleTapControl   // at offset 0
{
	volatile uint32_t seq;        // odd while the compositor writes
	uint32_t magic;               // VPPTAP_MAGIC
	uint32_t version;             // VPPTAP_VERSION
	uint32_t state;               // VPParticleTapState
	uint32_t exePid;
	uint32_t slots;               // VPPTAP_SLOTS
	uint32_t slotBytes;           // VPPTAP_SLOT_BYTES
	uint32_t slotOffset;          // VPPTAP_CONTROL_REGION
	uint64_t frameSeq;            // the last published frame (1, 2, ...); 0 = none yet
	uint32_t slot;                // = frameSeq % slots
	uint32_t frameBytes;          // = that frame image's imageBytes
	uint64_t fnv1a64;             // = that frame image's fnv1a64
	uint64_t presentCount;        // the camera block's presentCount of the Present that ended that frame
	int64_t presentQpc;           // that Present's QPC
	int64_t publishedQpc;
	int64_t qpcFrequency;
	uint32_t framesTruncated;     // frames with draws beyond a bound (VPPTAP_MAX_DRAWS, the slot, the staging)
	uint32_t recordsStale;        // records whose list ran more than two frames after it was recorded (bytes absent)
	uint32_t texKeys;             // version 2: keys given so far (new objects and reuses)
	uint32_t keyReuse;            // version 2: new keys given to a seen object (its size, format, mips or hash changed)
	uint32_t keyFull;             // version 2: VPPTAP_KEY_FULL handed out
	uint32_t reserved[13];
} VPParticleTapControl;

typedef struct VPParticleTapFrame   // 128 bytes at the slot's start
{
	uint32_t magic;               // VPPTAP_MAGIC
	uint32_t version;
	uint32_t headerBytes;         // sizeof(VPParticleTapFrame)
	uint32_t drawBytes;           // sizeof(VPParticleTapDraw)
	uint64_t frameSeq;
	uint64_t presentCount;        // the Present that ended the frame (the camera block's presentCount)
	int64_t presentQpc;           // that Present's QPC
	int64_t qpcFrequency;
	uint32_t drawCount;           // records
	uint32_t drawOffset;          // from the image start, 16-byte aligned
	uint32_t dataOffset;          // the bytes area; each record's offsets are from the image start
	uint32_t imageBytes;
	uint32_t truncated;           // Fork draws of this frame not recorded (a bound)
	uint32_t notPair;             // draws with a Fork program bound that were no Fork pair (passed, not recorded)
	uint32_t stale;               // records of this frame with VPPTAP_F_STALE
	uint32_t vtxOutside;          // records of this frame with VPPTAP_F_VTX_OUTSIDE
	uint64_t fnv1a64;             // FNV-1a 64 of the bytes [headerBytes, imageBytes)
	uint32_t reserved[10];
} VPParticleTapFrame;

#define VPPTAP_F_DEFERRED 0x01u       /* recorded on a deferred context (placed at its list's ExecuteCommandList) */
#define VPPTAP_F_STALE 0x02u          /* the list ran more than two frames after it was recorded: no bytes */
#define VPPTAP_F_NOBYTES 0x04u        /* no copy (no staging yet, the staging full, a buffer missing): arguments and state only */
#define VPPTAP_F_VTX_QUADS 0x08u      /* the vertex range was taken as the quads' range with one quad more on each side
                                         (4788 a3, 2026-12-06: a quad run can begin 2 vertices after startIndex / 6 * 4):
                                         first = startIndex / 6 * 4 - 4 (0 at least), count = up to indexCount / 6 * 4 + 8,
                                         clamped to the buffer (index counts in multiples of 6); a reader finds each quad
                                         from its indices (index - firstVertex). Records of before this change (J1) have
                                         first = startIndex / 6 * 4, count = indexCount / 6 * 4 */
#define VPPTAP_F_VTX_OUTSIDE 0x10u    /* an index of the copied index range (+ baseVertex) lies outside the copied vertex range */
#define VPPTAP_F_INDEXED 0x20u        /* DrawIndexed / DrawIndexedInstanced (else no index range) */
#define VPPTAP_F_TRACK_MISMATCH 0x40u /* the bound shaders read back differ from the track (recorded, flagged) */

typedef struct VPParticleTapTex   // 24 bytes: a PS texture's identity
{
	uint32_t width, height, format, mips;
	uint64_t hash;                // the model tap's content hash of its creation (0 = none known)
} VPParticleTapTex;

typedef struct VPParticleTapDraw   // 192 bytes, in execution order
{
	uint32_t order;               // place in the frame (0, 1, ...)
	uint32_t flags;               // VPPTAP_F_*
	uint8_t vs, ps;               // indices into kVPForkPrograms
	uint8_t material, pass;       // the pair's (45..49, 0..1)
	uint32_t recordFrame;         // the tap frame the draw was recorded in (a deferred list may run later)
	uint32_t indexCount, instanceCount, startIndex, startInstance;
	int32_t baseVertex;
	uint32_t ibFormat;            // DXGI_FORMAT of the index buffer (R16 or R32)
	uint32_t ibOffset;            // IASetIndexBuffer's offset
	uint32_t vbStride, vbOffset;  // slot 0
	uint32_t ibBytes, vbBytes, cbBytes;   // the bound buffers' ByteWidth (0 = none bound)
	uint32_t firstVertex, vertexCount;    // the copied vertex range, relative to baseVertex
	uint32_t idxOffset, idxSize;  // the index bytes in this image (offset from the image start; size 0 = none)
	uint32_t vtxOffset, vtxSize;  // the vertex bytes (vertex firstVertex + baseVertex first)
	uint32_t cbOffset, cbSize;    // VS cb1's bytes
	VPParticleTapTex tex[2];      // PS t0, t1 (at offset 96)
	uint32_t blendEnable, srcBlend, destBlend, blendOp, srcBlendAlpha, destBlendAlpha, blendOpAlpha;   // RT 0
	uint32_t pad0;
	int64_t qpc;                  // when the draw was recorded (offset 176)
	uint32_t texKey[2];           // version 2 (4788 a3): t0's and t1's session key (offset 184): see VPPTAP_KEY_* (version 1: 0)
} VPParticleTapDraw;

#ifdef __cplusplus
static_assert(sizeof(VPParticleTapFrame) == 128, "frame header");
static_assert(sizeof(VPParticleTapDraw) == 192, "draw record");
static_assert(offsetof(VPParticleTapDraw, tex) == 96 && offsetof(VPParticleTapDraw, qpc) == 176, "draw record layout");
static_assert(offsetof(VPParticleTapDraw, texKey) == 184, "draw record layout (version 2)");
static_assert(sizeof(VPParticleTapControl) == 160, "control block (versions 1 and 2)");
static_assert(offsetof(VPParticleTapFrame, fnv1a64) == 80, "frame header layout");
#endif

static inline uint64_t VPPTapFnv(const void* p, uint32_t n)
{
	const uint8_t* b = (const uint8_t*)p;
	uint64_t h = 0xcbf29ce484222325ull;
	for (uint32_t i = 0; i < n; ++i) { h ^= b[i]; h *= 0x100000001b3ull; }
	return h;
}
