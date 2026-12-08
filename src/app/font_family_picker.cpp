#include "font_family_picker.h"

#include <QFontDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>

FontFamilyPicker::FontFamilyPicker(const QString& fieldName, QWidget* parent, bool monospaced)
    : QWidget(parent), m_family(new QLineEdit(this))
{
    setObjectName(fieldName + QStringLiteral("Picker"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    m_family->setObjectName(fieldName);
    m_family->setMaxLength(120);
    m_family->setToolTip(tr("Семейство шрифта. Можно выбрать установленное или ввести имя вручную."));
    row->addWidget(m_family, 1);
    auto* choose = new QPushButton(tr("Выбрать…"), this);
    choose->setAutoDefault(false);
    choose->setObjectName(fieldName + QStringLiteral("Choose"));
    choose->setToolTip(tr("Выбрать семейство установленного шрифта. Кегль задаётся отдельно; "
                         "начертание определяется разметкой и стилями экспорта."));
    row->addWidget(choose);
    setFocusProxy(m_family);
    connect(m_family, &QLineEdit::textChanged, this, &FontFamilyPicker::textChanged);
    connect(choose, &QPushButton::clicked, this, [this, monospaced] {
        QFontDialog dialog(QFont(text()), this);
        dialog.setObjectName(QStringLiteral("fontFamilyDialog"));
        dialog.setWindowTitle(tr("Выбор семейства шрифта"));
        // Use the Qt Widgets dialog consistently, including its explanatory note.
        dialog.setOption(QFontDialog::DontUseNativeDialog);
        dialog.setOption(QFontDialog::MonospacedFonts, monospaced);
        QString explanation = tr("Применяется только семейство. Кегль задаётся отдельно "
                                 "в настройках экспорта; начертание — разметкой и стилями.");
        if (!m_selectionNote.isEmpty()) { explanation += u'\n' + m_selectionNote; }
        auto* note = new QLabel(explanation, &dialog);
        note->setWordWrap(true);
        if (auto* grid = qobject_cast<QGridLayout*>(dialog.layout())) {
            grid->addWidget(note, grid->rowCount(), 0, 1, grid->columnCount());
        } else {
            dialog.layout()->addWidget(note);
        }
        if (dialog.exec() == QDialog::Accepted) {
            setText(dialog.selectedFont().family());
        }
    });
}

QString FontFamilyPicker::text() const
{
    return m_family->text();
}

void FontFamilyPicker::setText(const QString& family)
{
    m_family->setText(family);
}

void FontFamilyPicker::setSelectionNote(const QString& note)
{
    m_selectionNote = note;
    QString hint = tr("Семейство шрифта. Можно выбрать установленное или ввести имя вручную.");
    if (!note.isEmpty()) { hint += u'\n' + note; }
    m_family->setToolTip(hint);
}
