#include "preview_markup.h"
#include "code_tokens.h"
#include "mermaid_renderer.h"
#include "preview_worker.h"
#include "document/markdown_fences.h"

#include <QCryptographicHash>
#include <QImage>
#include <QPainter>
#include <QRegularExpression>
#include <QSvgRenderer>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextTable>
#include <QtMath>
#include <cmath>

namespace PreviewMarkup {
AnnotatedSource annotateFences(const QString& source)
{
    AnnotatedSource result;
    result.markdown = source;
    const QString prefix = QStringLiteral("mdgui-fence-")
        + QString::fromLatin1(QCryptographicHash::hash(source.toUtf8(), QCryptographicHash::Sha256)
                                 .toHex().left(16)) + QLatin1Char('-');
    const auto blocks = MarkdownFences::parse(source);
    for (qsizetype index = blocks.size(); index > 0; --index) {
        const auto& block = blocks.at(index - 1);
        const QString tag = prefix + QString::number(index - 1);
        result.fences.insert(tag, block);
        if (block.language.compare(QStringLiteral("mermaid"), Qt::CaseInsensitive) == 0
            && block.source.trimmed().isEmpty()) {
            // Qt may omit empty code blocks, including their language metadata.
            // Seed only the display copy; the original snapshot remains empty.
            // Reverse-order edits keep all original fence offsets valid.
            const qsizetype newline = source.indexOf(QLatin1Char('\n'), block.infoEnd);
            const QString seed = block.continuationPrefix + MarkdownFences::diagnostic(block)
                + QLatin1Char('\n');
            if (newline < 0) {
                result.markdown += QLatin1Char('\n') + seed;
            } else {
                result.markdown.insert(newline + 1, seed);
            }
        }
        result.markdown.replace(block.infoStart, block.infoEnd - block.infoStart, tag);
    }
    return result;
}

namespace {
QTextCharFormat tokenFormat(CodeTokens::Kind kind, bool dark)
{
    QTextCharFormat format;
    format.setProperty(TokenProperty, static_cast<int>(kind));
    switch (kind) {
    case CodeTokens::Keyword:
        format.setForeground(QColor(dark ? "#c4b5fd" : "#7042a1"));
        format.setFontWeight(QFont::Bold);
        break;
    case CodeTokens::String:
        format.setForeground(QColor(dark ? "#86efac" : "#206238"));
        break;
    case CodeTokens::Comment:
        format.setForeground(QColor(dark ? "#a3b3be" : "#596b76"));
        format.setFontItalic(true);
        break;
    case CodeTokens::Number:
        format.setForeground(QColor(dark ? "#fdba74" : "#a34d00"));
        break;
    case CodeTokens::Directive:
    case CodeTokens::Tag:
        format.setForeground(QColor(dark ? "#7dd3fc" : "#006b8c"));
        break;
    }
    return format;
}

bool formatTables(QTextFrame* frame, bool dark, const std::function<bool()>& cancelled)
{
    if (auto* table = qobject_cast<QTextTable*>(frame)) {
        const QColor border(dark ? "#728596" : "#8795a2");
        QTextTableFormat format = table->format();
        format.setBorder(1);
        format.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
        format.setBorderBrush(border);
        format.setBorderCollapse(true);
        format.setCellSpacing(0);
        format.setCellPadding(6);
        // GitHub Markdown tables always start with a header row; Qt stores its
        // bold text but does not consistently set this table-level property.
        format.setHeaderRowCount(1);
        table->setFormat(format);
        for (int row = 0; row < table->rows(); ++row) {
            if (cancelled()) {
                return false;
            }
            for (int column = 0; column < table->columns(); ++column) {
                auto cell = table->cellAt(row, column);
                auto cellFormat = cell.format().toTableCellFormat();
                cellFormat.setBorder(1);
                cellFormat.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
                cellFormat.setBorderBrush(border);
                cellFormat.setPadding(6);
                if (row < format.headerRowCount()) {
                    cellFormat.setBackground(QColor(dark ? "#263340" : "#eaf0f6"));
                }
                cell.setFormat(cellFormat);
            }
        }
    }
    for (auto* child : frame->childFrames()) {
        if (!formatTables(child, dark, cancelled)) {
            return false;
        }
    }
    return !cancelled();
}
} // namespace

bool decorate(QTextDocument& document, const PreviewRequest& request,
              const AnnotatedSource& annotated, MermaidRenderer& renderer,
              const std::function<bool()>& cancelled)
{
    if (!formatTables(document.rootFrame(), request.dark, cancelled)) {
        return false;
    }
    int diagramIndex = 0;
    qint64 remainingPixels = 8 * 1024 * 1024;
    for (QTextBlock block = document.begin(); block.isValid();) {
        if (cancelled()) {
            return false;
        }
        if (!block.blockFormat().hasProperty(QTextFormat::BlockCodeLanguage)) {
            block = block.next();
            continue;
        }
        const QString tag = block.blockFormat().stringProperty(QTextFormat::BlockCodeLanguage);
        const auto fence = annotated.fences.constFind(tag);
        const bool knownFence = fence != annotated.fences.cend();
        const QString language = knownFence ? fence->language : tag;
        QTextBlock end = block;
        while (end.next().isValid()
               && end.next().blockFormat().hasProperty(QTextFormat::BlockCodeLanguage)
               && end.next().blockFormat().stringProperty(QTextFormat::BlockCodeLanguage) == tag) {
            end = end.next();
        }
        const QTextBlock next = end.next();
        if (knownFence && language.compare(QStringLiteral("mermaid"), Qt::CaseInsensitive) == 0) {
            // Qt is only the display representation. Preserve the shared parser's
            // source snapshot and closure state, just as export preparation does.
            const QString& source = fence->source;
            MermaidResult result;
            ++diagramIndex;
            result.error = MarkdownFences::diagnostic(*fence);
            if (!result.error.isEmpty()) {
                // No process/cache lookup for an incomplete or empty diagram.
            } else if (diagramIndex > MarkdownFences::MaximumDiagrams) {
                result.error = QStringLiteral("Mermaid: лимит %1 диаграмм на документ.")
                    .arg(MarkdownFences::MaximumDiagrams);
            } else {
                result = renderer.render(source, request.mermaidProgram, request.dark, cancelled);
            }
            if (cancelled()) {
                return false;
            }
            if (!result.svg.isEmpty()) {
                QSvgRenderer svg(result.svg);
                const QSizeF natural = svg.viewBoxF().size();
                if (!svg.isValid() || natural.width() <= 0 || natural.height() <= 0
                    || !std::isfinite(natural.width()) || !std::isfinite(natural.height())) {
                    result.error = QStringLiteral("Mermaid: некорректные размеры SVG.");
                } else {
                    const qreal fit = qMin(qreal(1), qMax(1, request.width - 40) / natural.width());
                    QSizeF display = natural * fit;
                    if (display.height() > 4096) {
                        display *= 4096 / display.height();
                    }
                    qreal ratio = qMax(qreal(1), request.pixelRatio);
                    const qreal pixels = display.width() * display.height() * ratio * ratio;
                    if (pixels > 4 * 1024 * 1024) {
                        ratio *= std::sqrt(4 * 1024 * 1024 / pixels);
                    }
                    const QSize imageSize(qMax(1, qCeil(display.width() * ratio)),
                                          qMax(1, qCeil(display.height() * ratio)));
                    const qint64 imagePixels = qint64(imageSize.width()) * imageSize.height();
                    if (imagePixels > remainingPixels) {
                        result.error = QStringLiteral("Mermaid: лимит памяти изображений (8 млн пикселей на документ).");
                    } else {
                        remainingPixels -= imagePixels;
                        QImage image(imageSize, QImage::Format_ARGB32_Premultiplied);
                        image.fill(Qt::transparent);
                        QPainter painter(&image);
                        svg.render(&painter, QRectF(QPointF(), imageSize));
                        painter.end();
                        const QUrl url(QStringLiteral("mdgui-mermaid:")
                            + QString::fromLatin1(QCryptographicHash::hash(result.svg, QCryptographicHash::Sha256).toHex()));
                        document.addResource(QTextDocument::ImageResource, url, image);
                        QUrl svgUrl(url);
                        svgUrl.setScheme(QStringLiteral("mdgui-mermaid-svg"));
                        // QTextDocument's resource cache is keyed by URL, not by type.
                        document.addResource(DiagramSvgResource, svgUrl, result.svg);
                        QTextCursor cursor(block);
                        cursor.setPosition(end.position() + end.length() - 1, QTextCursor::KeepAnchor);
                        QTextBlockFormat format = block.blockFormat();
                        format.clearProperty(QTextFormat::BlockCodeLanguage);
                        format.clearProperty(QTextFormat::BlockCodeFence);
                        format.setNonBreakableLines(false);
                        format.clearBackground();
                        cursor.setBlockFormat(format);
                        QTextImageFormat imageFormat;
                        imageFormat.setName(url.toString());
                        imageFormat.setAnchor(true);
                        imageFormat.setAnchorHref(svgUrl.toString());
                        imageFormat.setToolTip(QStringLiteral("Открыть диаграмму с масштабированием"));
                        imageFormat.setWidth(display.width());
                        imageFormat.setHeight(display.height());
                        imageFormat.setProperty(QTextFormat::ImageAltText, QStringLiteral("Диаграмма Mermaid: ") + source.left(256));
                        cursor.insertImage(imageFormat);
                    }
                }
            }
            if (!result.error.isEmpty()) {
                for (QTextBlock line = block;; line = line.next()) {
                    QTextCursor cursor(line);
                    QTextBlockFormat format = line.blockFormat();
                    format.setProperty(QTextFormat::BlockCodeLanguage, language);
                    cursor.setBlockFormat(format);
                    if (line == end) {
                        break;
                    }
                }
                QTextCursor cursor(block);
                QTextBlockFormat diagnosticBlock = cursor.blockFormat();
                diagnosticBlock.setNonBreakableLines(false);
                cursor.setBlockFormat(diagnosticBlock);
                if (source.trimmed().isEmpty()) {
                    // Replace the display seed and all empty lines with one message.
                    cursor.setPosition(end.position() + end.length() - 1, QTextCursor::KeepAnchor);
                    cursor.insertText(result.error, tokenFormat(CodeTokens::Comment, request.dark));
                } else {
                    cursor.insertText(result.error + QChar::LineSeparator,
                                      tokenFormat(CodeTokens::Comment, request.dark));
                }
            }
        } else {
            CodeTokens::State state;
            for (QTextBlock line = block;; line = line.next()) {
                if (cancelled()) {
                    return false;
                }
                QTextCursor cursor(line);
                QTextBlockFormat format = line.blockFormat();
                format.setBackground(QColor(request.dark ? "#202d38" : "#f0f4f8"));
                // Restore useful original language metadata, never synthetic tags.
                format.setProperty(QTextFormat::BlockCodeLanguage, language);
                cursor.setBlockFormat(format);
                for (const auto& span : CodeTokens::highlightLine(line.text(), language, state)) {
                    cursor.setPosition(line.position() + span.start);
                    cursor.setPosition(line.position() + span.start + span.length, QTextCursor::KeepAnchor);
                    cursor.mergeCharFormat(tokenFormat(span.kind, request.dark));
                }
                if (line == end) {
                    break;
                }
            }
        }
        block = next;
    }
    return !cancelled();
}
} // namespace PreviewMarkup
