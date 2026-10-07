#pragma once

#include <QSizeF>
#include <QString>

// Millimetres throughout; never accept converter/template fragments as settings.
struct PageOptions {
    enum class Paper { A4, A3, A5, Letter, Custom };
    Paper paper = Paper::A4;
    bool landscape = false;
    double widthMm = 210;
    double heightMm = 297;
    double leftMm = 25;
    double rightMm = 25;
    double topMm = 25;
    double bottomMm = 25;

    QSizeF sizeMm() const;
    QSizeF contentSizeMm() const;
    bool isValid(QString* error = nullptr) const;
    bool operator==(const PageOptions&) const = default;
};
