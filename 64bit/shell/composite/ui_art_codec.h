// ui_art_codec.h - codec 1 of the UI art store (Task 22): the filter of ui_art_format.h, then XPRESS_HUFF from Cabinet.dll.
// SPDX-License-Identifier: GPL-3.0-or-later
// Header-only, C++14, shared by the x64 generator (uiart/src/store.cpp, its tests) and the x86 compositor (ui_art.cpp,
// shell/tests/ui_art_test.cpp): one copy of the encode, the decode and the checks, with no build list to change on either side.
//
// - Cabinet.dll (the Windows Compression API, Windows 8 and later) is loaded at run time from System32 only (LoadSystem:
//   LoadLibraryExW with LOAD_LIBRARY_SEARCH_SYSTEM32, then GetProcAddress), never linked. Nothing here keeps state: the caller
//   holds the Api it loaded (or a test's own, to simulate Cabinet missing or broken), and every call makes and closes its own
//   compressor or decompressor handle, so any thread may call at any time; or (Task 24) the caller passes a decompressor handle
//   of its own (OpenDecompressor), used by one thread at a time.
// - A codec-1 body is Compress(FilterLevels(raw levels)) in buffer mode; storedBytes is the stream's size. Decoding checks that
//   the stream decompresses to exactly ChainBytes of the header's levels, so a short, long or corrupt stream is a clean failure.
// - After the stream: UiArtFmt::StreamCheck of it (4 bytes), checked before anything is decompressed: XPRESS_HUFF itself would
//   decode most flipped bytes to the right length with wrong pixels.
#pragma once
#include <windows.h>
#include <string.h>
#include <vector>
#include "ui_art_format.h"

#ifndef LOAD_LIBRARY_SEARCH_SYSTEM32
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
#endif

namespace UiArtCodec
{
	const DWORD kXpressHuff = 4;   // COMPRESS_ALGORITHM_XPRESS_HUFF

	// compressapi.h's six functions (declared here: the header needs _WIN32_WINNT 0x0602, and both sides build for Windows 7)
	typedef BOOL (WINAPI* CreateFn)(DWORD algorithm, void* allocationRoutines, void** handle);
	typedef BOOL (WINAPI* CodeFn)(void* handle, const void* in, SIZE_T inBytes, void* out, SIZE_T outBytes, SIZE_T* outData);
	typedef BOOL (WINAPI* CloseFn)(void* handle);
	struct Api
	{
		CreateFn createCompressor; CodeFn compress; CloseFn closeCompressor;
		CreateFn createDecompressor; CodeFn decompress; CloseFn closeDecompressor;
	};
	typedef bool (*Loader)(Api* out);

	// Cabinet.dll from System32 (the module is never freed: a process-lifetime load). False, with *out cleared, when the DLL or any
	// of the six functions is missing (Windows 7).
	inline bool LoadSystem(Api* out)
	{
		memset(out, 0, sizeof *out);
		HMODULE m = LoadLibraryExW(L"cabinet.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
		if (!m) return false;
		Api a;
		a.createCompressor = (CreateFn)(void*)GetProcAddress(m, "CreateCompressor");
		a.compress = (CodeFn)(void*)GetProcAddress(m, "Compress");
		a.closeCompressor = (CloseFn)(void*)GetProcAddress(m, "CloseCompressor");
		a.createDecompressor = (CreateFn)(void*)GetProcAddress(m, "CreateDecompressor");
		a.decompress = (CodeFn)(void*)GetProcAddress(m, "Decompress");
		a.closeDecompressor = (CloseFn)(void*)GetProcAddress(m, "CloseDecompressor");
		if (!a.createCompressor || !a.compress || !a.closeCompressor || !a.createDecompressor || !a.decompress || !a.closeDecompressor) return false;
		*out = a;
		return true;
	}
	inline bool CanDecode(const Api* a) { return a && a->createDecompressor && a->decompress && a->closeDecompressor; }
	inline bool CanEncode(const Api* a) { return CanDecode(a) && a->createCompressor && a->compress && a->closeCompressor; }

	// XPRESS_HUFF in buffer mode: the stream's size, or 0 when it would not fit in outCap bytes (not smaller) or anything failed
	inline size_t Compress(const Api& a, const uint8_t* in, size_t n, uint8_t* out, size_t outCap)
	{
		void* h = nullptr;
		if (!a.createCompressor(kXpressHuff, nullptr, &h) || !h) return 0;
		SIZE_T got = 0;
		const BOOL ok = a.compress(h, in, n, out, outCap, &got);
		a.closeCompressor(h);
		return ok && got && got <= outCap ? (size_t)got : 0;
	}
	// exactly outN bytes from the stream, or false (a corrupt stream, one that decodes to more or fewer bytes, no decompressor).
	// With handle (Task 24: a decompressor the caller made with OpenDecompressor and keeps for many calls on one thread at a time),
	// no handle is made or closed here; the caller closes it after a failure, so a broken stream never leaves state behind.
	inline bool Decompress(const Api& a, const uint8_t* in, size_t n, uint8_t* out, size_t outN, void* handle = nullptr)
	{
		void* h = handle;
		if (!n || (!h && (!a.createDecompressor(kXpressHuff, nullptr, &h) || !h))) return false;
		SIZE_T got = 0;
		const BOOL ok = a.decompress(h, in, n, out, outN, &got);
		if (!handle) a.closeDecompressor(h);
		return ok && got == outN;
	}
	// a decompressor for Decompress / DecodeBody's handle, or null; close it with a.closeDecompressor
	inline void* OpenDecompressor(const Api& a)
	{
		void* h = nullptr;
		return a.createDecompressor(kXpressHuff, nullptr, &h) ? h : nullptr;
	}

	// The raw levels of a file's body. f: a header UiArtFmt::ParseFileHeader accepted for this body (body: the n bytes after the
	// header); out: ChainBytes(f.outW, f.outH, f.levels) bytes. Codec 1 checks the stream, decompresses it into scratch (the same
	// size; unused for codec 0), then unfilters into out. For codec 1, out may be body itself (the stream is not read again once
	// it is decompressed); scratch must not overlap either. False, with *err set, on any failure; codec 1 without a decoder gives
	// exactly "file: codec 1 unavailable". handle: as Decompress's (null: one made for this call).
	inline bool DecodeBody(const Api* a, const UiArtFmt::FileHeader& f, const uint8_t* body, size_t n, uint8_t* out, uint8_t* scratch, const char** err,
	                       void* handle = nullptr)
	{
		const uint64_t raw = UiArtFmt::ChainBytes(f.outW, f.outH, f.levels);
		if (raw > (uint64_t)(SIZE_T)-1) return UiArtFmt::Fail(err, "file: stored size mismatch");
		if (f.codec == 0)
		{
			if ((uint64_t)n != raw || (uint64_t)f.storedBytes != raw) return UiArtFmt::Fail(err, "file: stored size mismatch");
			if (n) memcpy(out, body, n);
			return true;
		}
		if (f.codec != 1) return UiArtFmt::Fail(err, "file: unsupported codec");
		if (!f.storedBytes || (uint64_t)n != (uint64_t)f.storedBytes + UiArtFmt::kStreamCheckBytes) return UiArtFmt::Fail(err, "file: stored size mismatch");
		uint32_t check;
		memcpy(&check, body + f.storedBytes, 4);
		if (check != UiArtFmt::StreamCheck(body, f.storedBytes)) return UiArtFmt::Fail(err, "file: stream check mismatch");
		if (!CanDecode(a)) return UiArtFmt::Fail(err, "file: codec 1 unavailable");
		if (!scratch || !Decompress(*a, body, f.storedBytes, scratch, (size_t)raw, handle)) return UiArtFmt::Fail(err, "file: corrupt stream");
		UiArtFmt::UnfilterLevels(scratch, out, f.outW, f.outH, f.levels);
		return true;
	}

	enum EncodeResult { ENC_CODEC1, ENC_NOT_SMALLER, ENC_NO_CODEC, ENC_CHECK_FAILED };
	// The codec-1 body of raw (the w x h chain's first `levels` levels, ChainBytes of them) into *body: the stream, then its
	// StreamCheck (the header's storedBytes is body->size() - kStreamCheckBytes). It is decoded again in memory and compared with
	// raw before it is offered (ENC_CODEC1). Otherwise the caller writes codec 0: ENC_NOT_SMALLER (the body would not be smaller
	// than raw), ENC_NO_CODEC (no compressor), ENC_CHECK_FAILED (the decode did not give raw back). std::bad_alloc passes through.
	inline EncodeResult Encode(const Api* a, const uint8_t* raw, size_t n, uint32_t w, uint32_t h, uint32_t levels, std::vector<uint8_t>* body)
	{
		const size_t kc = UiArtFmt::kStreamCheckBytes;
		body->clear();
		if (!CanEncode(a)) return ENC_NO_CODEC;
		if ((uint64_t)n != UiArtFmt::ChainBytes(w, h, levels) || n <= kc + 1 || n > 0xffffffffu) return ENC_NOT_SMALLER;
		std::vector<uint8_t> filtered(n), back(n);
		UiArtFmt::FilterLevels(raw, filtered.data(), w, h, levels);
		body->resize(n - 1);   // a body of n bytes or more is not smaller: the stream gets n - 1 - kc at most
		const size_t got = Compress(*a, filtered.data(), n, body->data(), n - 1 - kc);
		if (!got) { body->clear(); return ENC_NOT_SMALLER; }
		const uint32_t check = UiArtFmt::StreamCheck(body->data(), got);
		memcpy(body->data() + got, &check, kc);
		body->resize(got + kc);
		// the check: the reader's own decode, into back (filtered is the scratch now)
		UiArtFmt::FileHeader f;
		memset(&f, 0, sizeof f);
		f.outW = w; f.outH = h; f.codec = 1; f.levels = (uint16_t)levels; f.storedBytes = (uint32_t)got;
		if (!DecodeBody(a, f, body->data(), body->size(), back.data(), filtered.data(), nullptr) || memcmp(back.data(), raw, n) != 0)
		{
			body->clear();
			return ENC_CHECK_FAILED;
		}
		return ENC_CODEC1;
	}
}
