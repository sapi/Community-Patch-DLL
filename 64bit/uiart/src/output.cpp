// output.cpp - OutputWriter: the output folder is built as <out>.partial and renamed at the end, so <out> holds all of it or nothing.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_uiart.h"
#include "vp64_fonts.h"
#include <windows.h>
#include <string.h>
#include <algorithm>

namespace Vp64UiArt
{
namespace
{
std::string Narrow(const std::wstring& w)
{
	if (w.empty()) return std::string();
	const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
	std::string s((size_t)(n > 0 ? n : 0), '\0');
	if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL);
	return s;
}

// 0 = absent, 1 = there (any kind), -1 = cannot tell
int Probe(const std::wstring& p)
{
	if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return 1;
	const DWORD e = GetLastError();
	return (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) ? 0 : -1;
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

// A relative path of plain components: no empty, ".", ".." or drive/stream parts and no characters Windows treats specially.
bool SafeRel(const std::string& rel)
{
	if (rel.empty() || rel.size() > 200) return false;
	size_t start = 0;
	for (size_t i = 0; i <= rel.size(); ++i)
	{
		if (i < rel.size() && rel[i] != '/' && rel[i] != '\\')
		{
			const unsigned char c = (unsigned char)rel[i];
			if (c < 32 || c > 126 || strchr(":*?\"<>|", c)) return false;
			continue;
		}
		const std::string part = rel.substr(start, i - start);
		if (part.empty() || part == "." || part == ".." || part[part.size() - 1] == ' ' || part[part.size() - 1] == '.') return false;
		start = i + 1;
	}
	return true;
}
}  // namespace

struct OutputWriter::Impl
{
	std::wstring out, partial;
	int failAfter = -1;
	int writes = 0;
	bool made = false, committed = false;
	std::vector<std::pair<std::string, std::string> > records;  // rel ('/'), sha256

	void MakeDir(const std::wstring& dir)
	{
		if (Probe(dir) == 1) return;
		if (!CreateDirectoryW(dir.c_str(), NULL)) throw OutputError("cannot create the folder " + Narrow(dir));
	}
	// writes one file under partial (rel with '/' separators), making the folders on the way
	void Write(const std::string& rel, const std::vector<uint8_t>& data)
	{
		if (failAfter >= 0 && writes == failAfter) throw OutputError("cannot write " + rel + " (simulated output error)");
		++writes;
		std::wstring path = partial;
		size_t start = 0;
		for (;;)
		{
			const size_t slash = rel.find_first_of("/\\", start);
			const std::string part = rel.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
			path += L"\\" + std::wstring(part.begin(), part.end());  // SafeRel: printable ASCII only
			if (slash == std::string::npos) break;
			MakeDir(path);
			start = slash + 1;
		}
		HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
		if (h == INVALID_HANDLE_VALUE) throw OutputError("cannot create " + rel);
		bool ok = true;
		size_t off = 0;
		while (ok && off < data.size())
		{
			const DWORD n = (DWORD)std::min<size_t>(data.size() - off, (size_t)1 << 24);
			DWORD got = 0;
			ok = WriteFile(h, &data[off], n, &got, NULL) && got == n;
			off += got;
		}
		ok = FlushFileBuffers(h) && ok;
		ok = CloseHandle(h) && ok;
		if (!ok) throw OutputError("cannot write " + rel);
	}
};

OutputWriter::OutputWriter(const std::wstring& out, int failAfterWrites) : p_(new Impl)
{
	try
	{
		std::wstring o = out;
		while (o.size() > 1 && (o[o.size() - 1] == L'\\' || o[o.size() - 1] == L'/')) o.erase(o.size() - 1);
		p_->out = o;
		p_->partial = o + L".partial";
		p_->failAfter = failAfterWrites;
		if (Probe(o) != 0) throw OutputError("the output folder already exists (or cannot be examined); it is not touched");
		if (Probe(p_->partial) != 0) throw OutputError("<out>.partial exists (left by an earlier run?); it is not touched");
		if (!CreateDirectoryW(p_->partial.c_str(), NULL)) throw OutputError("cannot create <out>.partial");
		p_->made = true;
	}
	catch (...)
	{
		delete p_;
		throw;
	}
}

OutputWriter::~OutputWriter()
{
	if (p_->made && !p_->committed) RemoveTree(p_->partial);
	delete p_;
}

void OutputWriter::File(const std::string& rel, const std::vector<uint8_t>& bytes, bool listed)
{
	if (!SafeRel(rel)) throw OutputError("not a usable output path: " + rel);
	p_->Write(rel, bytes);
	if (listed)
	{
		std::string norm = rel;
		std::replace(norm.begin(), norm.end(), '\\', '/');
		p_->records.push_back(std::make_pair(norm, Vp64Fonts::Sha256Hex(bytes.empty() ? NULL : &bytes[0], bytes.size())));
	}
}

size_t OutputWriter::ListedCount() const
{
	return p_->records.size();
}

std::wstring OutputWriter::PartialDir() const
{
	return p_->partial;
}

void OutputWriter::Remove(const std::string& rel)
{
	if (!SafeRel(rel)) throw OutputError("not a usable output path: " + rel);
	std::string norm = rel;
	std::replace(norm.begin(), norm.end(), '\\', '/');
	std::wstring path = p_->partial + L"\\" + std::wstring(norm.begin(), norm.end());  // SafeRel: printable ASCII only
	std::replace(path.begin() + (std::ptrdiff_t)p_->partial.size(), path.end(), L'/', L'\\');
	SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
	if (!DeleteFileW(path.c_str()) && Probe(path) != 0) throw OutputError("cannot remove " + rel);
	for (size_t i = 0; i < p_->records.size(); ++i)
		if (p_->records[i].first == norm)
		{
			p_->records.erase(p_->records.begin() + (std::ptrdiff_t)i);
			break;
		}
	// the folders left empty, up to (not including) the partial folder
	for (size_t cut = path.find_last_of(L'\\'); cut != std::wstring::npos && cut > p_->partial.size(); cut = path.find_last_of(L'\\', cut - 1))
	{
		path.resize(cut);
		if (!RemoveDirectoryW(path.c_str())) break;
	}
}

void OutputWriter::Commit()
{
	std::sort(p_->records.begin(), p_->records.end());
	std::string ft;
	for (size_t i = 0; i < p_->records.size(); ++i) ft += p_->records[i].first + "\t" + p_->records[i].second + "\n";
	p_->Write("files.txt", std::vector<uint8_t>(ft.begin(), ft.end()));
	if (!MoveFileExW(p_->partial.c_str(), p_->out.c_str(), 0)) throw OutputError("cannot rename <out>.partial to the output folder");
	p_->committed = true;
}
}  // namespace Vp64UiArt
