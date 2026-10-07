#pragma once

#include <QString>
#include <QVector>

namespace CodeTokens {
enum Kind { Keyword = 1, String, Comment, Number, Directive, Tag };
struct Span { int start; int length; Kind kind; };
struct State { QString terminator; bool comment = false; };

QString canonicalLanguage(const QString& language);
QVector<Span> highlightLine(const QString& text, const QString& language, State& state);
} // namespace CodeTokens
