// synth_install.cpp - see synth_install.h.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "synth_install.h"
#include <windows.h>
#include <stdio.h>

namespace
{
void P32(Bytes& b, uint32_t v)
{
	for (int i = 0; i < 4; ++i) b.push_back((uint8_t)(v >> (8 * i)));
}
void Set32(Bytes& b, size_t p, uint32_t v)
{
	for (int i = 0; i < 4; ++i) b[p + (size_t)i] = (uint8_t)(v >> (8 * i));
}
}  // namespace

Bytes MakeDds(int w, int h, int bpp, const std::string& tag, const Bytes& data)
{
	Bytes b(128, 0);
	b[0] = 'D', b[1] = 'D', b[2] = 'S', b[3] = ' ';
	Set32(b, 4, 124);
	Set32(b, 8, 0x100F);
	Set32(b, 12, (uint32_t)h);
	Set32(b, 16, (uint32_t)w);
	Set32(b, 20, (uint32_t)(w * bpp / 8));
	Set32(b, 28, 1);
	Set32(b, 76, 32);
	Set32(b, 88, (uint32_t)bpp);
	if (bpp == 32)
	{
		Set32(b, 80, 0x41);
		Set32(b, 92, 0x00FF0000);
		Set32(b, 96, 0x0000FF00);
		Set32(b, 100, 0x000000FF);
		Set32(b, 104, 0xFF000000);
	}
	else
	{
		Set32(b, 80, 0x20000);  // luminance
		Set32(b, 92, bpp == 8 ? 0xFF : 0xFFFF);
	}
	Set32(b, 108, 0x1000);
	for (size_t i = 0; i < tag.size() && i < 5; ++i) b[0x74 + i] = (uint8_t)tag[i];
	b.insert(b.end(), data.begin(), data.end());
	return b;
}

Bytes MakeDxt5(int w, int h)
{
	Bytes b = MakeDds(w, h, 32, "", Bytes(16 * (size_t)((w + 3) / 4) * (size_t)((h + 3) / 4), 0));
	Set32(b, 80, 0x4);
	b[84] = 'D', b[85] = 'X', b[86] = 'T', b[87] = '5';
	Set32(b, 88, 0);
	for (int o = 92; o < 108; o += 4) Set32(b, (size_t)o, 0);
	return b;
}

bool MakeDirs(const std::wstring& dir)
{
	if (dir.empty()) return false;
	if (GetFileAttributesW(dir.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
	const size_t cut = dir.find_last_of(L"\\/");
	if (cut != std::wstring::npos && cut > 2 && !MakeDirs(dir.substr(0, cut))) return false;
	return CreateDirectoryW(dir.c_str(), NULL) != 0 || GetLastError() == ERROR_ALREADY_EXISTS;
}

void RemoveTree(const std::wstring& dir)
{
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
	if (h != INVALID_HANDLE_VALUE)
	{
		do
		{
			const std::wstring n = fd.cFileName;
			if (n == L"." || n == L"..") continue;
			const std::wstring p = dir + L"\\" + n;
			SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
			if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
				RemoveTree(p);
			else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
				RemoveDirectoryW(p.c_str());
			else
				DeleteFileW(p.c_str());
		} while (FindNextFileW(h, &fd));
		FindClose(h);
	}
	RemoveDirectoryW(dir.c_str());
}

bool WriteFileBytes(const std::wstring& path, const Bytes& b)
{
	FILE* f = _wfopen(path.c_str(), L"wb");
	if (!f) return false;
	const bool ok = b.empty() || fwrite(&b[0], 1, b.size(), f) == b.size();
	return fclose(f) == 0 && ok;
}

// The game's FPK_ layout, written here independently of the readers.
bool WriteSynthPack(const std::wstring& path, const std::vector<std::pair<std::string, Bytes> >& es)
{
	Bytes b;
	P32(b, 6);
	b.push_back('F'), b.push_back('P'), b.push_back('K'), b.push_back('_');
	b.push_back(0), b.push_back(0);
	P32(b, (uint32_t)es.size());
	size_t indexLen = 0;
	for (size_t i = 0; i < es.size(); ++i) indexLen += 4 + es[i].first.size() + ((4 - (es[i].first.size() & 3)) & 3) + 16;
	size_t off = 14 + indexLen;
	for (size_t i = 0; i < es.size(); ++i)
	{
		P32(b, (uint32_t)es[i].first.size());
		b.insert(b.end(), es[i].first.begin(), es[i].first.end());
		for (size_t k = es[i].first.size(); k & 3; ++k) b.push_back(0);
		P32(b, 0);
		P32(b, 0);
		P32(b, (uint32_t)es[i].second.size());
		P32(b, (uint32_t)off);
		off += es[i].second.size();
	}
	for (size_t i = 0; i < es.size(); ++i) b.insert(b.end(), es[i].second.begin(), es[i].second.end());
	return WriteFileBytes(path, b);
}

SynthInstall MakeSynthInstall(const std::wstring& root)
{
	SynthInstall si;
	si.root = root;
	const std::wstring xmlDir = root + L"\\Assets\\Gameplay\\XML\\GameInfo", dx9 = root + L"\\Resource\\DX9";
	if (!MakeDirs(xmlDir) || !MakeDirs(dx9)) return si.err = "cannot make the install folders", si;
	const std::string xml =
	    "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<GameData>\n<IconTextureAtlases>\n"
	    "<Row><Atlas>SYNTH_ATLAS</Atlas><IconSize>4</IconSize><Filename>synthatlas.dds</Filename>"
	    "<IconsPerRow>2</IconsPerRow><IconsPerColumn>1</IconsPerColumn></Row>\n</IconTextureAtlases>\n</GameData>\n";
	if (!WriteFileBytes(xmlDir + L"\\IconTextureAtlases.xml", Bytes(xml.begin(), xml.end()))) return si.err = "cannot write the XML", si;
	// a 3x2 plain texture
	Bytes plain;
	for (int i = 0; i < 24; ++i) plain.push_back((uint8_t)(i * 11 + 3));
	// a 4x4 logical image from 2x2 tiles of 2 px in a 4x2 atlas: atlas 4 px wide (2 tiles per row), 2 rows of tiles
	Bytes atlas;
	for (int i = 0; i < 4 * 4 * 4; ++i) atlas.push_back((uint8_t)(i * 5 + 1));
	Bytes index;
	for (int i = 0; i < 4; ++i) index.push_back((uint8_t)(3 - i)), index.push_back(0);
	std::vector<std::pair<std::string, Bytes> > pack;
	pack.push_back(std::make_pair(std::string("synthplain.dds"), MakeDds(3, 2, 32, "", plain)));
	pack.push_back(std::make_pair(std::string("synthatlas.dds"), MakeDds(4, 4, 32, "BC002", atlas)));
	pack.push_back(std::make_pair(std::string("synthatlas-index.dds"), MakeDds(2, 2, 16, "", index)));
	if (!WriteSynthPack(dx9 + L"\\UITextures.fpk", pack)) return si.err = "cannot write UITextures.fpk", si;
	si.ok = true;
	return si;
}
