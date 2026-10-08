#include "latex_styles.h"

QByteArray LatexStyles::paragraphSettings(const ParagraphOptions& paragraph)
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
    return QStringLiteral("%1\t%2\t%3\t%4\t%5\n")
        .arg(alignment).arg(paragraph.firstLineMm, 0, 'f', 3)
        .arg(paragraph.beforePt, 0, 'f', 3).arg(paragraph.afterPt, 0, 'f', 3)
        .arg(paragraph.lineSpacing, 0, 'f', 3).toUtf8();
}
