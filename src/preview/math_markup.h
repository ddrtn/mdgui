#pragma once

#include "document/markdown_math.h"

#include <QHash>
#include <QTextFormat>
#include <functional>

class QTextDocument;
struct PreviewRequest;

namespace MathMarkup {
constexpr int SourceProperty = QTextFormat::UserProperty + 81;
constexpr int ErrorProperty = QTextFormat::UserProperty + 82;
struct AnnotatedSource {
    QString markdown;
    QHash<QString, MarkdownMath::Expression> expressions;
};
AnnotatedSource annotate(const QString& source);
bool decorate(QTextDocument& document, const PreviewRequest& request,
              const AnnotatedSource& source, const std::function<bool()>& cancelled);
} // namespace MathMarkup
