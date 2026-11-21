#pragma once

#include <QString>

struct SourceEdit {
    int start = 0;
    int length = 0;
    QString replacement;
};
