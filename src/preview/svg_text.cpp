#include "svg_text.h"

#include <QDomDocument>
#include <QMap>
#include <QRegularExpression>
#include <QRectF>
#include <QSet>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <cmath>
#include <limits>

namespace {
using Attributes = QMap<QString, QString>;

void copyNamespace(QXmlStreamWriter& writer, const QString& uri, const QString& prefix)
{
    if (prefix.isEmpty()) {
        writer.writeDefaultNamespace(uri);
    } else {
        writer.writeNamespace(uri, prefix);
    }
}

void copyToken(QXmlStreamWriter& writer, const QXmlStreamReader& reader,
               bool includeInheritedNamespace = false)
{
    if (!reader.isStartElement()) {
        writer.writeCurrentToken(reader);
        return;
    }
    // writeCurrentToken creates new prefixes without declaring inherited namespaces
    // when copying fragments. Preserve original qualified names instead.
    writer.writeStartElement(reader.qualifiedName().toString());
    QSet<QString> declared;
    for (const auto& declaration : reader.namespaceDeclarations()) {
        const QString prefix = declaration.prefix().toString();
        copyNamespace(writer, declaration.namespaceUri().toString(), prefix);
        declared.insert(prefix);
    }
    const QString prefix = reader.prefix().toString();
    if (includeInheritedNamespace && !reader.namespaceUri().isEmpty()
        && !declared.contains(prefix)) {
        copyNamespace(writer, reader.namespaceUri().toString(), prefix);
        declared.insert(prefix);
    }
    for (const auto& attribute : reader.attributes()) {
        const QString attributePrefix = attribute.prefix().toString();
        if (includeInheritedNamespace && !attributePrefix.isEmpty()
            && attributePrefix != QStringLiteral("xml") && !declared.contains(attributePrefix)) {
            copyNamespace(writer, attribute.namespaceUri().toString(), attributePrefix);
            declared.insert(attributePrefix);
        }
    }
    writer.writeAttributes(reader.attributes());
}

Attributes attributes(const QXmlStreamAttributes& source)
{
    Attributes result;
    for (const auto& attribute : source) {
        result.insert(attribute.qualifiedName().toString(), attribute.value().toString());
    }
    return result;
}

bool coordinate(const Attributes& values, const QString& name, double* result)
{
    if (!values.contains(name)) {
        *result = 0;
        return true;
    }
    bool valid = false;
    *result = values.value(name).toDouble(&valid);
    return valid && std::isfinite(*result);
}

QByteArray normalizeText(const QByteArray& original)
{
    QXmlStreamReader reader(original);
    reader.readNextStartElement();
    const QString namespaceUri = reader.namespaceUri().toString();
    const Attributes parent = attributes(reader.attributes());
    double x = 0;
    double y = 0;
    double dx = 0;
    double dy = 0;
    if (!coordinate(parent, "x", &x) || !coordinate(parent, "y", &y)
        || !coordinate(parent, "dx", &dx) || !coordinate(parent, "dy", &dy)) {
        return original;
    }
    x += dx;
    y += dy;
    struct Line { Attributes values; QString text; };
    QList<Line> lines;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isEndElement()) {
            break;
        }
        if (reader.isCharacters() && !reader.isWhitespace()) {
            return original; // Mixed inline runs need glyph advance measurements.
        }
        if (!reader.isStartElement()) {
            continue;
        }
        const Attributes span = attributes(reader.attributes());
        // mmdr's multiline labels reset x and advance y with dy. QtSvg ignores that
        // positioning on tspans; independent text elements preserve each baseline.
        if (reader.name() != QStringLiteral("tspan") || !span.contains("x")
            || !coordinate(span, "x", &x) || !coordinate(span, "dx", &dx)
            || !coordinate(span, "dy", &dy)) {
            return original;
        }
        if (span.contains("y") && !coordinate(span, "y", &y)) {
            return original;
        }
        x += dx;
        y += dy;
        Attributes merged = parent;
        if (!lines.isEmpty()) {
            merged.remove("id");
        }
        for (auto it = span.cbegin(); it != span.cend(); ++it) {
            // A span transform combined with its parent's needs matrix composition.
            if (it.key() == QStringLiteral("transform")) {
                return original;
            }
            merged.insert(it.key(), it.value());
        }
        merged.remove("dx");
        merged.remove("dy");
        merged.insert("x", QString::number(x, 'g', 15));
        merged.insert("y", QString::number(y, 'g', 15));
        const QString text = reader.readElementText(QXmlStreamReader::ErrorOnUnexpectedElement);
        if (reader.hasError()) {
            return original;
        }
        lines.append({merged, text});
    }
    if (lines.isEmpty()) {
        return original;
    }
    QByteArray result;
    QXmlStreamWriter writer(&result);
    for (const auto& line : lines) {
        writer.writeStartElement(QStringLiteral("text"));
        // Preserve SVG membership even when the source root uses a namespace prefix.
        if (!namespaceUri.isEmpty()) {
            writer.writeDefaultNamespace(namespaceUri);
        }
        for (auto it = line.values.cbegin(); it != line.values.cend(); ++it) {
            writer.writeAttribute(it.key(), it.value());
        }
        writer.writeCharacters(line.text);
        writer.writeEndElement();
    }
    return result;
}
} // namespace

QByteArray SvgText::normalizeLines(const QByteArray& svg)
{
    QXmlStreamReader reader(svg);
    QByteArray result;
    QXmlStreamWriter writer(&result);
    bool changed = false;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.hasError()) {
            return svg;
        }
        if (reader.isStartElement() && reader.name() == QStringLiteral("text")) {
            QByteArray fragment;
            QXmlStreamWriter capture(&fragment);
            int depth = 0;
            do {
                if (reader.isStartElement()) {
                    ++depth;
                } else if (reader.isEndElement()) {
                    --depth;
                }
                copyToken(capture, reader, reader.isStartElement());
                if (depth > 0) {
                    reader.readNext();
                }
            } while (depth > 0 && !reader.atEnd());
            // Parse a wrapper because one text element may become several siblings.
            const QByteArray normalized = normalizeText(fragment);
            changed |= normalized != fragment;
            QXmlStreamReader replacement("<g>" + normalized + "</g>");
            replacement.readNextStartElement();
            int wrapperDepth = 1;
            while (!replacement.atEnd()) {
                replacement.readNext();
                if (replacement.hasError()) {
                    return svg;
                }
                if (replacement.isStartElement()) {
                    ++wrapperDepth;
                } else if (replacement.isEndElement()) {
                    --wrapperDepth;
                }
                if (wrapperDepth == 0) {
                    break;
                }
                copyToken(writer, replacement);
            }
            if (replacement.hasError()) {
                return svg;
            }
        } else if (!reader.isEndDocument()) {
            copyToken(writer, reader);
        }
    }
    return reader.hasError() || !changed ? svg : result;
}

QByteArray SvgText::separateStateLoopLabels(const QByteArray& svg)
{
    QDomDocument document;
    if (!document.setContent(svg)) {
        return svg;
    }
    QDomElement root = document.documentElement();
    const QStringList view = root.attribute(QStringLiteral("viewBox"))
        .split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    if (view.size() != 4) {
        return svg;
    }
    bool valid = false;
    double canvasLeft = view.at(0).toDouble(&valid);
    if (!valid) { return svg; }
    const double canvasTop = view.at(1).toDouble(&valid);
    if (!valid) { return svg; }
    const double canvasWidth = view.at(2).toDouble(&valid);
    if (!valid || canvasWidth <= 0) { return svg; }
    const double canvasHeight = view.at(3).toDouble(&valid);
    if (!valid || canvasHeight <= 0) { return svg; }
    const double originalLeft = canvasLeft;
    const double right = canvasLeft + canvasWidth;
    double declaredWidth = root.attribute(QStringLiteral("width")).toDouble(&valid);
    if (!valid || !std::isfinite(declaredWidth) || declaredWidth <= 0) { return svg; }

    struct Label {
        QDomElement rect;
        QDomElement text;
        QDomElement path;
        QRectF bounds;
    };
    QList<Label> labels;
    for (QDomElement rect = root.firstChildElement(QStringLiteral("rect")); !rect.isNull();
         rect = rect.nextSiblingElement(QStringLiteral("rect"))) {
        if (rect.attribute(QStringLiteral("data-label-kind")) != QStringLiteral("center")) {
            continue;
        }
        const QString id = rect.attribute(QStringLiteral("data-edge-id"));
        QDomElement path, text;
        for (QDomElement element = root.firstChildElement(); !element.isNull();
             element = element.nextSiblingElement()) {
            if (element.attribute(QStringLiteral("data-edge-id")) != id) { continue; }
            if (element.tagName() == QStringLiteral("path")) { path = element; }
            if (element.tagName() == QStringLiteral("g")
                && element.attribute(QStringLiteral("data-label-kind")) == QStringLiteral("center")
                && element.attribute(QStringLiteral("transform")).isEmpty()) {
                text = element.firstChildElement(QStringLiteral("text"));
            }
        }
        if (id.isEmpty() || path.isNull() || text.isNull()
            || !text.attribute(QStringLiteral("transform")).isEmpty()
            || text.childNodes().count() != 1 || !text.firstChild().isText()) {
            continue;
        }
        const double x = rect.attribute(QStringLiteral("x")).toDouble(&valid);
        if (!valid) { continue; }
        const double y = rect.attribute(QStringLiteral("y")).toDouble(&valid);
        if (!valid) { continue; }
        const double width = rect.attribute(QStringLiteral("width")).toDouble(&valid);
        if (!valid) { continue; }
        const double height = rect.attribute(QStringLiteral("height")).toDouble(&valid);
        if (!valid || width <= 0 || height <= 0) { continue; }
        text.attribute(QStringLiteral("x")).toDouble(&valid);
        if (!valid) { continue; }
        labels.append({rect, text, path, QRectF(x, y, width, height)});
    }

    const auto loopLeft = [](const Label& label) {
        const QString route = label.path.attribute(QStringLiteral("d"));
        if (route.contains(QLatin1Char('C')) || route.contains(QLatin1Char('Q'))
            || route.count(QLatin1Char('L')) < 3) {
            return std::numeric_limits<double>::infinity();
        }
        static const QRegularExpression number(QStringLiteral("[-+]?(?:\\d+\\.?\\d*|\\.\\d+)"));
        auto matches = number.globalMatch(route);
        QList<double> coordinates;
        while (matches.hasNext()) {
            coordinates.append(matches.next().captured().toDouble());
        }
        if (coordinates.size() < 8 || coordinates.size() % 2 != 0) {
            return std::numeric_limits<double>::infinity();
        }
        double left = std::numeric_limits<double>::infinity();
        for (qsizetype i = 0; i < coordinates.size(); i += 2) {
            left = qMin(left, coordinates.at(i));
        }
        return left < label.bounds.left() ? left : std::numeric_limits<double>::infinity();
    };
    bool changed = false;
    for (qsizetype i = 0; i < labels.size(); ++i) {
        for (qsizetype j = 0; j < i; ++j) {
            const QRectF overlap = labels.at(i).bounds.intersected(labels.at(j).bounds);
            if (overlap.width() <= 1 || overlap.height() <= 1) { continue; }
            qsizetype candidate = i;
            double left = loopLeft(labels.at(i));
            const double previousLeft = loopLeft(labels.at(j));
            if (previousLeft < left) {
                candidate = j;
                left = previousLeft;
            }
            if (!std::isfinite(left)) { continue; }
            Label& label = labels[candidate];
            const double delta = left - 8 - label.bounds.right();
            const QRectF moved = label.bounds.translated(delta, 0);
            bool collision = false;
            for (qsizetype other = 0; other < labels.size(); ++other) {
                collision |= other != candidate && moved.intersects(labels.at(other).bounds);
            }
            if (collision) { continue; }
            const double textX = label.text.attribute(QStringLiteral("x")).toDouble();
            label.rect.setAttribute(QStringLiteral("x"), QString::number(moved.x(), 'g', 15));
            label.text.setAttribute(QStringLiteral("x"), QString::number(textX + delta, 'g', 15));
            label.bounds = moved;
            canvasLeft = qMin(canvasLeft, moved.left() - 8);
            changed = true;
        }
    }
    if (!changed) { return svg; }
    // mmdr paints its theme background as the first full-canvas rectangle.
    // Extend it with the viewBox so a dark preview has no differently colored strip.
    for (QDomElement rect = root.firstChildElement(QStringLiteral("rect")); !rect.isNull();
         rect = rect.nextSiblingElement(QStringLiteral("rect"))) {
        if (rect.hasAttribute(QStringLiteral("data-edge-id"))) { continue; }
        const double x = rect.attribute(QStringLiteral("x")).toDouble(&valid);
        if (!valid || qAbs(x - originalLeft) > 0.01) { continue; }
        const double y = rect.attribute(QStringLiteral("y")).toDouble(&valid);
        if (!valid || qAbs(y - canvasTop) > 0.01) { continue; }
        const double width = rect.attribute(QStringLiteral("width")).toDouble(&valid);
        if (!valid || qAbs(width - canvasWidth) > 0.01) { continue; }
        const double height = rect.attribute(QStringLiteral("height")).toDouble(&valid);
        if (!valid || qAbs(height - canvasHeight) > 0.01) { continue; }
        rect.setAttribute(QStringLiteral("x"), QString::number(canvasLeft, 'g', 15));
        rect.setAttribute(QStringLiteral("width"), QString::number(right - canvasLeft, 'g', 15));
        break;
    }
    root.setAttribute(QStringLiteral("viewBox"), QStringLiteral("%1 %2 %3 %4")
        .arg(canvasLeft, 0, 'g', 15).arg(canvasTop, 0, 'g', 15)
        .arg(right - canvasLeft, 0, 'g', 15).arg(canvasHeight, 0, 'g', 15));
    root.setAttribute(QStringLiteral("width"), QString::number(declaredWidth * (right - canvasLeft) / canvasWidth, 'g', 15));
    return document.toByteArray(-1);
}

double SvgText::minimumExplicitFontSize(const QByteArray& svg)
{
    double minimum = std::numeric_limits<double>::infinity();
    QXmlStreamReader reader(svg);
    while (!reader.atEnd()) {
        reader.readNext();
        if (!reader.isStartElement()) {
            continue;
        }
        QString value = reader.attributes().value(QStringLiteral("font-size")).toString();
        if (value.endsWith(QStringLiteral("px"))) {
            value.chop(2);
        }
        bool valid = false;
        const double size = value.toDouble(&valid);
        if (valid && size > 0 && std::isfinite(size)) {
            minimum = qMin(minimum, size);
        }
    }
    return std::isfinite(minimum) ? minimum : 0;
}
