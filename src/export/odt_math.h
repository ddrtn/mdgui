#pragma once

#include <QByteArray>
#include <QList>
#include <QStringList>
#include <functional>

struct OdtMathFormula {
    QString marker;
    QString name;
    QString tex;
    QString pngUrl;
    QByteArray pngSha256;
    bool display = false;
    bool widthLimited = false;
};

namespace OdtMath {
// Only a job-owned Pandoc package is accepted. Failed/cancelled edits discard
// the ZIP transaction. Source TeX is a snapshot, never reconstructed from Math.
QString apply(const QString& path, const QList<OdtMathFormula>& formulas,
              const QByteArray& sourceSha256, QStringList* warnings,
              const std::function<bool()>& cancelled);
}
