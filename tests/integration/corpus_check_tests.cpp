#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QTest>

namespace {
QJsonObject readReport(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly)
        ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

QByteArray readBytes(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool writeBytes(const QString& path, const QByteArray& bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::NewOnly) && file.write(bytes) == bytes.size();
}

QProcessEnvironment environment(const QString& root)
{
    auto result = QProcessEnvironment::systemEnvironment();
    result.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
    result.insert(QStringLiteral("XDG_CONFIG_HOME"), root + QStringLiteral("/config"));
    result.insert(QStringLiteral("XDG_CACHE_HOME"), root + QStringLiteral("/cache"));
    result.insert(QStringLiteral("MDGUI_MERMAID_RENDERER"), QString::fromUtf8(MDGUI_FAKE_MERMAID));
    // No Pandoc/PDF engine or external corpus is needed by these process tests.
    result.insert(QStringLiteral("PATH"), root);
    result.remove(QStringLiteral("MDGUI_CORPUS_ARTIFACTS"));
    result.remove(QStringLiteral("MDGUI_TEST_MERMAID_INPUT"));
    return result;
}
} // namespace

class CorpusCheckTests : public QObject {
    Q_OBJECT
private slots:
    void emptyDirectory();
    void invalidInput_data();
    void invalidInput();
    void existingOutput_data();
    void existingOutput();
    void unwritableOutput();
    void previewArtifacts();
    void mathDocuments_data();
    void mathDocuments();
    void missingConverter_data();
    void missingConverter();
    void interruptedStage();
    void reportWriteFailure_data();
    void reportWriteFailure();
};

void CorpusCheckTests::emptyDirectory()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString report = temporary.filePath(QStringLiteral("report.json"));
    QProcess process;
    process.setProcessEnvironment(environment(temporary.path()));
    process.start(QString::fromUtf8(MDGUI_CORPUS_CHECK), {temporary.path(), report});
    QVERIFY(process.waitForStarted(10000));
    const qint64 pid = process.processId();
    QVERIFY(process.waitForFinished(10000));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 0);
    const auto result = readReport(report);
    QVERIFY(result.value("complete").toBool());
    QCOMPARE(result.value("failures").toInt(), 0);
    QCOMPARE(result.value("files").toInt(), 0);
    QCOMPARE(result.value("diagrams").toInt(), 0);
    QCOMPARE(result.value("stage").toObject().value("name").toString(), QStringLiteral("complete"));
    QVERIFY(result.value("fatalError").toString().isEmpty());
    QVERIFY(!result.value("startedAt").toString().isEmpty());
    QVERIFY(!result.value("updatedAt").toString().isEmpty());
    QCOMPARE(result.value("pid").toInteger(), pid);
    QVERIFY(result.value("pid").toInteger() > 0);
    QVERIFY(result.value("elapsedMs").toInteger() >= 0);
    QVERIFY(process.readAllStandardError().contains("\"name\":\"input\""));
}

void CorpusCheckTests::invalidInput_data()
{
    QTest::addColumn<bool>("missingRenderer");
    QTest::newRow("missing-input") << false;
    QTest::newRow("missing-renderer") << true;
}

void CorpusCheckTests::invalidInput()
{
    QFETCH(bool, missingRenderer);
    QTemporaryDir temporary;
    const QString source = temporary.filePath(QStringLiteral("source.md"));
    const QString report = temporary.filePath(QStringLiteral("report.json"));
    auto isolated = environment(temporary.path());
    if (missingRenderer) {
        QVERIFY(writeBytes(source, "# Document\n"));
        isolated.insert(QStringLiteral("MDGUI_MERMAID_RENDERER"),
                        temporary.filePath(QStringLiteral("missing-renderer")));
    }
    QProcess process;
    process.setProcessEnvironment(isolated);
    process.start(QString::fromUtf8(MDGUI_CORPUS_CHECK), {source, report});
    QVERIFY(process.waitForFinished(10000));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 2);
    const auto result = readReport(report);
    QVERIFY(!result.value("complete").toBool(true));
    QCOMPARE(result.value("failures").toInt(), 1);
    QCOMPARE(result.value("stage").toObject().value("status").toString(), QStringLiteral("failed"));
    QVERIFY(result.value("fatalError").toString().contains(missingRenderer
        ? QStringLiteral("renderer unavailable") : QStringLiteral("directory unavailable")));
}

void CorpusCheckTests::existingOutput_data()
{
    QTest::addColumn<bool>("sameAsSource");
    QTest::newRow("previous-report") << false;
    QTest::newRow("source-as-report") << true;
}

void CorpusCheckTests::existingOutput()
{
    QFETCH(bool, sameAsSource);
    QTemporaryDir temporary;
    const QString source = temporary.filePath(QStringLiteral("source.md"));
    const QString report = sameAsSource ? source : temporary.filePath(QStringLiteral("report.json"));
    const QByteArray sourceBytes = "# Original\n";
    QVERIFY(writeBytes(source, sourceBytes));
    if (!sameAsSource) {
        QVERIFY(writeBytes(report, "previous report\n"));
    }
    QProcess process;
    process.setProcessEnvironment(environment(temporary.path()));
    process.start(QString::fromUtf8(MDGUI_CORPUS_CHECK), {source, report});
    QVERIFY(process.waitForFinished(10000));
    QCOMPARE(process.exitCode(), 2);
    QCOMPARE(readBytes(source), sourceBytes);
    QCOMPARE(readBytes(report), sameAsSource ? sourceBytes : QByteArray("previous report\n"));
    QVERIFY(process.readAllStandardError().contains("existing reports are preserved"));
}

void CorpusCheckTests::unwritableOutput()
{
    QTemporaryDir temporary;
    const QString report = temporary.filePath(QStringLiteral("missing/report.json"));
    QProcess process;
    process.setProcessEnvironment(environment(temporary.path()));
    process.start(QString::fromUtf8(MDGUI_CORPUS_CHECK), {temporary.path(), report});
    QVERIFY(process.waitForFinished(10000));
    QCOMPARE(process.exitCode(), 2);
    QVERIFY(!QFileInfo::exists(report));
    QVERIFY(process.readAllStandardError().contains("new writable file"));
}

void CorpusCheckTests::previewArtifacts()
{
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString source = temporary.filePath(QStringLiteral("Документ.md"));
    const QString report = temporary.filePath(QStringLiteral("report.json"));
    const QString artifacts = temporary.filePath(QStringLiteral("artifacts"));
    QVERIFY(QDir().mkpath(artifacts));
    const QByteArray sourceBytes = "# Example\n\n```mermaid\ngraph TD\nA-->B\n```\n";
    QVERIFY(writeBytes(source, sourceBytes));
    auto isolated = environment(temporary.path());
    isolated.insert(QStringLiteral("MDGUI_CORPUS_ARTIFACTS"), artifacts);
    QProcess process;
    process.setProcessEnvironment(isolated);
    process.start(QString::fromUtf8(MDGUI_CORPUS_CHECK), {source, report});
    QVERIFY(process.waitForFinished(20000));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    const auto checks = readReport(report).value("checks").toArray();
    QVERIFY(!checks.isEmpty());
    const auto diagram = checks.first().toObject();
    QVERIFY(diagram.value("lightPreviewArtifact").toBool());
    QVERIFY(diagram.value("darkPreviewArtifact").toBool());
    for (const QString& theme : {QStringLiteral("light"), QStringLiteral("dark")}) {
        const QImage image(artifacts + QStringLiteral("/Документ-mermaid-1-")
            + theme + QStringLiteral("-preview.png"));
        QCOMPARE(image.size(), QSize(160, 60));
    }
    QCOMPARE(readBytes(source), sourceBytes);
}

void CorpusCheckTests::mathDocuments_data()
{
    QTest::addColumn<bool>("diagram");
    QTest::addColumn<bool>("unsupported");
    QTest::newRow("math-only") << false << false;
    QTest::newRow("math-and-diagram") << true << false;
    QTest::newRow("unsupported-math") << false << true;
}

void CorpusCheckTests::mathDocuments()
{
    QFETCH(bool, diagram);
    QFETCH(bool, unsupported);
    QTemporaryDir temporary;
    const QString source = temporary.filePath("source.md");
    const QString report = temporary.filePath("report.json");
    QByteArray bytes = "# Document\n\n$$\nx^2\n$$\n";
    if (diagram) { bytes += "\n```mermaid\ngraph LR\nA-->B\n```\n"; }
    if (unsupported) { bytes += "\n$\\unsupported{x}$\n"; }
    QVERIFY(writeBytes(source, bytes));
    QProcess process;
    process.setProcessEnvironment(environment(temporary.path()));
    process.start(QString::fromUtf8(MDGUI_CORPUS_CHECK), {source, report});
    QVERIFY(process.waitForFinished(15000));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 1); // Converters are intentionally absent from PATH.
    const auto result = readReport(report);
    QVERIFY(result.value("complete").toBool());
    QCOMPARE(result.value("mathExpressions").toInt(), unsupported ? 2 : 1);
    QCOMPARE(result.value("failures").toInt(), unsupported ? 8 : 5);
    int formulas = 0, previews = 0, exports = 0;
    for (const auto& value : result.value("checks").toArray()) {
        const auto row = value.toObject();
        if (row.contains("math")) {
            ++formulas;
            const bool valid = row.value("math").toInt() == 1;
            QCOMPARE(row.value("success").toBool(), valid);
            QVERIFY(row.value("line").toInt() > 0);
            if (!valid) { QVERIFY(row.value("previewError").toString().contains("unsupported")); }
        }
        if (row.contains("fullPreviewDark")) {
            ++previews;
            QCOMPARE(row.value("mathImages").toInt(), 1);
            QCOMPARE(row.value("mathExpected").toInt(), unsupported ? 2 : 1);
            QCOMPARE(row.value("images").toInt(), diagram ? 2 : 1);
            QCOMPARE(row.value("success").toBool(), !unsupported);
        }
        if (row.contains("export")) { ++exports; }
    }
    QCOMPARE(formulas, unsupported ? 2 : 1);
    QCOMPARE(previews, 2);
    QCOMPARE(exports, 5);
    QCOMPARE(readBytes(source), bytes);
}

void CorpusCheckTests::missingConverter_data()
{
    QTest::addColumn<QByteArray>("diagram");
    QTest::addColumn<int>("failures");
    QTest::newRow("valid-diagram") << QByteArray("graph TD\nA-->B\n") << 5;
    QTest::newRow("invalid-diagram") << QByteArray("FAIL\n") << 9;
}

void CorpusCheckTests::missingConverter()
{
    QFETCH(QByteArray, diagram);
    QFETCH(int, failures);
    QTemporaryDir temporary;
    const QString source = temporary.filePath(QStringLiteral("Документ с пробелами.md"));
    const QString report = temporary.filePath(QStringLiteral("report.json"));
    const QByteArray sourceBytes = "# Document\n\n```mermaid\n" + diagram + "```\n";
    QVERIFY(writeBytes(source, sourceBytes));
    QProcess process;
    process.setProcessEnvironment(environment(temporary.path()));
    process.start(QString::fromUtf8(MDGUI_CORPUS_CHECK), {source, report});
    QVERIFY(process.waitForFinished(15000));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 1);
    const auto result = readReport(report);
    QVERIFY(result.value("complete").toBool());
    QCOMPARE(result.value("files").toInt(), 1);
    QCOMPARE(result.value("diagrams").toInt(), 1);
    QCOMPARE(result.value("failures").toInt(), failures);
    const auto checks = result.value("checks").toArray();
    QCOMPARE(checks.size(), 8); // One diagram, two complete previews, five exports.
    QStringList formats;
    for (const auto& check : checks) {
        const auto row = check.toObject();
        if (row.contains("export")) {
            formats.append(row.value("export").toString());
            QVERIFY(!row.value("success").toBool(true));
            QVERIFY(!row.value("timedOut").toBool(true));
            QVERIFY(!row.value("message").toString().isEmpty());
        }
    }
    QCOMPARE(formats, QStringList({"pdf", "odt", "html", "epub", "fb2"}));
    QCOMPARE(readBytes(source), sourceBytes);
    QVERIFY(process.readAllStandardError().contains("\"format\":\"fb2\""));
}

void CorpusCheckTests::interruptedStage()
{
    QTemporaryDir temporary;
    const QString source = temporary.filePath(QStringLiteral("source.md"));
    const QString report = temporary.filePath(QStringLiteral("report.json"));
    const QString capture = temporary.filePath(QStringLiteral("renderer-input.txt"));
    const QByteArray sourceBytes = "# Document\n\n```mermaid\nSLOW\n```\n";
    QVERIFY(writeBytes(source, sourceBytes));
    auto isolated = environment(temporary.path());
    isolated.insert(QStringLiteral("MDGUI_TEST_MERMAID_INPUT"), capture);
    QProcess process;
    process.setProcessEnvironment(isolated);
    process.start(QString::fromUtf8(MDGUI_CORPUS_CHECK), {source, report});
    QVERIFY(process.waitForStarted(10000));
    const qint64 pid = process.processId();
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(capture), 5000);
    const QByteArray before = readBytes(report);
    const auto pending = readReport(report);
    process.terminate();
    if (!process.waitForFinished(1000)) {
        process.kill();
        QVERIFY(process.waitForFinished(1000));
    }
    // The intentionally slow helper exits itself; leave no helper using this directory.
    QTest::qWait(5100);
    QCOMPARE(readBytes(report), before);
    QVERIFY(!pending.value("complete").toBool(true));
    QCOMPARE(pending.value("pid").toInteger(), pid);
    QCOMPARE(pending.value("files").toInt(), 1);
    QCOMPARE(pending.value("diagrams").toInt(), 1);
    const auto stage = pending.value("stage").toObject();
    QCOMPARE(stage.value("name").toString(), QStringLiteral("diagram-preview"));
    QCOMPARE(stage.value("status").toString(), QStringLiteral("running"));
    QCOMPARE(stage.value("file").toString(), source);
    QCOMPARE(stage.value("block").toInt(), 1);
    QVERIFY(!stage.value("dark").toBool(true));
    QCOMPARE(readBytes(source), sourceBytes);
    QVERIFY(process.readAllStandardError().contains("\"name\":\"diagram-preview\""));
}

void CorpusCheckTests::reportWriteFailure_data()
{
    QTest::addColumn<bool>("symlink");
    QTest::newRow("replaced-by-directory") << false;
#ifdef Q_OS_UNIX
    QTest::newRow("replaced-by-source-symlink") << true;
#endif
}

void CorpusCheckTests::reportWriteFailure()
{
    QFETCH(bool, symlink);
    QTemporaryDir temporary;
    const QString source = temporary.filePath(QStringLiteral("source.md"));
    const QString report = temporary.filePath(QStringLiteral("report.json"));
    const QString backup = temporary.filePath(QStringLiteral("previous.json"));
    const QString capture = temporary.filePath(QStringLiteral("renderer-input.txt"));
    const QByteArray sourceBytes = "```mermaid\nSLOW\n```\n";
    QVERIFY(writeBytes(source, sourceBytes));
    auto isolated = environment(temporary.path());
    isolated.insert(QStringLiteral("MDGUI_TEST_MERMAID_INPUT"), capture);
    QProcess process;
    process.setProcessEnvironment(isolated);
    process.start(QString::fromUtf8(MDGUI_CORPUS_CHECK), {source, report});
    QVERIFY(process.waitForStarted(10000));
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(capture), 5000);
    QVERIFY(QFile::rename(report, backup));
    if (symlink) {
        QVERIFY(QFile::link(source, report));
    } else {
        QVERIFY(QDir().mkdir(report));
    }
    QVERIFY(process.waitForFinished(10000));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 2);
    QVERIFY(symlink ? QFileInfo(report).isSymLink() : QFileInfo(report).isDir());
    QVERIFY(!readReport(backup).value("complete").toBool(true));
    QCOMPARE(readBytes(source), sourceBytes);
    const auto errors = process.readAllStandardError();
    QVERIFY(errors.contains("Could not save report:"));
    QVERIFY(!errors.contains("\"name\":\"full-preview\""));
    QVERIFY(!errors.contains("\"name\":\"export\""));
}

QTEST_GUILESS_MAIN(CorpusCheckTests)
#include "corpus_check_tests.moc"
