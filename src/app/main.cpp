#include "main_window.h"
#include "mdgui_version.h"
#include "mdgui_build_id.h"
#include <QTextStream>
#include <cstdio>
#include <cstring>

#include <QApplication>
#include <QCommandLineParser>
#include <QMessageBox>
#include <QFileInfo>
#include <QIcon>
#include <QLibraryInfo>
#include <QLocale>
#include <QSettings>
#include <QTranslator>
#include <QTimer>

int main(int argc, char* argv[])
{
    // Retrieve provenance on headless hosts without loading a GUI platform plugin.
    if (argc == 2 && std::strcmp(argv[1], "--build-id") == 0) {
        std::puts(MDGUI_BUILD_ID);
        return 0;
    }
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("MDGUI"));
    QCoreApplication::setApplicationName(QStringLiteral("mdgui"));
    QCoreApplication::setApplicationVersion(QStringLiteral(MDGUI_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("mdgui"));
#ifdef Q_OS_WIN
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/app/mdgui.ico")));
#else
    QApplication::setWindowIcon(QIcon::fromTheme(QStringLiteral("mdgui"),
                                                QIcon(QStringLiteral(":/app/mdgui.svg"))));
#endif
    QTranslator qtTranslations;
    if (qtTranslations.load(QLocale(QStringLiteral("ru_RU")), QStringLiteral("qtbase"),
        QStringLiteral("_"), QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
        app.installTranslator(&qtTranslations);
    }
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Markdown-редактор для Linux без веб-движка"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption({QStringLiteral("build-id"), QStringLiteral("Показать идентификатор сборки")});
    parser.addPositionalArgument(QStringLiteral("path"), QStringLiteral("Markdown-файл или рабочий каталог"),
                                 QStringLiteral("[path]"));
    parser.process(app);
    if (parser.isSet(QStringLiteral("build-id"))) {
        QTextStream(stdout) << QStringLiteral(MDGUI_BUILD_ID) << Qt::endl;
        return 0;
    }
    if (parser.positionalArguments().size() > 1) {
        parser.showHelp(1);
    }

    QSettings settings;
    MainWindow window(settings);
    if (!parser.positionalArguments().isEmpty()) {
        QString error;
        const QString path = parser.positionalArguments().first();
        const bool opened = QFileInfo(path).isDir() ? window.openWorkspace(path, &error)
                                                  : window.openDocument(path, &error);
        if (!opened && !error.isEmpty()) {
            QMessageBox::warning(&window, QStringLiteral("Открытие документа"), error);
        }
    }
    window.show();
    QTimer::singleShot(0, &window, [&window] { window.showRecoveryDialog(true); });
    return app.exec();
}
