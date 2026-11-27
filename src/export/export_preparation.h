#pragma once

#include "odt_math.h"
#include "mathml_export.h"

#include <QByteArray>
#include <QThread>
#include <QStringList>

struct DiagramOptions {
    enum class OverflowPolicy { Automatic, Warn, Paginate };
    bool dark = false;
    int dpi = 150;
    // PDF/ODT/Typst: zero selects the page area. HTML: zero selects 160 mm.
    // EPUB/FB2 use an independent screen profile; explicit mm caps are rejected.
    double maximumWidthMm = 0;
    // Zero selects the default height constraint for the output format.
    double maximumHeightMm = 0;
    bool keepSourceOnError = false;
    // Automatic: PDF/XeLaTeX, ODT and ebooks use fragments; HTML/Typst warn.
    OverflowPolicy overflow = OverflowPolicy::Automatic;
};

struct PreparedExport {
    QString markdown;
    QString error;
    QStringList warnings;
    // Exact generated URLs, plain captions and (ebooks only) CSS pixel widths.
    // Data, never executable code.
    QByteArray figureManifest;
    // Generated math URLs, CSS-pixel width/height/descent and display flag; never code.
    QByteArray mathManifest;
    QByteArray odtMathManifest;
    QList<OdtMathFormula> odtMath;
    QByteArray mathmlManifest;
    QList<MathmlFormula> mathml;
};

// Owns its renderer and temporary resources; no GUI work is performed here.
class ExportPreparation : public QThread {
public:
    enum class MathMode { Png, VectorPdf, EditableOdt, Mathml };
    ExportPreparation(QString source, QString directory, bool vector,
                      QString program, DiagramOptions options, bool reflowable = false,
                      MathMode mathMode = MathMode::Png);
    PreparedExport result;

protected:
    void run() override;

private:
    QString m_source;
    QString m_directory;
    bool m_vector;
    QString m_program;
    DiagramOptions m_options;
    bool m_reflowable;
    MathMode m_mathMode;
};
