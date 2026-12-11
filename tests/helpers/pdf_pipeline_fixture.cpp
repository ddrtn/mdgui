#include <QGuiApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPdfWriter>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <cstdio>

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    const auto receipt = qEnvironmentVariable("MDGUI_TEST_PIPELINE_RECEIPT");
    if (app.arguments().contains("--child")) {
        QTimer timer;
        QObject::connect(&timer, &QTimer::timeout, &app, [&] {
            QFile file(receipt + ".heartbeat");
            if (file.open(QIODevice::WriteOnly | QIODevice::Append)) { file.write("x"); }
        });
        timer.start(20); QTimer::singleShot(10000, &app, &QCoreApplication::quit);
        return app.exec();
    }
    QFile input;
    if (!input.open(stdin, QIODevice::ReadOnly)) { return 2; }
    const auto source = input.readAll();
    QString output;
    QString engine;
    for (const auto& arg : app.arguments()) {
        if (arg.startsWith("--output=")) { output = arg.mid(9); }
        if (arg.startsWith("--pdf-engine=")) { engine = arg.mid(13); }
    }
    if (output.isEmpty() || !source.contains("MDGUI PDF pipeline sample")) { return 3; }
    QProcess child;
    const auto mode = qEnvironmentVariable("MDGUI_TEST_PIPELINE_MODE");
    if (mode == "wait") {
        child.start(app.applicationFilePath(), {"--child"});
        if (!child.waitForStarted(1000)) { return 4; }
    }
    if (!receipt.isEmpty()) {
        QFile file(receipt);
        if (!file.open(QIODevice::WriteOnly)) { return 5; }
        file.write(QJsonDocument(QJsonObject{{"arguments", QJsonArray::fromStringList(app.arguments())},
            {"source", QString::fromUtf8(source)}, {"directory", QDir::currentPath()},
            {"resolvedEngine", QStandardPaths::findExecutable(engine)},
            {"child", child.processId()}}).toJson());
    }
    if (mode == "wait") { QTimer::singleShot(10000, &app, &QCoreApplication::quit); return app.exec(); }
    if (mode == "fail") { std::fputs("fixture template failure: Undefined control sequence \\pandocbounded\n", stderr); return 7; }
    if (mode == "large-log") { for (int i = 0; i < 160000; ++i) { std::fputc('X', stderr); } return 7; }
    if (mode == "no-file") { return 0; }
    if (mode == "bad" || mode == "large") {
        QFile file(output); if (!file.open(QIODevice::WriteOnly)) { return 6; }
        file.write(mode == "bad" ? QByteArray("not a PDF") : QByteArray(2 * 1024 * 1024 + 1, 'X'));
        return 0;
    }
    QPdfWriter writer(output); writer.setPageSize(QPageSize(QPageSize::A4));
    QPainter painter(&writer); painter.drawText(100, 100, "MDGUI pipeline fixture");
    return painter.end() ? 0 : 8;
}
