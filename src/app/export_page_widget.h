#pragma once

#include "export/page_options.h"
#include <QWidget>
#include <functional>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QSettings;

class ExportPageWidget : public QWidget {
public:
    explicit ExportPageWidget(QSettings& settings, QWidget* parent = nullptr);
    PageOptions options() const;
    void setOptions(const PageOptions& options);
    void save(QSettings& settings) const;
    void setForPrinting();
    std::function<void()> changed;

private:
    void updateArea();
    QComboBox* m_paper;
    QComboBox* m_orientation;
    QDoubleSpinBox* m_width;
    QDoubleSpinBox* m_height;
    QDoubleSpinBox* m_left;
    QDoubleSpinBox* m_right;
    QDoubleSpinBox* m_top;
    QDoubleSpinBox* m_bottom;
    QLabel* m_area;
    bool m_printing = false;
};
