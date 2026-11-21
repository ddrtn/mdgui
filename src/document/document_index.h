#pragma once

#include <QList>
#include <QString>

class QTextDocument;

// UTF-16 source offsets, never offsets in a serialized preview.
class DocumentIndex {
public:
    struct Block {
        int start = 0;
        int end = 0;
    };
    struct Heading {
        int start = 0;
        int end = 0;
        int level = 0;
        QString title;
        int previewPosition = -1;
    };

    static DocumentIndex build(const QString& source);
    void bindPreview(const QTextDocument& document);
    int sectionAt(int sourcePosition) const;
    QString source;
    QList<Block> blocks;
    QList<Heading> headings;
};
