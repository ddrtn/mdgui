#include "html_text_options.h"

#include <QRegularExpression>
#include <QSettings>
#include <cmath>

bool HtmlTextOptions::isValid(QString* error) const
{
    // A single quoted CSS family, never a user-provided CSS declaration or list.
    static const QRegularExpression name(QStringLiteral("\\A[\\p{L}\\p{N} ._+,\\-]{1,120}\\z"));
    const bool valid = !family.trimmed().isEmpty() && family == family.trimmed()
        && name.match(family).hasMatch() && std::isfinite(sizePt) && sizePt >= 8 && sizePt <= 36;
    if (!valid && error) {
        *error = QStringLiteral("HTML: укажите имя шрифта без управляющих символов/CSS "
                                "(до 120 символов) и кегль 8–36 пт.");
    }
    return valid;
}

HtmlTextOptions HtmlTextOptions::load(const QSettings& settings)
{
    HtmlTextOptions result;
    const QString enabled = settings.value(QStringLiteral("export/htmlText/enabled"), false).toString();
    if (enabled != QStringLiteral("true") && enabled != QStringLiteral("false")
        && enabled != QStringLiteral("0") && enabled != QStringLiteral("1")) { return {}; }
    result.enabled = enabled == QStringLiteral("true") || enabled == QStringLiteral("1");
    result.family = settings.value(QStringLiteral("export/htmlText/family"), result.family).toString();
    bool ok = false;
    result.sizePt = settings.value(QStringLiteral("export/htmlText/sizePt"), result.sizePt).toDouble(&ok);
    return ok && result.isValid() ? result : HtmlTextOptions{};
}

void HtmlTextOptions::save(QSettings& settings) const
{
    const auto value = isValid() ? *this : HtmlTextOptions{};
    settings.setValue(QStringLiteral("export/htmlText/enabled"), value.enabled);
    settings.setValue(QStringLiteral("export/htmlText/family"), value.family);
    settings.setValue(QStringLiteral("export/htmlText/sizePt"), value.sizePt);
}
