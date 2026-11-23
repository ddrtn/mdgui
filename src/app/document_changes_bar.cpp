#include "document_changes_bar.h"
#include "document/document_file_monitor.h"
#include "document/document_recovery.h"
#include "document/document_session.h"
#include "editor/markdown_editor.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSplitter>
#include <QTextDocument>
#include <QVBoxLayout>

DocumentChangesBar::DocumentChangesBar(DocumentSession* session, DocumentRecovery* recovery,
                                       MarkdownEditor* editor, QWidget* parent, DocumentFileMonitor* monitor)
    : QWidget(parent), m_session(session), m_recovery(recovery), m_editor(editor),
      m_monitor(monitor ? monitor : new DocumentFileMonitor(session, this)), m_label(new QLabel(this)),
      m_compare(new QPushButton(tr("Сравнить…"), this)),
      m_reload(new QPushButton(tr("Загрузить с диска"), this))
{
    setObjectName(QStringLiteral("documentChangesBar"));
    m_monitor->setObjectName(QStringLiteral("documentFileMonitor"));
    m_label->setTextFormat(Qt::PlainText);
    m_label->setWordWrap(true);
    m_compare->setObjectName(QStringLiteral("compareExternalButton"));
    m_reload->setObjectName(QStringLiteral("reloadExternalButton"));
    auto* keep = new QPushButton(tr("Оставить мой текст"), this);
    keep->setObjectName(QStringLiteral("keepExternalButton"));
    auto* layout = new QHBoxLayout(this);
    layout->addWidget(m_label, 1);
    layout->addWidget(m_compare);
    layout->addWidget(m_reload);
    layout->addWidget(keep);
    connect(m_monitor, &DocumentFileMonitor::changed, this, &DocumentChangesBar::updateState);
    connect(m_compare, &QPushButton::clicked, this, &DocumentChangesBar::compare);
    connect(m_reload, &QPushButton::clicked, this, &DocumentChangesBar::reload);
    connect(keep, &QPushButton::clicked, this, [this] {
        m_session->document()->setModified(true);
        hide(); // Keep the old baseline: saving still requires conflict confirmation.
    });
    updateState();
}

void DocumentChangesBar::bind(DocumentSession* session, DocumentRecovery* recovery, DocumentFileMonitor* monitor)
{
    disconnect(m_monitor, nullptr, this, nullptr);
    m_monitor->setObjectName({});
    if (m_monitor->parent() == this) { m_monitor->deleteLater(); }
    m_session = session; m_recovery = recovery; m_monitor = monitor;
    m_monitor->setObjectName(QStringLiteral("documentFileMonitor"));
    connect(m_monitor, &DocumentFileMonitor::changed, this, &DocumentChangesBar::updateState);
    m_monitor->checkNow(); updateState();
}

void DocumentChangesBar::updateState()
{
    using State = DocumentSession::ExternalState;
    const auto status = m_monitor->status();
    setVisible(status.state != State::Unchanged);
    m_compare->setEnabled(status.state == State::Modified);
    m_reload->setEnabled(status.state == State::Modified);
    if (status.state == State::Modified) {
        m_label->setText(tr("Файл изменён другой программой. В редакторе осталась ваша версия."));
    } else if (status.state == State::Missing) {
        m_label->setText(tr("Файл удалён или перемещён. Текст остался в редакторе."));
    } else if (status.state == State::Unreadable) {
        m_label->setText(tr("Файл недоступен: %1").arg(status.error));
    }
}

void DocumentChangesBar::compare()
{
    DocumentSession disk;
    QString error;
    if (!disk.openFile(m_session->filePath(), &error)) {
        QMessageBox::warning(this, tr("Сравнение версий"), error);
        return;
    }
    QDialog dialog(window());
    dialog.setObjectName(QStringLiteral("compareDocumentDialog"));
    dialog.setWindowTitle(tr("Сравнение версий документа"));
    dialog.resize(860, 480);
    auto* layout = new QVBoxLayout(&dialog);
    auto* splitter = new QSplitter(Qt::Horizontal, &dialog);
    const auto addPane = [&](const QString& title, const QString& text, const QString& name) {
        auto* panel = new QWidget(splitter);
        auto* column = new QVBoxLayout(panel);
        column->addWidget(new QLabel(title, panel));
        auto* view = new QPlainTextEdit(panel);
        view->setObjectName(name);
        view->setReadOnly(true);
        view->setFont(m_editor->font());
        view->setPlainText(text);
        column->addWidget(view);
        splitter->addWidget(panel);
    };
    addPane(tr("В редакторе · %1").arg(m_session->encodingDescription()),
            m_session->sourceText(), QStringLiteral("compareEditorText"));
    addPane(tr("На диске · %1").arg(disk.encodingDescription()),
            disk.sourceText(), QStringLiteral("compareDiskText"));
    layout->addWidget(splitter);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.exec();
}

void DocumentChangesBar::reload()
{
    const bool modified = m_session->isModified();
    if (modified && QMessageBox::question(window(), tr("Загрузить версию с диска"),
        tr("Заменить текст редактора версией с диска? Несохранённый текст останется "
           "доступен через «Файл → Восстановить черновик…»."),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) {
        return;
    }
    QString error;
    if (!m_recovery->retainCheckpoint(&error)) {
        QMessageBox::warning(window(), tr("Черновик не сохранён"), error);
        return;
    }
    const int position = m_editor->textCursor().position();
    const int scroll = m_editor->verticalScrollBar()->value();
    if (!m_session->openFile(m_session->filePath(), &error)) {
        m_session->document()->setModified(true);
        QMessageBox::warning(window(), tr("Загрузка документа"), error);
        return;
    }
    auto cursor = m_editor->textCursor();
    cursor.setPosition(qMin(position, m_session->document()->characterCount() - 1));
    m_editor->setTextCursor(cursor);
    m_editor->verticalScrollBar()->setValue(scroll);
    emit notification(modified ? tr("Загружена версия с диска. Прежний текст оставлен в черновиках.")
                               : tr("Загружена версия с диска."));
}
