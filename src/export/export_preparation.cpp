#include "export_preparation.h"
#include "document/markdown_fences.h"
#include "preview/mermaid_renderer.h"
#include "preview/svg_text.h"

#include <QDir>
#include <QImage>
#include <QPainter>
#include <QSaveFile>
#include <QSvgRenderer>
#include <QUrl>
#include <QtMath>
#include <cmath>

ExportPreparation::ExportPreparation(QString source, QString directory, bool vector,
                                     QString program, DiagramOptions options)
    : m_source(std::move(source)), m_directory(std::move(directory)), m_vector(vector),
      m_program(std::move(program)), m_options(options)
{
    if (m_options.maximumWidthMm == 0) {
        m_options.maximumWidthMm = 160;
    }
}

void ExportPreparation::run()
{
    const auto cancelled = [this] { return isInterruptionRequested(); };
    MermaidRenderer renderer;
    const auto blocks = MarkdownFences::parse(m_source);
    struct Replacement { qsizetype start; qsizetype length; QString text; };
    QList<Replacement> replacements;
    int index = 0;
    qint64 remainingPixels = 32 * 1024 * 1024;
    for (const auto& block : blocks) {
        if (cancelled()) {
            return;
        }
        if (block.language.compare(QStringLiteral("mermaid"), Qt::CaseInsensitive) != 0) {
            continue;
        }
        ++index;
        MermaidResult diagram;
        if (!block.closed) {
            diagram.error = QStringLiteral("Mermaid: незакрытое ограждение.");
        } else if (index > MarkdownFences::MaximumDiagrams) {
            diagram.error = QStringLiteral("Mermaid: лимит %1 диаграмм на документ.")
                .arg(MarkdownFences::MaximumDiagrams);
        } else {
            diagram = renderer.render(block.source, m_program, m_options.dark, cancelled);
        }
        if (cancelled()) {
            return;
        }
        QString path;
        if (diagram.error.isEmpty() && !diagram.svg.isEmpty()) {
            QSvgRenderer svg(diagram.svg);
            const QSizeF natural = svg.viewBoxF().size();
            if (!svg.isValid() || natural.width() <= 0 || natural.height() <= 0
                || !std::isfinite(natural.width()) || !std::isfinite(natural.height())) {
                diagram.error = QStringLiteral("Mermaid: некорректные размеры SVG.");
            } else {
                path = QDir(m_directory).filePath(QStringLiteral("mermaid-%1.").arg(index)
                                                + (m_vector ? QStringLiteral("svg") : QStringLiteral("png")));
                QSaveFile file(path);
                bool saved = file.open(QIODevice::WriteOnly);
                if (saved && m_vector) {
                    saved = file.write(diagram.svg) == diagram.svg.size();
                } else if (saved) {
                    qreal pixelWidth = qMin(natural.width() * (m_options.dpi / 96.0),
                                            m_options.maximumWidthMm / 25.4 * m_options.dpi);
                    if (m_options.maximumHeightMm > 0) {
                        pixelWidth = qMin(pixelWidth, m_options.maximumHeightMm / 25.4
                            * m_options.dpi * natural.width() / natural.height());
                    }
                    const qreal pixelHeight = pixelWidth * natural.height() / natural.width();
                    const double fontSize = SvgText::minimumExplicitFontSize(diagram.svg);
                    const double points = fontSize * pixelWidth / natural.width()
                                          / m_options.dpi * 72.0;
                    if (fontSize > 0 && points < 8.0) {
                        result.warnings.append(QStringLiteral("Диаграмма %1: подписи не более %2 пт "
                            "при выбранной области изображения (ориентир 8 пт). "
                            "Выберите большую страницу, уменьшите поля или измените "
                            "компоновку исходной схемы. Повышение DPI не увеличивает кегль.")
                            .arg(index).arg(points, 0, 'f', 1));
                    }
                    if (!std::isfinite(pixelHeight) || pixelWidth > 16384 || pixelHeight > 16384
                        || pixelWidth * pixelHeight > 16 * 1024 * 1024) {
                        diagram.error = QStringLiteral("Mermaid: слишком большое изображение для выбранного DPI.");
                        saved = false;
                    } else {
                        const QSize size(qMax(1, qCeil(pixelWidth)), qMax(1, qCeil(pixelHeight)));
                        const qint64 pixels = qint64(size.width()) * size.height();
                        if (pixels > remainingPixels) {
                            diagram.error = QStringLiteral("Mermaid: лимит памяти изображений экспорта.");
                            saved = false;
                        } else {
                            remainingPixels -= pixels;
                            QImage image(size, QImage::Format_ARGB32_Premultiplied);
                            image.fill(m_options.dark ? QColor("#1f2937") : Qt::white);
                            image.setDotsPerMeterX(qRound(m_options.dpi / 0.0254));
                            image.setDotsPerMeterY(qRound(m_options.dpi / 0.0254));
                            QPainter painter(&image);
                            svg.render(&painter, QRectF(QPointF(), size));
                            painter.end();
                            saved = image.save(&file, "PNG");
                        }
                    }
                }
                if (!saved || !file.commit()) {
                    if (diagram.error.isEmpty()) {
                        diagram.error = QStringLiteral("Mermaid: не удалось записать изображение.");
                    }
                }
            }
        }
        if (!diagram.error.isEmpty()) {
            const QString error = QStringLiteral("Диаграмма %1: %2").arg(index).arg(diagram.error);
            if (!m_options.keepSourceOnError) {
                result.error = error;
                return;
            }
            result.warnings.append(error);
            continue;
        }
        const QString image = block.prefix + QStringLiteral("![Диаграмма Mermaid %1](<%2>)\n")
            .arg(index).arg(QString::fromUtf8(QUrl::fromLocalFile(path).toEncoded()))
            + block.continuationPrefix + QLatin1Char('\n') + block.continuationPrefix
            + QStringLiteral("*Диаграмма Mermaid %1*\n").arg(index)
            + block.continuationPrefix + QLatin1Char('\n');
        replacements.append({block.start, block.end - block.start, image});
    }
    result.markdown = m_source;
    for (auto it = replacements.crbegin(); it != replacements.crend(); ++it) {
        result.markdown.replace(it->start, it->length, it->text);
    }
}
