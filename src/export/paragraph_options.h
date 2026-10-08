#pragma once

#include <QString>

struct ParagraphOptions {
    enum class Alignment { Left, Justify, Center, Right };
    // Opt-in: existing exports keep the converter's paragraph styles unchanged.
    bool enabled = false;
    Alignment alignment = Alignment::Left;
    double firstLineMm = 0;
    double beforePt = 0;
    double afterPt = 6;
    double lineSpacing = 1.2;
    bool isValid(QString* error = nullptr) const;
    bool operator==(const ParagraphOptions&) const = default;
};
