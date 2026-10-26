#include "diagram_pages.h"

#include <QStringList>
#include <QSvgRenderer>
#include <QTransform>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace {
constexpr int maximumParts = 16;

QList<double> starts(double origin, double length, double window)
{
    QList<double> result{origin};
    while (result.last() + window < origin + length - 0.01) {
        if (result.size() >= maximumParts) {
            return {};
        }
        result.append(qMin(result.last() + window / 2, origin + length - window));
    }
    return result;
}

bool contains(const QRectF& outer, const QRectF& inner)
{
    return outer.adjusted(-0.01, -0.01, 0.01, 0.01).contains(inner);
}
} // namespace

QString DiagramPages::positionDescription(const QRectF& canvas, const QRectF& region)
{
    for (double value : {canvas.x(), canvas.y(), canvas.width(), canvas.height(),
                         region.x(), region.y(), region.width(), region.height()}) {
        if (!std::isfinite(value)) {
            return {};
        }
    }
    if (canvas.isEmpty() || region.isEmpty() || !contains(canvas, region)) {
        return {};
    }
    const auto percentage = [](double position, double origin, double length) {
        return qBound(0, qRound((position - origin) / length * 100), 100);
    };
    QStringList continuation;
    if (region.left() > canvas.left() + 0.01) {
        continuation.append(QStringLiteral("слева"));
    }
    if (region.right() < canvas.right() - 0.01) {
        continuation.append(QStringLiteral("справа"));
    }
    if (region.top() > canvas.top() + 0.01) {
        continuation.append(QStringLiteral("сверху"));
    }
    if (region.bottom() < canvas.bottom() - 0.01) {
        continuation.append(QStringLiteral("снизу"));
    }
    return QStringLiteral("X %1–%2%, Y %3–%4%")
        .arg(percentage(region.left(), canvas.left(), canvas.width()))
        .arg(percentage(region.right(), canvas.left(), canvas.width()))
        .arg(percentage(region.top(), canvas.top(), canvas.height()))
        .arg(percentage(region.bottom(), canvas.top(), canvas.height()))
        + (continuation.isEmpty() ? QString() : QStringLiteral("; продолжение: ")
                                                    + continuation.join(QStringLiteral(", ")));
}

DiagramPages::Plan DiagramPages::prepare(const QByteArray& svg, double widthMm, double heightMm,
                                        double targetPoints)
{
    Plan result;
    const auto fail = [&result](const QString& reason) {
        result.regions.clear();
        result.error = QStringLiteral("Mermaid: %1 Отключите разбиение для экспорта с предупреждением.").arg(reason);
        return result;
    };
    if (!std::isfinite(widthMm) || !std::isfinite(heightMm) || widthMm <= 0 || heightMm <= 0
        || !std::isfinite(targetPoints) || targetPoints <= 0 || targetPoints > 72) {
        return fail(QStringLiteral("некорректная область фрагментов."));
    }
    // Add private probe IDs to a copy, never to the actual exported SVG.
    QString prefix = QStringLiteral("mdgui-probe-");
    while (svg.contains(prefix.toUtf8())) {
        prefix += QLatin1Char('x');
    }
    struct Probe { QString id; bool text; };
    QList<Probe> probes;
    double minimumFont = std::numeric_limits<double>::max();
    QByteArray measuredSvg;
    QXmlStreamReader reader(svg);
    QXmlStreamWriter writer(&measuredSvg);
    QList<bool> transformed;
    bool inText = false;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement()) {
            const auto attributes = reader.attributes();
            const bool unsafeTextStyle = attributes.hasAttribute(QStringLiteral("transform"))
                || attributes.hasAttribute(QStringLiteral("style"));
            transformed.append(unsafeTextStyle || (!transformed.isEmpty() && transformed.last()));
            const bool text = reader.name() == QStringLiteral("text");
            const bool rect = reader.name() == QStringLiteral("rect");
            if (reader.name() == QStringLiteral("style") || (inText && reader.isStartElement())) {
                return fail(QStringLiteral("разбиение SVG с CSS/вложенными текстовыми элементами пока не поддерживается."));
            }
            if (text && transformed.last()) {
                return fail(QStringLiteral("разбиение преобразованных текстовых элементов пока не поддерживается."));
            }
            if (text) {
                bool valid = false;
                const double font = attributes.value(QStringLiteral("font-size")).toDouble(&valid);
                if (!valid || !std::isfinite(font) || font <= 0) {
                    return fail(QStringLiteral("для разбиения нужен явный размер каждой подписи."));
                }
                minimumFont = qMin(minimumFont, font);
                inText = true;
            }
            writer.writeStartElement(reader.qualifiedName().toString());
            for (const auto& ns : reader.namespaceDeclarations()) {
                if (ns.prefix().isEmpty()) {
                    writer.writeDefaultNamespace(ns.namespaceUri().toString());
                } else {
                    writer.writeNamespace(ns.namespaceUri().toString(), ns.prefix().toString());
                }
            }
            const bool probe = text || (rect && !transformed.last());
            for (const auto& attribute : attributes) {
                if (!probe || attribute.name() != QStringLiteral("id")) {
                    writer.writeAttribute(attribute.qualifiedName().toString(), attribute.value().toString());
                }
            }
            if (probe) {
                if (probes.size() >= 4096) {
                    return fail(QStringLiteral("слишком много элементов для разбиения."));
                }
                const QString id = prefix + QString::number(probes.size());
                probes.append({id, text});
                writer.writeAttribute(QStringLiteral("id"), id);
            }
        } else {
            writer.writeCurrentToken(reader);
            if (reader.isEndElement()) {
                if (reader.name() == QStringLiteral("text")) {
                    inText = false;
                }
                if (!transformed.isEmpty()) {
                    transformed.removeLast();
                }
            }
        }
    }
    QSvgRenderer renderer(measuredSvg);
    const QRectF canvas = renderer.viewBoxF();
    if (reader.hasError() || !renderer.isValid() || canvas.isEmpty()
        || minimumFont == std::numeric_limits<double>::max() || probes.size() > 4096) {
        return fail(QStringLiteral("не удалось измерить подписи для разбиения."));
    }
    result.millimetersPerUnit = targetPoints / 72 * 25.4 / minimumFont;
    const double width = qMin(canvas.width(), widthMm / result.millimetersPerUnit);
    const double height = qMin(canvas.height(), heightMm / result.millimetersPerUnit);
    const auto xs = starts(canvas.x(), canvas.width(), width);
    const auto ys = starts(canvas.y(), canvas.height(), height);
    if (xs.isEmpty() || ys.isEmpty() || xs.size() * ys.size() > maximumParts) {
        return fail(QStringLiteral("нужно больше 16 фрагментов одной схемы."));
    }
    for (const double y : ys) {
        for (const double x : xs) {
            result.regions.append(QRectF(x, y, width, height));
        }
    }
    QList<QRectF> meaningfulBounds;
    for (const auto& probe : probes) {
        QRectF bounds = renderer.transformForElement(probe.id).mapRect(renderer.boundsOnElement(probe.id));
        if (bounds.isEmpty()) {
            if (probe.text) {
                return fail(QStringLiteral("не удалось измерить одну из подписей."));
            }
            continue;
        }
        bounds.adjust(-2, -2, 2, 2); // Antialiasing/stroke reserve in SVG units.
        // Large group/background frames need the overview, not an impossible tile.
        if (!probe.text && (bounds.width() > width || bounds.height() > height)) {
            continue;
        }
        if (!contains(canvas, bounds) || bounds.width() > width || bounds.height() > height) {
            return fail(QStringLiteral("подпись/узел не помещается целиком в читаемый фрагмент."));
        }
        meaningfulBounds.append(bounds);
        bool covered = false;
        for (const auto& region : result.regions) {
            covered |= contains(region, bounds);
        }
        if (!covered) {
            if (result.regions.size() >= maximumParts) {
                return fail(QStringLiteral("достигнут предел 16 фрагментов при сохранении подписей."));
            }
            const double x = qBound(canvas.left(), bounds.center().x() - width / 2, canvas.right() - width);
            const double y = qBound(canvas.top(), bounds.center().y() - height / 2, canvas.bottom() - height);
            result.regions.append(QRectF(x, y, width, height));
        }
    }
    std::stable_sort(result.regions.begin(), result.regions.end(), [](const QRectF& a, const QRectF& b) {
        return a.y() == b.y() ? a.x() < b.x() : a.y() < b.y();
    });
    // The overview retains connectors and large frames. A detail page is useful
    // only when it makes at least one whole label or node readable. Prefer the
    // few windows that cover every measured element.
    std::vector<bool> selected(result.regions.size(), false);
    std::vector<bool> covered(meaningfulBounds.size(), false);
    qsizetype remaining = meaningfulBounds.size();
    while (remaining > 0) {
        qsizetype best = -1;
        qsizetype bestGain = 0;
        for (qsizetype region = 0; region < result.regions.size(); ++region) {
            if (selected.at(region)) {
                continue;
            }
            qsizetype gain = 0;
            for (qsizetype element = 0; element < meaningfulBounds.size(); ++element) {
                gain += !covered.at(element)
                    && contains(result.regions.at(region), meaningfulBounds.at(element));
            }
            if (gain > bestGain) {
                best = region;
                bestGain = gain;
            }
        }
        if (best < 0) {
            return fail(QStringLiteral("не удалось сохранить все подписи в читаемых фрагментах."));
        }
        selected.at(best) = true;
        for (qsizetype element = 0; element < meaningfulBounds.size(); ++element) {
            if (!covered.at(element)
                && contains(result.regions.at(best), meaningfulBounds.at(element))) {
                covered.at(element) = true;
                --remaining;
            }
        }
    }
    QList<QRectF> useful;
    for (qsizetype region = 0; region < result.regions.size(); ++region) {
        if (selected.at(region)) {
            useful.append(result.regions.at(region));
        }
    }
    result.regions = std::move(useful);
    return result;
}
