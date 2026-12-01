#pragma once

#include <langinfo.h>
#include <locale.h>

#include <QByteArray>
#include <QHash>

#include "../PowerEditor/src/menuCmdID.h"
#include "ui-language.h"

namespace NppEncodings
{
struct Entry
{
	int command;
	unsigned page;
	const char *label;
	const char *aliases;
};

// Order, code pages and IANA aliases follow EncodingMapper.cpp. The menu
// labels from IDR_M30_MENU are also the fallback for the status bar.
inline constexpr Entry entries[]{
	{IDM_FORMAT_WIN_1250, 1250, "Windows-1250", "windows-1250"},
	{IDM_FORMAT_WIN_1251, 1251, "Windows-1251", "windows-1251"},
	{IDM_FORMAT_WIN_1252, 1252, "Windows-1252", "windows-1252"},
	{IDM_FORMAT_WIN_1253, 1253, "Windows-1253", "windows-1253"},
	{IDM_FORMAT_WIN_1254, 1254, "Windows-1254", "windows-1254"},
	{IDM_FORMAT_WIN_1255, 1255, "Windows-1255", "windows-1255"},
	{IDM_FORMAT_WIN_1256, 1256, "Windows-1256", "windows-1256"},
	{IDM_FORMAT_WIN_1257, 1257, "Windows-1257", "windows-1257"},
	{IDM_FORMAT_WIN_1258, 1258, "Windows-1258", "windows-1258"},
	{IDM_FORMAT_ISO_8859_1, 28591, "ISO 8859-1", "latin1 ISO_8859-1 ISO-8859-1 CP819 IBM819 csISOLatin1 iso-ir-100 l1"},
	{IDM_FORMAT_ISO_8859_2, 28592, "ISO 8859-2", "latin2 ISO_8859-2 ISO-8859-2 csISOLatin2 iso-ir-101 l2"},
	{IDM_FORMAT_ISO_8859_3, 28593, "ISO 8859-3", "latin3 ISO_8859-3 ISO-8859-3 csISOLatin3 iso-ir-109 l3"},
	{IDM_FORMAT_ISO_8859_4, 28594, "ISO 8859-4", "latin4 ISO_8859-4 ISO-8859-4 csISOLatin4 iso-ir-110 l4"},
	{IDM_FORMAT_ISO_8859_5, 28595, "ISO 8859-5", "cyrillic ISO_8859-5 ISO-8859-5 csISOLatinCyrillic iso-ir-144"},
	{IDM_FORMAT_ISO_8859_6, 28596, "ISO 8859-6", "arabic ISO_8859-6 ISO-8859-6 csISOLatinArabic iso-ir-127 ASMO-708 ECMA-114"},
	{IDM_FORMAT_ISO_8859_7, 28597, "ISO 8859-7", "greek ISO_8859-7 ISO-8859-7 csISOLatinGreek greek8 iso-ir-126 ELOT_928 ECMA-118"},
	{IDM_FORMAT_ISO_8859_8, 28598, "ISO 8859-8", "hebrew ISO_8859-8 ISO-8859-8 csISOLatinHebrew iso-ir-138"},
	{IDM_FORMAT_ISO_8859_9, 28599, "ISO 8859-9", "latin5 ISO_8859-9 ISO-8859-9 csISOLatin5 iso-ir-148 l5"},
	{IDM_FORMAT_ISO_8859_13, 28603, "ISO 8859-13", "ISO_8859-13 ISO-8859-13"},
	{IDM_FORMAT_ISO_8859_14, 28604, "ISO 8859-14", "iso-celtic latin8 ISO_8859-14 ISO-8859-14 18 iso-ir-199"},
	{IDM_FORMAT_ISO_8859_15, 28605, "ISO 8859-15", "Latin-9 ISO_8859-15 ISO-8859-15"},
	{IDM_FORMAT_DOS_437, 437, "OEM-US : CP437", "IBM437 cp437 437 csPC8CodePage437"},
	{IDM_FORMAT_DOS_720, 720, "OEM 720", "IBM720 cp720 oem720 720"},
	{IDM_FORMAT_DOS_737, 737, "OEM 737", "IBM737 cp737 oem737 737"},
	{IDM_FORMAT_DOS_775, 775, "OEM 775", "IBM775 cp775 oem775 775"},
	{IDM_FORMAT_DOS_850, 850, "OEM 850", "IBM850 cp850 oem850 850"},
	{IDM_FORMAT_DOS_852, 852, "OEM 852", "IBM852 cp852 oem852 852"},
	{IDM_FORMAT_DOS_855, 855, "OEM 855", "IBM855 cp855 oem855 855 csIBM855"},
	{IDM_FORMAT_DOS_857, 857, "OEM 857", "IBM857 cp857 oem857 857"},
	{IDM_FORMAT_DOS_858, 858, "OEM 858", "IBM858 cp858 oem858 858"},
	{IDM_FORMAT_DOS_860, 860, "OEM 860 : Portuguese", "IBM860 cp860 oem860 860"},
	{IDM_FORMAT_DOS_861, 861, "OEM 861 : Icelandic", "IBM861 cp861 oem861 861"},
	{IDM_FORMAT_DOS_862, 862, "OEM 862", "IBM862 cp862 oem862 862"},
	{IDM_FORMAT_DOS_863, 863, "OEM 863 : French", "IBM863 cp863 oem863 863"},
	{IDM_FORMAT_DOS_865, 865, "OEM 865 : Nordic", "IBM865 cp865 oem865 865"},
	{IDM_FORMAT_DOS_866, 866, "OEM 866", "IBM866 cp866 oem866 866"},
	{IDM_FORMAT_DOS_869, 869, "OEM 869", "IBM869 cp869 oem869 869"},
	{IDM_FORMAT_BIG5, 950, "Big5 (Traditional)", "big5 csBig5"},
	{IDM_FORMAT_GB2312, 936, "GB2312 (Simplified)", "gb2312 gbk csGB2312 gb18030"},
	{IDM_FORMAT_SHIFT_JIS, 932, "Shift-JIS", "Shift_JIS MS_Kanji csShiftJIS csWindows31J"},
	{IDM_FORMAT_KOREAN_WIN, 949, "Windows 949", "windows-949 korean"},
	{IDM_FORMAT_EUC_KR, 51949, "EUC-KR", "euc-kr csEUCKR"},
	{IDM_FORMAT_TIS_620, 874, "TIS-620", "tis-620"},
	{IDM_FORMAT_MAC_CYRILLIC, 10007, "Macintosh", "x-mac-cyrillic xmaccyrillic"},
	{IDM_FORMAT_KOI8U_CYRILLIC, 21866, "KOI8-U", "koi8_u"},
	{IDM_FORMAT_KOI8R_CYRILLIC, 20866, "KOI8-R", "koi8_r csKOI8R"},
};

inline constexpr int codePage(int menuCommand)
{
	for (const auto &entry : entries)
		if (entry.command == menuCommand)
			return static_cast<int>(entry.page);
	return -1;
}

inline constexpr bool supported(unsigned encoding)
{
	if (encoding < 4)
		return true;
	for (const auto &entry : entries)
		if (entry.page == encoding)
			return true;
	return false;
}

inline QString name(unsigned encoding)
{
	static constexpr const char *unicode[]{"UTF-8", "UTF-8-BOM", "UTF-16 LE BOM", "UTF-16 BE BOM"};
	if (encoding < 4)
		return QString::fromLatin1(unicode[encoding]);
	for (const auto &entry : entries)
		if (entry.page == encoding)
			return NppUiLanguage::plainCaption(NppUiLanguage::menu("Commands", QString::number(entry.command), QString::fromLatin1(entry.label)));
	return {};
}

inline int fromAlias(const QByteArray &name)
{
	const auto normalized = [](QByteArray alias) {
		return alias.trimmed().toLower().replace("-", "").replace("_", "");
	};
	static const auto pages = [&] {
		QHash<QByteArray, int> map{{"utf8", 65001}, {"sjis", 932}, {"windows31j", 932}, {"uhc", 949},
			{"maccyrillic", 10007}, {"msmaccyrillic", 10007}};
		for (const auto &entry : entries)
		{
			for (const auto &alias : QByteArray(entry.aliases).split(' '))
				map.insert(normalized(alias), static_cast<int>(entry.page));
			map.insert("cp" + QByteArray::number(entry.page), static_cast<int>(entry.page));
		}
		return map;
	}();
	return pages.value(normalized(name), -1);
}

inline int systemAnsi()
{
	static const int systemPage = [] {
		// Qt changes the process locale to UTF-8. Read the user's original LC_CTYPE
		// in a private locale object; changing the process locale would also affect the UI.
		const auto locale = newlocale(LC_CTYPE_MASK, "", nullptr);
		if (!locale)
			return -1;
		const QByteArray codeset(nl_langinfo_l(CODESET, locale));
		freelocale(locale);
		// GB18030 declarations use Windows' GBK alias, but a GB18030 locale is wider than CP936.
		if (codeset.compare("GB18030", Qt::CaseInsensitive) == 0)
			return -1;
		const int page = fromAlias(codeset);
		return page == 65001 ? -1 : page;
	}();
	return systemPage;
}
}
