#pragma once

#include "export/export_preparation.h"
#include <QWidget>

class QCheckBox;
class QComboBox;
class QSettings;

class ExportDiagramWidget : public QWidget {
public:
    explicit ExportDiagramWidget(QSettings& settings, QWidget* parent = nullptr);
    DiagramOptions options() const;
    DiagramOptions storedOptions() const;
    void setOptions(const DiagramOptions& options);
    void setPaginationSupported(bool supported);
    void reset();
    void save(QSettings& settings) const;

private:
    QComboBox* m_dpi;
    QCheckBox* m_dark;
    QCheckBox* m_paginate;
    QCheckBox* m_keepSource;
};
