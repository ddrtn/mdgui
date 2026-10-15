#pragma once

#include "export/odt_text_options.h"
#include <QWidget>
#include <functional>

class QSettings;
class QCheckBox;
class FontFamilyPicker;
class QDoubleSpinBox;
class QLabel;

class ExportOdtTextWidget : public QWidget {
    Q_OBJECT
public:
    explicit ExportOdtTextWidget(QSettings& settings, QWidget* parent = nullptr);
    OdtTextOptions options() const;
    void setOptions(const OdtTextOptions& options);
    void setSupported(bool supported);
    void save(QSettings& settings) const;
    std::function<void()> changed;

private:
    void updateFields();
    QCheckBox* m_enabled;
    FontFamilyPicker* m_family;
    QDoubleSpinBox* m_size;
    QLabel* m_note;
    bool m_supported = false;
};
