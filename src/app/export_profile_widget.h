#pragma once

#include "export/export_profiles.h"
#include <QWidget>
#include <functional>

class QAction;
class QComboBox;
class QLabel;
class QPushButton;

class ExportProfileWidget : public QWidget {
public:
    explicit ExportProfileWidget(QSettings& settings, QWidget* parent = nullptr);
    std::function<ExportProfile()> capture;
    std::function<void(const ExportProfile&)> apply;

private:
    void reload(const QString& selected = {});
    void save(bool replace);
    void rename();
    void remove();
    void report(const QString& error);
    QSettings& m_settings;
    QComboBox* m_profiles;
    QPushButton* m_apply;
    QPushButton* m_manage;
    QLabel* m_error;
    QAction* m_update;
    QAction* m_rename;
    QAction* m_remove;
};
