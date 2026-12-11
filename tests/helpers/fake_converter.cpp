#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTimer>
#include <cstdio>

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    if (app.arguments().contains("--version")) { std::puts("pandoc fixture"); return 0; }
    QFile input;
    if (!input.open(stdin, QIODevice::ReadOnly)) {
        return 2;
    }
    const QString source = QString::fromUtf8(input.readAll());
    QString output;
    for (const auto& argument : app.arguments()) {
        if (argument.startsWith(QStringLiteral("--output="))) {
            output = argument.mid(9);
        }
    }
    const auto finish = [&] {
        if (source.startsWith(QStringLiteral("FAIL"))) {
            std::fputs("Deliberate converter failure\n", stderr);
            app.exit(7);
            return;
        }
        QSaveFile file(output);
        const QJsonObject result{{QStringLiteral("input"), source},
            {QStringLiteral("arguments"), QJsonArray::fromStringList(app.arguments())},
            {QStringLiteral("directory"), QDir::currentPath()}};
        const QByteArray bytes = QJsonDocument(result).toJson();
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
            app.exit(3);
            return;
        }
        app.exit(0);
    };
    QTimer::singleShot(source.startsWith(QStringLiteral("SLOW")) ? 1000 : 0, &app, finish);
    return app.exec();
}
