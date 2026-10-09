#include "epub_text_options.h"

#include <QRegularExpression>
#include <QSettings>
#include <cmath>

bool EpubTextOptions::isValid(QString* error) const
{
    // One quoted CSS family, never a user-supplied declaration or fallback list.
    static const QRegularExpression name(QStringLiteral("\\A[\\p{L}\\p{N} ._+,\\-]{1,120}\\z"));
    const bool valid = !family.trimmed().isEmpty() && family == family.trimmed()
        && name.match(family).hasMatch() && std::isfinite(sizePt) && sizePt >= 8 && sizePt <= 36;
    if (!valid && error) {
        *error = QStringLiteral("EPUB: укажите имя шрифта без управляющих символов/CSS "
                                "(до 120 символов) и кегль 8–36 пт.");
    }
    return valid;
}

EpubTextOptions EpubTextOptions::load(const QSettings& settings)
{
    EpubTextOptions result;
    const QString enabled = settings.value(QStringLiteral("export/epubText/enabled"), false).toString();
    if (enabled != QStringLiteral("true") && enabled != QStringLiteral("false")
        && enabled != QStringLiteral("0") && enabled != QStringLiteral("1")) { return {}; }
    result.enabled = enabled == QStringLiteral("true") || enabled == QStringLiteral("1");
    result.family = settings.value(QStringLiteral("export/epubText/family"), result.family).toString();
    bool ok = false;
    result.sizePt = settings.value(QStringLiteral("export/epubText/sizePt"), result.sizePt).toDouble(&ok);
    return ok && result.isValid() ? result : EpubTextOptions{};
}

void EpubTextOptions::save(QSettings& settings) const
{
    const auto value = isValid() ? *this : EpubTextOptions{};
    settings.setValue(QStringLiteral("export/epubText/enabled"), value.enabled);
    settings.setValue(QStringLiteral("export/epubText/family"), value.family);
    settings.setValue(QStringLiteral("export/epubText/sizePt"), value.sizePt);
}
