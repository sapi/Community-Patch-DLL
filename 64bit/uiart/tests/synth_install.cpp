// synth_install.cpp - see synth_install.h.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "synth_install.h"
#include <math.h>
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

Bytes MakeFourCC(int w, int h, const char* cc)
{
	Bytes b = MakeDds(w, h, 32, "", Bytes(16 * (size_t)((w + 3) / 4) * (size_t)((h + 3) / 4), 0));
	Set32(b, 80, 0x4);
	for (int i = 0; i < 4; ++i) b[84 + (size_t)i] = (uint8_t)cc[i];
	Set32(b, 88, 0);
	for (int o = 92; o < 108; o += 4) Set32(b, (size_t)o, 0);
	return b;
}

Bytes MakeDxt5(int w, int h)
{
	return MakeFourCC(w, h, "DXT5");
}

Bytes MakeDdsMasks(int w, int h, int bpp, uint32_t flags, uint32_t r, uint32_t g, uint32_t b, uint32_t a)
{
	Bytes d = MakeDds(w, h, bpp, "", Bytes((size_t)w * h * (size_t)bpp / 8, 0));
	Set32(d, 80, flags);
	Set32(d, 92, r);
	Set32(d, 96, g);
	Set32(d, 100, b);
	Set32(d, 104, a);
	return d;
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

Bytes PlainDds(int w, int h, int seed)
{
	Bytes px((size_t)w * h * 4);
	for (size_t i = 0; i < px.size(); ++i) px[i] = (uint8_t)(i * 11 + 3 + (size_t)seed * 29);
	return MakeDds(w, h, 32, "", px);
}

Bytes SynthAtlasDds(int iconSize)
{
	if (iconSize != 64 && iconSize != 128) return Bytes();
	const int W = 256, H = 128;
	std::vector<double> big((size_t)W * H * 4);
	for (int y = 0; y < H; ++y)
		for (int x = 0; x < W; ++x)
		{
			const double k = x < 128 ? 0.0 : 1.7;  // the two cells differ
			double* p = &big[((size_t)y * W + x) * 4];
			p[0] = 128 + 90 * sin(x * 0.05 + k), p[1] = 128 + 90 * cos(y * 0.045 + k), p[2] = 128 + 60 * sin((x + y) * 0.03);
			p[3] = 200 + 50 * sin(x * 0.02 + y * 0.03 + k);
		}
	const int f = iconSize == 128 ? 1 : 2, w = W / f, h = H / f;
	Bytes px((size_t)w * h * 4);
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x)
			for (int c = 0; c < 4; ++c)
			{
				double s = 0;
				for (int j = 0; j < f; ++j)
					for (int i = 0; i < f; ++i) s += big[((size_t)(y * f + j) * W + (x * f + i)) * 4 + c];
				px[((size_t)y * w + x) * 4 + c] = (uint8_t)floor(s / (f * f) + 0.5);
			}
	return MakeDds(w, h, 32, "", px);
}

namespace
{
bool WriteText(const std::wstring& path, const std::string& s)
{
	return WriteFileBytes(path, Bytes(s.begin(), s.end()));
}
// A BC002 atlas of 2 x 2 tiles of 2 px (4 x 4) and its 2 x 2 index (16- or 8-bit).
void TaggedPair(std::vector<std::pair<std::string, Bytes> >& pack, const std::string& base, int indexBits)
{
	Bytes atlas;
	for (int i = 0; i < 4 * 4 * 4; ++i) atlas.push_back((uint8_t)(i * 5 + 1));
	Bytes index;
	for (int i = 0; i < 4; ++i)
	{
		index.push_back((uint8_t)(3 - i));
		if (indexBits == 16) index.push_back(0);
	}
	pack.push_back(std::make_pair(base + ".dds", MakeDds(4, 4, 32, "BC002", atlas)));
	pack.push_back(std::make_pair(base + "-index.dds", MakeDds(2, 2, indexBits, "", index)));
}
}  // namespace

SynthInstall MakeSynthInstall(const std::wstring& root)
{
	SynthInstall si;
	si.root = root;
	si.mods = root + L" mods";
	const std::wstring xmlDir = root + L"\\Assets\\Gameplay\\XML\\GameInfo", dx9 = root + L"\\Resource\\DX9";
	const std::wstring fe = root + L"\\Assets\\UI\\FrontEnd", ingame = root + L"\\Assets\\UI\\InGame";
	const std::wstring icons = root + L"\\Assets\\UI\\Fonts\\SynthIcons", art = root + L"\\Assets\\Art";
	const std::wstring xp2 = root + L"\\Assets\\DLC\\Expansion2", mod = si.mods + L"\\Synth Mod";
	const std::wstring dirs[] = {xmlDir, dx9, fe, ingame, icons, art, xp2, mod + L"\\Art", mod + L"\\Fonts", mod + L"\\UI"};
	for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; ++i)
		if (!MakeDirs(dirs[i])) return si.err = "cannot make the install folders", si;
	const std::string xml =
	    "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<GameData>\n\t<IconTextureAtlases>\n"
	    "\t\t<!-- <Row><Atlas>COMMENTED</Atlas><IconSize>8</IconSize><Filename>commented.dds</Filename></Row> -->\n"
	    "\t\t<Row>\n\t\t\t<Atlas>SYNTH_ATLAS</Atlas>\n\t\t\t<IconSize>64</IconSize>\n\t\t\t<Filename>synthatlas64.dds</Filename>\n"
	    "\t\t\t<IconsPerRow>2</IconsPerRow>\n\t\t\t<IconsPerColumn>1</IconsPerColumn>\n\t\t</Row>\n"
	    "\t\t<Row>\n\t\t\t<Atlas>SYNTH_ATLAS</Atlas>\n\t\t\t<IconSize>128</IconSize>\n\t\t\t<Filename>synthatlas128.dds</Filename>\n"
	    "\t\t\t<IconsPerRow>2</IconsPerRow>\n\t\t\t<IconsPerColumn>1</IconsPerColumn>\n\t\t</Row>\n"
	    "\t</IconTextureAtlases>\n\t<IconFontTextures>\n\t\t<Row>\n\t\t\t<IconFontTexture>ICON_FONT_TEXTURE_SYNTH</IconFontTexture>\n"
	    "\t\t\t<IconFontTextureFile>SynthIcons</IconFontTextureFile>\n\t\t</Row>\n\t</IconFontTextures>\n</GameData>\n";
	if (!WriteText(xmlDir + L"\\IconTextureAtlases.xml", xml)) return si.err = "cannot write the XML", si;
	if (!WriteText(fe + L"\\Foo.xml", "<Context><Image Texture=\"fe_only.dds\"/><Image Texture=\"shared_fe.dds\"/>"
	                                  "<Image Texture=\"synthatlas64.dds\"/></Context>\n") ||
	    !WriteText(ingame + L"\\Bar.lua", "local t = \"Assets/UI/Art/shared_fe.dds\"\nControls.X:SetTexture('Plain_A.DDS')\n"))
		return si.err = "cannot write the interface files", si;
	const std::string iconsGg =
	    "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<glyphgen>\n  <textures width=\"24\" height=\"8\">\n"
	    "    <texture name=\"\" src=\"SynthIcons.dds\" />\n  </textures>\n  <glyphs count=\"3\">\n"
	    "    <glyph ch=\"1\" u=\"0\" v=\"0\" width=\"8\" height=\"8\" a=\"0\" b=\"8\" c=\"0\" originx=\"0\" originy=\"8\" />\n"
	    "    <glyph ch=\"2\" u=\"8\" v=\"0\" width=\"8\" height=\"8\" a=\"0\" b=\"8\" c=\"0\" originx=\"0\" originy=\"8\" />\n"
	    "    <glyph ch=\"3\" u=\"16\" v=\"0\" width=\"8\" height=\"8\" a=\"0\" b=\"8\" c=\"0\" originx=\"0\" originy=\"8\" />\n"
	    "  </glyphs>\n</glyphgen>\n";
	if (!WriteText(icons + L"\\SynthIcons.ggxml", iconsGg) || !WriteFileBytes(icons + L"\\SynthIcons.dds", PlainDds(24, 8, 7)) ||
	    !WriteFileBytes(art + L"\\sqlonly.dds", PlainDds(8, 8, 8)))
		return si.err = "cannot write the loose textures", si;

	std::vector<std::pair<std::string, Bytes> > pack;
	pack.push_back(std::make_pair(std::string("plain_a.dds"), PlainDds(3, 2, 1)));
	pack.push_back(std::make_pair(std::string("plain_b.dds"), PlainDds(4, 4, 2)));
	TaggedPair(pack, "tagged16", 16);
	TaggedPair(pack, "tagged8", 8);
	pack.push_back(std::make_pair(std::string("fe_only.dds"), PlainDds(4, 2, 3)));
	pack.push_back(std::make_pair(std::string("shared_fe.dds"), PlainDds(2, 4, 4)));
	pack.push_back(std::make_pair(std::string("loading_x.dds"), PlainDds(4, 4, 5)));
	pack.push_back(std::make_pair(std::string("dom_test.dds"), PlainDds(4, 4, 6)));
	Bytes dxt1 = MakeFourCC(8, 8, "DXT1");  // varied blocks (not all zero) so that the DXT1 art is made, not "no gain"
	for (size_t i = 128; i < dxt1.size(); ++i) dxt1[i] = (uint8_t)(i * 37 + 11);
	pack.push_back(std::make_pair(std::string("dxt1.dds"), dxt1));
	pack.push_back(std::make_pair(std::string("a8.dds"), MakeDdsMasks(4, 4, 8, 0x2, 0, 0, 0, 0xFF)));
	pack.push_back(std::make_pair(std::string("onepx.dds"), PlainDds(1, 1, 9)));
	pack.push_back(std::make_pair(std::string("r5g6b5.dds"), MakeDdsMasks(4, 4, 16, 0x40, 0xF800, 0x07E0, 0x001F, 0)));
	pack.push_back(std::make_pair(std::string("synthatlas64.dds"), SynthAtlasDds(64)));
	pack.push_back(std::make_pair(std::string("synthatlas128.dds"), SynthAtlasDds(128)));
	if (!WriteSynthPack(dx9 + L"\\UITextures.fpk", pack)) return si.err = "cannot write UITextures.fpk", si;
	std::vector<std::pair<std::string, Bytes> > xp2pack(1, std::make_pair(std::string("xp2tex.dds"), PlainDds(4, 4, 12)));
	std::vector<std::pair<std::string, Bytes> > other(1, std::make_pair(std::string("unlisted.dds"), PlainDds(4, 4, 13)));
	if (!WriteSynthPack(dx9 + L"\\Expansion2UITextures.fpk", xp2pack) || !WriteSynthPack(dx9 + L"\\OtherTextures.fpk", other) ||
	    !WriteText(xp2 + L"\\Expansion2.Civ5Pkg", "<?xml version=\"1.0\"?>\n<Civ5Package><Priority>200</Priority><Paks>"
	                                             "<File>Expansion2UITextures.fpk</File><File>OtherTextures.fpk</File></Paks></Civ5Package>\n"))
		return si.err = "cannot write the expansion package", si;

	const std::string fontGg =
	    "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<glyphgen>\n  <textures width=\"8\" height=\"8\">\n"
	    "    <texture name=\"\" src=\"SynthFont14.dds\" />\n  </textures>\n  <glyphs count=\"1\">\n"
	    "    <glyph ch=\"65\" u=\"0\" v=\"0\" width=\"8\" height=\"8\" a=\"0\" b=\"8\" c=\"0\" originx=\"0\" originy=\"8\" />\n"
	    "  </glyphs>\n</glyphgen>\n";
	if (!WriteFileBytes(mod + L"\\Art\\modtex.dds", PlainDds(4, 4, 14)) || !WriteText(mod + L"\\Fonts\\SynthFont14.ggxml", fontGg) ||
	    !WriteFileBytes(mod + L"\\Fonts\\SynthFont14.dds", PlainDds(8, 8, 15)) ||
	    !WriteText(mod + L"\\UI\\SynthMod.lua", "Controls.A:SetTexture(\"modtex.dds\")\nlocal f = \"SynthFont14.dds\"\n"))
		return si.err = "cannot write the mod", si;
	si.ok = true;
	return si;
}
