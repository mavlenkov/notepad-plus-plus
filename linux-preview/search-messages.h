#pragma once

#include <QByteArrayView>

#include "ui-language.h"

namespace NppSearchMessages
{
inline QString text(const char *id)
{
	if (!id || !*id)
		return {};
	const QByteArrayView key(id);
	if (key == "FindRegexBackwardDisabled")
		return NppUiLanguage::message(id, "title", "Regex backward search disabled");
	if (key.startsWith("search."))
		return NppUiLanguage::port(id);
	return NppUiLanguage::misc(id);
}
}
