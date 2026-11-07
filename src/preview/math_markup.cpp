#include "math_markup.h"
#include "math_renderer.h"
#include "preview_worker.h"

#include <QCryptographicHash>
#include <QFontMetricsF>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <algorithm>

MathMarkup::AnnotatedSource MathMarkup::annotate(const QString& source)
{
    AnnotatedSource result;
    result.markdown = source;
    const auto expressions = MarkdownMath::parse(source);
    if (expressions.isEmpty()) { return result; }
    QString prefix = QStringLiteral("MDGUIMATH")
        + QString::fromLatin1(QCryptographicHash::hash(source.toUtf8(), QCryptographicHash::Sha256).toHex());
    while (source.contains(prefix)) { prefix += QLatin1Char('Q'); }
    for (qsizetype i = expressions.size(); i > 0; --i) {
        const auto& expression = expressions.at(i - 1);
        const QString token = prefix + QString::number(i) + QStringLiteral("END");
        result.expressions.insert(token, expression);
        result.markdown.replace(expression.start, expression.length, token);
    }
    return result;
}

bool MathMarkup::decorate(QTextDocument& document, const PreviewRequest& request,
                          const AnnotatedSource& source, const std::function<bool()>& cancelled)
{
    int index = 0;
    qint64 remainingPixels = 16 * 1024 * 1024;
    const qreal fontPixels = request.font.pixelSize() > 0 ? request.font.pixelSize()
        : request.font.pointSizeF() * request.dpiY / 72;
    QImage metricsDevice(1, 1, QImage::Format_ARGB32);
    metricsDevice.setDotsPerMeterY(qRound(request.dpiY / 0.0254));
    // Computer Modern's x-height is 0.430555 em. Match the visible text size;
    // nominally equal em sizes make Cyrillic subscripts almost unreadable at 96 DPI.
    const qreal textXHeight = QFontMetricsF(request.font, &metricsDevice).xHeight();
    const qreal matchingPixels = qCeil(qBound(fontPixels, textXHeight / 0.430555, fontPixels * 1.5));
    const qreal mathPixels = qMax(fontPixels, qMin(qreal(96), matchingPixels));
    auto tokens = source.expressions.keys();
    std::sort(tokens.begin(), tokens.end(), [&source](const auto& left, const auto& right) {
        return source.expressions.value(left).start < source.expressions.value(right).start;
    });
    for (const auto& token : tokens) {
        if (cancelled()) { return false; }
        QTextCursor cursor = document.find(token);
        if (cursor.isNull()) { continue; }
        const auto expression = source.expressions.value(token);
        MathResult rendered;
        if (!expression.closed) {
            rendered.error = QStringLiteral("Формула: не закрыт блок $$.");
        } else if (++index > MarkdownMath::MaximumExpressions) {
            rendered.error = QStringLiteral("Формула: лимит 128 формул на документ.");
        } else {
            rendered = MathRenderer::render(expression.tex, expression.display, qMax(qreal(5), mathPixels),
                QColor(request.dark ? "#f1f5f9" : "#17202a"), qBound(qreal(1), request.pixelRatio, qreal(4)),
                qMax(1, request.width - 48), cancelled);
            // Keep previously fitting formulas available in very narrow split views.
            if (mathPixels > fontPixels && rendered.error.contains(QStringLiteral("лимит размеров"))
                && !cancelled()) {
                rendered = MathRenderer::render(expression.tex, expression.display,
                    qMax(qreal(5), fontPixels), QColor(request.dark ? "#f1f5f9" : "#17202a"),
                    qBound(qreal(1), request.pixelRatio, qreal(4)),
                    qMax(1, request.width - 48), cancelled);
            }
        }
        const qint64 pixels = qint64(rendered.image.width()) * rendered.image.height();
        if (pixels > remainingPixels) { rendered.error = QStringLiteral("Формула: лимит памяти превью."); }
        if (!rendered.error.isEmpty()) {
            QTextCharFormat format = cursor.charFormat();
            format.setProperty(ErrorProperty, rendered.error);
            format.setToolTip(rendered.error);
            format.setForeground(QColor(request.dark ? "#fca5a5" : "#b91c1c"));
            cursor.insertText(request.source.mid(expression.start, expression.length)
                + QStringLiteral(" [%1]").arg(rendered.error), format);
            continue;
        }
        remainingPixels -= pixels;
        const QUrl url(QStringLiteral("mdgui-math:") + token);
        document.addResource(QTextDocument::ImageResource, url, rendered.image);
        if (expression.display && cursor.block().text().trimmed() == token) {
            QTextBlockFormat block = cursor.blockFormat();
            block.setAlignment(Qt::AlignHCenter);
            block.setTopMargin(8);
            block.setBottomMargin(8);
            cursor.setBlockFormat(block);
        }
        QTextImageFormat image;
        image.setName(url.toString());
        image.setWidth(rendered.size.width());
        image.setHeight(rendered.size.height());
        image.setVerticalAlignment(QTextCharFormat::AlignMiddle);
        image.setToolTip(expression.tex);
        image.setProperty(QTextFormat::ImageAltText, expression.tex);
        image.setProperty(SourceProperty, expression.tex);
        cursor.insertImage(image);
    }
    return !cancelled();
}
