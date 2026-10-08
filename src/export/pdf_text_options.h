#pragma once

#include <QString>

class QSettings;

struct PdfTextOptions {
    // Standard LaTeX article sizes; Default leaves Pandoc's template unchanged.
    enum class Size { Default = 0, Pt10 = 10, Pt11 = 11, Pt12 = 12 };
    Size size = Size::Default;
    bool isValid(QString* error = nullptr) const;
    static PdfTextOptions load(const QSettings& settings);
    void save(QSettings& settings) const;
    bool operator==(const PdfTextOptions&) const = default;
};
