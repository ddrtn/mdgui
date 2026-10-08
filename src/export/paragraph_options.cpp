#include "paragraph_options.h"

#include <cmath>

bool ParagraphOptions::isValid(QString* error) const
{
    const auto bounded = [](double value, double minimum, double maximum) {
        return std::isfinite(value) && value >= minimum && value <= maximum;
    };
    const bool valid = alignment >= Alignment::Left && alignment <= Alignment::Right
        && bounded(firstLineMm, 0, 30) && bounded(beforePt, 0, 72)
        && bounded(afterPt, 0, 72) && bounded(lineSpacing, 1, 3);
    if (!valid && error) {
        *error = QStringLiteral("Абзац: отступ 0–30 мм, интервалы 0–72 пт, "
                                "межстрочный множитель 1–3; выберите допустимое выравнивание.");
    }
    return valid;
}
