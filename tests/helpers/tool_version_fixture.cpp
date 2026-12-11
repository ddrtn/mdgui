#include <QCoreApplication>
#include <QTimer>
#include <cstdio>

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const auto mode = app.arguments().value(1);
    if (mode == "channels") { std::puts("html5"); std::fputs("typst\n", stderr); return 0; }
    if (mode == "stderr") { std::fputs("fixture version 1.0\n", stderr); return 0; }
    if (mode == "large-error") { for (int i = 0; i < 20000; ++i) { std::fputc('X', stderr); } return 0; }
    if (mode == "wait") { QTimer::singleShot(10000, &app, &QCoreApplication::quit); return app.exec(); }
    if (mode == "large") { for (int i = 0; i < 20000; ++i) { std::putchar('X'); } return 0; }
    if (mode == "empty") { return 0; }
    std::puts("fixture version 1.0\nUser data directory: /test data/шаблоны");
    return mode == "fail" ? 9 : 0;
}
