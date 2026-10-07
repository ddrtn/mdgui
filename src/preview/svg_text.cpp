#include "svg_text.h"

#include <QMap>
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
