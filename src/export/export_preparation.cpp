#include "export_preparation.h"
#include "diagram_pages.h"
#include "math_pdf.h"
#include "document/markdown_fences.h"
#include "document/markdown_math.h"
#include "preview/math_renderer.h"
#include "preview/mermaid_renderer.h"
#include "preview/svg_text.h"

#include <QDir>
#include <QCryptographicHash>
#include <QFile>
#include <QHash>
#include <QImage>
#include <QPainter>
#include <QSaveFile>
#include <QSvgRenderer>
#include <QUrl>
#include <QUuid>
#include <QtMath>
#include <cmath>
#include <algorithm>

ExportPreparation::ExportPreparation(QString source, QString directory, bool vector,
                                     QString program, DiagramOptions options, bool reflowable,
                                     MathMode mathMode)
    : m_source(std::move(source)), m_directory(std::move(directory)), m_vector(vector),
      m_program(std::move(program)), m_options(options), m_reflowable(reflowable),
      m_mathMode(mathMode)
{
    if (m_reflowable) {
        // Virtual 640x960 CSS-pixel reading area, with 80 pixels for a caption.
        // These units reuse the crop planner, not a physical ebook page size.
        m_options.maximumWidthMm = 640.0 / 96 * 25.4;
        m_options.maximumHeightMm = 880.0 / 96 * 25.4;
    } else if (m_options.maximumWidthMm == 0) {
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
    qint64 remainingPdfBytes = 32 * 1024 * 1024;
    const auto math = MarkdownMath::parse(m_source);
    if (math.size() > MarkdownMath::MaximumExpressions) {
        result.error = QStringLiteral("Формула: лимит 128 формул на документ.");
        return;
    }
    int mathIndex = 0;
    const bool vectorMath = m_mathMode == MathMode::VectorPdf;
    const QString markerPrefix = QStringLiteral("mdgui-math-")
        + QUuid::createUuid().toString(QUuid::WithoutBraces) + QLatin1Char('-');
    for (const auto& expression : math) {
        if (cancelled()) { return; }
        if (!expression.closed) {
            result.error = QStringLiteral("Формула: не закрыт блок $$.");
            return;
        }
        // Fixed screen typography. PNG density and PDF point sizes preserve it in print.
        constexpr qreal ratio = 300.0 / 96;
        const qreal maximumWidth = m_options.maximumWidthMm / 25.4 * 96;
        MathResult rendered;
        MathPdfResult pdf;
        if (vectorMath) {
            pdf = MathPdf::render(expression.tex, expression.display, 16, maximumWidth, cancelled);
            rendered.size = pdf.size;
            rendered.descent = pdf.descent;
            rendered.error = pdf.error;
        } else {
            rendered = MathRenderer::render(expression.tex, expression.display, 16,
                                            Qt::black, ratio, maximumWidth, cancelled);
        }
        if (!rendered.error.isEmpty()) { result.error = rendered.error; return; }
        const qint64 pixels = qint64(qCeil(rendered.size.width() * ratio))
            * qCeil(rendered.size.height() * ratio);
        if (pixels > remainingPixels || pdf.data.size() > remainingPdfBytes) {
            result.error = QStringLiteral("Формула: лимит памяти экспорта."); return;
        }
        remainingPixels -= pixels;
        remainingPdfBytes -= pdf.data.size();
        const QString path = QDir(m_directory).filePath(QStringLiteral("math-%1.").arg(++mathIndex)
            + (vectorMath ? QStringLiteral("pdf") : QStringLiteral("png")));
        QSaveFile file(path);
        bool written = file.open(QIODevice::WriteOnly);
        if (written && vectorMath) {
            written = file.write(pdf.data) == pdf.data.size();
        } else if (written) {
            QImage image(rendered.image.size(), QImage::Format_RGB32);
            image.fill(Qt::white);
            QPainter painter(&image);
            painter.drawImage(0, 0, rendered.image);
            painter.end();
            image.setDotsPerMeterX(qRound(300 / 0.0254));
            image.setDotsPerMeterY(qRound(300 / 0.0254));
            written = image.save(&file, "PNG");
        }
        if (cancelled()) { return; }
        if (!written || !file.commit()) {
            result.error = QStringLiteral("Формула: не удалось записать изображение."); return;
        }
        if (m_mathMode == MathMode::EditableOdt || m_mathMode == MathMode::Mathml) {
            QFile png(path);
            if (!png.open(QIODevice::ReadOnly)) {
                result.error = QStringLiteral("Не удалось проверить запасную формулу PNG."); return;
            }
            OdtMathFormula item;
            item.marker = markerPrefix + QString::number(mathIndex);
            item.name = QStringLiteral("formula-%1").arg(mathIndex, 2, 10, QLatin1Char('0'));
            item.tex = expression.tex;
            item.pngUrl = QUrl::fromLocalFile(path).path(QUrl::FullyEncoded);
            item.pngSha256 = QCryptographicHash::hash(png.readAll(), QCryptographicHash::Sha256);
            item.display = expression.display;
            item.widthLimited = rendered.scale < 1 - 1e-6;
            if (m_mathMode == MathMode::EditableOdt) {
                result.odtMathManifest += (item.pngUrl + QLatin1Char('\t') + item.marker
                + QLatin1Char('\t') + (item.display ? QLatin1Char('1') : QLatin1Char('0'))
                + QLatin1Char('\t') + (item.widthLimited ? QLatin1Char('0') : QLatin1Char('1'))
                + QLatin1Char('\t') + QString::fromLatin1(QUrl::toPercentEncoding(item.tex))
                + QLatin1Char('\n')).toUtf8();
                result.odtMath.append(std::move(item));
            } else {
                result.mathmlManifest += (item.pngUrl + QLatin1Char('\t') + item.marker
                    + QLatin1Char('\t') + item.name + QLatin1Char('\t')
                    + (item.display ? QLatin1Char('1') : QLatin1Char('0')) + QLatin1Char('\t')
                    + QString::fromLatin1(QUrl::toPercentEncoding(item.tex)) + QLatin1Char('\t')
                    + QString::fromLatin1(item.tex.toUtf8().toBase64()) + QLatin1Char('\n')).toUtf8();
                result.mathml.append({item.marker, item.name, item.tex, item.pngSha256, item.display});
            }
        }
        QString alternative = expression.tex.simplified();
        alternative.replace(QStringLiteral("\\"), QStringLiteral("\\\\"));
        alternative.replace(QStringLiteral("["), QStringLiteral("\\["));
        alternative.replace(QStringLiteral("]"), QStringLiteral("\\]"));
        alternative.replace(QStringLiteral("|"), QStringLiteral("\\|"));
        const QString replacement = QStringLiteral("![%1](<%2>)").arg(alternative,
            QUrl::fromLocalFile(path).path(QUrl::FullyEncoded));
        result.mathManifest += (QUrl::fromLocalFile(path).path(QUrl::FullyEncoded)
            + QStringLiteral("\t%1\t%2\t%3\t%4\n")
                .arg(rendered.size.width(), 0, 'f', 3).arg(rendered.size.height(), 0, 'f', 3)
            .arg(rendered.descent, 0, 'f', 3).arg(expression.display ? 1 : 0)).toUtf8();
        replacements.append({expression.start, expression.length, replacement});
    }
    QHash<QString, double> screenWidths;
    const auto saveRaster = [&](QSvgRenderer& svg, const QString& path, const QRectF& region,
                                double scale, QString* error) {
        const double pixelWidth = region.width() * scale;
        const double pixelHeight = region.height() * scale;
        if (!std::isfinite(pixelWidth) || !std::isfinite(pixelHeight)
            || pixelWidth <= 0 || pixelHeight <= 0 || pixelWidth > 16384 || pixelHeight > 16384
            || pixelWidth * pixelHeight > 16 * 1024 * 1024) {
            *error = QStringLiteral("Mermaid: слишком большое изображение для выбранного DPI.");
            return false;
        }
        const QSize size(qCeil(pixelWidth), qCeil(pixelHeight));
        const qint64 pixels = qint64(size.width()) * size.height();
        if (pixels > remainingPixels) {
            *error = QStringLiteral("Mermaid: лимит памяти изображений экспорта.");
            return false;
        }
        remainingPixels -= pixels;
        QImage image(size, QImage::Format_ARGB32_Premultiplied);
        if (image.isNull()) {
            *error = QStringLiteral("Mermaid: не удалось выделить память изображения.");
            return false;
        }
        image.fill(m_options.dark ? QColor("#1f2937") : Qt::white);
        image.setDotsPerMeterX(qRound(m_options.dpi / 0.0254));
        image.setDotsPerMeterY(qRound(m_options.dpi / 0.0254));
        QPainter painter(&image);
        const QRectF canvas = svg.viewBoxF();
        painter.translate(-(region.x() - canvas.x()) * scale, -(region.y() - canvas.y()) * scale);
        svg.render(&painter, QRectF(0, 0, canvas.width() * scale, canvas.height() * scale));
        painter.end();
        if (cancelled()) {
            return false;
        }
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || !image.save(&file, "PNG") || !file.commit()) {
            *error = QStringLiteral("Mermaid: не удалось записать изображение.");
            return false;
        }
        if (m_reflowable) {
            screenWidths.insert(path, region.width() * scale / m_options.dpi * 96);
        }
        return true;
    };
    for (const auto& block : blocks) {
        if (cancelled()) {
            return;
        }
        if (block.language.compare(QStringLiteral("mermaid"), Qt::CaseInsensitive) != 0) {
            continue;
        }
        ++index;
        MermaidResult diagram;
        diagram.error = MarkdownFences::diagnostic(block);
        if (!diagram.error.isEmpty()) {
            // Keep preview/export diagnostics and pre-render policy identical.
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
        QStringList parts;
        QStringList positions;
        if (diagram.error.isEmpty() && !diagram.svg.isEmpty()) {
            QSvgRenderer svg(diagram.svg);
            const QSizeF natural = svg.viewBoxF().size();
            if (!svg.isValid() || natural.width() <= 0 || natural.height() <= 0
                || !std::isfinite(natural.width()) || !std::isfinite(natural.height())) {
                diagram.error = QStringLiteral("Mermaid: некорректные размеры SVG.");
            } else {
                path = QDir(m_directory).filePath(QStringLiteral("mermaid-%1.").arg(index)
                                                + (m_vector ? QStringLiteral("svg") : QStringLiteral("png")));
                bool saved = false;
                if (m_vector) {
                    QSaveFile file(path);
                    saved = file.open(QIODevice::WriteOnly)
                        && file.write(diagram.svg) == diagram.svg.size() && file.commit();
                } else {
                    qreal pixelWidth = qMin(natural.width() * (m_options.dpi / 96.0),
                                            m_options.maximumWidthMm / 25.4 * m_options.dpi);
                    if (m_options.maximumHeightMm > 0) {
                        pixelWidth = qMin(pixelWidth, m_options.maximumHeightMm / 25.4
                            * m_options.dpi * natural.width() / natural.height());
                    }
                    const double fontSize = SvgText::minimumExplicitFontSize(diagram.svg);
                    const double points = fontSize * pixelWidth / natural.width()
                                          / m_options.dpi * 72.0;
                    const double minimumPoints = m_reflowable ? 12.0 : 8.0;
                    const bool paginate = fontSize > 0 && points < minimumPoints
                        && m_options.overflow == DiagramOptions::OverflowPolicy::Paginate;
                    if (fontSize > 0 && points < minimumPoints && !paginate) {
                        result.warnings.append(m_reflowable
                            ? QStringLiteral("Диаграмма %1: подписи около %2 CSS px в экранном "
                                "ориентире 640×960 px (цель 16 px). Включите крупные фрагменты "
                                "или увеличьте изображение в читалке. DPI не увеличивает подписи.")
                                .arg(index).arg(points / 72 * 96, 0, 'f', 1)
                            : QStringLiteral("Диаграмма %1: подписи не более %2 пт "
                            "при выбранной области изображения (ориентир 8 пт). "
                            "Требуется компактная компоновка или разбиение схемы на части "
                            "для базовой книжной A4. Повышение DPI не увеличивает кегль.")
                            .arg(index).arg(points, 0, 'f', 1));
                    }
                    saved = saveRaster(svg, path, svg.viewBoxF(), pixelWidth / natural.width(), &diagram.error);
                    if (saved && paginate) {
                        const auto plan = DiagramPages::prepare(diagram.svg, m_options.maximumWidthMm,
                            m_options.maximumHeightMm, m_reflowable ? 12.3 : 8.2);
                        diagram.error = plan.error;
                        saved = plan.error.isEmpty();
                        for (const auto& region : plan.regions) {
                            if (cancelled()) {
                                return;
                            }
                            const QString part = QDir(m_directory).filePath(QStringLiteral("mermaid-%1-part-%2.png")
                                                                            .arg(index).arg(parts.size() + 1));
                            if (!saveRaster(svg, part, region,
                                plan.millimetersPerUnit / 25.4 * m_options.dpi, &diagram.error)) {
                                saved = false;
                                break;
                            }
                            parts.append(part);
                            positions.append(DiagramPages::positionDescription(svg.viewBoxF(), region));
                        }
                    }
                }
                if (!saved) {
                    if (diagram.error.isEmpty()) {
                        diagram.error = QStringLiteral("Mermaid: не удалось записать изображение.");
                    }
                }
            }
        }
        if (cancelled()) {
            return;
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
        const QString overviewCaption = parts.isEmpty() ? QStringLiteral("Диаграмма Mermaid %1").arg(index)
            : QStringLiteral("Диаграмма Mermaid %1 — обзор. Далее крупные области с подписями и узлами; "
                             "X/Y — проценты ширины/высоты обзора. Все связи видны на обзоре.").arg(index);
        const auto url = [](const QString& filename) {
            // Pandoc decodes escaped filesystem paths, but not escaped file://
            // URLs. The latter silently lose images in Unicode/spaced folders.
            return QUrl::fromLocalFile(filename).path(QUrl::FullyEncoded);
        };
        const auto registerFigure = [&](const QString& filename, const QString& caption) {
            const QString width = m_reflowable
                ? QLatin1Char('\t') + QString::number(screenWidths.value(filename), 'f', 3) : QString();
            result.figureManifest += (url(filename) + QLatin1Char('\t') + caption + width
                                      + QLatin1Char('\n')).toUtf8();
        };
        registerFigure(path, overviewCaption);
        QString image = block.prefix + QStringLiteral("![Диаграмма Mermaid %1](<%2>)\n")
            .arg(index).arg(url(path))
            + block.continuationPrefix + QLatin1Char('\n') + block.continuationPrefix
            + QStringLiteral("*%1*\n").arg(overviewCaption)
            + block.continuationPrefix + QLatin1Char('\n');
        for (qsizetype part = 0; part < parts.size(); ++part) {
            const QString caption = QStringLiteral("Диаграмма Mermaid %1 — фрагмент %2/%3")
                .arg(index).arg(part + 1).arg(parts.size()) + QStringLiteral(". ") + positions.at(part);
            registerFigure(parts.at(part), caption);
            image += block.continuationPrefix + QStringLiteral("![%1](<%2>)\n").arg(caption,
                url(parts.at(part)))
                + block.continuationPrefix + QLatin1Char('\n') + block.continuationPrefix
                + QStringLiteral("*%1*\n").arg(caption) + block.continuationPrefix + QLatin1Char('\n');
        }
        replacements.append({block.start, block.end - block.start, image});
    }
    if (m_reflowable && !result.figureManifest.isEmpty()) {
        result.warnings.prepend(QStringLiteral("EPUB/FB2: экранный ориентир 640×960 CSS px, "
            "при разбиении подписи фрагментов около 16,4 px; это не фиксированная страница. "
            "Читалка может уменьшить изображения и разнести подпись. "
            "При мелком тексте откройте изображение с увеличением."));
    }
    result.markdown = m_source;
    std::sort(replacements.begin(), replacements.end(), [](const auto& left, const auto& right) {
        return left.start < right.start;
    });
    for (auto it = replacements.crbegin(); it != replacements.crend(); ++it) {
        result.markdown.replace(it->start, it->length, it->text);
    }
}
