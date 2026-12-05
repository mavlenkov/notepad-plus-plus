#pragma once
// Minimal compatibility surface for Lexilla's upstream LexUser.cxx on Linux.
// The lexer uses the Windows CRT-only _itoa spelling; no Win32 API is needed.
#include <cstdio>
inline char *_itoa(int value, char *buffer, int radix)
{
	if (radix == 10)
		std::sprintf(buffer, "%d", value);
	else if (radix == 16)
		std::sprintf(buffer, "%x", value);
	else
	{
		char *out = buffer;
		unsigned v = static_cast<unsigned>(value);
		do { *out++ = char('0' + v % radix); v /= radix; } while (v);
		*out = 0;
		for (char *end = out - 1; buffer < end; ++buffer, --end) { char c = *buffer; *buffer = *end; *end = c; }
	}
	return buffer;
}
