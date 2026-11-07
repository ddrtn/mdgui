#pragma once

#include <QTextDocument>
#include <functional>

namespace ImageMarkup {
// Work around Qt importing each text fragment of an image caption as another image.
// Only the display copy is normalized; the source and intentionally repeated images stay intact.
bool setMarkdown(QTextDocument& document, const QString& source,
                 QTextDocument::MarkdownFeatures features, const std::function<bool()>& cancelled);
} // namespace ImageMarkup
