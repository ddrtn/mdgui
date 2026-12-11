#include <QCoreApplication>
#include <QFile>
#include <QThread>
#include <cstdio>

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    if (app.arguments().contains("--version")) { std::puts("mmdr 0.3.1"); return 0; }
    QFile input;
    if (!input.open(stdin, QIODevice::ReadOnly)) {
        return 2;
    }
    const QByteArray source = input.readAll();
    // A test-only, fresh destination proves both invocation and exact input bytes.
    const QString capturePath = qEnvironmentVariable("MDGUI_TEST_MERMAID_INPUT");
    if (!capturePath.isEmpty()) {
        QFile capture(capturePath);
        if (!capture.open(QIODevice::WriteOnly | QIODevice::NewOnly)
            || capture.write(source) != source.size()) {
            return 9;
        }
    }
    if (source.contains("NESTED") || source.contains("MULTI_HEADING")) {
        const QString fixture = source.contains("MULTI_HEADING")
            ? QStringLiteral("/mermaid-multiple-headings") : QStringLiteral("/mermaid-nested-heading");
        QFile svg(QStringLiteral(MDGUI_FIXTURE_DIR) + fixture + QStringLiteral(".svg"));
        QFile layout(QStringLiteral(MDGUI_FIXTURE_DIR) + fixture + QStringLiteral(".json"));
        if (!svg.open(QIODevice::ReadOnly) || !layout.open(QIODevice::ReadOnly)) {
            return 8;
        }
        const auto arguments = app.arguments();
        const qsizetype dump = arguments.indexOf(QStringLiteral("--dumpLayout"));
        if (dump >= 0 && dump + 1 < arguments.size()) {
            QFile output(arguments.at(dump + 1));
            const QByteArray bytes = layout.readAll();
            if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size()) {
                return 8;
            }
        }
        const QByteArray bytes = svg.readAll();
        std::fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()), stdout);
        return 0;
    }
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
    } else if (source.contains("IMPOSSIBLE")) {
        std::fputs("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 3000 70\">"
                   "<text x=\"20\" y=\"35\" font-size=\"16\">", stdout);
        for (int i = 0; i < 200; ++i) {
            std::fputc('W', stdout);
        }
        std::fputs("</text></svg>", stdout);
    } else if (source.contains("TALL")) {
        std::fputs("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 -20 160 1800\">"
                   "<rect x=\"10\" y=\"-10\" width=\"140\" height=\"1780\" fill=\"#eeeeee\"/>"
                   "<text x=\"20\" y=\"15\" font-size=\"16\">Top</text>"
                   "<text x=\"20\" y=\"1750\" font-size=\"16\">Bottom</text></svg>", stdout);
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
