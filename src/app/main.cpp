#include "main_window.h"
#include "mdgui_version.h"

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
    parser.addPositionalArgument(QStringLiteral("path"), QStringLiteral("Markdown-файл или рабочий каталог"),
                                 QStringLiteral("[path]"));
    parser.process(app);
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
