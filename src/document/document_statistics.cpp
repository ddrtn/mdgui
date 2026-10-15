#include "document_statistics.h"

#include <QChar>

DocumentStatistics DocumentStatistics::fromText(QStringView text)
{
    DocumentStatistics result;
    bool inWord = false;
    for (qsizetype i = 0; i < text.size(); ++i) {
        char32_t point = text.at(i).unicode();
        if (text.at(i).isHighSurrogate() && i + 1 < text.size()
            && text.at(i + 1).isLowSurrogate()) {
            point = QChar::surrogateToUcs4(text.at(i), text.at(i + 1));
            ++i;
        }
        ++result.characters;
        if (point == '\n') {
            ++result.lines;
        }
        if (QChar::isLetterOrNumber(point)) {
            if (!inWord) {
                ++result.words;
            }
            inWord = true;
        } else if (!QChar::isMark(point) || !inWord) {
            inWord = false;
        }
    }
    return result;
}
