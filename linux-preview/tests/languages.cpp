#include <cstdio>
#include <stdexcept>

#include <QApplication>
#include <QFile>
#include <QXmlStreamReader>

#include "languages.h"

namespace
{
void require(bool ok, const QString &message)
{
	if (!ok)
		throw std::runtime_error(message.toStdString());
}

struct Sample
{
	const char *filename;
	const char *source;
	const char *token;
	int style;
	const char *styler;
};

const Sample samples[]{
	{"demo.rs", "fn main() { let n = 10; }", "fn", SCE_RUST_WORD, "rust"},
	{"demo.rs", "fn main() { let s = \"Привет\"; }", "Привет", SCE_RUST_STRING, "rust"},
	{"demo.rs", "// Комментарий\nfn main() {}", "Комментарий", SCE_RUST_COMMENTLINE, "rust"},
	{"demo.py", "def run():\n    print('Привет')\n", "def", SCE_P_WORD, "python"},
	{"demo.py", "print('Привет')\n", "print", SCE_P_WORD2, "python"},
	{"demo.cpp", "if (ok) return 42;", "return", SCE_C_WORD, "cpp"},
	{"demo.cpp", "class Example { int n; };", "int", SCE_C_WORD2, "cpp"},
	{"demo.c", "if (a) return 10; /* abc */", "abc", SCE_C_COMMENT, "c"},
	{"demo.go", "package main\nfunc run() {}", "func", SCE_C_WORD, "go"},
	{"demo.js", "function f() { return \"yes\"; }", "function", SCE_C_WORD, "javascript.js"},
	{"demo.ts", "interface Thing { n: number; }", "number", SCE_C_WORD2, "typescript"},
	{"demo.sh", "if test -n \"$x\"; then echo hello; fi", "then", SCE_SH_WORD, "bash"},
	{"demo.sql", "SELECT * FROM records", "SELECT", SCE_SQL_WORD, "sql"},
	{"demo.json", "{\"enabled\": true}", "true", SCE_JSON_KEYWORD, "json"},
	{"demo.jsonc", "{\n// comment\n\"a\": true\n}", "comment", SCE_JSON_LINECOMMENT, "json"},
	{"demo.html", "<div class='x'>Hi</div>", "div", SCE_H_TAG, "html"},
	{"demo.html", "<script>function f() {}</script>", "function", SCE_HJ_KEYWORD, "javascript"},
	{"demo.php", "<?php echo strlen('abc'); ?>", "echo", SCE_HPHP_WORD, "php"},
	{"demo.php", "<?php echo strlen('abc'); ?>", "strlen", 214, "php"},
	{"demo.css", "div { display: block; }", "display", SCE_CSS_IDENTIFIER, "css"},
	{"CMakeLists.txt", "cmake_minimum_required(VERSION 3.19)", "cmake_minimum_required", SCE_CMAKE_COMMANDS, "cmake"},
	{"sample.toml", "[dependencies]\nvalue = 123", "123", SCE_TOML_NUMBER, "toml"},
	{"sample.yaml", "enabled: true", "true", SCE_YAML_KEYWORD, "yaml"},
};

struct Colour
{
	int fg, attrs;
};

QHash<QString, Colour> theme(const QString &filename)
{
	QFile source(filename);
	require(source.open(QIODevice::ReadOnly), filename);
	QXmlStreamReader xml(&source);
	QHash<QString, Colour> result;
	QString lexer;
	while (!xml.atEnd())
	{
		xml.readNext();
		if (!xml.isStartElement())
			continue;
		const auto attrs = xml.attributes();
		if (xml.name() == u"LexerType")
			lexer = attrs.value(u"name").toString();
		if (xml.name() == u"WordsStyle" && !lexer.isEmpty())
		{
			QColor color("#" + attrs.value(u"fgColor").toString());
			result.insert(lexer + "/" + attrs.value(u"styleID").toString(),
				{color.red() | (color.green() << 8) | (color.blue() << 16), attrs.value(u"fontStyle").toInt()});
		}
	}
	require(!xml.hasError(), xml.errorString());
	return result;
}

void testDetection()
{
	struct Match { const char *path, *start; int command; };
	const Match cases[]{
		{"/путь с пробелом/ПРОГРАММА.PY", "", IDM_LANG_PYTHON},
		{"demo.h", "", IDM_LANG_CPP}, {"hello.TeX", "", IDM_LANG_TEX},
		{"main.m", "", IDM_LANG_MATLAB}, {"main.mm", "", IDM_LANG_OBJC},
		{"theme.bashrc", "", IDM_LANG_BASH}, {".bashrc", "", IDM_LANG_BASH},
		{"Makefile", "", IDM_LANG_MAKEFILE}, {"GNUmakefile", "", IDM_LANG_MAKEFILE},
		{"CMakeLists.txt", "", IDM_LANG_CMAKE}, {"SConstruct", "", IDM_LANG_PYTHON},
		{"Vagrantfile", "", IDM_LANG_RUBY}, {"PKGBUILD", "", IDM_LANG_BASH},
		{"unseen.other", "", IDM_LANG_TEXT}, {"new", "#!/usr/bin/env python3\n", IDM_LANG_PYTHON},
		{"no-ext", "\xEF\xBB\xBF  \n#!/usr/bin/env node\n", IDM_LANG_JS},
		{"no-ext", "\t<?xml version='1.0'?>", IDM_LANG_XML},
		{"unseen", "<!DOCTYPE html>", IDM_LANG_HTML}, {"demo.txt", "<?php\necho 1;", IDM_LANG_PHP},
		{"demo.sh", "#!/usr/bin/env python3", IDM_LANG_BASH},
		{"no-ext", "#!/bin/unknown\npython", IDM_LANG_TEXT},
	};
	for (const auto &match : cases)
		require(Languages::detect(QString::fromUtf8(match.path), match.start) == match.command,
			QStringLiteral("Unexpected language for %1").arg(match.path));
	std::printf("PASS %zu file-name, extension, priority and first-line cases\n", std::size(cases));
}

void testTokens(ScintillaEditBase &editor, const QString &checkout, bool dark)
{
	auto palette = editor.palette();
	palette.setColor(QPalette::Base, dark ? Qt::black : Qt::white);
	editor.setPalette(palette);
	const auto styles = theme(checkout + (dark ? "/PowerEditor/installer/themes/DarkModeDefault.xml" : "/PowerEditor/src/stylers.model.xml"));
	for (const auto &sample : samples)
	{
		const QByteArray bytes(sample.source);
		const int command = Languages::detect(sample.filename);
		editor.sends(SCI_SETTEXT, 0, bytes.constData());
		require(Languages::apply(editor, command), sample.filename);
		const auto pos = bytes.indexOf(sample.token);
		const auto style = editor.send(SCI_GETSTYLEINDEXAT, pos);
		const QString desc = QString("%1, token %2").arg(sample.filename, sample.token);
		require(pos >= 0 && style == sample.style,
			desc + QString(": expected style %1, got %2").arg(sample.style).arg(style));
		const auto key = QString::fromLatin1(sample.styler) + "/" + QString::number(style);
		require(styles.contains(key), "Missing XML style " + key);
		const auto wanted = styles.value(key);
		require(editor.send(SCI_STYLEGETFORE, style) == wanted.fg, desc + ": XML foreground differs");
		require((editor.send(SCI_STYLEGETBOLD, style) != 0) == bool(wanted.attrs & 1), desc + ": XML bold differs");
		require((editor.send(SCI_STYLEGETITALIC, style) != 0) == bool(wanted.attrs & 2), desc + ": XML italic differs");
	}
	std::printf("PASS %zu token classes and colours from %s XML\n", std::size(samples), dark ? "dark" : "light");
}

void testSwitch(ScintillaEditBase &editor)
{
	editor.sends(SCI_SETTEXT, 0, "def function(): pass\n");
	editor.send(SCI_EMPTYUNDOBUFFER);
	editor.send(SCI_SETSAVEPOINT);
	editor.sends(SCI_APPENDTEXT, 3, "# x");
	editor.send(SCI_SETSEL, 0, 3);
	require(Languages::apply(editor, IDM_LANG_PYTHON), "Python");
	require(editor.send(SCI_GETSTYLEINDEXAT, 0) == SCE_P_WORD, "Python keyword");
	require(Languages::apply(editor, IDM_LANG_TEXT), "Normal text");
	for (int i = 0; i < editor.send(SCI_GETLENGTH); ++i)
		require(editor.send(SCI_GETSTYLEINDEXAT, i) == 0, "stale colour after selecting plain text");
	require(editor.send(SCI_GETSELECTIONSTART) == 0 && editor.send(SCI_GETSELECTIONEND) == 3, "selection changed");
	require(editor.send(SCI_GETMODIFY) && editor.send(SCI_CANUNDO), "manual switch lost edits");
	editor.send(SCI_UNDO);
	require(editor.send(SCI_GETMODIFY) == 0 && editor.send(SCI_GETLENGTH) == 21, "switch lost save point");
	editor.sends(SCI_SETTEXT, 0, "// comment");
	require(Languages::apply(editor, IDM_LANG_JSON5) && editor.send(SCI_GETSTYLEINDEXAT, 3) == SCE_JSON_LINECOMMENT, "JSON5 comments missing");
	require(Languages::apply(editor, IDM_LANG_JSON) && editor.send(SCI_GETSTYLEINDEXAT, 3) != SCE_JSON_LINECOMMENT, "JSON inherited JSON5 option");
	std::puts("PASS explicit switching, clean styling, selections, undo, JSON5 options");
}
}

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	try
	{
		require(argc == 2, "Expected checkout location");
		ScintillaEditBase editor;
		editor.send(SCI_SETCODEPAGE, SC_CP_UTF8);
		for (int command : Languages::commands())
		{
			require(Languages::apply(editor, command), "Could not install " + Languages::label(command));
			require(Languages::fromSessionName(Languages::label(command)) == command, "Session language name did not round trip");
		}
		for (const auto *name : {"Normal text", "Текст", "Обычный Текст", "Aucun (Texte normal)"})
			require(Languages::fromSessionName(QString::fromUtf8(name)) == IDM_LANG_TEXT, "Cannot import a localized or legacy session name");
		require(Languages::commands().size() == 94, "Unexpected number of built-in commands");
		require(!Languages::apply(editor, IDM_LANG_USER), "UDL unexpectedly advertised");
		std::printf("PASS %lld built-in menu commands install their Lexilla engine\n", static_cast<long long>(Languages::commands().size()));
		testDetection();
		testTokens(editor, QString::fromLocal8Bit(argv[1]), false);
		testTokens(editor, QString::fromLocal8Bit(argv[1]), true);
		testSwitch(editor);
	}
	catch (const std::exception &error)
	{
		std::fprintf(stderr, "FAIL %s\n", error.what());
		return 1;
	}
}
