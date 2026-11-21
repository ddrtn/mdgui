#pragma once

#include <QList>
#include <QString>

namespace MarkdownMath {
constexpr int MaximumExpressions = 128;
constexpr int MaximumLength = 4096;
struct Expression {
    qsizetype start = 0;
    qsizetype length = 0;
    QString tex;
    bool display = false;
    bool closed = true;
};

// Source offsets are shared by preview and export; code and link targets are excluded.
QList<Expression> parse(const QString& source);
// Syntax-only protection for source edits: no render limits, and link-like
// notation inside math is retained. Ignore spans starting in URL destinations.
QList<Expression> sourceExpressions(const QString& source);
} // namespace MarkdownMath
