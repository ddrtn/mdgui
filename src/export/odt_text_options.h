#pragma once

#include <QString>

class QSettings;

struct OdtTextOptions {
    bool enabled = false;
    QString family = QStringLiteral("DejaVu Serif");
    double sizePt = 12;
    bool isValid(QString* error = nullptr) const;
    static OdtTextOptions load(const QSettings& settings);
    void save(QSettings& settings) const;
    bool operator==(const OdtTextOptions&) const = default;
};
