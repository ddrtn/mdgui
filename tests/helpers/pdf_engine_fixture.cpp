#include <QGuiApplication>
#include <QDir>
#include <QFile>
#include <QPainter>
#include <QPdfWriter>
#include <QTimer>
#include <cstdio>

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    auto args = app.arguments().mid(1);
    QString mode;
    if (args.value(0).startsWith("--fixture=")) { mode = args.takeFirst().mid(10); }
    const bool tex = args.contains("sample.tex");
    const QStringList expected = tex
        ? QStringList{"-no-shell-escape", "-halt-on-error", "-interaction=nonstopmode", "-output-directory=.", "sample.tex"}
        : QStringList{"compile", "--root", ".", "sample.typ", "sample.pdf"};
    if (args != expected) { return 7; }
    QFile source(tex ? "sample.tex" : "sample.typ");
    if (!source.open(QIODevice::ReadOnly) || !source.readAll().contains("MDGUI PDF diagnostic sample")) { return 8; }
    if (mode == "wait") { QTimer::singleShot(10000, &app, &QCoreApplication::quit); return app.exec(); }
    if (mode == "fail") { std::fputs("fixture compiler failure\n", stderr); return 9; }
    if (mode == "no-file") { return 0; }
    if (mode == "path") { std::puts(qPrintable(QDir::currentPath())); }
    if (mode == "large-log") { for (int i = 0; i < 140000; ++i) { std::fputc('X', stderr); } return 0; }
    if (mode == "directory") { QDir().mkdir("sample.pdf"); return 0; }
    if (mode == "bad" || mode == "large") {
        QFile output("sample.pdf");
        if (!output.open(QIODevice::WriteOnly)) { return 10; }
        output.write(mode == "bad" ? QByteArray("%PDF-1.4\ntruncated") : QByteArray(2 * 1024 * 1024 + 1, 'X'));
        return 0;
    }
    // A real, independently parseable positive artifact, not a header-only mock PDF.
    QPdfWriter writer("sample.pdf"); writer.setPageSize(QPageSize(QPageSize::A4));
    QPainter painter(&writer); painter.drawText(100, 100, "MDGUI PDF fixture");
    return painter.end() ? 0 : 11;
}
