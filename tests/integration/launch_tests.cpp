#include "mdgui_version.h"
#include "mdgui_build_id.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QTest>
#include <QXmlStreamReader>

class LaunchTests : public QObject {
    Q_OBJECT
private slots:
    void helpAndVersion();
    void installedAssets();
    void tooManyPathsRejected();
    void startsWithUnicodePaths_data();
    void startsWithUnicodePaths();

private:
    QString binary() const;
    QProcessEnvironment isolatedEnvironment(const QString& root) const;
};

QString LaunchTests::binary() const
{
    return qEnvironmentVariable("MDGUI_TEST_BINARY", QString::fromUtf8(MDGUI_BINARY));
}

QProcessEnvironment LaunchTests::isolatedEnvironment(const QString& root) const
{
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
    environment.insert(QStringLiteral("XDG_CONFIG_HOME"), root + QStringLiteral("/config"));
    environment.insert(QStringLiteral("XDG_DATA_HOME"), root + QStringLiteral("/data"));
    environment.insert(QStringLiteral("XDG_CACHE_HOME"), root + QStringLiteral("/cache"));
    return environment;
}

void LaunchTests::helpAndVersion()
{
    QTemporaryDir directory;
    QProcess process;
    process.setProcessEnvironment(isolatedEnvironment(directory.path()));
    process.start(binary(), {QStringLiteral("--help")});
    QVERIFY(process.waitForFinished(10000));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 0);
    QVERIFY(process.readAllStandardOutput().contains("[path]"));
    process.start(binary(), {QStringLiteral("--version")});
    QVERIFY(process.waitForFinished(10000));
    QCOMPARE(process.exitCode(), 0);
    QCOMPARE(process.readAllStandardOutput().trimmed(), QByteArray("mdgui " MDGUI_VERSION));
    auto headless = isolatedEnvironment(directory.path());
    headless.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("mdgui-invalid-platform"));
    process.setProcessEnvironment(headless);
    process.start(binary(), {QStringLiteral("--build-id")});
    QVERIFY(process.waitForFinished(10000));
    QCOMPARE(process.exitCode(), 0);
    QCOMPARE(process.readAllStandardOutput().trimmed(), QByteArray(MDGUI_BUILD_ID));
    QFile metadata(QStringLiteral(MDGUI_BUILD_ID_FILE));
    QVERIFY(metadata.open(QIODevice::ReadOnly));
    QCOMPARE(metadata.readAll().trimmed(), QByteArray(MDGUI_BUILD_ID));
}

void LaunchTests::tooManyPathsRejected()
{
    QTemporaryDir directory;
    QProcess process;
    process.setProcessEnvironment(isolatedEnvironment(directory.path()));
    process.start(binary(), {QStringLiteral("first.md"), QStringLiteral("second.md")});
    QVERIFY(process.waitForFinished(10000));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 1);
}

void LaunchTests::installedAssets()
{
    const QString prefix = qEnvironmentVariable("MDGUI_TEST_PREFIX");
    const QString assets = QString::fromUtf8(MDGUI_ASSET_DIR);
    QFile desktop(prefix.isEmpty() ? assets + QStringLiteral("/mdgui.desktop")
        : prefix + QStringLiteral("/share/applications/mdgui.desktop"));
    QVERIFY(desktop.open(QIODevice::ReadOnly));
    const QByteArray entry = desktop.readAll();
    QVERIFY(entry.contains("Exec=mdgui %f\n"));
    QVERIFY(entry.contains("Icon=mdgui\n"));
    QVERIFY(entry.contains("text/markdown"));
    QFile icon(prefix.isEmpty() ? assets + QStringLiteral("/icons/mdgui.svg")
        : prefix + QStringLiteral("/share/icons/hicolor/scalable/apps/mdgui.svg"));
    QVERIFY(icon.open(QIODevice::ReadOnly));
    QXmlStreamReader xml(&icon);
    QVERIFY(xml.readNextStartElement());
    QCOMPARE(xml.name(), QStringLiteral("svg"));
    QCOMPARE(xml.namespaceUri(), QStringLiteral("http://www.w3.org/2000/svg"));
    while (!xml.atEnd()) {
        xml.readNext();
    }
    QVERIFY2(!xml.hasError(), qPrintable(xml.errorString()));
}

void LaunchTests::startsWithUnicodePaths_data()
{
    QTest::addColumn<bool>("workspace");
    QTest::newRow("file") << false;
    QTest::newRow("workspace") << true;
}

void LaunchTests::startsWithUnicodePaths()
{
    QFETCH(bool, workspace);
    QTemporaryDir directory;
    const QString notes = directory.filePath(QStringLiteral("Заметки с пробелами"));
    QVERIFY(QDir().mkpath(notes));
    const QString path = notes + QStringLiteral("/Документ.md");
    QFile source(path);
    QVERIFY(source.open(QIODevice::WriteOnly));
    const QByteArray bytes = QStringLiteral("# Кириллица\n\nТекст **документа**.\n\n").repeated(700).toUtf8();
    QCOMPARE(source.write(bytes), bytes.size());
    source.close();
    QProcess process;
    process.setProcessEnvironment(isolatedEnvironment(directory.path()));
    process.start(binary(), {workspace ? notes : path});
    QVERIFY(process.waitForStarted(10000));
    // Exercise startup, workspace restoration and the first background render.
    QTest::qWait(2000);
    const bool running = process.state() == QProcess::Running;
    const QByteArray errors = process.readAllStandardError();
    process.terminate();
    if (!process.waitForFinished(5000)) {
        process.kill();
        process.waitForFinished(1000);
    }
    QVERIFY2(running, errors.constData());
    QVERIFY2(!errors.contains("QObject::") && !errors.contains("QThread:"), errors.constData());
    QFile unchanged(path);
    QVERIFY(unchanged.open(QIODevice::ReadOnly));
    QCOMPARE(unchanged.readAll(), bytes);
}

QTEST_GUILESS_MAIN(LaunchTests)
#include "launch_tests.moc"
