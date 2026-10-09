#pragma once

#include "page_options.h"
#include "paragraph_options.h"
#include "html_text_options.h"
#include "epub_text_options.h"
#include <QByteArray>

namespace HtmlStyles {
// Self-contained, print-only header. Invalid page values produce no CSS.
QByteArray printHeader(const PageOptions& page);
// Targets only wrappers created by the trusted HTML paragraph filter.
// Disabled or invalid profiles produce no extra styling.
QByteArray paragraphHeader(const ParagraphOptions& paragraph);
// Same scoped paragraphs as paragraphHeader; independent, opt-in typography.
// The validated family is quoted as one name, not treated as arbitrary CSS.
QByteArray textHeader(const HtmlTextOptions& text);
// EPUB chapter sections require a scoped wrapper selector without body >.
// Does not impose paper size or replace the writer's default ebook stylesheet.
QByteArray epubParagraphHeader(const ParagraphOptions& paragraph);
// Advisory ebook typography, scoped inside chapter sections; no embedded fonts.
QByteArray epubTextHeader(const EpubTextOptions& text);
} // namespace HtmlStyles
