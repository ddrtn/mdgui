#pragma once

#include "export/paragraph_options.h"
#include <QWidget>

class QSettings;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;

class ExportParagraphWidget : public QWidget {
public:
    explicit ExportParagraphWidget(QSettings& settings, QWidget* parent = nullptr);
    ParagraphOptions options() const;
    void setOptions(const ParagraphOptions& options);
    void setSupported(bool supported);
    void save(QSettings& settings) const;

private:
    void updateFields();
    QCheckBox* m_enabled;
    QComboBox* m_alignment;
    QDoubleSpinBox* m_firstLine;
    QDoubleSpinBox* m_before;
    QDoubleSpinBox* m_after;
    QDoubleSpinBox* m_spacing;
    QLabel* m_note;
    bool m_supported = true;
};
