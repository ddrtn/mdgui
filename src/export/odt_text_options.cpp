#include "odt_text_options.h"

#include <QRegularExpression>
#include <QSettings>
#include <cmath>

bool OdtTextOptions::isValid(QString* error) const
{
    static const QRegularExpression name(QStringLiteral("\\A[\\p{L}\\p{N} ._+,\\-]{1,120}\\z"));
    const bool valid = !family.trimmed().isEmpty() && family == family.trimmed()
        && name.match(family).hasMatch() && std::isfinite(sizePt) && sizePt >= 8 && sizePt <= 36;
    if (!valid && error) {
        *error = QStringLiteral("ODT: укажите имя шрифта без управляющих символов/кода "
                                "(до 120 символов) и кегль 8–36 пт.");
    }
    return valid;
}

OdtTextOptions OdtTextOptions::load(const QSettings& settings)
{
    OdtTextOptions result;
    const QString enabled = settings.value(QStringLiteral("export/odtText/enabled"), false).toString();
    if (enabled != QStringLiteral("true") && enabled != QStringLiteral("false")
        && enabled != QStringLiteral("0") && enabled != QStringLiteral("1")) { return {}; }
    result.enabled = enabled == QStringLiteral("true") || enabled == QStringLiteral("1");
    result.family = settings.value(QStringLiteral("export/odtText/family"), result.family).toString();
    bool ok = false;
    result.sizePt = settings.value(QStringLiteral("export/odtText/sizePt"), result.sizePt).toDouble(&ok);
    return ok && result.isValid() ? result : OdtTextOptions{};
}

void OdtTextOptions::save(QSettings& settings) const
{
    const auto value = isValid() ? *this : OdtTextOptions{};
    settings.setValue(QStringLiteral("export/odtText/enabled"), value.enabled);
    settings.setValue(QStringLiteral("export/odtText/family"), value.family);
    settings.setValue(QStringLiteral("export/odtText/sizePt"), value.sizePt);
}
