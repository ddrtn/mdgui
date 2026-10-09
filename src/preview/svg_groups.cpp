#include "svg_groups.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRectF>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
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
        && std::isfinite(rect->right()) && std::isfinite(rect->bottom())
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

struct Group {
    QRectF rect;
    QSet<QString> members;
    QString title;
};

struct Root {
    Group group;
    // Logical lines from layout; a renderer may wrap each at an ordinary space.
    QStringList lines;
    int lineIndex = 0;
    qsizetype lineOffset = 0;
    double bodyTop = std::numeric_limits<double>::infinity();
    int frameIndex = -1;
    QList<int> titleIndices;
    QList<double> baselines;
    double font = 0;
};

bool consumeTitleLine(Root& root, const QString& visible)
{
    if (root.lineIndex >= root.lines.size() || root.titleIndices.size() >= 8
        || visible.isEmpty() || visible.size() > 512) {
        return false;
    }
    const auto& logical = root.lines.at(root.lineIndex);
    if (logical.mid(root.lineOffset, visible.size()) != visible) {
        return false;
    }
    const qsizetype end = root.lineOffset + visible.size();
    if (end == logical.size()) {
        ++root.lineIndex;
        root.lineOffset = 0;
        return true;
    }
    // Do not simplify whitespace, split words, or merge across explicit breaks.
    // A wrapped boundary replaces exactly one ASCII space with the new baseline.
    if (logical.at(end) != QLatin1Char(' ') || visible.endsWith(QLatin1Char(' '))
        || end + 1 == logical.size() || logical.at(end + 1).isSpace()) {
        return false;
    }
    root.lineOffset = end + 1;
    return true;
}

// Clip a straight route segment to a group's horizontal band, not its old
// rectangle: routes above the old frame must also stay below the moved title.
void includeSegment(Root& root, const QPointF& first, const QPointF& second)
{
    const double dx = second.x() - first.x();
    double begin = 0;
    double end = 1;
    if (qAbs(dx) < 1e-9) {
        if (first.x() < root.group.rect.left() || first.x() > root.group.rect.right()) {
            return;
        }
    } else {
        const double left = (root.group.rect.left() - first.x()) / dx;
        const double right = (root.group.rect.right() - first.x()) / dx;
        begin = qMax(0.0, qMin(left, right));
        end = qMin(1.0, qMax(left, right));
        if (begin > end) {
            return;
        }
    }
    const double dy = second.y() - first.y();
    root.bodyTop = qMin(root.bodyTop, qMin(first.y() + begin * dy, first.y() + end * dy));
}

void startElement(QXmlStreamWriter& writer, const QXmlStreamReader& reader,
                  const QMap<QString, QString>& replacements)
{
    writer.writeStartElement(reader.qualifiedName().toString());
    for (const auto& declaration : reader.namespaceDeclarations()) {
        if (declaration.prefix().isEmpty()) {
            writer.writeDefaultNamespace(declaration.namespaceUri().toString());
        } else {
            writer.writeNamespace(declaration.namespaceUri().toString(),
                                  declaration.prefix().toString());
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
    if (layout.size() > 4 * 1024 * 1024 || svg.size() > 4 * 1024 * 1024) {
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
    QMap<QString, QRectF> nodeBounds;
    for (const auto& value : nodes) {
        const auto node = value.toObject();
        QRectF rect;
        const QString id = node.value("id").toString();
        if (!bounds(node, &rect) || id.isEmpty() || nodeIds.contains(id)) {
            return svg;
        }
        nodeIds.insert(id);
        nodeBounds.insert(id, rect);
    }
    QList<Group> parsedGroups;
    QSet<QString> groupIds;
    for (const auto& value : groups) {
        const auto object = value.toObject();
        const QString id = object.value("id").toString();
        Group group;
        group.title = object.value("label").toString();
        if (id.isEmpty() || groupIds.contains(id) || !bounds(object, &group.rect)) {
            return svg;
        }
        groupIds.insert(id);
        for (const auto& member : object.value("nodes").toArray()) {
            const QString node = member.toString();
            if (!nodeIds.contains(node) || group.members.contains(node)) {
                return svg;
            }
            if (!group.rect.adjusted(-0.02, -0.02, 0.02, 0.02).contains(nodeBounds.value(node))) {
                return svg;
            }
            group.members.insert(node);
        }
        if (group.members.isEmpty()) {
            return svg;
        }
        parsedGroups.append(group);
    }
    QList<Root> roots;
    QSet<QString> covered;
    for (qsizetype i = 0; i < parsedGroups.size(); ++i) {
        const auto& candidate = parsedGroups.at(i);
        bool enclosed = false;
        for (qsizetype j = 0; j < parsedGroups.size(); ++j) {
            if (i == j) {
                continue;
            }
            const auto& other = parsedGroups.at(j);
            if (candidate.members == other.members) {
                return svg; // Coincident/ambiguous groups are not repaired.
            }
            if (other.members.contains(candidate.members)) {
                if (!other.rect.adjusted(-0.02, -0.02, 0.02, 0.02).contains(candidate.rect)) {
                    return svg;
                }
                enclosed = true;
            } else if (candidate.members.intersects(other.members)
                       && !candidate.members.contains(other.members)) {
                return svg;
            }
        }
        if (enclosed) {
            continue;
        }
        if (candidate.title.isEmpty() || candidate.title.size() > 4096
            || covered.intersects(candidate.members)) {
            return svg;
        }
        covered.unite(candidate.members);
        Root root;
        root.group = candidate;
        static const QRegularExpression breaks(QStringLiteral("<br\\s*/?>|\\r?\\n"),
                                               QRegularExpression::CaseInsensitiveOption);
        root.lines = candidate.title.split(breaks, Qt::KeepEmptyParts);
        if (root.lines.size() > 8) {
            return svg;
        }
        for (const auto& line : root.lines) {
            if (line.isEmpty() || line.size() > 512 || line.contains(QLatin1Char('\r'))) {
                return svg;
            }
        }
        for (const auto& node : candidate.members) {
            const QRectF rect = nodeBounds.value(node);
            if (!candidate.rect.adjusted(-0.02, -0.02, 0.02, 0.02).contains(rect)) {
                return svg;
            }
            root.bodyTop = qMin(root.bodyTop, rect.top());
        }
        for (const auto& child : parsedGroups) {
            if (child.members != candidate.members && candidate.members.contains(child.members)) {
                root.bodyTop = qMin(root.bodyTop, child.rect.top());
            }
        }
        roots.append(root);
    }
    if (covered != nodeIds || roots.isEmpty()) {
        return svg; // Unrelated nodes outside enclosing groups remain unsupported.
    }
    for (qsizetype i = 0; i < roots.size(); ++i) {
        for (qsizetype j = i + 1; j < roots.size(); ++j) {
            if (roots.at(i).group.rect.intersects(roots.at(j).group.rect)) {
                return svg;
            }
        }
    }
    // Edge routes/labels can sit above nodes. Leave their geometry untouched and
    // include them when determining the available heading band.
    if (!native.value("edges").isUndefined() && !native.value("edges").isArray()) {
        return svg;
    }
    const auto edges = native.value("edges").toArray();
    if (edges.size() > 4096) {
        return svg;
    }
    int totalPoints = 0;
    for (const auto& value : edges) {
        if (!value.isObject()) {
            return svg;
        }
        const auto edge = value.toObject();
        if ((!edge.value("points").isUndefined() && !edge.value("points").isArray())
            || (!edge.value("label_anchor").isUndefined() && !edge.value("label_anchor").isNull()
                && !edge.value("label_anchor").isArray())) {
            return svg;
        }
        QPointF previous;
        bool hasPrevious = false;
        for (const auto& point : edge.value("points").toArray()) {
            const auto xy = point.toArray();
            if (xy.size() != 2 || ++totalPoints > 65536) {
                return svg;
            }
            const QPointF current(xy.at(0).toDouble(std::numeric_limits<double>::quiet_NaN()),
                                  xy.at(1).toDouble(std::numeric_limits<double>::quiet_NaN()));
            if (!std::isfinite(current.x()) || !std::isfinite(current.y())) {
                return svg;
            }
            for (auto& root : roots) {
                includeSegment(root, hasPrevious ? previous : current, current);
            }
            previous = current;
            hasPrevious = true;
        }
        const auto anchor = edge.value("label_anchor").toArray();
        if (!anchor.isEmpty()) {
            if (anchor.size() != 2) {
                return svg;
            }
            const double x = anchor.at(0).toDouble(std::numeric_limits<double>::quiet_NaN());
            const double y = anchor.at(1).toDouble(std::numeric_limits<double>::quiet_NaN());
            const double width = number(edge, "label_width");
            const double height = number(edge, "label_height");
            if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(width)
                || !std::isfinite(height) || width < 0 || height < 0) {
                return svg;
            }
            for (auto& root : roots) {
                if (x + width / 2 >= root.group.rect.left()
                    && x - width / 2 <= root.group.rect.right()) {
                    root.bodyTop = qMin(root.bodyTop, y - height / 2);
                }
            }
        }
    }

    QXmlStreamReader reader(svg);
    QRectF canvas;
    int depth = 0;
    int index = -1;
    int backgroundIndex = -1;
    int pendingRoot = -1;
    int completedRoot = -1;
    int tokens = 0;
    while (!reader.atEnd()) {
        reader.readNext();
        if (++tokens > 400000 || reader.tokenType() == QXmlStreamReader::DTD
            || reader.tokenType() == QXmlStreamReader::EntityReference) {
            return svg;
        }
        if (reader.isEndElement()) {
            --depth;
        }
        if (!reader.isStartElement()) {
            continue;
        }
        ++index;
        ++depth;
        if (depth > 64) {
            return svg;
        }
        const auto attributes = reader.attributes();
        if (depth == 1) {
            if (reader.name() != QStringLiteral("svg")
                || reader.namespaceUri() != QStringLiteral("http://www.w3.org/2000/svg")
                || attributes.hasAttribute("transform")) {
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
            if (canvas.width() <= 0 || canvas.height() <= 0
                || !std::isfinite(canvas.right()) || !std::isfinite(canvas.bottom())
                || qAbs(attribute(attributes, "height") - canvas.height()) >= 0.02
                || !std::isfinite(attribute(attributes, "height"))) {
                return svg;
            }
            for (const auto& root : roots) {
                if (!canvas.contains(root.group.rect)) {
                    return svg;
                }
            }
        } else if (depth == 2) {
            if (completedRoot >= 0 && reader.name() == QStringLiteral("text")) {
                const auto& root = roots.at(completedRoot);
                if (qAbs(attribute(attributes, "x") - root.group.rect.center().x()) < 0.02) {
                    return svg; // An extra adjacent centred line is not in the layout title.
                }
            }
            completedRoot = -1;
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
                } else {
                    bool belongs = false;
                    int matchedRoot = -1;
                    for (qsizetype i = 0; i < roots.size(); ++i) {
                        auto& root = roots[i];
                        if (same(rect, root.group.rect)) {
                            if (root.frameIndex >= 0) {
                                return svg;
                            }
                            root.frameIndex = index;
                            matchedRoot = static_cast<int>(i);
                            belongs = true;
                            break;
                        }
                        belongs |= root.group.rect.adjusted(-0.02, -0.02, 0.02, 0.02).contains(rect);
                    }
                    if (matchedRoot >= 0) {
                        pendingRoot = matchedRoot;
                        continue;
                    }
                    const bool edgeLabel = attributes.hasAttribute("data-edge-id")
                        && attributes.value("data-label-kind") == QStringLiteral("center");
                    if (!belongs && !edgeLabel) {
                        return svg;
                    }
                }
            } else if (pendingRoot >= 0 && reader.name() == QStringLiteral("text")) {
                auto& root = roots[pendingRoot];
                const double baseline = attribute(attributes, "y");
                const double font = attribute(attributes, "font-size");
                const double x = attribute(attributes, "x");
                if (attributes.hasAttribute("transform") || attributes.hasAttribute("dy")
                    || attributes.hasAttribute("dx") || attributes.hasAttribute("rotate")
                    || attributes.hasAttribute("textLength") || attributes.hasAttribute("style")
                    || attributes.value("text-anchor") != QStringLiteral("middle")
                    || qAbs(x - root.group.rect.center().x()) >= 0.02 || !std::isfinite(x)
                    || !std::isfinite(baseline) || !std::isfinite(font) || font <= 0
                    || baseline <= root.group.rect.top() || baseline >= root.group.rect.bottom()
                    || (!root.baselines.isEmpty()
                        && (baseline - root.baselines.last() < font
                            || baseline - root.baselines.last() > font * 3
                            || qAbs(root.font - font) >= 0.02))) {
                    return svg;
                }
                const QString visible = reader.readElementText(
                    QXmlStreamReader::ErrorOnUnexpectedElement);
                if (reader.hasError() || !consumeTitleLine(root, visible)) {
                    return svg;
                }
                --depth;
                root.font = font;
                root.titleIndices.append(index);
                root.baselines.append(baseline);
                if (root.lineIndex < root.lines.size()) {
                    continue; // All normalised title lines must be adjacent siblings.
                }
                completedRoot = pendingRoot;
            }
            pendingRoot = -1;
        }
    }
    if (reader.hasError() || backgroundIndex < 0) {
        return svg;
    }
    const auto textNumber = [](double value) { return QString::number(value, 'g', 15); };
    QMap<int, QMap<QString, QString>> edits;
    QList<QRectF> repairedFrames;
    double canvasTop = canvas.top();
    double padding = std::numeric_limits<double>::infinity();
    for (const auto& root : roots) {
        padding = qMin(padding, root.group.rect.top() - canvas.top());
    }
    for (const auto& root : roots) {
        if (root.frameIndex < 0 || root.lineIndex != root.lines.size()) {
            return svg;
        }
        const double extra = root.baselines.last() + root.font * 0.3 + 8 - root.bodyTop;
        if (!std::isfinite(extra) || extra > 1024) {
            return svg;
        }
        const double top = root.group.rect.top() - qMax(0.0, extra);
        repairedFrames.append(QRectF(root.group.rect.left(), top, root.group.rect.width(),
                                    root.group.rect.bottom() - top));
        if (extra <= 0) {
            continue;
        }
        canvasTop = qMin(canvasTop, top - padding);
        edits[root.frameIndex] = {{"y", textNumber(top)},
                                  {"height", textNumber(root.group.rect.bottom() - top)}};
        for (qsizetype i = 0; i < root.titleIndices.size(); ++i) {
            edits[root.titleIndices.at(i)] = {{"y", textNumber(root.baselines.at(i) - extra)}};
        }
    }
    if (edits.isEmpty()) {
        return svg;
    }
    for (qsizetype i = 0; i < repairedFrames.size(); ++i) {
        for (qsizetype j = i + 1; j < repairedFrames.size(); ++j) {
            if (repairedFrames.at(i).intersects(repairedFrames.at(j))) {
                return svg; // Do not create collisions between vertically adjacent roots.
            }
        }
    }
    const double height = canvas.bottom() - canvasTop;
    if (!std::isfinite(height) || height > 32768) {
        return svg;
    }
    edits[0] = {{"height", textNumber(height)},
                {"viewBox", QStringLiteral("%1 %2 %3 %4").arg(textNumber(canvas.x()),
                    textNumber(canvasTop), textNumber(canvas.width()), textNumber(height))}};
    edits[backgroundIndex] = {{"y", textNumber(canvasTop)}, {"height", textNumber(height)}};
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
