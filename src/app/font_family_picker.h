#pragma once

#include <QWidget>

class QLineEdit;

// Selects a family only; export profiles own their size and Markdown owns style.
class FontFamilyPicker : public QWidget {
    Q_OBJECT
public:
    explicit FontFamilyPicker(const QString& fieldName, QWidget* parent = nullptr,
                              bool monospaced = false);
    QString text() const;
    void setText(const QString& family);

signals:
    void textChanged(const QString& family);

private:
    QLineEdit* m_family;
};
