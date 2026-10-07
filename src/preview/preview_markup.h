#pragma once

#include <QHash>
#include <QString>
#include <QTextFormat>
#include <functional>

class QTextDocument;
class MermaidRenderer;
struct PreviewRequest;

namespace PreviewMarkup {
constexpr int TokenProperty = QTextFormat::UserProperty + 61;
constexpr int DiagramSvgResource = 101;
struct AnnotatedSource { QString markdown; QHash<QString, QString> languages; };

// Unique fence language tags preserve boundaries lost by Qt between adjacent fences.
AnnotatedSource annotateFences(const QString& source);
bool decorate(QTextDocument& document, const PreviewRequest& request,
              const QHash<QString, QString>& languages, MermaidRenderer& renderer,
              const std::function<bool()>& cancelled);
} // namespace PreviewMarkup
