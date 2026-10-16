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
#include <QTemporaryDir>
#include <QTest>
#include <QXmlStreamReader>

namespace {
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
        for (const auto& item : value.toArray()) {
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
    QByteArray source = readBytes(QStringLiteral(MDGUI_FIXTURE_DIR) + "/pdf-tables.md");
    QVERIFY(!source.isEmpty());
    if (quoted) { source = "> " + source.replace("\n", "\n> "); }
    const auto before = pandoc(source, {"--from=gfm", "--to=json"});
    QCOMPARE(before.code, 0);
    const auto after = pandoc(source, {"--from=gfm", "--to=latex",
        QStringLiteral("--lua-filter=") + MDGUI_TABLE_FILTER,
        QStringLiteral("--lua-filter=") + MDGUI_TABLE_INSPECTOR});
    QVERIFY2(after.code == 0, after.error.constData());
    const auto original = QJsonDocument::fromJson(before.output).object();
    const auto result = QJsonDocument::fromJson(after.error).object();
    QVERIFY(!original.isEmpty() && !result.isEmpty());
    int tables = 0;
    QCOMPARE(normalized(result, &tables), normalized(original));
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
        QStringLiteral("--lua-filter=") + MDGUI_TABLE_FILTER,
        QStringLiteral("--lua-filter=") + MDGUI_TABLE_INSPECTOR});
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
    const QString helper = QString::fromUtf8(MDGUI_FAKE_CONVERTER);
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
    const QByteArray source = readBytes(QStringLiteral(MDGUI_FIXTURE_DIR) + "/pdf-tables.md");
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
    const QString source = "| A | B |\n|---|---|\n| `" + QString(16385, 'x') + "` | text |\n";
    ExportService service(nullptr, {}, QStandardPaths::findExecutable("xelatex"));
    QSignalSpy finished(&service, &ExportService::finished);
    QVERIFY(service.start(source, {}, target, ExportService::Format::Pdf, options));
    QVERIFY(!finished.isEmpty() || finished.wait(10000));
    QVERIFY(!finished.first().at(0).toBool());
    QVERIFY(finished.first().at(1).toString().contains("safe wrapping limit"));
    QCOMPARE(readBytes(target), QByteArray("previous"));
    QVERIFY(QDir(directory.path()).entryList({".mdgui-export-*"}, QDir::Dirs | QDir::Hidden).isEmpty());
}

QTEST_MAIN(TableTests)
#include "table_tests.moc"
