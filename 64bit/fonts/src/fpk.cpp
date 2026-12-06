// fpk.cpp - reads the game's FPK_ pack files. SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_fonts.h"
#include <windows.h>
#include <stdio.h>
#include <ctype.h>

namespace Vp64Fonts
{
namespace
{
uint32_t U32(const std::vector<uint8_t>& d, size_t p)
{
	return (uint32_t)d[p] | ((uint32_t)d[p + 1] << 8) | ((uint32_t)d[p + 2] << 16) | ((uint32_t)d[p + 3] << 24);
}
}  // namespace

bool ReadFpk(const std::wstring& path, Pack& out, std::string& err)
{
	out.clear();
	FILE* f = _wfopen(path.c_str(), L"rb");
	if (!f)
	{
		err = "cannot open the pack file";
		return false;
	}
	std::vector<uint8_t> d;
	uint8_t buf[65536];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0) d.insert(d.end(), buf, buf + n);
	const bool readErr = ferror(f) != 0;
	fclose(f);
	if (readErr)
	{
		err = "cannot read the pack file";
		return false;
	}
	if (d.size() < 14 || d[4] != 'F' || d[5] != 'P' || d[6] != 'K' || d[7] != '_')
	{
		err = "bad magic: not an FPK_ pack";
		return false;
	}
	const uint32_t count = U32(d, 10);
	size_t p = 14;
	struct Ref
	{
		std::string name;
		uint32_t size, off;
	};
	std::vector<Ref> refs;
	for (uint32_t i = 0; i < count; ++i)
	{
		if (p + 4 > d.size())
		{
			err = "truncated index: entry name length";
			return false;
		}
		const uint32_t nl = U32(d, p);
		p += 4;
		const uint64_t padded = (uint64_t)nl + ((4 - (nl & 3)) & 3);
		if (padded + 16 > d.size() - p)
		{
			err = "truncated index: entry name or fields";
			return false;
		}
		std::string name((const char*)&d[p], nl);
		p += (size_t)padded;
		Ref r;
		r.name = name;
		r.size = U32(d, p + 8);
		r.off = U32(d, p + 12);
		p += 16;
		refs.push_back(r);
	}
	// The whole index is read before any entry is checked, so a cut-off index is reported as that.
	Pack tmp;
	for (size_t i = 0; i < refs.size(); ++i)
	{
		std::string name = refs[i].name;
		if ((uint64_t)refs[i].off + refs[i].size > d.size())
		{
			err = "entry '" + name + "' lies beyond the end of the file";
			return false;
		}
		for (size_t k = 0; k < name.size(); ++k) name[k] = (char)tolower((unsigned char)name[k]);
		tmp[name].assign(d.begin() + refs[i].off, d.begin() + refs[i].off + refs[i].size);
	}
	out.swap(tmp);
	return true;
}
}  // namespace Vp64Fonts
