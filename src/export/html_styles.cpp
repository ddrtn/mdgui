#include "html_styles.h"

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
        "</style>\n")
        .arg(size.width(), 0, 'f', 3).arg(size.height(), 0, 'f', 3)
        .arg(page.topMm, 0, 'f', 3).arg(page.rightMm, 0, 'f', 3)
        .arg(page.bottomMm, 0, 'f', 3).arg(page.leftMm, 0, 'f', 3).toUtf8();
}
