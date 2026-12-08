#pragma once

#include <QString>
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
    // Adds family-selection guidance to the field and the font dialog.
    void setSelectionNote(const QString& note);

signals:
    void textChanged(const QString& family);

private:
    QLineEdit* m_family;
    QString m_selectionNote;
};
