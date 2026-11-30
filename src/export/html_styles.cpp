#include "html_styles.h"

namespace {
QByteArray textCss(const QString& family, double sizePt, const QString& selector)
{
    // Callers validate the family/size before using this shared CSS generator.
    return QStringLiteral(
        "<style id=\"mdgui-text-style\" type=\"text/css\">\n"
        "%1 {\n"
        "  font-family: '%2';\n"
        "  font-size: %3pt;\n"
        "}\n</style>\n")
        .arg(selector).arg(family).arg(sizePt, 0, 'f', 3).toUtf8();
}

QByteArray paragraphCss(const ParagraphOptions& paragraph, const QString& selector)
{
    if (!paragraph.enabled || !paragraph.isValid()) {
        return {};
    }
    QString alignment;
    switch (paragraph.alignment) {
    case ParagraphOptions::Alignment::Left: alignment = QStringLiteral("left"); break;
    case ParagraphOptions::Alignment::Justify: alignment = QStringLiteral("justify"); break;
    case ParagraphOptions::Alignment::Center: alignment = QStringLiteral("center"); break;
    case ParagraphOptions::Alignment::Right: alignment = QStringLiteral("right"); break;
    }
    return QStringLiteral(
        "<style id=\"mdgui-paragraph-style\" type=\"text/css\">\n"
        "%1 {\n"
        "  text-align: %2;\n"
        "  text-indent: %3mm;\n"
        "  margin-top: %4pt;\n"
        "  margin-bottom: %5pt;\n"
        "  line-height: %6;\n"
        "}\n</style>\n")
        .arg(selector).arg(alignment).arg(paragraph.firstLineMm, 0, 'f', 3)
        .arg(paragraph.beforePt, 0, 'f', 3).arg(paragraph.afterPt, 0, 'f', 3)
        .arg(paragraph.lineSpacing, 0, 'f', 3).toUtf8();
}
} // namespace

QByteArray HtmlStyles::paragraphHeader(const ParagraphOptions& paragraph)
{
    return paragraphCss(paragraph, QStringLiteral("body > div.mdgui-paragraph > p"));
}

QByteArray HtmlStyles::epubParagraphHeader(const ParagraphOptions& paragraph)
{
    return paragraphCss(paragraph, QStringLiteral("div.mdgui-paragraph > p"));
}

QByteArray HtmlStyles::textHeader(const HtmlTextOptions& text)
{
    if (!text.enabled || !text.isValid()) { return {}; }
    return textCss(text.family, text.sizePt, QStringLiteral("body > div.mdgui-paragraph > p"));
}

QByteArray HtmlStyles::epubTextHeader(const EpubTextOptions& text)
{
    if (!text.enabled || !text.isValid()) { return {}; }
    return textCss(text.family, text.sizePt, QStringLiteral("div.mdgui-paragraph > p"));
}

QByteArray HtmlStyles::printHeader(const PageOptions& page)
{
    if (!page.isValid()) {
        return {};
    }
    const QSizeF size = page.sizeMm();
    // QString's numeric formatting uses a decimal point, not the UI locale.
    // No font names, user CSS, file paths or converter fragments are interpolated.
    return QStringLiteral(
        "<style id=\"mdgui-print-page\" type=\"text/css\" media=\"print\">\n"
        "@page {\n"
        "  size: %1mm %2mm;\n"
        "  margin-top: %3mm;\n"
        "  margin-right: %4mm;\n"
        "  margin-bottom: %5mm;\n"
        "  margin-left: %6mm;\n"
        "}\n"
        "/* Remove the template's extra inset and reading-width cap only in print. */\n"
        "html, body { margin: 0; padding: 0; max-width: none; width: auto; }\n"
        "table { display: table; overflow: visible; break-inside: auto; }\n"
        "thead { display: table-header-group; }\n"
        "tr { break-inside: avoid; }\n"
        "img.mdgui-math-image { width: min(100%, var(--mdgui-math-width)); "
        "max-width: 100%; height: auto; }\n"
        "</style>\n")
        .arg(size.width(), 0, 'f', 3).arg(size.height(), 0, 'f', 3)
        .arg(page.topMm, 0, 'f', 3).arg(page.rightMm, 0, 'f', 3)
        .arg(page.bottomMm, 0, 'f', 3).arg(page.leftMm, 0, 'f', 3).toUtf8();
}
