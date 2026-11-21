#pragma once

#include "source_edit.h"
#include <QList>
#include <QString>
#include <QUrl>

namespace DocumentLinks {
struct Link {
    int start = 0;
    int length = 0;
    QUrl url;
    bool image = false;
};

// Source spans are validated with Qt's Markdown importer, without serializing
// its output. Code, math, comments and invalid link syntax stay untouched.
QList<Link> relativeLinks(const QString& source);
QString decoded(const QString& source, bool markdownEscapes = true);
QString encoded(QUrl url, const QString& relativePath);
} // namespace DocumentLinks
