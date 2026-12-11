#pragma once

#include <QObject>
#include <QProcess>
#include <QTimer>
#include <memory>
#include "export_preparation.h"
#include "page_options.h"
#include "paragraph_options.h"
#include "pdf_text_options.h"
#include "odt_text_options.h"
#include "html_text_options.h"
#include "epub_text_options.h"

class QTemporaryDir;
class OdtStyleWorker;
#ifdef Q_OS_WIN
class WindowsExportJob;
#endif

struct ExportOptions {
    QString title;
    QString author;
    QString pdfFont = QStringLiteral("DejaVu Serif");
    QString pdfMonoFont = QStringLiteral("DejaVu Sans Mono");
    bool overwrite = false;
    // XeLaTeX only. Other PDF engines keep PNG and report a warning.
    bool pdfVectorMath = false;
    bool odtEditableMath = false;
    bool htmlEpubMathml = false;
    DiagramOptions diagrams;
    PageOptions page;
    ParagraphOptions paragraph;
    PdfTextOptions pdfText;
    OdtTextOptions odtText;
    HtmlTextOptions htmlText;
    EpubTextOptions epubText;
};

class ExportService : public QObject {
    Q_OBJECT

public:
    enum class Format { Pdf, Odt, Html, Epub, Fb2 };
    Q_ENUM(Format)
    explicit ExportService(QObject* parent = nullptr, QString pandoc = {}, QString pdfEngine = {});
    ~ExportService() override;
    bool start(const QString& source, const QString& sourcePath, const QString& target,
               Format format, const ExportOptions& options = {}, QString* error = nullptr);
    bool isBusy() const;
    bool wasCancelled() const;
    bool isAvailable(Format format) const;
    QString pdfEngine() const;
    QString pandocProgram() const;
    bool setPrograms(const QString& pandoc, const QString& pdfEngine, const QString& mermaid);
    // Diagnostics of the last accepted job, also available in the finished handler.
    QStringList warnings() const;
    void cancel();
    static QString extension(Format format);

signals:
    void started();
    void progress(const QString& stage);
    void finished(bool success, const QString& message);

private:
    void processFinished(int exitCode, QProcess::ExitStatus status);
    void complete(bool success, const QString& message);
    void killProcessGroup(int signal);
    void publishResult();
    bool publish(QString* error);
    QString m_pandoc;
    QString m_pdfEngine;
    QString m_mermaidProgram;
    QProcess m_process;
    QTimer m_killTimer;
    std::unique_ptr<QTemporaryDir> m_temporary;
    QByteArray m_source;
    std::unique_ptr<ExportPreparation> m_preparation;
    std::unique_ptr<OdtStyleWorker> m_odtStyles;
    std::unique_ptr<MathmlWorker> m_mathmlWorker;
    QList<MathmlFormula> m_mathml;
    bool m_isMathmlEpub = false;
    PageOptions m_page;
    ParagraphOptions m_paragraph;
    OdtTextOptions m_odtText;
    int m_figures = 0;
    bool m_isOdt = false;
    QList<OdtMathFormula> m_odtMath;
    QByteArray m_mathSourceSha256;
    QStringList m_arguments;
    QStringList m_warnings;
    QByteArray m_log;
    QByteArray m_targetHash;
    QString m_target;
    QString m_output;
    qint64 m_processGroup = 0;
#ifdef Q_OS_WIN
    std::unique_ptr<WindowsExportJob> m_windowsJob;
#endif
    bool m_targetExisted = false;
    bool m_busy = false;
    bool m_cancelled = false;
};
