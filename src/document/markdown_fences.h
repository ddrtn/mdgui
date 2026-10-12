#pragma once

#include <QList>
#include <QString>

namespace MarkdownFences {
constexpr int MaximumDiagrams = 32;
struct Block {
    qsizetype start = 0;
    qsizetype end = 0;
    qsizetype infoStart = 0;
    qsizetype infoEnd = 0;
    QString language;
    QString source;
    QString prefix;
    QString continuationPrefix;
    bool closed = false;
};

// Source offsets allow consumers to replace fences without round-tripping Markdown.
QList<Block> parse(const QString& source);
// Pre-render checks shared by preview/export, not a Mermaid syntax validator.
QString diagnostic(const Block& block);
} // namespace MarkdownFences
