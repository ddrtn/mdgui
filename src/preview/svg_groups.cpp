#include "svg_groups.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRectF>
#include <QRegularExpression>
#include <QSet>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <cmath>
#include <limits>

namespace {
double number(const QJsonObject& object, const QString& key)
{
    return object.value(key).toDouble(std::numeric_limits<double>::quiet_NaN());
}

bool bounds(const QJsonObject& object, QRectF* rect)
{
    *rect = QRectF(number(object, "x"), number(object, "y"),
                   number(object, "width"), number(object, "height"));
    return std::isfinite(rect->x()) && std::isfinite(rect->y())
        && std::isfinite(rect->width()) && std::isfinite(rect->height())
        && rect->width() > 0 && rect->height() > 0;
}

double attribute(const QXmlStreamAttributes& attributes, const QString& key)
{
    bool ok = false;
    const double value = attributes.value(key).toDouble(&ok);
    return ok && std::isfinite(value) ? value : std::numeric_limits<double>::quiet_NaN();
}

bool same(const QRectF& a, const QRectF& b)
{
    // mmdr rounds SVG coordinates to two decimals, JSON retains full precision.
    return qAbs(a.x() - b.x()) < 0.02 && qAbs(a.y() - b.y()) < 0.02
        && qAbs(a.width() - b.width()) < 0.02 && qAbs(a.height() - b.height()) < 0.02;
}

void startElement(QXmlStreamWriter& writer, const QXmlStreamReader& reader,
                  const QMap<QString, QString>& replacements)
{
    writer.writeStartElement(reader.qualifiedName().toString());
    for (const auto& declaration : reader.namespaceDeclarations()) {
        if (declaration.prefix().isEmpty()) {
            writer.writeDefaultNamespace(declaration.namespaceUri().toString());
        } else {
            writer.writeNamespace(declaration.namespaceUri().toString(), declaration.prefix().toString());
        }
    }
    for (const auto& original : reader.attributes()) {
        const QString name = original.qualifiedName().toString();
        writer.writeAttribute(name, replacements.value(name, original.value().toString()));
    }
}
} // namespace

QByteArray SvgGroups::reserveOuterHeading(const QByteArray& svg, const QByteArray& layout)
{
    if (layout.size() > 4 * 1024 * 1024) {
        return svg;
    }
    const QJsonObject native = QJsonDocument::fromJson(layout).object();
    const auto groups = native.value("subgraphs").toArray();
    const auto nodes = native.value("nodes").toArray();
    if (native.value("kind").toString() != QStringLiteral("Flowchart")
        || groups.size() < 2 || groups.size() > 64 || nodes.isEmpty() || nodes.size() > 1024) {
        return svg;
    }
    QSet<QString> nodeIds;
    double bodyTop = std::numeric_limits<double>::infinity();
    for (const auto& value : nodes) {
        const auto node = value.toObject();
        QRectF rect;
        if (!bounds(node, &rect) || node.value("id").toString().isEmpty()) {
            return svg;
        }
        nodeIds.insert(node.value("id").toString());
        bodyTop = qMin(bodyTop, rect.top());
    }
    QRectF outer;
    QString title;
    int outerIndex = -1;
    for (qsizetype i = 0; i < groups.size(); ++i) {
        const auto group = groups.at(i).toObject();
        QSet<QString> members;
        for (const auto& value : group.value("nodes").toArray()) {
            members.insert(value.toString());
        }
        if (members == nodeIds) {
            if (outerIndex >= 0 || !bounds(group, &outer)) {
                return svg; // Ambiguous/coincident enclosing groups are unsupported.
            }
            outerIndex = static_cast<int>(i);
            title = group.value("label").toString();
        }
    }
    if (outerIndex < 0 || title.isEmpty() || title.contains(QLatin1Char('\n'))) {
        return svg;
    }
    for (qsizetype i = 0; i < groups.size(); ++i) {
        if (i == outerIndex) {
            continue;
        }
        QRectF rect;
        if (!bounds(groups.at(i).toObject(), &rect) || !outer.contains(rect)) {
            return svg;
        }
        bodyTop = qMin(bodyTop, rect.top());
    }
    // Edge routes/labels can sit above nodes. Leave their geometry untouched and
    // include them when determining the available heading band.
    for (const auto& value : native.value("edges").toArray()) {
        const auto edge = value.toObject();
        for (const auto& point : edge.value("points").toArray()) {
            const auto xy = point.toArray();
            const double y = xy.size() == 2 ? xy.at(1).toDouble(bodyTop) : bodyTop;
            if (!std::isfinite(y)) {
                return svg;
            }
            bodyTop = qMin(bodyTop, y);
        }
        const auto anchor = edge.value("label_anchor").toArray();
        if (anchor.size() == 2) {
            bodyTop = qMin(bodyTop, anchor.at(1).toDouble(bodyTop)
                - edge.value("label_height").toDouble(0) / 2);
        }
    }

    QXmlStreamReader reader(svg);
    QRectF canvas;
    int depth = 0;
    int index = -1;
    int frameIndex = -1;
    int backgroundIndex = -1;
    int titleIndex = -1;
    bool framePending = false;
    double baseline = 0;
    double font = 0;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isEndElement()) {
            --depth;
        }
        if (!reader.isStartElement()) {
            continue;
        }
        ++index;
        ++depth;
        const auto attributes = reader.attributes();
        if (depth == 1) {
            if (reader.name() != QStringLiteral("svg") || attributes.hasAttribute("transform")) {
                return svg;
            }
            const auto values = attributes.value("viewBox").toString().split(
                QRegularExpression(QStringLiteral("[\\s,]+")), Qt::SkipEmptyParts);
            if (values.size() != 4) {
                return svg;
            }
            double coordinates[4];
            for (int i = 0; i < 4; ++i) {
                bool ok = false;
                coordinates[i] = values.at(i).toDouble(&ok);
                if (!ok || !std::isfinite(coordinates[i])) {
                    return svg;
                }
            }
            canvas = QRectF(coordinates[0], coordinates[1], coordinates[2], coordinates[3]);
            if (!canvas.contains(outer) || canvas.width() <= 0 || canvas.height() <= 0
                || qAbs(attribute(attributes, "height") - canvas.height()) >= 0.02
                || !std::isfinite(attribute(attributes, "height"))) {
                return svg;
            }
        } else if (depth == 2) {
            if (reader.name() == QStringLiteral("rect")) {
                const QRectF rect(attribute(attributes, "x"), attribute(attributes, "y"),
                                   attribute(attributes, "width"), attribute(attributes, "height"));
                if (attributes.hasAttribute("transform")) {
                    return svg;
                }
                if (same(rect, canvas)) {
                    if (backgroundIndex >= 0) {
                        return svg;
                    }
                    backgroundIndex = index;
                } else if (same(rect, outer)) {
                    if (frameIndex >= 0) {
                        return svg;
                    }
                    frameIndex = index;
                    framePending = true;
                    continue;
                } else if (!outer.adjusted(-0.02, -0.02, 0.02, 0.02).contains(rect)) {
                    return svg; // No geometry repair near unrelated diagram objects.
                }
            } else if (framePending && reader.name() == QStringLiteral("text")) {
                baseline = attribute(attributes, "y");
                font = attribute(attributes, "font-size");
                const double x = attribute(attributes, "x");
                if (attributes.hasAttribute("transform") || attributes.hasAttribute("dy")
                    || attributes.value("text-anchor") != QStringLiteral("middle")
                    || qAbs(x - outer.center().x()) >= 0.02 || !std::isfinite(x)
                    || !std::isfinite(baseline) || !std::isfinite(font) || font <= 0
                    || baseline <= outer.top() || baseline >= outer.bottom()) {
                    return svg;
                }
                if (reader.readElementText(QXmlStreamReader::ErrorOnUnexpectedElement) != title) {
                    return svg;
                }
                --depth;
                titleIndex = index;
            }
            framePending = false;
        }
    }
    if (reader.hasError() || frameIndex < 0 || backgroundIndex < 0 || titleIndex < 0) {
        return svg;
    }
    const double extra = baseline + font * 0.3 + 8 - bodyTop;
    if (!std::isfinite(extra) || extra <= 0 || extra > 1024) {
        return svg;
    }
    const double top = outer.top() - extra;
    const double canvasTop = qMin(canvas.top(), top - (outer.top() - canvas.top()));
    const double height = canvas.bottom() - canvasTop;
    if (height > 32768) {
        return svg;
    }
    const auto textNumber = [](double value) { return QString::number(value, 'g', 15); };
    QMap<int, QMap<QString, QString>> edits;
    edits[0] = {{"height", textNumber(height)},
                {"viewBox", QStringLiteral("%1 %2 %3 %4").arg(textNumber(canvas.x()),
                    textNumber(canvasTop), textNumber(canvas.width()), textNumber(height))}};
    edits[backgroundIndex] = {{"y", textNumber(canvasTop)}, {"height", textNumber(height)}};
    edits[frameIndex] = {{"y", textNumber(top)}, {"height", textNumber(outer.bottom() - top)}};
    edits[titleIndex] = {{"y", textNumber(baseline - extra)}};
    QByteArray result;
    QXmlStreamWriter writer(&result);
    QXmlStreamReader original(svg);
    index = -1;
    while (!original.atEnd()) {
        original.readNext();
        if (original.isStartElement()) {
            startElement(writer, original, edits.value(++index));
        } else if (!original.isEndDocument()) {
            writer.writeCurrentToken(original);
        }
    }
    return original.hasError() ? svg : result;
}
