#include "export/export_service.h"
#include "preview/mermaid_renderer.h"
#include "preview/preview_worker.h"
#include "preview/svg_groups.h"
#include "preview/svg_text.h"

#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QSvgRenderer>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextDocument>
#include <QXmlStreamReader>
#include <QtMath>
#include <zip.h>

namespace {
const QStringList titles{QStringLiteral("Левая группа"), QStringLiteral("Правая группа")};
const QStringList continuationLines{QStringLiteral("Обработка данных"),
    QStringLiteral("Третий уровень"), QStringLiteral("Передача данных")};
const QStringList wrappedLines{QStringLiteral("Левая группа обработки"),
    QStringLiteral("входящих данных"), QStringLiteral("Передача обработанных"),
    QStringLiteral("данных")};

bool isHeadingLine(const QString& text)
{
    return titles.contains(text) || continuationLines.contains(text) || wrappedLines.contains(text);
}

QString fixtureName(bool multiline, bool wrapped)
{
    return wrapped ? QStringLiteral("mermaid-wrapped-headings")
        : multiline ? QStringLiteral("mermaid-multiline-headings")
                    : QStringLiteral("mermaid-multiple-headings");
}

QByteArray readBytes(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QByteArray fixture(const QString& extension, bool multiline = false, bool wrapped = false)
{
    return readBytes(QStringLiteral(MDGUI_FIXTURE_DIR) + QLatin1Char('/')
        + fixtureName(multiline, wrapped) + QLatin1Char('.') + extension);
}

bool parse(QDomDocument& document, const QByteArray& bytes)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    return static_cast<bool>(
        document.setContent(bytes, QDomDocument::ParseOption::UseNamespaceProcessing));
#else
    return document.setContent(bytes, true);
#endif
}

QDomElement byId(QDomDocument& document, const QString& id)
{
    for (auto element = document.documentElement().firstChildElement(); !element.isNull();
         element = element.nextSiblingElement()) {
        if (element.attribute(QStringLiteral("id")) == id) {
            return element;
        }
    }
    return {};
}

QPair<QByteArray, QByteArray> multilineFixture()
{
    QDomDocument document;
    if (!parse(document, fixture(QStringLiteral("svg")))) {
        return {};
    }
    for (const auto& side : {QStringLiteral("left"), QStringLiteral("right")}) {
        auto first = byId(document, QStringLiteral("heading-") + side);
        auto previous = first;
        const QStringList lines = side == QStringLiteral("left")
            ? continuationLines.mid(0, 2) : continuationLines.mid(2, 1);
        for (qsizetype i = 0; i < lines.size(); ++i) {
            auto line = first.cloneNode(true).toElement();
            line.setAttribute("id", QStringLiteral("heading-") + side + QString::number(i + 2));
            line.setAttribute("y", first.attribute("y").toDouble() + (i + 1) * 24);
            line.firstChild().setNodeValue(lines.at(i));
            first.parentNode().insertAfter(line, previous);
            previous = line;
        }
    }
    auto metadata = QJsonDocument::fromJson(fixture(QStringLiteral("json"))).object();
    auto groups = metadata.value("subgraphs").toArray();
    auto left = groups.at(0).toObject();
    left.insert("label", titles.at(0) + "<br/>" + continuationLines.at(0)
        + "<br/>" + continuationLines.at(1));
    groups[0] = left;
    auto right = groups.at(1).toObject();
    right.insert("label", titles.at(1) + "<br/>" + continuationLines.at(2));
    groups[1] = right;
    metadata.insert("subgraphs", groups);
    return {document.toByteArray(-1), QJsonDocument(metadata).toJson()};
}

// Removing exactly the permitted coordinate changes must restore the entire
// document, including arrow polygons, paths, text, colours and namespaces.
QByteArray unchangedGeometry(const QByteArray& svg)
{
    QDomDocument document;
    if (!parse(document, svg)) {
        return {};
    }
    auto root = document.documentElement();
    for (auto node = document.firstChild(); !node.isNull();) {
        const auto next = node.nextSibling();
        if (node.isProcessingInstruction() && node.nodeName() == QStringLiteral("xml")) {
            document.removeChild(node);
        }
        node = next;
    }
    root.removeAttribute(QStringLiteral("height"));
    root.removeAttribute(QStringLiteral("viewBox"));
    auto background = root.firstChildElement();
    background.removeAttribute(QStringLiteral("y"));
    background.removeAttribute(QStringLiteral("height"));
    for (auto element = background.nextSiblingElement(); !element.isNull();
         element = element.nextSiblingElement()) {
        if (element.localName() != QStringLiteral("rect")) {
            continue;
        }
        auto heading = element.nextSiblingElement();
        if (heading.localName() == QStringLiteral("text") && isHeadingLine(heading.text())) {
            element.removeAttribute(QStringLiteral("y"));
            element.removeAttribute(QStringLiteral("height"));
            while (heading.localName() == QStringLiteral("text")
                   && isHeadingLine(heading.text())) {
                heading.removeAttribute(QStringLiteral("y"));
                heading = heading.nextSiblingElement();
            }
        }
    }
    return document.toByteArray(-1);
}

int greenPixels(QSvgRenderer& svg, int scale)
{
    const QSizeF size = svg.viewBoxF().size() * scale;
    QImage image(qCeil(size.width()), qCeil(size.height()), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    svg.render(&painter);
    painter.end();
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const auto colour = image.pixelColor(x, y);
            count += colour.green() > 80 && colour.red() < 50 && colour.blue() < 50;
        }
    }
    return count;
}

bool writeNew(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::NewOnly) && file.write(bytes) == bytes.size();
}

bool saveSvgImage(const QString& path, const QByteArray& svg)
{
    QSvgRenderer renderer(svg);
    if (!renderer.isValid() || QFile::exists(path)) {
        return false;
    }
    const auto size = renderer.viewBoxF().size();
    QImage image(qCeil(size.width()), qCeil(size.height()), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    renderer.render(&painter);
    painter.end();
    return image.save(path);
}

QByteArray firstZipImage(const QString& path)
{
    zip_t* archive = zip_open(QFile::encodeName(path).constData(), ZIP_RDONLY, nullptr);
    if (!archive) {
        return {};
    }
    const auto close = qScopeGuard([&] { zip_discard(archive); });
    const auto count = zip_get_num_entries(archive, 0);
    for (zip_int64_t i = 0; i < count; ++i) {
        zip_stat_t stat;
        if (zip_stat_index(archive, i, 0, &stat) != 0 || !QByteArray(stat.name).endsWith(".png")
            || stat.size > 16 * 1024 * 1024) {
            continue;
        }
        zip_file_t* file = zip_fopen_index(archive, i, 0);
        if (!file) {
            return {};
        }
        QByteArray result(static_cast<qsizetype>(stat.size), Qt::Uninitialized);
        const auto size = zip_fread(file, result.data(), stat.size);
        zip_fclose(file);
        return size == static_cast<zip_int64_t>(stat.size) ? result : QByteArray();
    }
    return {};
}
} // namespace

class MermaidGroupTests : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void geometry_data();
    void geometry();
    void clearSiblingWasNotMoved();
    void lowerRootDoesNotEnlargeCanvas();
    void edgeBands_data();
    void edgeBands();
    void rejectedLayouts_data();
    void rejectedLayouts();
    void expandedFramesCannotIntersect();
    void multilineGeometry_data();
    void multilineGeometry();
    void lineLimit_data();
    void lineLimit();
    void rejectedMultiline_data();
    void rejectedMultiline();
    void rejectedWrapping_data();
    void rejectedWrapping();
    void nativeRenderer_data();
    void nativeRenderer();
    void preparation_data();
    void preparation();
    void realFormats_data();
    void realFormats();

private:
    QTemporaryDir m_directory;
    QString m_artifacts;
};

void MermaidGroupTests::initTestCase()
{
    QVERIFY(m_directory.isValid());
    m_artifacts = qEnvironmentVariable("MDGUI_MULTIPLE_HEADING_ARTIFACTS", m_directory.path());
    QVERIFY(QDir(m_artifacts).exists());
    QTest::failOnWarning(QRegularExpression(
        QStringLiteral(".*(QObject::|QThread:|QXmlStreamWriter:|Calling.*null node).*")));
}

void MermaidGroupTests::geometry_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<int>("scale");
    QTest::newRow("light-1x") << false << 1;
    QTest::newRow("light-2x") << false << 2;
    QTest::newRow("dark-1x") << true << 1;
    QTest::newRow("dark-2x") << true << 2;
}

void MermaidGroupTests::geometry()
{
    QFETCH(bool, dark);
    QFETCH(int, scale);
    QByteArray original = fixture(QStringLiteral("svg"));
    const auto layout = fixture(QStringLiteral("json"));
    QVERIFY(!original.isEmpty() && !layout.isEmpty());
    if (dark) {
        original.replace("#ffffff", "#1f2937");
    }
    const auto repaired = SvgGroups::reserveOuterHeading(original, layout);
    QVERIFY(repaired != original);
    QCOMPARE(SvgGroups::reserveOuterHeading(repaired, layout), repaired);
    QCOMPARE(unchangedGeometry(repaired), unchangedGeometry(original));
    QDomDocument document;
    QVERIFY(parse(document, repaired));
    QVERIFY(!byId(document, QStringLiteral("heading-left")).isNull());
    QVERIFY(!byId(document, QStringLiteral("heading-right")).isNull());
    const double left = byId(document, QStringLiteral("heading-left")).attribute("y").toDouble();
    const double right = byId(document, QStringLiteral("heading-right")).attribute("y").toDouble();
    QVERIFY(qAbs(left - 7.2) < 0.01);
    QVERIFY(qAbs(right - 65.2) < 0.01); // Independent, smaller adjustment of the second root.
    QSvgRenderer before(original);
    QSvgRenderer after(repaired);
    QVERIFY(before.isValid() && after.isValid());
    QCOMPARE(after.viewBoxF().width(), before.viewBoxF().width());
    QCOMPARE(after.viewBoxF().bottom(), before.viewBoxF().bottom());
    for (const auto& suffix : {QStringLiteral("left"), QStringLiteral("right")}) {
        const auto heading = after.boundsOnElement(QStringLiteral("heading-") + suffix);
        const auto child = after.boundsOnElement(QStringLiteral("child-") + suffix);
        QVERIFY(heading.bottom() < child.top() - 7);
        QVERIFY(after.viewBoxF().contains(after.boundsOnElement(QStringLiteral("outer-") + suffix)));
    }
    QVERIFY(greenPixels(after, scale) > greenPixels(before, scale) + 80 * scale);
    QByteArray prefixed = original;
    prefixed.replace("<svg ", "<s:svg xmlns:s=\"http://www.w3.org/2000/svg\" ");
    prefixed.replace("</svg>", "</s:svg>");
    const auto prefixedResult = SvgGroups::reserveOuterHeading(prefixed, layout);
    QVERIFY(prefixedResult != prefixed);
    QCOMPARE(unchangedGeometry(prefixedResult), unchangedGeometry(prefixed));
    QXmlStreamReader xml(prefixedResult);
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            QCOMPARE(xml.namespaceUri(), QStringLiteral("http://www.w3.org/2000/svg"));
        }
    }
    QVERIFY(!xml.hasError());
}

void MermaidGroupTests::clearSiblingWasNotMoved()
{
    auto original = fixture(QStringLiteral("svg"));
    original.replace("y=\"76\"", "y=\"50\"");
    const auto repaired = SvgGroups::reserveOuterHeading(original, fixture(QStringLiteral("json")));
    QVERIFY(repaired != original);
    QDomDocument before;
    QDomDocument after;
    QVERIFY(parse(before, original) && parse(after, repaired));
    for (const auto& id : {QStringLiteral("outer-right"), QStringLiteral("heading-right")}) {
        QCOMPARE(byId(after, id).attribute("y"), byId(before, id).attribute("y"));
        QCOMPARE(byId(after, id).attribute("height"), byId(before, id).attribute("height"));
    }
    QCOMPARE(unchangedGeometry(repaired), unchangedGeometry(original));
}

void MermaidGroupTests::lowerRootDoesNotEnlargeCanvas()
{
    QDomDocument document;
    QVERIFY(parse(document, fixture(QStringLiteral("svg"))));
    auto heading = byId(document, QStringLiteral("heading-left"));
    QVERIFY(!heading.isNull());
    heading.setAttribute("y", 9);
    heading.setAttribute("font-size", 8);
    const auto original = document.toByteArray(-1);
    const auto repaired = SvgGroups::reserveOuterHeading(original, fixture(QStringLiteral("json")));
    QVERIFY(repaired != original);
    QDomDocument after;
    QVERIFY(parse(after, repaired));
    QCOMPARE(after.documentElement().attribute("height"),
             document.documentElement().attribute("height"));
    QCOMPARE(after.documentElement().attribute("viewBox"),
             document.documentElement().attribute("viewBox"));
    QCOMPARE(byId(after, QStringLiteral("heading-left")).attribute("y"), QStringLiteral("9"));
    QVERIFY(qAbs(byId(after, QStringLiteral("heading-right")).attribute("y").toDouble() - 65.2) < 0.01);
    QCOMPARE(unchangedGeometry(repaired), unchangedGeometry(original));
}

void MermaidGroupTests::edgeBands_data()
{
    QTest::addColumn<int>("kind");
    QTest::addColumn<double>("leftBaseline");
    QTest::addColumn<double>("rightBaseline");
    QTest::newRow("local-route-above-frame") << 0 << -27.8 << 65.2;
    QTest::newRow("segment-crosses-both-without-inside-endpoints") << 1 << -22.8 << -22.8;
    QTest::newRow("label-overlaps-left-only") << 2 << -17.8 << 65.2;
}

void MermaidGroupTests::edgeBands()
{
    QFETCH(int, kind);
    QFETCH(double, leftBaseline);
    QFETCH(double, rightBaseline);
    auto metadata = QJsonDocument::fromJson(fixture(QStringLiteral("json"))).object();
    auto edges = metadata.value("edges").toArray();
    QJsonObject edge;
    if (kind == 0) {
        edge.insert("points", QJsonArray{QJsonArray{150, -15}});
    } else if (kind == 1) {
        edge.insert("points", QJsonArray{QJsonArray{-10, -10}, QJsonArray{710, -10}});
    } else {
        edge = {{"label_anchor", QJsonArray{150, 5}}, {"label_width", 80}, {"label_height", 20}};
    }
    edges.append(edge);
    metadata.insert("edges", edges);
    const auto original = fixture(QStringLiteral("svg"));
    const auto repaired = SvgGroups::reserveOuterHeading(original, QJsonDocument(metadata).toJson());
    QVERIFY(repaired != original);
    QDomDocument after;
    QVERIFY(parse(after, repaired));
    QVERIFY(qAbs(byId(after, QStringLiteral("heading-left")).attribute("y").toDouble()
                 - leftBaseline) < 0.01);
    QVERIFY(qAbs(byId(after, QStringLiteral("heading-right")).attribute("y").toDouble()
                 - rightBaseline) < 0.01);
    QCOMPARE(unchangedGeometry(repaired), unchangedGeometry(original));
}

void MermaidGroupTests::rejectedLayouts_data()
{
    QTest::addColumn<int>("kind");
    const QStringList cases{QStringLiteral("duplicate-node"), QStringLiteral("unknown-member"),
        QStringLiteral("duplicate-member"), QStringLiteral("coincident-groups"),
        QStringLiteral("overlapping-membership"), QStringLiteral("node-outside-child"),
        QStringLiteral("child-outside-root"), QStringLiteral("multiline-title"),
        QStringLiteral("bad-route-point"), QStringLiteral("bad-label-size"),
        QStringLiteral("duplicate-group-id"), QStringLiteral("uncovered-node"),
        QStringLiteral("duplicate-frame"), QStringLiteral("missing-title"),
        QStringLiteral("title-dx"), QStringLiteral("nested-title-span"),
        QStringLiteral("unrelated-rectangle"), QStringLiteral("transformed-root"),
        QStringLiteral("oversized-json"), QStringLiteral("wrong-edge-type"),
        QStringLiteral("wrong-route-type"), QStringLiteral("wrong-anchor-type"),
        QStringLiteral("wrong-edges-type")};
    for (int i = 0; i < cases.size(); ++i) {
        QTest::newRow(qPrintable(cases.at(i))) << i;
    }
}

void MermaidGroupTests::rejectedLayouts()
{
    QFETCH(int, kind);
    auto original = fixture(QStringLiteral("svg"));
    auto metadata = QJsonDocument::fromJson(fixture(QStringLiteral("json"))).object();
    auto nodes = metadata.value("nodes").toArray();
    auto groups = metadata.value("subgraphs").toArray();
    auto edges = metadata.value("edges").toArray();
    if (kind == 0) {
        nodes.append(nodes.first());
    } else if (kind == 11) {
        nodes.append(QJsonObject{{"id", "outside"}, {"x", 330}, {"y", 190},
                                 {"width", 10}, {"height", 10}});
    } else if (kind == 8) {
        edges.append(QJsonObject{{"points", QJsonArray{QJsonArray{"bad", 10}}}});
    } else if (kind == 9) {
        edges.append(QJsonObject{{"label_anchor", QJsonArray{150, 5}},
                                 {"label_width", -1}, {"label_height", 20}});
    } else if (kind == 19) {
        edges.append(QStringLiteral("bad"));
    } else if (kind == 20) {
        edges.append(QJsonObject{{"points", "bad"}});
    } else if (kind == 21) {
        edges.append(QJsonObject{{"label_anchor", "bad"}});
    } else if (kind >= 1 && kind <= 7) {
        auto group = groups.at(2).toObject();
        if (kind == 1) { group.insert("nodes", QJsonArray{"unknown"}); }
        if (kind == 2) { group.insert("nodes", QJsonArray{"A", "A"}); }
        if (kind == 3) { group.insert("nodes", QJsonArray{"A", "B"}); }
        if (kind == 4) { group.insert("nodes", QJsonArray{"A", "C"}); }
        if (kind == 5) { group.insert("x", 130); }
        if (kind == 6) { group.insert("x", -100); }
        if (kind == 7) {
            group = groups.first().toObject();
            group.insert("label", "Левая\nгруппа");
            groups[0] = group;
        } else {
            groups[2] = group;
        }
    } else if (kind == 10) {
        auto group = groups.at(1).toObject();
        group.insert("id", "Left");
        groups[1] = group;
    } else if (kind >= 12 && kind <= 17) {
        QDomDocument document;
        QVERIFY(parse(document, original));
        auto heading = byId(document, QStringLiteral("heading-right"));
        QVERIFY(!heading.isNull());
        if (kind == 12) {
            auto frame = byId(document, QStringLiteral("outer-right"));
            QVERIFY(!frame.isNull());
            frame.parentNode().appendChild(frame.cloneNode(true));
        }
        if (kind == 13) { heading.parentNode().removeChild(heading); }
        if (kind == 14) { heading.setAttribute("dx", 10); }
        if (kind == 15) {
            auto span = document.createElementNS(QStringLiteral("http://www.w3.org/2000/svg"), "tspan");
            span.appendChild(document.createTextNode(heading.text()));
            heading.removeChild(heading.firstChild());
            heading.appendChild(span);
        }
        if (kind == 16) {
            auto rectangle = document.createElementNS(
                QStringLiteral("http://www.w3.org/2000/svg"), "rect");
            rectangle.setAttribute("x", 320);
            rectangle.setAttribute("y", 10);
            rectangle.setAttribute("width", 20);
            rectangle.setAttribute("height", 10);
            document.documentElement().appendChild(rectangle);
        }
        if (kind == 17) { document.documentElement().setAttribute("transform", "translate(10 10)"); }
        original = document.toByteArray(-1);
    }
    metadata.insert("nodes", nodes);
    metadata.insert("subgraphs", groups);
    if (kind == 22) {
        metadata.insert("edges", "bad");
    } else {
        metadata.insert("edges", edges);
    }
    const auto layout = kind == 18 ? QByteArray(4 * 1024 * 1024 + 1, ' ')
                                   : QJsonDocument(metadata).toJson();
    QCOMPARE(SvgGroups::reserveOuterHeading(original, layout), original);
}

void MermaidGroupTests::expandedFramesCannotIntersect()
{
    auto metadata = QJsonDocument::fromJson(fixture(QStringLiteral("json"))).object();
    auto groups = metadata.value("subgraphs").toArray();
    for (int i : {1, 3}) {
        auto group = groups.at(i).toObject();
        group.insert("x", group.value("x").toDouble() - 400);
        group.insert("y", group.value("y").toDouble() + 130);
        groups[i] = group;
    }
    auto nodes = metadata.value("nodes").toArray();
    for (int i : {2, 3}) {
        auto node = nodes.at(i).toObject();
        node.insert("x", node.value("x").toDouble() - 400);
        node.insert("y", node.value("y").toDouble() + 130);
        nodes[i] = node;
    }
    metadata.insert("subgraphs", groups);
    metadata.insert("nodes", nodes);
    metadata.insert("edges", QJsonArray{});
    QDomDocument document;
    QVERIFY(parse(document, fixture(QStringLiteral("svg"))));
    for (const auto& id : {QStringLiteral("outer-right"), QStringLiteral("heading-right"),
                           QStringLiteral("child-right"), QStringLiteral("node-C"),
                           QStringLiteral("node-D")}) {
        auto element = byId(document, id);
        QVERIFY(!element.isNull());
        element.setAttribute("x", element.attribute("x").toDouble() - 400);
        element.setAttribute("y", element.attribute("y").toDouble() + 130);
    }
    auto root = document.documentElement();
    root.setAttribute("height", 360);
    root.setAttribute("viewBox", "0 0 700 360");
    root.firstChildElement().setAttribute("height", 360);
    const auto original = document.toByteArray(-1);
    QCOMPARE(SvgGroups::reserveOuterHeading(original, QJsonDocument(metadata).toJson()), original);
}

void MermaidGroupTests::multilineGeometry_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<int>("scale");
    QTest::addColumn<bool>("wrapped");
    for (bool wrapped : {false, true}) {
        for (bool dark : {false, true}) {
            for (int scale : {1, 2}) {
                const QString name = QStringLiteral("%1%2-%3x")
                    .arg(wrapped ? QStringLiteral("wrapped-") : QString(),
                         dark ? QStringLiteral("dark") : QStringLiteral("light"))
                    .arg(scale);
                QTest::newRow(qPrintable(name)) << dark << scale << wrapped;
            }
        }
    }
}

void MermaidGroupTests::multilineGeometry()
{
    QFETCH(bool, dark);
    QFETCH(int, scale);
    QFETCH(bool, wrapped);
    auto [original, layout] = multilineFixture();
    QVERIFY(!original.isEmpty() && !layout.isEmpty());
    if (wrapped) {
        auto metadata = QJsonDocument::fromJson(layout).object();
        auto groups = metadata.value("subgraphs").toArray();
        auto left = groups.at(0).toObject();
        left.insert("label", titles.at(0) + " " + continuationLines.at(0)
            + "<br/>" + continuationLines.at(1));
        groups[0] = left;
        auto right = groups.at(1).toObject();
        right.insert("label", titles.at(1) + " " + continuationLines.at(2));
        groups[1] = right;
        metadata.insert("subgraphs", groups);
        layout = QJsonDocument(metadata).toJson();
    }
    if (dark) { original.replace("#ffffff", "#1f2937"); }
    // Both native HTML line-break spellings and literal newlines are bounded data.
    if (scale == 2) { layout.replace("<br/>", dark ? "\\n" : "<BR >"); }
    const auto repaired = SvgGroups::reserveOuterHeading(original, layout);
    QVERIFY(repaired != original);
    QCOMPARE(SvgGroups::reserveOuterHeading(repaired, layout), repaired);
    QCOMPARE(unchangedGeometry(repaired), unchangedGeometry(original));
    QDomDocument before;
    QDomDocument after;
    QVERIFY(parse(before, original) && parse(after, repaired));
    for (const auto& side : {QStringLiteral("left"), QStringLiteral("right")}) {
        const int count = side == QStringLiteral("left") ? 3 : 2;
        double previousY = 0;
        for (int i = 0; i < count; ++i) {
            const QString id = QStringLiteral("heading-") + side
                + (i == 0 ? QString() : QString::number(i + 1));
            const auto line = byId(after, id);
            QVERIFY(!line.isNull());
            const double y = line.attribute("y").toDouble();
            const double expectedShift = side == QStringLiteral("left") ? 76.8 : 34.8;
            QVERIFY(qAbs(y - byId(before, id).attribute("y").toDouble() + expectedShift) < 0.01);
            if (i > 0) { QVERIFY(qAbs(y - previousY - 24) < 0.01); }
            previousY = y;
        }
    }
    QSvgRenderer beforeSvg(original);
    QSvgRenderer afterSvg(repaired);
    QVERIFY(beforeSvg.isValid() && afterSvg.isValid());
    QVERIFY(greenPixels(afterSvg, scale) > greenPixels(beforeSvg, scale) + 80 * scale);
    for (const auto& id : {QStringLiteral("heading-left3"), QStringLiteral("heading-right2")}) {
        const auto heading = afterSvg.boundsOnElement(id);
        const QString child = id.contains("left") ? QStringLiteral("child-left")
                                                   : QStringLiteral("child-right");
        QVERIFY(heading.bottom() < afterSvg.boundsOnElement(child).top() - 7);
    }
    QByteArray prefixed = original;
    prefixed.replace("<svg ", "<s:svg xmlns:s=\"http://www.w3.org/2000/svg\" ");
    prefixed.replace("</svg>", "</s:svg>");
    QCOMPARE(unchangedGeometry(SvgGroups::reserveOuterHeading(prefixed, layout)),
             unchangedGeometry(prefixed));
}

void MermaidGroupTests::rejectedMultiline_data()
{
    QTest::addColumn<int>("kind");
    const QStringList cases{QStringLiteral("missing-line"), QStringLiteral("wrong-line"),
        QStringLiteral("wrong-x"), QStringLiteral("backwards-y"), QStringLiteral("different-font"),
        QStringLiteral("too-many-lines"), QStringLiteral("empty-line"),
        QStringLiteral("extra-adjacent-line"), QStringLiteral("line-transform"),
        QStringLiteral("excessive-line-gap"), QStringLiteral("overlapping-lines")};
    for (int i = 0; i < cases.size(); ++i) { QTest::newRow(qPrintable(cases.at(i))) << i; }
}

void MermaidGroupTests::rejectedMultiline()
{
    QFETCH(int, kind);
    auto [svg, layout] = multilineFixture();
    QDomDocument document;
    QVERIFY(parse(document, svg));
    auto line = byId(document, QStringLiteral("heading-left2"));
    QVERIFY(!line.isNull());
    if (kind == 0) { line.parentNode().removeChild(line); }
    if (kind == 1) { line.firstChild().setNodeValue(QStringLiteral("Неизвестная строка")); }
    if (kind == 2) { line.setAttribute("x", 151); }
    if (kind == 3) { line.setAttribute("y", 35); }
    if (kind == 4) { line.setAttribute("font-size", 18); }
    if (kind == 8) { line.setAttribute("transform", "translate(0 1)"); }
    if (kind == 9) { line.setAttribute("y", 100); }
    if (kind == 10) { line.setAttribute("y", 37); }
    if (kind == 7) {
        auto last = byId(document, QStringLiteral("heading-left3"));
        auto extra = last.cloneNode(true).toElement();
        extra.setAttribute("id", "extra-line");
        extra.setAttribute("y", 108);
        last.parentNode().insertAfter(extra, last);
    }
    if (kind == 5 || kind == 6) {
        auto metadata = QJsonDocument::fromJson(layout).object();
        auto groups = metadata.value("subgraphs").toArray();
        auto group = groups.first().toObject();
        group.insert("label", kind == 5 ? QStringLiteral("Строка<br/>").repeated(9)
                                       : QStringLiteral("Левая группа<br/><br/>Третий уровень"));
        groups[0] = group;
        metadata.insert("subgraphs", groups);
        layout = QJsonDocument(metadata).toJson();
    }
    svg = document.toByteArray(-1);
    QCOMPARE(SvgGroups::reserveOuterHeading(svg, layout), svg);
}

void MermaidGroupTests::nativeRenderer_data()
{
    QTest::addColumn<bool>("multiline");
    QTest::addColumn<bool>("wrapped");
    QTest::newRow("single-line") << false << false;
    QTest::newRow("multiline") << true << false;
    QTest::newRow("wrapped") << false << true;
}

void MermaidGroupTests::rejectedWrapping_data()
{
    QTest::addColumn<int>("kind");
    const QStringList cases{QStringLiteral("wrong-word"), QStringLiteral("missing-space"),
        QStringLiteral("repeated-boundary-space"), QStringLiteral("nbsp-boundary"),
        QStringLiteral("tab-boundary"), QStringLiteral("split-word"),
        QStringLiteral("merged-explicit-break"), QStringLiteral("missing-final-line"),
        QStringLiteral("empty-line"), QStringLiteral("nonadjacent-line"),
        QStringLiteral("added-leading-space")};
    for (int i = 0; i < cases.size(); ++i) { QTest::newRow(qPrintable(cases.at(i))) << i; }
}

void MermaidGroupTests::rejectedWrapping()
{
    QFETCH(int, kind);
    auto [svg, layout] = multilineFixture();
    QDomDocument document;
    QVERIFY(parse(document, svg));
    auto first = byId(document, QStringLiteral("heading-left"));
    auto second = byId(document, QStringLiteral("heading-left2"));
    auto third = byId(document, QStringLiteral("heading-left3"));
    QVERIFY(!first.isNull() && !second.isNull() && !third.isNull());
    QString label = titles.first() + " " + continuationLines.at(0)
        + " " + continuationLines.at(1);
    if (kind == 0) { label.replace(QStringLiteral("группа"), QStringLiteral("группы")); }
    if (kind >= 1 && kind <= 4) {
        const QStringList separators{QString(), QStringLiteral("  "),
            QString(QChar(0x00a0)), QStringLiteral("\t")};
        label = titles.first() + separators.at(kind - 1) + continuationLines.at(0)
            + " " + continuationLines.at(1);
    }
    if (kind == 5) {
        first.firstChild().setNodeValue(QStringLiteral("Левая груп"));
        second.firstChild().setNodeValue(QStringLiteral("па Обработка данных"));
    }
    if (kind == 6) {
        label = titles.first() + "<br/>" + continuationLines.at(0)
            + "<br/>" + continuationLines.at(1);
        first.firstChild().setNodeValue(titles.first() + " " + continuationLines.at(0));
        second.parentNode().removeChild(second);
    }
    if (kind == 7) { third.parentNode().removeChild(third); }
    if (kind == 8) { second.firstChild().setNodeValue(QString()); }
    if (kind == 9) {
        auto intervening = document.createElementNS(
            QStringLiteral("http://www.w3.org/2000/svg"), QStringLiteral("g"));
        first.parentNode().insertAfter(intervening, first);
    }
    if (kind == 10) { second.firstChild().setNodeValue(" " + continuationLines.at(0)); }
    auto metadata = QJsonDocument::fromJson(layout).object();
    auto groups = metadata.value("subgraphs").toArray();
    auto group = groups.first().toObject();
    group.insert("label", label);
    groups[0] = group;
    metadata.insert("subgraphs", groups);
    svg = document.toByteArray(-1);
    QCOMPARE(SvgGroups::reserveOuterHeading(svg, QJsonDocument(metadata).toJson()), svg);
}

void MermaidGroupTests::lineLimit_data()
{
    QTest::addColumn<bool>("wrapped");
    QTest::addColumn<int>("count");
    QTest::newRow("eight-explicit") << false << 8;
    QTest::newRow("eight-wrapped") << true << 8;
    QTest::newRow("nine-wrapped-rejected") << true << 9;
}

void MermaidGroupTests::lineLimit()
{
    QFETCH(bool, wrapped);
    QFETCH(int, count);
    auto [svg, layout] = multilineFixture();
    QDomDocument document;
    QVERIFY(parse(document, svg));
    auto first = byId(document, QStringLiteral("heading-left"));
    for (const auto& id : {QStringLiteral("heading-left2"), QStringLiteral("heading-left3")}) {
        const auto line = byId(document, id);
        document.documentElement().removeChild(line);
    }
    auto previous = first;
    for (int i = 1; i < count; ++i) {
        auto line = first.cloneNode(true).toElement();
        line.setAttribute("id", QStringLiteral("heading-left") + QString::number(i + 1));
        line.setAttribute("y", 36 + i * 24);
        line.firstChild().setNodeValue(QStringLiteral("Строка"));
        document.documentElement().insertAfter(line, previous);
        previous = line;
    }
    byId(document, QStringLiteral("outer-left")).setAttribute("height", 320);
    document.documentElement().setAttribute("height", 400);
    document.documentElement().setAttribute("viewBox", "0 0 700 400");
    document.documentElement().firstChildElement().setAttribute("height", 400);
    auto metadata = QJsonDocument::fromJson(layout).object();
    auto groups = metadata.value("subgraphs").toArray();
    auto group = groups.first().toObject();
    group.insert("height", 320);
    group.insert("label", titles.first()
        + (wrapped ? QStringLiteral(" Строка") : QStringLiteral("<br/>Строка")).repeated(count - 1));
    groups[0] = group;
    metadata.insert("subgraphs", groups);
    svg = document.toByteArray(-1);
    layout = QJsonDocument(metadata).toJson();
    const auto repaired = SvgGroups::reserveOuterHeading(svg, layout);
    if (count > 8) {
        QCOMPARE(repaired, svg);
        return;
    }
    QVERIFY(repaired != svg);
    QCOMPARE(SvgGroups::reserveOuterHeading(repaired, layout), repaired);
    QDomDocument after;
    QVERIFY(parse(after, repaired));
    for (int i = 0; i < 8; ++i) {
        const QString id = QStringLiteral("heading-left")
            + (i == 0 ? QString() : QString::number(i + 1));
        QVERIFY(qAbs(byId(after, id).attribute("y").toDouble() - (36 + i * 24 - 196.8)) < 0.01);
    }
}

void MermaidGroupTests::nativeRenderer()
{
    QFETCH(bool, multiline);
    QFETCH(bool, wrapped);
    const QString program = MermaidRenderer::findProgram();
    if (program.isEmpty()) { QSKIP("Native mmdr is required"); }
    const QString source = QString::fromUtf8(fixture(QStringLiteral("mmd"), multiline, wrapped));
    QVERIFY(!source.isEmpty());
    for (bool dark : {false, true}) {
        const QString theme = dark ? QStringLiteral("dark") : QStringLiteral("neutral");
        const QString name = (wrapped ? QStringLiteral("wrapped-")
            : multiline ? QStringLiteral("multiline-") : QString()) + theme;
        const QString rawPath = QDir(m_artifacts).filePath(name + QStringLiteral("-raw.svg"));
        const QString layoutPath = QDir(m_artifacts).filePath(name + QStringLiteral("-layout.json"));
        QVERIFY(!QFile::exists(rawPath) && !QFile::exists(layoutPath));
        QProcess process;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("RAYON_NUM_THREADS"), QStringLiteral("1"));
        process.setProcessEnvironment(environment);
        process.start(program, {QStringLiteral("-i"), QStringLiteral(MDGUI_FIXTURE_DIR)
            + QLatin1Char('/') + fixtureName(multiline, wrapped) + QStringLiteral(".mmd"),
            QStringLiteral("-t"), theme,
            QStringLiteral("-o"), rawPath, QStringLiteral("--dumpLayout"), layoutPath});
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitCode(), 0);
        const auto original = SvgText::normalizeLines(readBytes(rawPath));
        const auto repaired = SvgGroups::reserveOuterHeading(original, readBytes(layoutPath));
        QVERIFY(repaired != original);
        QCOMPARE(unchangedGeometry(repaired), unchangedGeometry(original));
        QCOMPARE(SvgGroups::reserveOuterHeading(repaired, readBytes(layoutPath)), repaired);
        MermaidRenderer renderer;
        const auto result = renderer.render(source, program, dark, [] { return false; });
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.svg, repaired);
        QCOMPARE(renderer.render(source, program, dark, [] { return false; }).svg, result.svg);
        QDomDocument document;
        QVERIFY(parse(document, repaired));
        int headings = 0;
        for (auto element = document.documentElement().firstChildElement(); !element.isNull();
             element = element.nextSiblingElement()) {
            if (element.localName() == QStringLiteral("text")
                && isHeadingLine(element.text())) {
                ++headings;
                QVERIFY(element.attribute("y").toDouble() + 16 * 0.3 + 8
                        <= (multiline || wrapped ? 56.02 : 20.02));
            }
        }
        QCOMPARE(headings, multiline || wrapped ? 5 : 2);
        PreviewRequest request;
        request.source = QStringLiteral("```mermaid\n") + source + QStringLiteral("```\n");
        request.width = 520;
        request.dark = dark;
        request.mermaidProgram = program;
        const auto preview = preparePreview(request, [] { return false; }, &renderer);
        QVERIFY(preview);
        int images = 0;
        for (auto block = preview->begin(); block.isValid(); block = block.next()) {
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                images += it.fragment().charFormat().isImageFormat();
            }
        }
        QCOMPARE(images, 1);
        QVERIFY(writeNew(QDir(m_artifacts).filePath(name + QStringLiteral("-repaired.svg")), repaired));
        QVERIFY(saveSvgImage(QDir(m_artifacts).filePath(name + QStringLiteral("-raw.png")), original));
        QVERIFY(saveSvgImage(QDir(m_artifacts).filePath(name + QStringLiteral("-repaired.png")),
                             repaired));
    }
}

void MermaidGroupTests::preparation_data()
{
    QTest::addColumn<bool>("native");
    QTest::addColumn<bool>("vector");
    QTest::addColumn<bool>("multiline");
    QTest::addColumn<bool>("wrapped");
    QTest::newRow("fixture-svg") << false << true << false << false;
    QTest::newRow("fixture-png") << false << false << false << false;
    QTest::newRow("native-svg") << true << true << false << false;
    QTest::newRow("native-png") << true << false << false << false;
    QTest::newRow("native-multiline-svg") << true << true << true << false;
    QTest::newRow("native-multiline-png") << true << false << true << false;
    QTest::newRow("native-wrapped-svg") << true << true << false << true;
    QTest::newRow("native-wrapped-png") << true << false << false << true;
}

void MermaidGroupTests::preparation()
{
    QFETCH(bool, native);
    QFETCH(bool, vector);
    QFETCH(bool, multiline);
    QFETCH(bool, wrapped);
    const QString program = native ? MermaidRenderer::findProgram()
                                   : QStringLiteral(MDGUI_FAKE_MERMAID);
    if (program.isEmpty()) { QSKIP("Native mmdr is required"); }
    const QString source = QStringLiteral("BeforeMarker\n\n```mermaid\n")
        + (native ? QString::fromUtf8(fixture(QStringLiteral("mmd"), multiline, wrapped))
                  : QStringLiteral("flowchart LR\n%% MULTI_HEADING\nsubgraph L\nA\nend\n"
                                   "subgraph R\nB\nend\n"))
        + QStringLiteral("```\n\nAfterMarker\n");
    QTemporaryDir directory;
    ExportPreparation worker(source, directory.path(), vector, program, {});
    QSignalSpy finished(&worker, &QThread::finished);
    worker.start();
    QVERIFY(!finished.isEmpty() || finished.wait(15000));
    worker.wait();
    QVERIFY2(worker.result.error.isEmpty(), qPrintable(worker.result.error));
    QVERIFY(worker.result.markdown.contains("BeforeMarker")
            && worker.result.markdown.contains("AfterMarker"));
    QVERIFY(!worker.result.markdown.contains("```mermaid"));
    MermaidRenderer renderer;
    const QString diagram = native
        ? QString::fromUtf8(fixture(QStringLiteral("mmd"), multiline, wrapped))
        : QStringLiteral("flowchart LR\n%% MULTI_HEADING\nsubgraph L\nA\nend\nsubgraph R\nB\nend\n");
    const auto expected = renderer.render(diagram, program, false, [] { return false; });
    QVERIFY2(expected.error.isEmpty(), qPrintable(expected.error));
    if (vector) {
        QCOMPARE(readBytes(directory.filePath(QStringLiteral("mermaid-1.svg"))), expected.svg);
    } else {
        const QImage image(directory.filePath(QStringLiteral("mermaid-1.png")));
        QVERIFY(!image.isNull());
        QSvgRenderer svg(expected.svg);
        const double ratio = svg.viewBoxF().width() / svg.viewBoxF().height();
        QVERIFY(qAbs(double(image.width()) / image.height() - ratio) < 0.02);
        QVERIFY(image.height() > (native ? 200 : 330));
    }
}

void MermaidGroupTests::realFormats_data()
{
    QTest::addColumn<ExportService::Format>("format");
    QTest::addColumn<bool>("multiline");
    QTest::addColumn<bool>("wrapped");
    for (int kind = 0; kind < 3; ++kind) {
        const bool multiline = kind == 1;
        const bool wrapped = kind == 2;
        for (auto format : {ExportService::Format::Pdf, ExportService::Format::Odt,
                            ExportService::Format::Html, ExportService::Format::Epub,
                            ExportService::Format::Fb2}) {
            const QString name = (wrapped ? QStringLiteral("wrapped-")
                : multiline ? QStringLiteral("multiline-") : QString())
                + ExportService::extension(format);
            QTest::newRow(qPrintable(name)) << format << multiline << wrapped;
        }
    }
}

void MermaidGroupTests::realFormats()
{
    QFETCH(ExportService::Format, format);
    QFETCH(bool, multiline);
    QFETCH(bool, wrapped);
    const QString program = MermaidRenderer::findProgram();
    ExportService service;
    if (program.isEmpty() || !service.isAvailable(format)) {
        QSKIP("Native mmdr and converter are required");
    }
    const QByteArray oldRenderer = qgetenv("MDGUI_MERMAID_RENDERER");
    const bool wasSet = qEnvironmentVariableIsSet("MDGUI_MERMAID_RENDERER");
    const auto restore = qScopeGuard([&] {
        if (wasSet) { qputenv("MDGUI_MERMAID_RENDERER", oldRenderer); }
        else { qunsetenv("MDGUI_MERMAID_RENDERER"); }
    });
    qputenv("MDGUI_MERMAID_RENDERER", program.toUtf8());
    QTemporaryDir directory;
    const QString sourcePath = directory.filePath(QStringLiteral("Исходник с пробелами.md"));
    QVERIFY(writeNew(sourcePath, QByteArrayLiteral("OriginalOnDisk")));
    const QString prefixName = wrapped ? QStringLiteral("wrapped-headings")
        : multiline ? QStringLiteral("multiline-headings") : QStringLiteral("multiple-headings");
    const QString target = QDir(m_artifacts).filePath(prefixName + QLatin1Char('.')
        + ExportService::extension(format));
    QVERIFY(!QFile::exists(target));
    const QString source = QStringLiteral("# Проверка\n\nBeforeMarker\n\n```mermaid\n")
        + QString::fromUtf8(fixture(QStringLiteral("mmd"), multiline, wrapped))
        + QStringLiteral("```\n\nAfterMarker\n");
    ExportOptions options;
    options.diagrams.overflow = DiagramOptions::OverflowPolicy::Warn; // One image for exact comparison.
    QSignalSpy finished(&service, &ExportService::finished);
    QString error;
    QVERIFY2(service.start(source, sourcePath, target, format, options, &error), qPrintable(error));
    QVERIFY(!finished.isEmpty() || finished.wait(120000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QCOMPARE(readBytes(sourcePath), QByteArrayLiteral("OriginalOnDisk"));
    QVERIFY(QDir(m_artifacts).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
    const auto bytes = readBytes(target);
    QVERIFY(bytes.size() > 100);
    QTemporaryDir expectedDirectory;
    ExportPreparation expected(source, expectedDirectory.path(), format == ExportService::Format::Html,
                               program, options.diagrams,
                               format == ExportService::Format::Epub
                                   || format == ExportService::Format::Fb2);
    QSignalSpy prepared(&expected, &QThread::finished);
    expected.start();
    QVERIFY(!prepared.isEmpty() || prepared.wait(15000));
    expected.wait();
    QVERIFY2(expected.result.error.isEmpty(), qPrintable(expected.result.error));
    const QImage expectedImage(expectedDirectory.filePath(QStringLiteral("mermaid-1.png")));
    if (format == ExportService::Format::Html) {
        const QByteArray prefix("data:image/svg+xml;base64,");
        const auto begin = bytes.indexOf(prefix);
        QVERIFY(begin >= 0);
        const auto end = bytes.indexOf('"', begin);
        const auto svg = QByteArray::fromBase64(
            bytes.mid(begin + prefix.size(), end - begin - prefix.size()));
        QCOMPARE(svg, readBytes(expectedDirectory.filePath(QStringLiteral("mermaid-1.svg"))));
        QVERIFY(bytes.contains("BeforeMarker") && bytes.contains("AfterMarker"));
    } else if (format == ExportService::Format::Odt || format == ExportService::Format::Epub) {
        const QImage embedded = QImage::fromData(firstZipImage(target));
        QVERIFY(!embedded.isNull() && !expectedImage.isNull());
        QCOMPARE(embedded, expectedImage);
    } else if (format == ExportService::Format::Fb2) {
        QXmlStreamReader xml(bytes);
        QImage embedded;
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isStartElement() && xml.name() == QStringLiteral("binary")) {
                embedded = QImage::fromData(QByteArray::fromBase64(xml.readElementText().toUtf8()));
            }
        }
        QVERIFY(!xml.hasError() && !embedded.isNull() && !expectedImage.isNull());
        QCOMPARE(embedded, expectedImage);
    } else {
        const QString pdfimages = QStandardPaths::findExecutable(QStringLiteral("pdfimages"));
        if (pdfimages.isEmpty()) { QSKIP("Poppler pdfimages is required for PDF image verification"); }
        const QString prefix = QDir(m_artifacts).filePath(prefixName + QStringLiteral("-pdf-image"));
        QProcess process;
        process.start(pdfimages, {QStringLiteral("-png"), target, prefix});
        QVERIFY(process.waitForFinished(15000));
        QCOMPARE(process.exitCode(), 0);
        const QImage embedded(prefix + QStringLiteral("-000.png"));
        QVERIFY(!embedded.isNull() && !expectedImage.isNull());
        QCOMPARE(embedded.convertToFormat(QImage::Format_RGB32),
                 expectedImage.convertToFormat(QImage::Format_RGB32));
    }
}

QTEST_MAIN(MermaidGroupTests)
#include "mermaid_group_tests.moc"
