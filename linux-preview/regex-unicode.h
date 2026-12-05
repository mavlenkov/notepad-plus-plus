#pragma once

// Unicode character classes for the vendored Boost regex engine. The Windows
// build selects w32_regex_traits: GetStringTypeExW classifies letters and
// decimal digits of every script, so \w matches Cyrillic, Greek, CJK and the
// other alphabets there. On Linux boost selects cpp_regex_traits instead,
// whose classification comes from std::ctype<wchar_t> of the active C++
// locale — the default "C" locale knows ASCII only. This facet supplies the
// Windows-compatible Unicode classification through Qt's Unicode tables
// without touching scintilla/, lexilla/ or boostregex.
//
// std::locale::global is process-wide, so the facet is installed only for the
// synchronous duration of one regex compile/match operation and the previous
// locale is always restored. All users of the scope serialize on one mutex:
// a background file operation can therefore never observe the temporary locale
// in the middle of another thread's restoration, nor restore it underneath an
// active regex. The mutex is recursive because a Function List parse may hold
// the scope while its individual target searches pass through the same helper.
//
// libstdc++ defines graph as alpha|digit|punct rather than as an independent
// bit. The exact graph query is therefore recognized before the individual
// classes are tested: Unicode symbols are graph but not punctuation, matching
// the GetStringTypeExW classification where C1_PUNCT is punctuation proper.

#include "ScintillaEditBase.h"
#include "BoostRegexSearch.h"

#include <QChar>

#include <locale>
#include <mutex>

namespace NppRegexUnicode
{

class UnicodeCtype final : public std::ctype<wchar_t>
{
protected:
	bool do_is(mask m, char_type c) const override
	{
		const char32_t u = static_cast<char32_t>(c);
		const bool isAlpha = QChar::isLetter(u);
		const bool isDigit = QChar::isDigit(u);
		const bool isPunct = QChar::isPunct(u);
		const bool isPrint = QChar::isPrint(u);
		const bool isSpace = QChar::isSpace(u);
		const bool isCntrl = QChar::category(u) == QChar::Other_Control;
		// GetStringTypeExW's printable-nonblank graph class is independent of
		// punctuation. libstdc++ encodes graph as alpha|digit|punct, so answer
		// the exact composite query semantically before the bit intersection.
		if ((m & graph) == graph && isPrint && !isSpace && !isCntrl)
			return true;

		mask value = 0;
		if (isAlpha)
			value |= alpha;
		if (isDigit)
			value |= digit;
		if (QChar::isLower(u))
			value |= lower;
		if (QChar::isUpper(u) || QChar::isTitleCase(u))
			value |= upper;
		if (isPunct)
			value |= punct;
		if (isPrint)
			value |= print;
		if (isSpace)
			value |= space;
		if (isCntrl)
			value |= cntrl;
		if ((u >= '0' && u <= '9') || (u >= 'a' && u <= 'f') || (u >= 'A' && u <= 'F'))
			value |= xdigit;
		if (u == ' ' || u == '\t')
			value |= blank;
		return (value & m) != 0;
	}

	const char_type *do_scan_is(mask m, const char_type *lo, const char_type *hi) const override
	{
		while (lo != hi && !do_is(m, *lo))
			++lo;
		return lo;
	}

	const char_type *do_scan_not(mask m, const char_type *lo, const char_type *hi) const override
	{
		while (lo != hi && do_is(m, *lo))
			++lo;
		return lo;
	}

	char_type do_toupper(char_type c) const override
	{
		const char32_t converted = QChar::toUpper(static_cast<char32_t>(c));
		return converted <= 0x10ffff ? static_cast<char_type>(converted) : c;
	}

	const char_type *do_toupper(char_type *lo, const char_type *hi) const override
	{
		for (; lo != hi; ++lo)
			*lo = do_toupper(*lo);
		return hi;
	}

	char_type do_tolower(char_type c) const override
	{
		const char32_t converted = QChar::toLower(static_cast<char32_t>(c));
		return converted <= 0x10ffff ? static_cast<char_type>(converted) : c;
	}

	const char_type *do_tolower(char_type *lo, const char_type *hi) const override
	{
		for (; lo != hi; ++lo)
			*lo = do_tolower(*lo);
		return hi;
	}

	char_type do_widen(char c) const override
	{
		return static_cast<unsigned char>(c);
	}

	const char *do_widen(const char *lo, const char *hi, char_type *dest) const override
	{
		while (lo != hi)
			*dest++ = do_widen(*lo++);
		return hi;
	}

	char do_narrow(char_type c, char dfault) const override
	{
		return c <= 0xff ? static_cast<char>(c) : dfault;
	}

	const char_type *do_narrow(const char_type *lo, const char_type *hi, char dfault, char *dest) const override
	{
		while (lo != hi)
			*dest++ = do_narrow(*lo++, dfault);
		return hi;
	}
};

class RegexUnicodeLocaleScope final
{
public:
	RegexUnicodeLocaleScope()
		: _lock(serialization()), _previous(std::locale::global(regexLocale()))
	{}
	~RegexUnicodeLocaleScope()
	{
		std::locale::global(_previous);
	}

private:
	static std::recursive_mutex &serialization()
	{
		static std::recursive_mutex mutex;
		return mutex;
	}
	static std::locale regexLocale()
	{
		static const std::locale locale(std::locale::classic(), new UnicodeCtype);
		return locale;
	}
	std::unique_lock<std::recursive_mutex> _lock;
	std::locale _previous;
};

inline bool regexMessage(ScintillaEditBase *editor, unsigned int id, uintptr_t value)
{
	if (id == SCI_REPLACETARGETRE)
		return true;
	if ((id == SCI_SEARCHNEXT || id == SCI_SEARCHPREV) && (value & SCFIND_REGEXP))
		return true;
	return id == SCI_SEARCHINTARGET
		&& (editor->send(SCI_GETSEARCHFLAGS, 0, 0) & SCFIND_REGEXP);
}

// Send one potentially regex-powered Scintilla message with the Windows
// classification active. Non-regex messages keep the ordinary process locale
// and pay no synchronization cost.
inline sptr_t send(ScintillaEditBase *editor, unsigned int id, uintptr_t value, sptr_t data)
{
	if (!regexMessage(editor, id, value))
		return editor->send(id, value, data);
	const RegexUnicodeLocaleScope unicodeClasses;
	return editor->send(id, value, data);
}

}
