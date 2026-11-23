#pragma once

#include <QList>
#include <QString>
#include <functional>
#include <optional>

class QTextDocument;

namespace TextSearch {
struct Query {
    QString text;
    bool caseSensitive = false;
    bool wholeWords = false;
};
struct Match { int start = 0; int length = 0; };
struct Matches { QList<Match> items; bool complete = true; bool cancelled = false; };
struct Replaced { int count = 0; QString error; };

QString source(const QTextDocument& document);
bool matchesAt(const QString& source, const Query& query, int start);
std::optional<Match> find(const QString& source, const Query& query, int origin,
                          bool backwards = false, bool wrap = true);
Matches all(const QString& source, const Query& query, int maximum = 100000,
            const std::function<bool()>& cancelled = {});
Replaced replaceAll(QTextDocument& document, const Query& query, const QString& replacement,
                    int maximum = 10000);
} // namespace TextSearch
