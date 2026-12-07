// package.cpp - the package of untagged 1x copies of tagged atlases (spec 5.4): VP64_HiDPI_Art/ with one .Civ5Pkg and Art/<name>.
// Tagged atlases are uploaded by the game as tiles and rebuilt by a shader, so their logical image is never one texture; the copy is that
// image, untagged, in a DLC-like package that outranks the base packs, so the game uploads a plain image whose hash the stores key on.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_uiart.h"
#include "c5r/gamefs/gamefiles.h"
#include <string.h>
#include <mutex>
#include <set>
#include <stdexcept>

namespace Vp64UiArt
{
namespace
{
using c5r::gamefs::GameFiles;

const char* const kFolder = "VP64_HiDPI_Art";
const char* const kPkgFile = "VP64_HiDPI_Art/VP64_HiDPI_Art_0.Civ5Pkg";

// The text of the one package, as the fonts generator writes its packages (the same fields; CivPkgText there is private to its generator
// and fixed to its own GUID, name and folder), with CRLF line ends.
std::string PackageText()
{
	std::string t;
	t += "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<Civ5Package>\n";
	t += "\t<GUID>{3b7e9d21-6a4f-4c88-b1d5-0e92f4a6c713}</GUID>\n\t<Version>1</Version>\n";
	t += "\t<Priority>250</Priority>\n";
	t += "\t<PTags>\n\t\t<Tag>Version</Tag>\n\t</PTags>\n";
	t += "\t<Name>\n\t\t<Value language=\"en_US\">VP64 sharper interface art</Value>\n\t</Name>\n";
	t += "\t<Description>\n\t\t<Value language=\"en_US\">Untagged copies of the game's interface atlases, made on this computer by the VP64 installer.</Value>\n\t</Description>\n";
	t += "\t<UISkin name=\"Expansion2Primary\" set=\"Expansion2\" platform=\"Common\">\n";  // VP needs Brave New World
	t += "\t\t<Skin>\n\t\t\t<Directory>Art</Directory>\n\t\t</Skin>\n\t</UISkin>\n</Civ5Package>\n";
	std::string crlf;
	for (size_t i = 0; i < t.size(); ++i)
	{
		if (t[i] == '\n') crlf += '\r';
		crlf += t[i];
	}
	return crlf;
}

std::string Lower(std::string s)
{
	for (size_t i = 0; i < s.size(); ++i)
	{
		if (s[i] >= 'A' && s[i] <= 'Z') s[i] = (char)(s[i] - 'A' + 'a');
		if (s[i] == '\\') s[i] = '/';
	}
	return s;
}

// A name the output writer takes as a file name: printable ASCII, none of the characters Windows treats specially, no path.
bool UsableName(const std::string& n)
{
	if (n.empty() || n.size() > 100 || n[n.size() - 1] == ' ' || n[n.size() - 1] == '.') return false;
	for (size_t i = 0; i < n.size(); ++i)
		if ((unsigned char)n[i] < 32 || (unsigned char)n[i] > 126 || strchr(":*?\"<>|/\\", n[i])) return false;
	return true;
}

std::string CopyRel(const std::string& name)
{
	return std::string(kFolder) + "/Art/" + name;
}
}  // namespace

void WritePackage(OutputWriter& w, const GameFiles& fs, const std::vector<Candidate>& tagged, std::vector<Exclusion>& notCopied)
{
	std::mutex lock;
	std::set<std::string> done;
	size_t copies = 0;
	for (size_t i = 0; i < tagged.size(); ++i)
	{
		const Candidate& c = tagged[i];
		const std::vector<GameFiles::Candidate> cs = fs.candidates(c.name);
		// the copy is of the file the game opens today, and only when that is in a pack (a loose file already is a plain texture to the game)
		if (cs.empty() || !cs[0].fromPak || cs[0].origin != c.origin || !UsableName(c.name) || done.count(c.name))
		{
			notCopied.push_back(Exclusion{c.name, c.origin, "not in the package", TexInfo()});
			continue;
		}
		Rgba img;
		std::string err;
		if (!LoadCandidate(fs, lock, c.name, 0, img, err))
		{
			notCopied.push_back(Exclusion{c.name, c.origin, "not loadable (" + err + ")", TexInfo()});
			continue;
		}
		w.File(CopyRel(c.name), WriteUntaggedA8R8G8B8(img));
		done.insert(c.name);
		++copies;
	}
	if (!copies) return;
	const std::string t = PackageText();
	w.File(kPkgFile, std::vector<uint8_t>(t.begin(), t.end()));
}

void CheckPackage(OutputWriter& w, const GameFiles& before, const std::wstring& game, const std::vector<std::wstring>& modRoots,
                  const std::vector<Candidate>& copied, std::vector<Exclusion>& notCopied)
{
	std::vector<std::string> removed;  // names whose copy goes again
	std::vector<Exclusion> drops;
	{
		GameFiles after;
		std::string err;
		if (!OpenDiscovery(after, game, modRoots, err, std::vector<std::wstring>(1, w.PartialDir() + L"\\" + std::wstring(kFolder, kFolder + strlen(kFolder)))))
			throw std::runtime_error("the package cannot be checked: the install cannot be opened with it (" + err + ")");
		for (size_t i = 0; i < copied.size(); ++i)
		{
			const Candidate& c = copied[i];
			const std::vector<GameFiles::Candidate> was = before.candidates(c.name), now = after.candidates(c.name);
			std::string reason;
			if (!was.empty() && !was[0].fromPak)
				reason = "loose file wins";  // it is a plain texture already, and a copy of the pack's must not take its place
			else if (now.empty() || now[0].fromPak || Lower(now[0].origin).find("/" + Lower(CopyRel(c.name))) == std::string::npos)
				reason = "package would not win";
			if (reason.empty()) continue;
			drops.push_back(Exclusion{c.name, c.origin, reason, TexInfo()});
			removed.push_back(c.name);
		}
	}  // the file system is closed before files are deleted
	for (size_t i = 0; i < removed.size(); ++i) w.Remove(CopyRel(removed[i]));
	notCopied.insert(notCopied.end(), drops.begin(), drops.end());
	if (removed.size() >= copied.size()) w.Remove(kPkgFile);  // no copy left (copied: every copy WritePackage made)
}
}  // namespace Vp64UiArt
