#pragma once

#include "export/epub_text_options.h"
#include <QWidget>
#include <functional>

class QSettings;
class QCheckBox;
class FontFamilyPicker;
class QDoubleSpinBox;

class ExportEpubTextWidget : public QWidget {
    Q_OBJECT
public:
    explicit ExportEpubTextWidget(QSettings& settings, QWidget* parent = nullptr);
    EpubTextOptions options() const;
    void setOptions(const EpubTextOptions& options);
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
