// generate.cpp - RunGenerator: read the install, fit and render the six Tw Cen MT fonts at 2x (and 4x), write the package atomically.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_fonts.h"
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <chrono>
#include <exception>
#include <memory>
#include <thread>

namespace Vp64Fonts
{
namespace
{
const char* kPackageName = "VP64_HiDPI_Fonts";
const int kPoints[] = {14, 16, 18, 20, 22, 24};
const int kSourcePt = 24;
const double kGuardMedian = 30.0;  // a font whose median per-glyph rmse is worse than this is not the font the fit assumes

// An input or output problem: the exit code and one line naming it.
struct Fail
{
	int code;
	std::string msg;
	Fail(int c, const std::string& m) : code(c), msg(m) {}
};

double Now()
{
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
std::string Fmt(const char* f, double a)
{
	char b[64];
	snprintf(b, sizeof b, f, a);
	return b;
}
std::string Narrow(const std::wstring& w)
{
	if (w.empty()) return std::string();
	const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
	std::string s((size_t)(n > 0 ? n : 0), '\0');
	if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL);
	return s;
}
std::wstring WidenAscii(const std::string& s)
{
	return std::wstring(s.begin(), s.end());
}
std::string Lower(std::string s)
{
	for (size_t i = 0; i < s.size(); ++i)
		if (s[i] >= 'A' && s[i] <= 'Z') s[i] = (char)(s[i] - 'A' + 'a');
	return s;
}
bool EndsWith(const std::string& s, const std::string& t)
{
	return s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
}

// 0 = absent, 1 = there (any kind), -1 = cannot tell
int Probe(const std::wstring& p)
{
	if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return 1;
	const DWORD e = GetLastError();
	return (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) ? 0 : -1;
}
bool Readable(const std::wstring& p)
{
	HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE) return false;
	CloseHandle(h);
	return true;
}

// Deletes a folder this run made (never follows a link out of it).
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

// The five layers of a font, as the .ggxml names them.
enum Role { kPlain, kBase, kShadow, kStroke, kSoft, kRoles };
const char* kRoleName[kRoles] = {"plain", "Base", "Shadow", "Stroke", "Soft"};

struct Layer
{
	std::string src;                  // as in the .ggxml
	std::vector<uint8_t> header;      // the game file's first 128 bytes
	Image one;                        // the game's 1x texture
};
struct FontData
{
	int pt = 0;
	std::string name;  // TwCenMT<pt>
	Font font;
	Layer layer[kRoles];
};

bool Role_Of(const std::string& texName, Role& r)
{
	if (texName.empty()) return r = kPlain, true;
	const Role order[] = {kBase, kShadow, kStroke, kSoft};
	for (int i = 0; i < 4; ++i)
		if (EndsWith(texName, kRoleName[order[i]])) return r = order[i], true;
	return false;
}

bool SafeSrc(const std::string& s)
{
	if (s.size() < 5 || !EndsWith(Lower(s), ".dds") || s[0] == '.' || s[0] == ' ') return false;
	for (size_t i = 0; i < s.size(); ++i)
	{
		const unsigned char c = (unsigned char)s[i];
		if (c < 32 || c > 126 || strchr("\\/:*?\"<>|", c)) return false;
	}
	return true;
}

uint32_t U32(const std::vector<uint8_t>& d, size_t p)
{
	return (uint32_t)d[p] | ((uint32_t)d[p + 1] << 8) | ((uint32_t)d[p + 2] << 16) | ((uint32_t)d[p + 3] << 24);
}

bool HasInk(const Image& im)
{
	for (size_t i = 0; i < im.px.size(); ++i)
		if (im.px[i] != 0.0f) return true;
	return false;
}

// Reads, parses and checks one font against the pack (everything that does not need the fit).
void LoadFont(const std::wstring& ggxml, int pt, const Pack& pack, FontData& fd)
{
	fd.pt = pt;
	fd.name = "TwCenMT" + std::to_string(pt);
	const std::string nm = fd.name;
	if (!Readable(ggxml)) throw Fail(kExitMissing, nm + ".ggxml is missing or cannot be read");
	std::string err;
	if (!ParseGgxml(ggxml, fd.font, err)) throw Fail(kExitBadInput, nm + ".ggxml: " + err);
	const Font& f = fd.font;
	if (!(f.pt > 0)) throw Fail(kExitBadInput, nm + ".ggxml: no point size (toolonly/metainfo pt)");
	if (f.texW < 64 || f.texH < 64 || f.texW > 4096 || f.texH > 4096 || (f.texW & 1) || (f.texH & 1))
		throw Fail(kExitBadInput, nm + ".ggxml: texture size " + std::to_string(f.texW) + " x " + std::to_string(f.texH) + " is not usable");
	bool have[kRoles] = {false, false, false, false, false};
	if (f.textures.size() != (size_t)kRoles) throw Fail(kExitBadInput, nm + ".ggxml: it does not name the five textures (plain, Base, Shadow, Stroke, Soft)");
	for (size_t i = 0; i < f.textures.size(); ++i)
	{
		Role r;
		if (!Role_Of(f.textures[i].first, r) || have[r])
			throw Fail(kExitBadInput, nm + ".ggxml: the texture \"" + f.textures[i].first + "\" is not one of plain, Base, Shadow, Stroke, Soft");
		have[r] = true;
		fd.layer[r].src = f.textures[i].second;
		if (!SafeSrc(fd.layer[r].src)) throw Fail(kExitBadInput, nm + ".ggxml: the texture file name \"" + fd.layer[r].src + "\" is not a plain .dds name");
	}
	for (int r = 0; r < kRoles; ++r)
	{
		Layer& L = fd.layer[r];
		const std::string key = Lower(L.src);
		Pack::const_iterator it = pack.find(key);
		if (it == pack.end()) throw Fail(kExitMissing, nm + ": " + L.src + " is not in UITextures.fpk");
		const std::vector<uint8_t>& d = it->second;
		if (d.size() < 128 || memcmp(&d[0], "DDS ", 4) != 0 || U32(d, 80) != 2 || U32(d, 88) != 8)
			throw Fail(kExitBadInput, nm + ": " + L.src + " is not an 8 bit single-channel DDS");
		L.header.assign(d.begin(), d.begin() + 128);
		if (!LoadTexture(pack, key, L.one, err)) throw Fail(kExitBadInput, nm + ": " + err);
		if (L.one.w != f.texW || L.one.h != f.texH)
			throw Fail(kExitBadInput, nm + ": " + L.src + " is " + std::to_string(L.one.w) + " x " + std::to_string(L.one.h) +
			                              ", the .ggxml declares " + std::to_string(f.texW) + " x " + std::to_string(f.texH));
	}
	for (size_t i = 0; i < f.glyphs.size(); ++i)
	{
		const Glyph& g = f.glyphs[i];
		if (g.u < 0 || g.v < 0 || g.width < 0 || g.height < 0 || g.u + g.width > f.texW || g.v + g.height > f.texH)
			throw Fail(kExitBadInput, nm + ".ggxml: the glyph " + std::to_string(g.ch) + " lies outside the " + std::to_string(f.texW) + " x " +
			                              std::to_string(f.texH) + " texture");
	}
	int scorable = 0;
	for (size_t i = 0; i < f.glyphs.size(); ++i)
		if (f.glyphs[i].width >= 3 && f.glyphs[i].ch >= 33 && f.glyphs[i].ch < 127) ++scorable;
	if (!scorable) throw Fail(kExitBadInput, nm + ".ggxml: no glyph of width 3 or more among the characters 33 to 126 to fit");
	if (!HasInk(fd.layer[kBase].one)) throw Fail(kExitBadInput, nm + ": the Base texture is blank (no ink)");
}

// ---- output ----

struct Writer
{
	std::wstring root;  // <out>.partial
	int failAfter;
	int writes = 0;
	std::vector<std::pair<std::string, std::string> > records;  // relative path (backslashes), sha256

	void Dir(const std::wstring& rel)
	{
		if (!CreateDirectoryW((root + (rel.empty() ? L"" : L"\\" + rel)).c_str(), NULL))
			throw Fail(kExitOutput, "cannot create the output folder " + (rel.empty() ? std::string("<out>.partial") : Narrow(rel)));
	}
	// rel: path under root with backslashes; recorded in files.txt when record is true
	void File(const std::string& rel, const std::vector<uint8_t>& data, bool record = true)
	{
		const std::wstring path = root + L"\\" + WidenAscii(rel);
		if (failAfter >= 0 && writes == failAfter) throw Fail(kExitOutput, "cannot write " + rel + " (simulated output error)");
		++writes;
		HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
		if (h == INVALID_HANDLE_VALUE) throw Fail(kExitOutput, "cannot create " + rel);
		bool ok = true;
		size_t off = 0;
		while (ok && off < data.size())
		{
			const DWORD n = (DWORD)std::min<size_t>(data.size() - off, 1u << 24);
			DWORD got = 0;
			ok = WriteFile(h, &data[off], n, &got, NULL) && got == n;
			off += got;
		}
		ok = FlushFileBuffers(h) && ok;
		ok = CloseHandle(h) && ok;
		if (!ok) throw Fail(kExitOutput, "cannot write " + rel);
		if (record) records.push_back(std::make_pair(rel, Sha256Hex(data.empty() ? NULL : &data[0], data.size())));
	}
};

std::string CivPkgText(const char* prio, const char* skin, const char* set)
{
	std::string t;
	t += "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<Civ5Package>\n";
	t += "\t<GUID>{5f0c2a8e-3d1b-4e7a-9c64-2b8d0e1f7a35}</GUID>\n\t<Version>1</Version>\n";
	t += std::string("\t<Priority>") + prio + "</Priority>\n";
	t += "\t<PTags>\n\t\t<Tag>Version</Tag>\n\t</PTags>\n";
	t += "\t<Name>\n\t\t<Value language=\"en_US\">VP64 sharper interface text</Value>\n\t</Name>\n";
	t += "\t<Description>\n\t\t<Value language=\"en_US\">Tw Cen MT font textures at 2x, generated on this computer from the game's own glyphs by the VP64 installer.</Value>\n\t</Description>\n";
	t += std::string("\t<UISkin name=\"") + skin + "\" set=\"" + set + "\" platform=\"Common\">\n";
	t += "\t\t<Skin>\n\t\t\t<Directory>Fonts</Directory>\n\t\t</Skin>\n\t</UISkin>\n</Civ5Package>\n";
	std::string crlf;  // as the live-tested files of the spike (Python write_text on Windows): CRLF
	for (size_t i = 0; i < t.size(); ++i)
	{
		if (t[i] == '\n') crlf += '\r';
		crlf += t[i];
	}
	return crlf;
}

void Line(std::string& log, const std::string& s)
{
	log += s;
	log += '\n';
}

int Run(const GenArgs& a, std::string& log)
{
	const double t0 = Now();
	if (a.game.empty() || a.out.empty() || a.threads < 0 || (a.scale != 2 && a.scale != 4)) return kExitUsage;
	std::wstring out = a.out;
	while (out.size() > 1 && (out[out.size() - 1] == L'\\' || out[out.size() - 1] == L'/')) out.erase(out.size() - 1);
	const std::wstring partial = out + L".partial";
	if (Probe(out) != 0) throw Fail(kExitOutput, "the output folder already exists (or cannot be examined); it is not touched");
	if (Probe(partial) != 0) throw Fail(kExitOutput, "<out>.partial exists (left by an earlier run?); it is not touched");

	// 1. read
	const double tRead = Now();
	std::wstring game = a.game;
	while (game.size() > 1 && (game[game.size() - 1] == L'\\' || game[game.size() - 1] == L'/')) game.erase(game.size() - 1);
	const std::wstring fpk = game + L"\\Resource\\DX9\\UITextures.fpk";
	if (!Readable(fpk)) throw Fail(kExitMissing, "UITextures.fpk is missing or cannot be read");
	Pack pack;
	std::string err;
	if (!ReadFpk(fpk, pack, err)) throw Fail(kExitBadInput, "UITextures.fpk: " + err);
	std::vector<FontData> fonts(sizeof kPoints / sizeof kPoints[0]);
	for (size_t i = 0; i < fonts.size(); ++i)
		LoadFont(game + L"\\Assets\\UI\\Fonts\\Tw Cent MT\\TwCenMT" + std::to_wstring(kPoints[i]) + L".ggxml", kPoints[i], pack, fonts[i]);
	// no two textures may share an output file
	std::vector<std::string> names;
	for (size_t i = 0; i < fonts.size(); ++i)
		for (int r = 0; r < kRoles; ++r) names.push_back(Lower(fonts[i].layer[r].src));
	std::vector<std::string> sorted = names;
	std::sort(sorted.begin(), sorted.end());
	if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end()) throw Fail(kExitBadInput, "two textures of the six fonts share one file name");
	pack.clear();  // the layers hold what is needed
	const double tReadEnd = Now();
	int sourceIdx = -1;
	for (size_t i = 0; i < fonts.size(); ++i)
		if (fonts[i].pt == kSourcePt) sourceIdx = (int)i;
	const int threads = a.threads > 0 ? a.threads : (int)std::max(1u, std::thread::hardware_concurrency());
	Line(log, "read the pack and six .ggxml in " + Fmt("%.1f", tReadEnd - tRead) + " s; " + std::to_string(threads) + " thread(s)" +
	              (a.scale == 4 ? "; levels 4x 2x 1x" : ""));

	// 2. the output folder (made before the long part, so an unwritable place is found at once)
	Writer w;
	w.root = partial;
	w.failAfter = a.failAfterWrites;
	bool made = false;
	try
	{
		w.Dir(L"");
		made = true;
		w.Dir(WidenAscii(kPackageName));
		w.Dir(WidenAscii(std::string(kPackageName) + "\\Fonts"));

		// 3. fit and render, font by font
		const double tSrc = Now();
		std::shared_ptr<const SourceMasks> masks = std::make_shared<const SourceMasks>(fonts[(size_t)sourceIdx].font, fonts[(size_t)sourceIdx].layer[kBase].one);
		Line(log, "outlines of the " + std::to_string(kSourcePt) + " pt glyphs in " + Fmt("%.1f", Now() - tSrc) + " s");
		// where each glyph's ink sits across its advance by design: the six fonts' 1x places per point, averaged (Task 28)
		std::vector<const Font*> allFonts;
		std::vector<const Image*> allBases;
		for (size_t i = 0; i < fonts.size(); ++i) allFonts.push_back(&fonts[i].font), allBases.push_back(&fonts[i].layer[kBase].one);
		const std::map<int, double> design = DesignOffsets(allFonts, allBases);
		for (size_t i = 0; i < fonts.size(); ++i)
		{
			FontData& fd = fonts[i];
			const Image& base1 = fd.layer[kBase].one;
			const double tf = Now();
			const Outline outline(masks, fd.font, true);
			FitResult fit = FitFont(outline, fd.font, base1, a.threads);
			if (!(fit.medianRmse <= kGuardMedian))
				throw Fail(kExitBadInput, fd.name + ": the fit is worse than the limit: median rmse " + Fmt("%.1f", fit.medianRmse) + " per glyph (limit " +
				                              Fmt("%.0f", kGuardMedian) + "); the glyphs are not the shapes this program expects");
			// the fit copies the 1x bitmap's whole-pixel place; the 2x glyph goes to the design place instead
			const Placement placed = PlaceByDesign(outline, fd.font, design, fit, a.threads);
			const double tFit = Now() - tf;
			const double te = Now();
			const Effects e = FitEffects(base1, fd.layer[kStroke].one, fd.layer[kShadow].one, fd.layer[kSoft].one);
			const double tEff = Now() - te;
			if (e.shadowOp == 0 && e.softSigma == 0 && e.softGain == 0 && e.strokeR == 0)
				throw Fail(kExitBadInput, fd.name + ": the effect layers cannot be fitted to the Base layer");
			const double tr = Now();
			const Image base2 = RenderBase2x(outline, fd.font, fit);
			Image layers2[kRoles];
			layers2[kPlain] = base2;
			layers2[kBase] = base2;
			layers2[kShadow] = Shadow(base2, 2.0, e.shadowOp);
			layers2[kSoft] = Soft(base2, e.softSigma * 2.0, e.softGain);
			layers2[kStroke] = Stroke(base2, e.strokeR * 2.0);
			const double tRen = Now() - tr;
			// --scale 4: a 4x level on top, from the same fit and effect parameters (scaled by 4: shadow offset 4 px, sigma and r * 4)
			const double t4 = Now();
			Image layers4[kRoles];
			if (a.scale == 4)
			{
				const Image base4 = RenderBase(outline, fd.font, fit, 4);
				layers4[kPlain] = base4;
				layers4[kBase] = base4;
				layers4[kShadow] = Shadow(base4, 4.0, e.shadowOp);
				layers4[kSoft] = Soft(base4, e.softSigma * 4.0, e.softGain);
				layers4[kStroke] = StrokeTiled(base4, e.strokeR * 4.0, a.threads);
			}
			const double tRen4 = Now() - t4;
			for (int r = 0; r < kRoles; ++r)
			{
				std::vector<const Image*> levels;
				if (a.scale == 4) levels.push_back(&layers4[r]);
				levels.push_back(&layers2[r]);
				levels.push_back(&fd.layer[r].one);
				w.File(std::string(kPackageName) + "\\Fonts\\" + fd.layer[r].src, WriteA8Levels(fd.layer[r].header, levels));
			}
			Line(log, fd.name + ": scale " + Fmt("%.2f", fit.sx) + " x " + Fmt("%.2f", fit.sy) + ", fit median " + Fmt("%.2f", fit.medianRmse) + " p90 " +
			              Fmt("%.2f", fit.p90Rmse) + "; placed by design " + std::to_string(placed.moved) + " glyphs (largest move " +
			              Fmt("%.2f", placed.largest) + " px, " + std::to_string(placed.clamped) + " held at the edge); shadowOp " + Fmt("%.2f", e.shadowOp) + " softSigma " + Fmt("%.2f", e.softSigma) + " softGain " +
			              Fmt("%.2f", e.softGain) + " strokeR " + Fmt("%.2f", e.strokeR) + "; fit " + Fmt("%.1f", tFit) + " s, effects " +
			              Fmt("%.1f", tEff) + " s, render " + Fmt("%.1f", tRen) + " s" + (a.scale == 4 ? ", render 4x " + Fmt("%.1f", tRen4) + " s" : ""));
		}

		// 4. the package files and files.txt
		const char* prio[3] = {"050", "150", "250"};
		const char* skin[3] = {"BaseGame", "Expansion1Primary", "Expansion2Primary"};
		const char* set[3] = {"BaseGame", "Expansion1", "Expansion2"};
		for (int i = 0; i < 3; ++i)
		{
			const std::string t = CivPkgText(prio[i], skin[i], set[i]);
			w.File(std::string(kPackageName) + "\\" + kPackageName + "_" + std::to_string(i) + ".Civ5Pkg", std::vector<uint8_t>(t.begin(), t.end()));
		}
		std::sort(w.records.begin(), w.records.end());
		std::string ft;
		for (size_t i = 0; i < w.records.size(); ++i) ft += w.records[i].first + "\t" + w.records[i].second + "\n";
		w.File("files.txt", std::vector<uint8_t>(ft.begin(), ft.end()), false);

		// 5. all of it or nothing
		// (an antivirus scan of the files just written can hold them for a moment: RenameWithRetry's default tries and
		// wait, VP64's one rename retry in common/include/vp64_rename_retry.h, the installer's too)
		DWORD renameErr = 0;
		if (!RenameWithRetry(partial, out, log, renameErr))
			throw Fail(kExitOutput, "cannot rename <out>.partial to the output folder (error " + std::to_string(renameErr) + ")");
	}
	catch (...)
	{
		if (made) RemoveTree(partial);
		throw;
	}
	Line(log, "wrote " + std::to_string(w.records.size()) + " files and files.txt; total " + Fmt("%.1f", Now() - t0) + " s");
	return kExitOk;
}
}  // namespace

static int RunGeneratorCore(const GenArgs& a, std::string& log)
{
	log.clear();
	try
	{
		return Run(a, log);
	}
	catch (const Fail& f)
	{
		Line(log, "error: " + f.msg);
		return f.code;
	}
	catch (const std::bad_alloc&)
	{
		Line(log, "error: out of memory");
		return kExitBadInput;
	}
	catch (const std::exception& e)
	{
		Line(log, std::string("error: ") + e.what());
		return kExitBadInput;
	}
}

bool RenameWithRetry(const std::wstring& from, const std::wstring& to, std::string& log, unsigned long& lastErr, int tries,
                     int waitMs)
{
	for (int i = 0;; ++i)
	{
		if (MoveFileExW(from.c_str(), to.c_str(), 0)) return true;
		lastErr = GetLastError();
		if (i >= tries) return false;
		char msg[512] = {};
		FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, lastErr, 0, msg, sizeof msg, nullptr);
		std::string text = msg;
		while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) text.pop_back();
		Line(log, "cannot rename yet (error " + std::to_string(lastErr) + ": " + text + "), retry " + std::to_string(i + 1) + " of " +
		              std::to_string(tries) + " in " + std::to_string(waitMs) + " ms");
		Sleep((DWORD)waitMs);
	}
}

int RunGenerator(const GenArgs& a, std::string& log)
{
	const int rc = RunGeneratorCore(a, log);
	if (!a.logFile.empty())
	{
		// best effort: the exit code and the output are already settled
		FILE* f = _wfopen(a.logFile.c_str(), L"wb");
		if (f)
		{
			fwrite(log.data(), 1, log.size(), f);
			fclose(f);
		}
	}
	return rc;
}

bool ParseCommandLine(int argc, wchar_t** argv, GenArgs& a, std::string& err)
{
	bool game = false, out = false, thr = false, lg = false, sc = false;
	GenArgs r;
	for (int i = 1; i < argc; ++i)
	{
		const std::wstring k = argv[i];
		const bool known = k == L"--game" || k == L"--out" || k == L"--threads" || k == L"--log" || k == L"--scale";
		if (!known)
		{
			err = "unknown argument: " + Narrow(k);
			return false;
		}
		if (i + 1 >= argc)
		{
			err = Narrow(k) + " needs a value";
			return false;
		}
		const std::wstring v = argv[++i];
		if (k == L"--threads")
		{
			if (thr) return err = "--threads given twice", false;
			thr = true;
			if (v.empty() || v.size() > 4) return err = "--threads needs a whole number from 0 to 9999", false;
			int n = 0;
			for (size_t c = 0; c < v.size(); ++c)
			{
				if (v[c] < L'0' || v[c] > L'9') return err = "--threads needs a whole number from 0 to 9999", false;
				n = n * 10 + (v[c] - L'0');
			}
			r.threads = n;
		}
		else if (k == L"--scale")
		{
			if (sc) return err = "--scale given twice", false;
			sc = true;
			if (v != L"2" && v != L"4") return err = "--scale needs 2 or 4", false;
			r.scale = v == L"4" ? 4 : 2;
		}
		else if (k == L"--log")
		{
			if (lg) return err = "--log given twice", false;
			lg = true;
			if (v.empty()) return err = "--log needs a file name", false;
			r.logFile = v;
		}
		else
		{
			bool& seen = k == L"--game" ? game : out;
			if (seen) return err = Narrow(k) + " given twice", false;
			seen = true;
			if (v.empty()) return err = Narrow(k) + " needs a folder name", false;
			(k == L"--game" ? r.game : r.out) = v;
		}
	}
	if (!game || !out)
	{
		err = "both --game and --out are required";
		return false;
	}
	a = r;
	return true;
}
}  // namespace Vp64Fonts
