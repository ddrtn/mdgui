#pragma once

#include <QByteArray>
#include <QThread>
#include <QStringList>

struct DiagramOptions {
    enum class OverflowPolicy { Automatic, Warn, Paginate };
    bool dark = false;
    int dpi = 150;
    // Zero: use the PDF/ODT page area, or 160 mm for other formats.
    double maximumWidthMm = 0;
    // Zero means no page-height constraint (reflowable formats).
    double maximumHeightMm = 0;
    bool keepSourceOnError = false;
    // Automatic: PDF/XeLaTeX and ODT use readable fragments; other paths warn.
    OverflowPolicy overflow = OverflowPolicy::Automatic;
};

struct PreparedExport {
    QString markdown;
    QString error;
    QStringList warnings;
    // Exact generated image URLs and plain captions; data, never executable code.
    QByteArray figureManifest;
};

// Owns its renderer and temporary resources; no GUI work is performed here.
class ExportPreparation : public QThread {
public:
    ExportPreparation(QString source, QString directory, bool vector,
                      QString program, DiagramOptions options);
    PreparedExport result;

protected:
    void run() override;

private:
    QString m_source;
    QString m_directory;
    bool m_vector;
    QString m_program;
    DiagramOptions m_options;
};
