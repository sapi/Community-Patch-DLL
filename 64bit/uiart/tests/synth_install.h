// synth_install.h - synthetic DDS files and a synthetic Civilization V install for the tests of vp64uiart. Nothing is derived from the game.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <string>
#include <utility>
#include <vector>

typedef std::vector<uint8_t> Bytes;

// A 128-byte-header DDS, uncompressed. bpp 32: A8R8G8B8 (data is B,G,R,A per pixel); bpp 16 / 8: a single channel. tag: "" or five
// characters such as "BC002" written at 0x74. Level 0 only.
Bytes MakeDds(int w, int h, int bpp, const std::string& tag, const Bytes& data);
// A DXT5 header (FourCC) with a block of zero data.
Bytes MakeDxt5(int w, int h);
// A FourCC header (cc: four characters such as "DXT1") with a block of zero data.
Bytes MakeFourCC(int w, int h, const char* cc);
// An uncompressed DDS with the given pixel format flags and channel masks (R, G, B, A); data is w * h * bpp / 8 zero bytes.
Bytes MakeDdsMasks(int w, int h, int bpp, uint32_t flags, uint32_t r, uint32_t g, uint32_t b, uint32_t a);
// Creates a folder and its parents; true when it exists afterwards.
bool MakeDirs(const std::wstring& dir);
// Deletes a folder and everything in it (links are not followed).
void RemoveTree(const std::wstring& dir);
bool WriteFileBytes(const std::wstring& path, const Bytes& b);
bool WriteSynthPack(const std::wstring& path, const std::vector<std::pair<std::string, Bytes> >& entries);

struct SynthInstall
{
	bool ok = false;
	std::string err;
	std::wstring root;  // the install: <base>\<leaf>
	std::wstring mods;  // the --mods folder: root + L" mods"
};
// Creates root (and parents) and a mods folder beside it:
//   Assets/Gameplay/XML/GameInfo/IconTextureAtlases.xml  SYNTH_ATLAS at 64 px (synthatlas64.dds, 2 x 1) and 128 px (synthatlas128.dds,
//                                                        2 x 1); icon font SynthIcons
//   Assets/UI/FrontEnd/Foo.xml   names fe_only.dds, shared_fe.dds, synthatlas64.dds
//   Assets/UI/InGame/Bar.lua     names shared_fe.dds, Plain_A.DDS
//   Assets/UI/Fonts/SynthIcons/  SynthIcons.ggxml (3 glyphs: 8x8 at x 0, 8, 16) and SynthIcons.dds (24 x 8)
//   Assets/Art/sqlonly.dds       named by nothing (an atlas only the database knows: SQL_ONLY_ATLAS, 4 px, 2 x 2)
//   Resource/DX9/UITextures.fpk  plain_a (3x2), plain_b (4x4), tagged16 (+ 16-bit index), tagged8 (+ 8-bit index), fe_only,
//                                shared_fe, loading_x, dom_test, dxt1 (DXT1), a8 (A8), onepx (1x1), r5g6b5 (R5G6B5),
//                                synthatlas64 (128x64), synthatlas128 (256x128): SynthAtlasDds, the same art at two sizes
//   Assets/DLC/Expansion2/Expansion2.Civ5Pkg naming Resource/DX9/Expansion2UITextures.fpk (xp2tex.dds) and OtherTextures.fpk
//                                (unlisted.dds: no UI pack, named by nothing)
//   <mods>/Synth Mod/Art/modtex.dds, <mods>/Synth Mod/Fonts/SynthFont14.ggxml + SynthFont14.dds (a glyph font),
//                                <mods>/Synth Mod/UI/SynthMod.lua naming modtex.dds and SynthFont14.dds (a mod's file is a
//                                candidate only when something names it)
SynthInstall MakeSynthInstall(const std::wstring& root);
// A plain 32-bit texture of w x h whose bytes are seeded by seed (different seeds give different bytes).
Bytes PlainDds(int w, int h, int seed);
// The SYNTH_ATLAS files: iconSize 128 is a smooth 256 x 128 image (two cells of different art), iconSize 64 its 2 x 2 box mean (128 x 64,
// rounded): the same art at two sizes, as the game's real larger copies are. Any other iconSize gives an empty vector.
Bytes SynthAtlasDds(int iconSize);
