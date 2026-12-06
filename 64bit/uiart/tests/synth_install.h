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
	std::wstring root;
};
// Creates root (and parents): Assets/ with an IconTextureAtlases XML, Resource/DX9/UITextures.fpk holding a plain texture, a tiled
// atlas with its index and a second plain one.
SynthInstall MakeSynthInstall(const std::wstring& root);
