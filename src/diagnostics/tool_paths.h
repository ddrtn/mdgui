#pragma once
#include <QString>
class QSettings;

// Empty values retain automatic discovery. Explicit paths never fall back.
struct ToolPaths {
    QString pandoc;
    QString pdfEngine;
    QString mermaid;
    static ToolPaths read(QSettings& settings);
    QString validate() const;
    bool save(QSettings& settings) const;
    QString resolvedPandoc() const;
    QString resolvedPdfEngine() const;
};
