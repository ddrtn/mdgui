#pragma once

#include <QByteArray>
#include <QList>
#include <QStringList>
#include <QThread>
#include <functional>

struct MathmlFormula {
    QString marker;
    QString name;
    QString tex;
    QByteArray pngSha256;
    bool display = false;
};

namespace MathmlExport {
QByteArray font();
QByteArray license();
QByteArray css(bool epub);
QString finish(const QString& path, bool epub, const QList<MathmlFormula>& formulas,
               QStringList* warnings, const std::function<bool()>& cancelled);
}

class MathmlWorker : public QThread {
public:
    MathmlWorker(QString path, bool epub, QList<MathmlFormula> formulas);
    QString error;
    QStringList warnings;
protected:
    void run() override;
private:
    QString m_path;
    bool m_epub;
    QList<MathmlFormula> m_formulas;
};
