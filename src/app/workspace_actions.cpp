#include "workspace_actions.h"
#include "action_icons.h"
#include "attachment_dialog.h"
#include "link_rewrite_dialog.h"
#include "project_replace_dialog.h"
#include "workspace/project_transaction.h"
#include "workspace/workspace_controller.h"
#include "workspace/workspace_model.h"
#include "workspace/workspace_links.h"
#include "document/document_session.h"

#include <QAction>
#include <QDir>
#include <QFileInfo>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QStatusBar>
#include <QStandardPaths>
#include <QToolBar>
#include <QTreeView>
#include <functional>

WorkspaceActions::WorkspaceActions(QMainWindow* window, QTreeView* tree,
    WorkspaceController* workspace, DocumentSession* document, const QString& journals)
    : QObject(window), m_window(window), m_tree(tree), m_workspace(workspace), m_document(document),
      m_journals(journals.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
          + "/link-transactions" : journals)
{
    auto* menu = new QMenu(tr("Проект"), window);
    if (auto* help = window->findChild<QMenu*>("helpMenu")) {
        window->menuBar()->insertMenu(help->menuAction(), menu);
    } else { window->menuBar()->addMenu(menu); }
    menu->setObjectName(QStringLiteral("projectMenu"));
    const auto add = [&](const QString& text, const QString& name, const QString& icon,
                         const std::function<void()>& run) {
        auto* action = menu->addAction(text);
        action->setObjectName(name);
        setActionIcon(action, icon);
        tree->addAction(action);
        connect(action, &QAction::triggered, this, run);
        return action;
    };
    auto* file = add(tr("Создать Markdown-файл…"), "createProjectFileAction", "new", [this] { create(false); });
    auto* folder = add(tr("Создать каталог…"), "createProjectDirectoryAction", "folder", [this] { create(true); });
    auto* rename = add(tr("Переименовать…"), "renameProjectEntryAction", "save-as", [this] { move(true); });
    auto* moveAction = add(tr("Переместить в каталог…"), "moveProjectEntryAction", "open", [this] { move(false); });
    menu->addSeparator();
    auto* checkDocument = add(tr("Проверить вложения документа…"), "checkDocumentAttachments", "search",
                              [this] { checkAttachments(false); });
    auto* checkProject = add(tr("Проверить вложения проекта…"), "checkProjectAttachments", "search",
                             [this] { checkAttachments(true); });
    auto* rewrite = add(tr("Исправить ссылки проекта…"), "rewriteProjectLinks", "link", [this] { rewriteLinks(false); });
    auto* replace = add(tr("Заменить текст в проекте…"), "replaceProjectText", "editor", [this] { replaceText(); });
    add(tr("Восстановить правку проекта…"), "recoverProjectLinks", "recent", [this] { rewriteLinks(true); });
    const int interrupted = static_cast<int>(ProjectTransaction::pending(m_journals).size());
    if (interrupted) {
        window->statusBar()->showMessage(tr("Незавершённых правок проекта: %1. Доступно восстановление в меню «Проект».").arg(interrupted), 20000);
    }
    rename->setShortcut(QKeySequence(Qt::Key_F2));
    rename->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    if (auto* tools = window->findChild<QToolBar*>("workspaceTools")) {
        tools->addSeparator(); tools->addAction(file); tools->addAction(folder);
    }
    const auto update = [=, this] {
        const bool open = !workspace->rootPath().isEmpty();
        file->setEnabled(open); folder->setEnabled(open);
        checkDocument->setEnabled(!document->filePath().isEmpty());
        checkProject->setEnabled(open);
        rewrite->setEnabled(open);
        replace->setEnabled(open);
        rename->setEnabled(open && tree->currentIndex().isValid());
        moveAction->setEnabled(open && tree->currentIndex().isValid());
    };
    connect(workspace, &WorkspaceController::treeChanged, this, update);
    connect(document, &DocumentSession::filePathChanged, this, update);
    connect(tree->selectionModel(), &QItemSelectionModel::currentChanged, this, update);
    update();
}

void WorkspaceActions::replaceText()
{
    if (auto* existing = m_window->findChild<ProjectReplaceDialog*>("projectReplaceDialog")) {
        if (existing->isVisible()) { existing->raise(); existing->activateWindow(); return; }
        existing->setObjectName({}); existing->close();
    }
    auto* dialog = new ProjectReplaceDialog(m_workspace, m_document, m_journals, m_window);
    dialog->show();
}

void WorkspaceActions::rewriteLinks(bool recovery)
{
    const QString name = recovery ? "linkRecoveryDialog" : "linkRewriteDialog";
    if (auto* existing = m_window->findChild<LinkRewriteDialog*>(name)) { existing->raise(); existing->activateWindow(); return; }
    auto* dialog = new LinkRewriteDialog(m_workspace, m_document, m_journals, recovery, m_window);
    if (!recovery && !m_lastSource.isEmpty() && m_lastRoot == m_workspace->rootPath()) {
        dialog->findChild<QLineEdit*>("oldLinkPath")->setText(m_lastSource);
        dialog->findChild<QLineEdit*>("newLinkPath")->setText(m_lastTarget);
    }
    dialog->show();
}

void WorkspaceActions::checkAttachments(bool project)
{
    if (auto* existing = m_window->findChild<AttachmentDialog*>("attachmentCheckDialog")) { existing->close(); }
    auto* dialog = new AttachmentDialog(m_document, m_workspace, project, m_window);
    connect(dialog, &AttachmentDialog::sourceRequested, this, &WorkspaceActions::sourceRequested);
    dialog->show();
}

void WorkspaceActions::error(const QString& message)
{
    QMessageBox::warning(m_window, tr("Операция с проектом"), message);
}

void WorkspaceActions::create(bool directory)
{
    const auto current = m_tree->currentIndex();
    const QString selected = m_workspace->model()->relativePath(current);
    const QString parent = !current.isValid() ? QStringLiteral(".")
        : m_workspace->model()->isDirectory(current) ? selected : QFileInfo(selected).path();
    QInputDialog dialog(m_window);
    dialog.setObjectName(QStringLiteral("createProjectEntryDialog"));
    dialog.setWindowTitle(directory ? tr("Создать каталог") : tr("Создать Markdown-файл"));
    dialog.setLabelText(tr("Имя в каталоге %1:").arg(parent));
    dialog.setTextValue(directory ? tr("Новый каталог") : QStringLiteral("document.md"));
    if (dialog.exec() != QDialog::Accepted) { return; }
    QString name = dialog.textValue();
    if (!directory && !name.isEmpty() && QFileInfo(name).suffix().isEmpty()) { name += ".md"; }
    QString message;
    if (!m_workspace->createEntry(parent, name, directory, &message)) { error(message); return; }
    m_window->statusBar()->showMessage(tr("Создано: %1").arg(name), 8000);
}

void WorkspaceActions::move(bool rename)
{
    const QString source = m_workspace->model()->relativePath(m_tree->currentIndex());
    if (source.isEmpty()) { return; }
    QInputDialog dialog(m_window);
    dialog.setObjectName(QStringLiteral("moveProjectEntryDialog"));
    dialog.setWindowTitle(rename ? tr("Переименовать") : tr("Переместить в каталог"));
    dialog.setLabelText(rename ? tr("Новое имя:")
        : tr("Каталог назначения относительно корня проекта (точка — корень):"));
    dialog.setTextValue(rename ? QFileInfo(source).fileName() : QFileInfo(source).path());
    if (dialog.exec() != QDialog::Accepted) { return; }
    const QString value = dialog.textValue();
    if (rename && (value.isEmpty() || value.contains('/') || value.contains('\\'))) {
        error(tr("Введите только имя, без пути.")); return;
    }
    const QString target = rename
        ? (QFileInfo(source).path() == "." ? value : QFileInfo(source).path() + '/' + value)
        : (value == "." ? QFileInfo(source).fileName() : value + '/' + QFileInfo(source).fileName());
    if (source == target) { return; }
    const QString from = QDir(m_workspace->rootPath()).filePath(source);
    if ((m_document->filePath() == from || m_document->filePath().startsWith(from + '/'))
        && m_document->externalStatus().state != DocumentSession::ExternalState::Unchanged) {
        error(tr("Открытый документ изменён или удалён извне. Сначала разрешите конфликт.")); return;
    }
    // Refresh before inspecting, so new Markdown files are included in the report.
    m_workspace->refresh();
    const auto report = WorkspaceLinks::inspectMove(*m_workspace, source, target, m_document);
    if (!report.error.isEmpty()) { error(report.error); return; }
    if (report.affected > 0) {
        QMessageBox confirm(QMessageBox::Warning, tr("Затронутые ссылки"),
            tr("Затронутых относительных ссылок: %1. Перенос не исправляет ссылки. "
               "Для отдельной правки доступна команда «Исправить ссылки проекта…». "
               "Рекомендуемые адреса приведены в подробностях. Продолжить?")
                .arg(report.affected), QMessageBox::Yes | QMessageBox::Cancel, m_window);
        confirm.setObjectName(QStringLiteral("projectLinksWarning"));
        confirm.setTextFormat(Qt::PlainText);
        confirm.setDefaultButton(QMessageBox::Cancel);
        QString details = report.examples.join('\n');
        if (report.affected > report.examples.size()) {
            details += tr("\nПоказаны первые 100 ссылок из %1.").arg(report.affected);
        }
        confirm.setDetailedText(details);
        if (confirm.exec() != QMessageBox::Yes) { return; }
        const auto current = WorkspaceLinks::inspectMove(*m_workspace, source, target, m_document);
        if (!current.error.isEmpty() || current.affected != report.affected
            || current.examples != report.examples) {
            error(tr("Ссылки изменились во время подтверждения. Повторите операцию.")); return;
        }
    }
    QString message;
    if (!m_workspace->moveEntry(source, target, &message)) { error(message); return; }
    m_lastSource = source; m_lastTarget = target; m_lastRoot = m_workspace->rootPath();
    m_window->statusBar()->showMessage(tr("Перемещено: %1 → %2").arg(source, target), 10000);
}
