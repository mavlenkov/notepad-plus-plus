#!/usr/bin/env python3
"""Build-time transformation of the upstream Scintilla Qt backend sources for
the real RTL editing surface. Upstream scintilla/ stays an untouched input:
this script copies the three backend translation units into the build tree
and applies exact, reviewable text substitutions — the same mechanics the
engine build already uses for lexilla's Lexilla.cxx. The transformation adds
a coordinate mirror faithful to what WS_EX_LAYOUTRTL does for the original on
Windows: every primitive is mirrored through the painter transform, while
text runs counter the transform and are drawn glyph-by-glyph at exactly
mirrored character positions, so glyphs keep their correct shapes and mouse
hit-testing stays consistent by construction."""
import sys
from pathlib import Path

def main():
    if len(sys.argv) != 3:
        print("usage: rtl-backend.py <upstream-qt-backend-dir> <target-dir>", file=sys.stderr)
        return 2
    src_dir = Path(sys.argv[1])
    out = Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)

    plat = (src_dir / "PlatQt.cpp").read_text(encoding="utf-8")

    # 1. Mirror state, exported for the activation hook in ScintillaEditBase.
    anchor = "namespace Scintilla::Internal {\n"
    assert plat.count(anchor) == 1
    plat = plat.replace(anchor, anchor + """
// --- linux-preview RTL mirror state -------------------------------------
// The original Windows version flips the editing surface with
// WS_EX_LAYOUTRTL: the OS mirrors every coordinate of the window while text
// glyphs keep their correct shapes, and mouse input arrives mirrored as
// well, so the Scintilla core never learns about the transformation. This
// backend reproduction does the same at the painter level: the state below
// is set around each paint session by ScintillaEditBase::paintEvent.
static bool nppRtlPaintActive = false;
static double nppRtlPaintWidth = 0.0;
static int nppRtlPaintSuppress = 0;

void NppRtlPaintSession(bool active, double width)
{
\tnppRtlPaintActive = active;
\tnppRtlPaintWidth = width;
}
void NppRtlPaintSuppressBlit(bool suppress)
{
\tnppRtlPaintSuppress += suppress ? 1 : -1;
}
bool NppRtlPaintMirrored()
{
\treturn nppRtlPaintActive && nppRtlPaintSuppress == 0;
}
double NppRtlPaintWidth()
{
\treturn nppRtlPaintWidth;
}

namespace {

// Draw one text run in the mirrored surface. The mirror transform is
// cancelled first (it is self-inverse), then every character is drawn at
// the exact mirror position of the span the core layout assigned it: a
// character occupying logical [x, x+w] is painted inside [W-x-w, W-x].
// Because both painting and the mirrored mouse input use the same mapping,
// hit-testing the visible glyph is consistent by construction. Characters
// are drawn one at a time so no bidi reordering can move them away from
// their mirrored positions — the exact visual result of the original
// mirror: Hebrew logical order reads correctly right-to-left, while Latin
// and digits reverse exactly like they do under WS_EX_LAYOUTRTL.
void NppRtlDrawTextRun(QPainter *painter, double width, PRectangle rc, XYPOSITION ybase,
                       const QString &su, const QFont &font)
{
\tpainter->save();
\tpainter->translate(width, 0.0);
\tpainter->scale(-1.0, 1.0);
\t// Character positions must match the layout the core computed, so they are
\t// measured exactly like SurfaceImpl::MeasureWidths does — QTextLayout
\t// cursor positions over the whole run, never per-character advances that
\t// would drift with kerning and hinting.
\tQTextLayout layout(su, font);
\tlayout.beginLayout();
\tQTextLine line = layout.createLine();
\tlayout.endLayout();
\tfor (int i = 0; i < su.size();) {
\t\tint units = 1;
\t\tif (su.at(i).isHighSurrogate() && i + 1 < su.size() && su.at(i + 1).isLowSurrogate())
\t\t\tunits = 2;
\t\tconst QString ch = su.mid(i, units);
\t\tconst double x = rc.left + line.cursorToX(i);
\t\tconst double next = rc.left + line.cursorToX(i + units);
\t\tconst double w = next - x;
\t\tpainter->drawText(QPointF(width - x - w, ybase), ch);
\t\ti += units;
\t}
\tpainter->restore();
}

}
""", 1)

    # 2. Mirror transform in the painter shared by all primitive operations.
    anchor = """		if (scale) {
			painter->scale(1.0 / scale, 1.0 / scale);
		}
	}

	return painter;
}"""
    assert plat.count(anchor) == 1
    plat = plat.replace(anchor, """		if (scale) {
			painter->scale(1.0 / scale, 1.0 / scale);
		}

		if (NppRtlPaintMirrored()) {
			// Exact mirror across the surface width: margins, carets,
			// selections and every primitive land where Windows would put
			// them under WS_EX_LAYOUTRTL. Text methods counter this
			// transform per run so glyphs are never flipped.
			painter->translate(nppRtlPaintWidth, 0.0);
			painter->scale(-1.0, 1.0);
		}
	}

	return painter;
}""", 1)

    # 3. (helper lives next to the state, before all text methods)

    # UTF8 variants — the document text of the port is UTF-8.
    for base, transparent in (("DrawTextNoClipUTF8", False), ("DrawTextTransparentUTF8", True)):
        old = f"""	QString su = QString::fromUtf8(text.data(), static_cast<int>(text.length()));
	GetPainter()->drawText(QPointF(rc.left, ybase), su);
}}"""
        # matches twice (noclip/transparent share the shape) — replace one at a time in order
        assert old in plat
        new = f"""	QString su = QString::fromUtf8(text.data(), static_cast<int>(text.length()));
	if (NppRtlPaintMirrored())
		NppRtlDrawTextRun(GetPainter(), nppRtlPaintWidth, rc, ybase, su, *FontPointer(font));
	else
		GetPainter()->drawText(QPointF(rc.left, ybase), su);
}}"""
        plat = plat.replace(old, new, 1)

    # codec variants — single-byte encodings.
    for _ in range(2):
        old = """	QString su = UnicodeFromText(codec, text);
	GetPainter()->drawText(QPointF(rc.left, ybase), su);
}"""
        if old not in plat:
            break
        new = """	QString su = UnicodeFromText(codec, text);
	if (NppRtlPaintMirrored())
		NppRtlDrawTextRun(GetPainter(), nppRtlPaintWidth, rc, ybase, su, font ? *FontPointer(font) : QFont());
	else
		GetPainter()->drawText(QPointF(rc.left, ybase), su);
}"""
        plat = plat.replace(old, new, 1)

    # 4. Activation hook in the widget paint session.
    eb = (src_dir / "ScintillaEditBase.cpp").read_text(encoding="utf-8")
    anchor = """void ScintillaEditBase::paintEvent(QPaintEvent *event)
{
	sqt->PartialPaint(PRectFromQRect(event->rect()));
}"""
    assert eb.count(anchor) == 1
    eb = eb.replace(anchor, """namespace Scintilla::Internal {
void NppRtlPaintSession(bool active, double width);
}

void ScintillaEditBase::paintEvent(QPaintEvent *event)
{
	// linux-preview: the editing surface mirrors exactly like the original
	// WS_EX_LAYOUTRTL window when the document is RTL. The flag lives on the
	// viewport so no backend API is needed; the width is the mirror axis.
	const QVariant rtl = viewport()->property("nppRTL");
	Scintilla::Internal::NppRtlPaintSession(rtl.toBool(), viewport()->width());
	sqt->PartialPaint(PRectFromQRect(event->rect()));
	Scintilla::Internal::NppRtlPaintSession(false, 0.0);
}""", 1)

    # 5. Pixel-aligned final blit must not re-mirror already mirrored raster.
    sq = (src_dir / "ScintillaQt.cpp").read_text(encoding="utf-8")
    anchor = """		Paint(surfPix.get(), rcScaled);
		surfacePaint->Copy(rcScaled, Point(0,0), *surfPix);"""
    assert sq.count(anchor) == 1
    sq = sq.replace(anchor, """		Paint(surfPix.get(), rcScaled);
		Scintilla::Internal::NppRtlPaintSuppressBlit(true);
		surfacePaint->Copy(rcScaled, Point(0,0), *surfPix);
		Scintilla::Internal::NppRtlPaintSuppressBlit(false);""", 1)
    anchor2 = "using namespace Scintilla;"
    assert sq.count(anchor2) == 1
    sq = sq.replace(anchor2, anchor2 + """

namespace Scintilla::Internal {
void NppRtlPaintSuppressBlit(bool suppress);
}""", 1)

    for name, content in (("PlatQt.cpp", plat), ("ScintillaEditBase.cpp", eb), ("ScintillaQt.cpp", sq)):
        target = out / name
        if not target.exists() or target.read_text(encoding="utf-8") != content:
            target.write_text(content, encoding="utf-8")
    # headers copied verbatim so the .pro relative layout stays intact
    for name in ("PlatQt.h", "ScintillaQt.h", "ScintillaEditBase.h", "ScintillaEditBase.pro", "Notes.txt"):
        target = out / name
        data = (src_dir / name).read_bytes()
        if not target.exists() or target.read_bytes() != data:
            target.write_bytes(data)
    print(f"rtl-backend: patched copy ready in {out}")
    return 0

if __name__ == "__main__":
    sys.exit(main())
