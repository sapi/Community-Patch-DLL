// CvTextBound.h: a bound on the length of notification texts that reach the user interface.
//
// The game's user interface copies a label's text into a block from its string allocator, whose largest block holds
// 16,384 bytes; a text of 16,384 bytes or more gets no block and the game ends at once. A notification's message is
// shown in such a label (the notification log), and some messages grow without limit: CvPlayer::addInstantYieldText
// appends one line per yield event of a turn, and one "Gifting a Unit to a City-State" message reached 50,600 bytes.
//
// BoundNotificationText cuts a text longer than iMaxBytes (default 16,000) bytes at its last [NEWLINE] that leaves room
// for one marker line, and adds the marker line "[NEWLINE]... (N more lines not shown)". A text without such a
// [NEWLINE] is cut at a UTF-8 character boundary, before any [TAG] the cut would split. The result is never longer than
// iMaxBytes bytes; a text of iMaxBytes bytes or less is left as it is.
#pragma once
#ifndef CV_TEXT_BOUND_H
#define CV_TEXT_BOUND_H

#include <string>

// Below the user interface's 16,384-byte limit, with room for a caller that adds a few words around the text.
static const unsigned int kMaxNotificationTextBytes = 16000;

// Cuts strText to at most iMaxBytes bytes (see above). Returns true when it changed the text.
inline bool BoundNotificationText(std::string& strText, unsigned int iMaxBytes = kMaxNotificationTextBytes)
{
	typedef std::string::size_type Size;
	if (strText.size() <= iMaxBytes)
		return false;

	const char* const szNewline = "[NEWLINE]";
	const Size iNewlineLen = 9;
	const Size iMarkerRoom = 64; // the marker line takes at most 46 bytes
	const bool bMarker = iMaxBytes > iMarkerRoom;
	const Size iLimit = bMarker ? iMaxBytes - iMarkerRoom : iMaxBytes; // at most this many bytes of the text are kept

	// The last [NEWLINE] that starts at or before the limit, if it keeps at least half of it.
	Size iCut = strText.rfind(szNewline, iLimit);
	if (iCut == std::string::npos || iCut == 0 || iCut < iLimit / 2)
	{
		iCut = iLimit;
		// Not inside a UTF-8 character: the first byte left out is no continuation byte (10xxxxxx).
		for (int iStep = 0; iStep < 3 && iCut > 0 && (static_cast<unsigned char>(strText[iCut]) & 0xC0) == 0x80; ++iStep)
			--iCut;
		// Not inside a [TAG]: a '[' among the last kept bytes with no ']' after it is left out too.
		if (iCut > 0)
		{
			const Size iOpen = strText.rfind('[', iCut - 1);
			if (iOpen != std::string::npos && iCut - iOpen <= iMarkerRoom)
			{
				const Size iClose = strText.rfind(']', iCut - 1);
				if (iClose == std::string::npos || iClose < iOpen)
					iCut = iOpen;
			}
		}
	}

	// The lines left out: one per [NEWLINE] after the cut, and the rest of the cut line when the cut is inside a line.
	unsigned int iLines = (strText.compare(iCut, iNewlineLen, szNewline) == 0) ? 0 : 1;
	for (Size iAt = strText.find(szNewline, iCut); iAt != std::string::npos; iAt = strText.find(szNewline, iAt + iNewlineLen))
		++iLines;

	strText.erase(iCut);
	if (bMarker)
	{
		char szDigits[16];
		int iDigits = 0;
		do
		{
			szDigits[iDigits++] = static_cast<char>('0' + iLines % 10);
			iLines /= 10;
		} while (iLines > 0);
		strText += "[NEWLINE]... (";
		while (iDigits > 0)
			strText += szDigits[--iDigits];
		strText += " more lines not shown)";
	}
	return true;
}

#endif // CV_TEXT_BOUND_H
