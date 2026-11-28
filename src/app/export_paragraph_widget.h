#pragma once

#include "export/paragraph_options.h"
#include <QWidget>
#include <functional>

class QSettings;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;

class ExportParagraphWidget : public QWidget {
public:
    enum class Format { Html, Pdf, Odt, Epub, Print };
    explicit ExportParagraphWidget(QSettings& settings, QWidget* parent = nullptr);
    ParagraphOptions options() const;
    void setOptions(const ParagraphOptions& options);
    void setSupported(bool supported, Format format = Format::Html);
    void save(QSettings& settings) const;
    std::function<void()> changed;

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
    Format m_format = Format::Html;
};
