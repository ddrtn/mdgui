#include "page_options.h"

#include <cmath>

QSizeF PageOptions::sizeMm() const
{
    QSizeF size;
    switch (paper) {
    case Paper::A4: size = QSizeF(210, 297); break;
    case Paper::A3: size = QSizeF(297, 420); break;
    case Paper::A5: size = QSizeF(148, 210); break;
    case Paper::Letter: size = QSizeF(215.9, 279.4); break;
    case Paper::Custom: size = QSizeF(widthMm, heightMm); break;
    }
    return landscape ? QSizeF(size.height(), size.width()) : size;
}

QSizeF PageOptions::contentSizeMm() const
{
    const QSizeF size = sizeMm();
    return QSizeF(size.width() - leftMm - rightMm, size.height() - topMm - bottomMm);
}

bool PageOptions::isValid(QString* error) const
{
    const auto bounded = [](double value, double minimum, double maximum) {
        return std::isfinite(value) && value >= minimum && value <= maximum;
    };
    const bool valid = paper >= Paper::A4 && paper <= Paper::Custom
        && bounded(widthMm, 50, 500) && bounded(heightMm, 50, 500)
        && bounded(leftMm, 0, 100) && bounded(rightMm, 0, 100)
        && bounded(topMm, 0, 100) && bounded(bottomMm, 0, 100)
        && contentSizeMm().width() >= 20 && contentSizeMm().height() >= 40;
    if (!valid && error) {
        *error = QStringLiteral("Размер страницы: 50–500 мм; поля: 0–100 мм. "
                                "Оставьте область текста не менее 20 × 40 мм.");
    }
    return valid;
}
