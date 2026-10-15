#pragma once

#include "export/html_text_options.h"
#include <QWidget>
#include <functional>

class QSettings;
class QCheckBox;
class FontFamilyPicker;
class QDoubleSpinBox;

class ExportHtmlTextWidget : public QWidget {
    Q_OBJECT
public:
    explicit ExportHtmlTextWidget(QSettings& settings, QWidget* parent = nullptr);
    HtmlTextOptions options() const;
    void setOptions(const HtmlTextOptions& options);
    void setSupported(bool supported);
    void save(QSettings& settings) const;
    std::function<void()> changed;

private:
    void updateFields();
    QCheckBox* m_enabled;
    FontFamilyPicker* m_family;
    QDoubleSpinBox* m_size;
    bool m_supported = false;
};
