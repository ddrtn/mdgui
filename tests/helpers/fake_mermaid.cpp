#include <QCoreApplication>
#include <QFile>
#include <QThread>
#include <cstdio>

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    QFile input;
    if (!input.open(stdin, QIODevice::ReadOnly)) {
        return 2;
    }
    const QByteArray source = input.readAll();
    if (source.contains("SLOW")) {
        QThread::msleep(5000);
    }
    if (source.contains("FAIL")) {
        std::fputs("Deliberate diagram failure\n", stderr);
        return 7;
    }
    if (source.contains("EXTERNAL_STYLE")) {
        std::fputs("<svg xmlns=\"http://www.w3.org/2000/svg\"><style>@import url(https://example.com/style.css);</style></svg>", stdout);
    } else if (source.contains("EXTERNAL_FILL")) {
        std::fputs("<svg xmlns=\"http://www.w3.org/2000/svg\"><rect fill=\"url(file:///etc/passwd)\"/></svg>", stdout);
    } else if (source.contains("UNSAFE")) {
        std::fputs("<svg xmlns=\"http://www.w3.org/2000/svg\"><image href=\"file:///etc/passwd\"/></svg>", stdout);
    } else if (source.contains("INVALID")) {
        std::fputs("not an svg", stdout);
    } else if (source.contains("HUGE")) {
        for (int i = 0; i < 5 * 1024 * 1024; ++i) {
            std::fputc('x', stdout);
        }
    } else if (source.contains("MULTILINE")) {
        std::fputs("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 200 70\">"
                   "<rect x=\"10\" y=\"1\" width=\"180\" height=\"68\" fill=\"none\" stroke=\"blue\"/>"
                   "<text x=\"100\" y=\"28\" text-anchor=\"middle\" font-family=\"DejaVu Sans\" font-size=\"16\">"
                   "<tspan x=\"100\" dy=\"0\" fill=\"red\">Первая</tspan>"
                   "<tspan x=\"100\" dy=\"24\" fill=\"green\">Вторая</tspan>"
                   "</text></svg>", stdout);
    } else if (source.contains("WIDE")) {
        std::fputs("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 1400 70\">"
                   "<text x=\"20\" y=\"35\" font-size=\"16\">Wide diagram</text></svg>", stdout);
    } else {
        std::fputs("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 160 60\">"
                   "<rect x=\"1\" y=\"1\" width=\"158\" height=\"58\" fill=\"#85c7a2\"/>"
                   "<text x=\"10\" y=\"35\" font-size=\"16\">Diagram</text></svg>", stdout);
    }
    return 0;
}
