#pragma once

#include <QStringView>

struct DocumentStatistics {
    qsizetype words = 0;
    qsizetype characters = 0;
    qsizetype lines = 1;

    // Count Markdown source, not rendered text. Characters are Unicode code points;
    // words are runs of letters/numbers, with combining marks kept inside a word.
    static DocumentStatistics fromText(QStringView text);
};
