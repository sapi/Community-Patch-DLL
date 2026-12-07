// store.cpp - StoreWriter: one .uia file per image written as it is made (codec 1 when smaller and checked, else codec 0), and
// each size's sorted index.bin at the end.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vp64_uiart.h"
#include "../../shell/composite/ui_art_format.h"
#include "../../shell/composite/ui_art_codec.h"
#include <string.h>
#include <algorithm>

namespace Vp64UiArt
{
namespace
{
// Cabinet.dll from System32, loaded once per process (thread-safe static initialisation); null on Windows 7
const UiArtCodec::Api* SystemCodec()
{
	static UiArtCodec::Api a;
	static const bool ok = UiArtCodec::LoadSystem(&a);
	return ok ? &a : NULL;
}
}  // namespace

StoreWriter::StoreWriter(OutputWriter& w, const std::vector<int>& sizes, int codec, const UiArtCodec::Api* api)
    : w_(w), sizes_(sizes), recs_(sizes.size()), stats_(sizes.size()), api_(NULL), checkFailures_(0)
{
	for (size_t i = 0; i < sizes.size(); ++i)
		if (!UiArtFmt::IsSize(sizes[i])) throw std::invalid_argument("StoreWriter: not a size");
	if (codec != 0 && codec != 1) throw std::invalid_argument("StoreWriter: not a codec");
	if (codec == 1)
	{
		api_ = api ? api : SystemCodec();
		if (!UiArtCodec::CanEncode(api_))
		{
			api_ = NULL;
			notes_.push_back("codec 1 unavailable (Cabinet.dll or its compression functions missing): every file written as codec 0");
		}
	}
}

void StoreWriter::Add(int pct, const UiArtFmt::IndexRecord& r, const std::vector<uint8_t>& bytes)
{
	const size_t k = (size_t)(std::find(sizes_.begin(), sizes_.end(), pct) - sizes_.begin());
	if (k == sizes_.size()) throw std::invalid_argument("StoreWriter: a size not being written");
	// the original is 32-bit or BC1/BC2/BC3 art (the stored image is always 32-bit); the file holds the output's whole chain when the
	// original has mips, whatever its format
	if (!UiArtFmt::IsArtFormat(r.format) || r.mips < 1 || r.mips > UiArtFmt::ChainLevels(r.w, r.h))
		throw std::invalid_argument("StoreWriter: a record this writer cannot store");
	const uint32_t levels = r.mips > 1 ? UiArtFmt::ChainLevels(r.outW, r.outH) : 1;
	uint64_t want = 0;
	for (uint32_t l = 0; l < levels; ++l) want += UiArtFmt::LevelBytes(r.outW, r.outH, l);
	if (r.outW != UiArtFmt::OutSize(r.w, pct) || r.outH != UiArtFmt::OutSize(r.h, pct) || (uint64_t)bytes.size() != want)
		throw std::invalid_argument("StoreWriter: the record and the bytes do not agree");
	UiArtFmt::FileHeader fh;
	memset(&fh, 0, sizeof fh);
	memcpy(fh.magic, UiArtFmt::kFileMagic, 8);
	fh.version = UiArtFmt::kVersion;
	fh.outW = r.outW;
	fh.outH = r.outH;
	fh.format = 27;
	fh.levels = (uint16_t)levels;
	char name[48];
	UiArtFmt::FileName(name, r.hash, r.w, r.h);
	// codec 1 when it is smaller and the reader's decode gives bytes back (outside the lock: the threads compress in parallel)
	std::vector<uint8_t> stream;
	const UiArtCodec::EncodeResult er =
	    api_ ? UiArtCodec::Encode(api_, bytes.data(), bytes.size(), r.outW, r.outH, levels, &stream) : UiArtCodec::ENC_NO_CODEC;
	const bool c1 = er == UiArtCodec::ENC_CODEC1;
	const std::vector<uint8_t>& body = c1 ? stream : bytes;
	fh.codec = c1 ? 1 : 0;
	fh.storedBytes = (uint32_t)(c1 ? body.size() - UiArtFmt::kStreamCheckBytes : body.size());   // codec 1: the stream, not its check
	std::vector<uint8_t> file(sizeof fh + body.size());
	memcpy(&file[0], &fh, sizeof fh);
	if (!body.empty()) memcpy(&file[sizeof fh], &body[0], body.size());
	std::lock_guard<std::mutex> lock(m_);
	w_.File("ui-art/" + std::to_string(pct) + "/" + name, file);
	recs_[k].push_back(r);
	Stats& st = stats_[k];
	++(c1 ? st.codec1 : st.codec0);
	st.stored += body.size();
	st.raw += bytes.size();
	if (er == UiArtCodec::ENC_CHECK_FAILED)
	{
		++checkFailures_;
		notes_.push_back("store check failed: " + std::to_string(pct) + "/" + name + ": the codec-1 body did not decode to the same bytes; written as codec 0");
	}
}

void StoreWriter::Finish()
{
	std::lock_guard<std::mutex> lock(m_);
	for (size_t k = 0; k < sizes_.size(); ++k)
	{
		std::vector<UiArtFmt::IndexRecord>& v = recs_[k];
		std::sort(v.begin(), v.end(), UiArtFmt::Less);
		for (size_t i = 1; i < v.size(); ++i)
			if (!UiArtFmt::Less(v[i - 1], v[i])) throw std::logic_error("StoreWriter: a key was added twice");
		UiArtFmt::IndexHeader h;
		memset(&h, 0, sizeof h);
		memcpy(h.magic, UiArtFmt::kIndexMagic, 8);
		h.version = UiArtFmt::kVersion;
		h.pct = (uint32_t)sizes_[k];
		h.count = (uint32_t)v.size();
		std::vector<uint8_t> b(sizeof h + v.size() * sizeof(UiArtFmt::IndexRecord));
		memcpy(&b[0], &h, sizeof h);
		if (!v.empty()) memcpy(&b[sizeof h], &v[0], v.size() * sizeof(UiArtFmt::IndexRecord));
		w_.File("ui-art/" + std::to_string(sizes_[k]) + "/index.bin", b);
	}
}

size_t StoreWriter::Count(int pct) const
{
	std::lock_guard<std::mutex> lock(m_);
	for (size_t k = 0; k < sizes_.size(); ++k)
		if (sizes_[k] == pct) return recs_[k].size();
	return 0;
}
}  // namespace Vp64UiArt

namespace Vp64UiArt
{
StoreWriter::Stats StoreWriter::StatsOf(int pct) const
{
	std::lock_guard<std::mutex> lock(m_);
	for (size_t k = 0; k < sizes_.size(); ++k)
		if (sizes_[k] == pct) return stats_[k];
	return Stats();
}
size_t StoreWriter::CheckFailures() const
{
	std::lock_guard<std::mutex> lock(m_);
	return checkFailures_;
}
std::vector<std::string> StoreWriter::Notes() const
{
	std::lock_guard<std::mutex> lock(m_);
	return notes_;
}
}  // namespace Vp64UiArt
