#include "export/export_service.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTextBoundaryFinder>
#include <QTemporaryDir>
#include <QTest>
#include <QXmlStreamReader>
#include <functional>
#include <algorithm>

namespace {
QString fixtures() { return qEnvironmentVariable("MDGUI_TABLE_FIXTURES", MDGUI_FIXTURE_DIR); }
QString tableFilterPath() { return qEnvironmentVariable("MDGUI_TABLE_FILTER_PATH", MDGUI_TABLE_FILTER); }
QString tableInspectorPath() { return qEnvironmentVariable("MDGUI_TABLE_INSPECTOR_PATH", MDGUI_TABLE_INSPECTOR); }
QString converter() { return qEnvironmentVariable("MDGUI_TABLE_CONVERTER", MDGUI_FAKE_CONVERTER); }

bool raw(const QJsonValue& value, const QString& text)
{
    const auto node = value.toObject();
    return node.value("t") == "RawInline" && node.value("c").toArray() == QJsonArray({"latex", text});
}

bool breakMarker(const QJsonValue& value)
{
    return raw(value, "\\penalty100\\relax{}") || raw(value, "\\penalty10\\relax{}");
}

// A word wrapper has an original branch and a candidate branch. Compare both
// against the original and verify candidate boundaries with Qt's grapheme API.
bool word(const QJsonArray& array, qsizetype start, qsizetype* end, QJsonValue* original,
          QList<int>* boundaries = nullptr)
{
    if (!raw(array[start], "\\MDGUITableWord{") || start + 3 >= array.size()
        || array[start + 1].toObject().value("t") != "Str" || !raw(array[start + 2], "}{")) { return false; }
    QString combined;
    for (qsizetype i = start + 3; i < array.size(); ++i) {
        if (raw(array[i], "}")) {
            if (combined != array[start + 1].toObject().value("c").toString()) { return false; }
            *original = array[start + 1]; *end = i; return true;
        }
        if (breakMarker(array[i])) {
            if (boundaries) { boundaries->append(static_cast<int>(combined.size())); }
        } else if (array[i].toObject().value("t") == "Str") { combined += array[i].toObject().value("c").toString(); }
        else { return false; }
    }
    return false;
}

QJsonObject withoutHeader(QJsonObject document)
{
    auto meta = document.value("meta").toObject();
    const auto includes = meta.value("header-includes").toObject().value("c").toArray();
    if (includes.size() == 1) {
        const auto blocks = includes.first().toObject().value("c").toArray();
        if (blocks.size() == 1 && blocks.first().toObject().value("t") == "RawBlock"
            && blocks.first().toObject().value("c").toArray().at(1).toString().startsWith("% MDGUI table word wrapping\n")) {
            meta.remove("header-includes"); document["meta"] = meta;
        }
    }
    return document;
}
QByteArray readBytes(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool writeBytes(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

struct ToolResult {
    int code = -1;
    QByteArray output;
    QByteArray error;
};

ToolResult pandoc(const QByteArray& input, const QStringList& arguments)
{
    QProcess process;
    process.start(QStandardPaths::findExecutable("pandoc"), arguments);
    if (!process.waitForStarted(5000)) { return {}; }
    process.write(input);
    process.closeWriteChannel();
    if (!process.waitForFinished(30000)) {
        process.kill();
        process.waitForFinished(1000);
        return {};
    }
    return {process.exitCode(), process.readAllStandardOutput(), process.readAllStandardError()};
}

// Undo only the documented transformation to compare the complete original AST:
// column widths, fixed break markers and adjacent pieces of the same Code node.
QJsonValue normalized(QJsonValue value, int* tables = nullptr)
{
    if (value.isObject()) {
        auto object = value.toObject();
        if (object.value("t") == "Table") {
            if (tables) { ++*tables; }
            auto contents = object.value("c").toArray();
            auto columns = contents.at(2).toArray();
            for (qsizetype index = 0; index < columns.size(); ++index) {
                auto column = columns.at(index).toArray();
                column[1] = QJsonObject{{"t", "ColWidthDefault"}};
                columns[index] = column;
            }
            contents[2] = columns;
            object["c"] = contents;
        }
        for (auto it = object.begin(); it != object.end(); ++it) {
            it.value() = normalized(it.value(), tables);
        }
        return object;
    }
    if (value.isArray()) {
        QJsonArray result;
        const auto array = value.toArray();
        for (qsizetype i = 0; i < array.size(); ++i) {
            QJsonValue original; qsizetype end = i;
            if (word(array, i, &end, &original)) { result.append(original); i = end; continue; }
            const auto item = array[i];
            const auto object = item.toObject();
            if (object.value("t") == "RawInline"
                && object.value("c").toArray() == QJsonArray({"latex", "\\penalty100\\relax{}"})) {
                continue;
            }
            const auto current = normalized(item, tables);
            if (!result.isEmpty() && object.value("t") == "Code") {
                auto previous = result.last().toObject();
                auto left = previous.value("c").toArray();
                const auto right = current.toObject().value("c").toArray();
                if (previous.value("t") == "Code" && left.at(0) == right.at(0)) {
                    left[1] = left.at(1).toString() + right.at(1).toString();
                    previous["c"] = left;
                    result[result.size() - 1] = previous;
                    continue;
                }
            }
            result.append(current);
        }
        return result;
    }
    return value;
}

QString compact(QString text)
{
    return text.remove(QRegularExpression(QStringLiteral("\\s+")));
}
} // namespace

class TableTests : public QObject {
    Q_OBJECT
private slots:
    void filter_data();
    void filter();
    void explicitWidths();
    void scopedArguments_data();
    void scopedArguments();
    void realPdf_data();
    void realPdf();
    void wrappingLimit();
    void wrappingLimit_data();
    void wordBoundaries();
    void widePdf_data();
    void widePdf();
};

void TableTests::filter_data()
{
    QTest::addColumn<bool>("quoted");
    QTest::newRow("top-level") << false;
    QTest::newRow("inside-quote") << true;
}

void TableTests::filter()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()) { QSKIP("Pandoc unavailable"); }
    QFETCH(bool, quoted);
    QByteArray source = readBytes(fixtures() + "/pdf-tables.md");
    QVERIFY(!source.isEmpty());
    if (quoted) { source = "> " + source.replace("\n", "\n> "); }
    const auto before = pandoc(source, {"--from=gfm", "--to=json"});
    QCOMPARE(before.code, 0);
    const auto after = pandoc(source, {"--from=gfm", "--to=latex",
        QStringLiteral("--lua-filter=") + tableFilterPath(),
        QStringLiteral("--lua-filter=") + tableInspectorPath()});
    QVERIFY2(after.code == 0, after.error.constData());
    const auto original = QJsonDocument::fromJson(before.output).object();
    const auto result = QJsonDocument::fromJson(after.error).object();
    QVERIFY(!original.isEmpty() && !result.isEmpty());
    int tables = 0;
    QCOMPARE(normalized(withoutHeader(result), &tables), normalized(original));
    QCOMPARE(tables, 2);
    QVERIFY(after.output.contains("\\real{0.3333}"));
    QVERIFY(after.output.contains("\\real{0.5000}"));
    QVERIFY(after.output.contains("\\centering\\arraybackslash"));
    QVERIFY(after.output.contains("\\raggedleft\\arraybackslash"));
    QVERIFY(after.output.contains("\\penalty100\\relax{}"));
    QVERIFY(after.output.contains("\\texttt{OutsideCodeUnchanged}"));
    QVERIFY(after.output.contains("OutsideBlockUnchanged"));
    QVERIFY(after.output.contains("\\textbf{"));
    QVERIFY(after.output.contains("\\emph{"));
    QVERIFY(after.output.contains("\\href{https://example.org/path}"));
    QVERIFY(!after.output.contains("\\end{longtable}\\end{longtable}"));
}

void TableTests::explicitWidths()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()) { QSKIP("Pandoc unavailable"); }
    const auto parsed = pandoc("| A | B |\n|---|---|\n| `code` | text |\n",
                               {"--from=gfm", "--to=json"});
    QCOMPARE(parsed.code, 0);
    auto document = QJsonDocument::fromJson(parsed.output).object();
    auto blocks = document.value("blocks").toArray();
    auto table = blocks.at(0).toObject();
    auto contents = table.value("c").toArray();
    auto columns = contents.at(2).toArray();
    for (int index = 0; index < 2; ++index) {
        auto column = columns.at(index).toArray();
        column[1] = QJsonObject{{"t", "ColWidth"}, {"c", index == 0 ? 0.25 : 0.75}};
        columns[index] = column;
    }
    contents[2] = columns;
    table["c"] = contents;
    blocks[0] = table;
    document["blocks"] = blocks;
    const auto result = pandoc(QJsonDocument(document).toJson(), {"--from=json", "--to=latex",
        QStringLiteral("--lua-filter=") + tableFilterPath(),
        QStringLiteral("--lua-filter=") + tableInspectorPath()});
    QCOMPARE(result.code, 0);
    QCOMPARE(QJsonDocument::fromJson(result.error).object(), document);
    QVERIFY(!result.output.contains("\\penalty100\\relax{}"));
}

void TableTests::scopedArguments_data()
{
    QTest::addColumn<int>("format");
    QTest::addColumn<bool>("typst");
    for (int index = 0; index < 5; ++index) {
        QTest::newRow(qPrintable(QString::number(index))) << index << false;
    }
    QTest::newRow("typst") << 0 << true;
}

void TableTests::scopedArguments()
{
    QFETCH(int, format);
    QFETCH(bool, typst);
    QTemporaryDir directory;
    const QString helper = converter();
    const QString engine = directory.filePath(typst ? "typst" : "xelatex");
    QVERIFY(QFile::link(helper, engine));
    const auto selected = static_cast<ExportService::Format>(format);
    if (selected == ExportService::Format::Odt
        && QStandardPaths::findExecutable("pandoc").isEmpty()) {
        QSKIP("Pandoc required for a valid ODT archive");
    }
    // ODT has a ZIP/XML postprocessor: use real Pandoc for this format. If the
    // LaTeX-only filter leaks here, its FORMAT assertion rejects the export.
    ExportService service(nullptr, selected == ExportService::Format::Odt ? QString() : helper,
                          engine);
    QSignalSpy finished(&service, &ExportService::finished);
    const QString source = "| A | B |\n|---|---|\n| `code` | text |\n";
    const QString target = directory.filePath("result." + ExportService::extension(selected));
    QVERIFY(service.start(source, {}, target, selected));
    QVERIFY(!finished.isEmpty() || finished.wait(10000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    if (selected == ExportService::Format::Odt) {
        QVERIFY(readBytes(target).startsWith("PK"));
        return;
    }
    const auto result = QJsonDocument::fromJson(readBytes(target)).object();
    QCOMPARE(result.value("input").toString(), source);
    int filters = 0;
    for (const auto& argument : result.value("arguments").toArray()) {
        if (argument.toString().endsWith("/latex_tables.lua")) { ++filters; }
    }
    QCOMPARE(filters, selected == ExportService::Format::Pdf && !typst ? 1 : 0);
}

void TableTests::realPdf_data()
{
    QTest::addColumn<int>("profile");
    QTest::newRow("a4-default") << 0;
    QTest::newRow("a5-12pt-paragraph") << 1;
}

void TableTests::realPdf()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()
        || QStandardPaths::findExecutable("xelatex").isEmpty()
        || QStandardPaths::findExecutable("pdftotext").isEmpty()) {
        QSKIP("Pandoc, XeLaTeX and pdftotext required");
    }
    QFETCH(int, profile);
    QTemporaryDir directory;
    const QString artifacts = qEnvironmentVariable("MDGUI_TABLE_ARTIFACTS");
    const QString root = artifacts.isEmpty() ? directory.path() : artifacts;
    const QString target = QDir(root).filePath(QStringLiteral("table-%1.pdf").arg(profile));
    ExportOptions options;
    if (profile) {
        options.page.paper = PageOptions::Paper::A5;
        options.page.leftMm = options.page.rightMm = 15;
        options.pdfText.size = PdfTextOptions::Size::Pt12;
        options.paragraph.enabled = true;
        options.paragraph.firstLineMm = 5;
        options.paragraph.lineSpacing = 1.2;
    }
    const QByteArray source = readBytes(fixtures() + "/pdf-tables.md");
    ExportService service(nullptr, {}, QStandardPaths::findExecutable("xelatex"));
    QSignalSpy finished(&service, &ExportService::finished);
    QString error;
    QVERIFY2(service.start(QString::fromUtf8(source), {}, target, ExportService::Format::Pdf,
                           options, &error), qPrintable(error));
    QVERIFY(!finished.isEmpty() || finished.wait(60000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QProcess text;
    text.start("pdftotext", {"-bbox", target, "-"});
    QVERIFY(text.waitForFinished(10000));
    QCOMPARE(text.exitCode(), 0);
    QXmlStreamReader xml(text.readAllStandardOutput());
    QString all;
    int words = 0;
    const qreal left = options.page.leftMm * 72 / 25.4;
    const qreal right = (options.page.sizeMm().width() - options.page.rightMm) * 72 / 25.4;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QStringLiteral("word")) {
            const auto attributes = xml.attributes();
            const qreal minimum = attributes.value("xMin").toDouble();
            const qreal maximum = attributes.value("xMax").toDouble();
            const QString word = xml.readElementText();
            // Pandoc's microtype profile optically protrudes punctuation. Do
            // not mistake a hanging period for an overflowing word or column.
            const qreal tolerance = word.size() == 1 && word.at(0).isPunct() ? 4 : 1;
            QVERIFY2(minimum >= left - tolerance && maximum <= right + tolerance,
                     qPrintable(QStringLiteral("%1 [%2, %3], page [%4, %5]")
                         .arg(word).arg(minimum).arg(maximum).arg(left).arg(right)));
            all += word;
            ++words;
        }
    }
    QVERIFY(!xml.hasError());
    QVERIFY(words > 60);
    for (const QString& marker : {QStringLiteral("CellEnd"),
             QStringLiteral("UnicodeEnd"), QStringLiteral("DetailEnd"),
             QStringLiteral("FinalMarker"), QStringLiteral("UnsupportedClassVersionError"),
             QStringLiteral("FirstIdentifierWithManyCharactersAndDigits0123456789"),
             QStringLiteral("путь/файл.md"), QStringLiteral("Кириллица"),
             QStringLiteral("a_b#c%{d}\\\\end{longtable}")}) {
        QVERIFY2(compact(all).contains(marker), qPrintable(marker));
    }
}

void TableTests::wordBoundaries()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()) { QSKIP("Pandoc unavailable"); }
    const QString source = "OutsideLongIdentifierUnchanged\n\n| ЗаголовокСтолбца | Details |\n|---|---|\n"
        "| **КодОбучения** | *ÁbcIdentifier* |\n"
        "| Ко҃дОбучения | 👩🏽‍💻ИмяСотрудника |\n"
        "| 🇷🇺КодОтдела | 각КодРегистрации |\n"
        "| Код名字Сотрудника | ؀AБПоследовательность |\n"
        "| [LongLinkLabelIdentifier](https://example.org/LongURLIdentifier) | ![AlternativeLongIdentifier](missing.png) |\n";
    const auto before = pandoc(source.toUtf8(), {"--from=gfm", "--to=json"});
    const auto after = pandoc(source.toUtf8(), {"--from=gfm", "--to=latex",
        "--lua-filter=" + tableFilterPath(), "--lua-filter=" + tableInspectorPath()});
    QVERIFY2(after.code == 0, after.error.constData());
    const auto original = QJsonDocument::fromJson(before.output).object();
    const auto transformed = QJsonDocument::fromJson(after.error).object();
    QCOMPARE(normalized(withoutHeader(transformed)), normalized(original));
    int words = 0;
    bool valid = true;
    std::function<void(const QJsonValue&)> inspect = [&](const QJsonValue& value) {
        if (value.isObject()) {
            const auto object = value.toObject();
            for (auto it = object.begin(); it != object.end(); ++it) { inspect(it.value()); }
        } else if (value.isArray()) {
            const auto array = value.toArray();
            for (qsizetype i = 0; i < array.size(); ++i) {
                qsizetype end = i; QJsonValue item; QList<int> boundaries;
                if (raw(array[i], "\\MDGUITableWord{")) {
                    if (!word(array, i, &end, &item, &boundaries)) { valid = false; return; }
                    QTextBoundaryFinder graphemes(QTextBoundaryFinder::Grapheme, item.toObject().value("c").toString());
                    for (int at : boundaries) {
                        graphemes.setPosition(at); if (!graphemes.isAtBoundary()) { valid = false; }
                    }
                    ++words; i = end;
                } else { inspect(array[i]); }
            }
        }
    };
    inspect(transformed); QVERIFY(valid); QVERIFY(words >= 10);
    QVERIFY(after.output.contains("\\href{https://example.org/LongURLIdentifier}"));
    QVERIFY(after.output.contains("OutsideLongIdentifierUnchanged"));
    QVERIFY(!after.output.contains("\\MDGUITableWord{AlternativeLongIdentifier}"));
}

void TableTests::widePdf_data()
{
    QTest::addColumn<bool>("styled");
    QTest::newRow("a4-default") << false;
    QTest::newRow("a4-paragraph-profile") << true;
}

void TableTests::widePdf()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()
        || QStandardPaths::findExecutable("xelatex").isEmpty()
        || QStandardPaths::findExecutable("pdftotext").isEmpty()) {
        QSKIP("Pandoc, XeLaTeX and pdftotext required");
    }
    QFETCH(bool, styled);
    QTemporaryDir directory;
    const auto root = qEnvironmentVariable("MDGUI_TABLE_ARTIFACTS", directory.path());
    const QString target = QDir(root).filePath(styled ? "wide-styled.pdf" : "wide-default.pdf");
    const auto source = readBytes(fixtures() + "/pdf-table-headers.md"); QVERIFY(!source.isEmpty());
    ExportOptions options;
    options.paragraph.enabled = styled;
    options.paragraph.firstLineMm = 8; options.paragraph.beforePt = 12;
    options.paragraph.afterPt = 15; options.paragraph.lineSpacing = 1.5;
    ExportService service(nullptr, {}, QStandardPaths::findExecutable("xelatex"));
    QSignalSpy finished(&service, &ExportService::finished); QString error;
    QVERIFY2(service.start(QString::fromUtf8(source), {}, target, ExportService::Format::Pdf, options, &error), qPrintable(error));
    QVERIFY(!finished.isEmpty() || finished.wait(60000));
    QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(1).toString()));
    QProcess text;
    text.start("pdftotext", {"-bbox", target, "-"}); QVERIFY(text.waitForFinished(10000));
    QCOMPARE(text.exitCode(), 0);
    struct Word { QString text; qreal left, right, top, bottom; };
    QList<Word> words;
    QList<Word> anchors;
    const auto bbox = text.readAllStandardOutput();
    if (!qEnvironmentVariableIsEmpty("MDGUI_TABLE_ARTIFACTS")) {
        QVERIFY(writeBytes(target + ".html", bbox));
    }
    QXmlStreamReader xml(bbox);
    int pages = 0;
    while (!xml.atEnd()) {
        xml.readNext();
        if (!xml.isStartElement()) { continue; }
        if (xml.name() == QStringLiteral("page")) {
            ++pages;
            QVERIFY(qAbs(xml.attributes().value("width").toDouble() - 210 * 72 / 25.4) < 1);
            QVERIFY(qAbs(xml.attributes().value("height").toDouble() - 297 * 72 / 25.4) < 1);
        } else if (xml.name() == QStringLiteral("word")) {
            const auto attrs = xml.attributes();
            Word current{{}, attrs.value("xMin").toDouble(), attrs.value("xMax").toDouble(),
                         attrs.value("yMin").toDouble(), attrs.value("yMax").toDouble()};
            current.text = xml.readElementText(); words.append(current);
            if (QRegularExpression("^C0[1-9]$").match(current.text).hasMatch()) { anchors.append(current); }
        }
    }
    QVERIFY(!xml.hasError()); QCOMPARE(pages, 1); QCOMPARE(anchors.size(), 9);
    std::sort(anchors.begin(), anchors.end(), [](const Word& a, const Word& b) { return a.left < b.left; });
    QStringList headers;
    for (const auto& name : QString::fromUtf8(source).section('\n', 0, 0).split('|', Qt::SkipEmptyParts)) { headers.append(name.trimmed()); }
    QCOMPARE(headers.size(), 9);
    const auto firstBody = anchors[0].top;
    const qreal pageRight = (210 - 25) * 72 / 25.4;
    for (int column = 0; column < 9; ++column) {
        const qreal left = anchors[column].left;
        const qreal right = column < 8 ? anchors[column + 1].left - 2 : pageRight;
        QString reconstructed;
        for (const auto& current : words) {
            if (current.bottom < firstBody && current.left >= left - 1 && current.left < right) {
                QVERIFY2(current.right <= right + 1,
                    qPrintable(QString("Header %1: %2 [%3,%4] exceeds column [%5,%6]")
                        .arg(column).arg(current.text).arg(current.left).arg(current.right).arg(left).arg(right)));
                reconstructed += current.text;
            }
        }
        QCOMPARE(compact(reconstructed), headers[column]);
    }
}

void TableTests::wrappingLimit_data()
{
    QTest::addColumn<QString>("input");
    QTest::newRow("code-node") << "| A | B |\n|---|---|\n| `" + QString(16385, 'x') + "` | text |\n";
    QTest::newRow("text-node") << "| A | B |\n|---|---|\n| " + QString(16385, 'x') + " | text |\n";
    QTest::newRow("text-total") << "| A | B |\n|---|---|\n" + QString("| " + QString(80, 'x') + " | text |\n").repeated(220);
}

void TableTests::wrappingLimit()
{
    if (QStandardPaths::findExecutable("pandoc").isEmpty()
        || QStandardPaths::findExecutable("xelatex").isEmpty()) {
        QSKIP("Pandoc and XeLaTeX required");
    }
    QTemporaryDir directory;
    const QString target = directory.filePath("previous.pdf");
    QVERIFY(writeBytes(target, "previous"));
    ExportOptions options;
    options.overwrite = true;
    QFETCH(QString, input);
    ExportService service(nullptr, {}, QStandardPaths::findExecutable("xelatex"));
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start(input, {}, target, ExportService::Format::Pdf, options));
    QVERIFY(!finished.isEmpty() || finished.wait(10000));
    QVERIFY(!finished.first().at(0).toBool());
    QVERIFY(finished.first().at(1).toString().contains("safe wrapping limit"));
    QCOMPARE(readBytes(target), QByteArray("previous"));
    QVERIFY(QDir(directory.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
}

QTEST_MAIN(TableTests)
#include "table_tests.moc"
