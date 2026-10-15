#include "interface_theme.h"

#include <QApplication>
#include <QColor>
#include <QMenu>
#include <QMenuBar>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>
#include <QToolBar>
#include <QToolButton>

namespace {
QPalette themePalette(InterfaceTheme::Theme theme)
{
    const bool dark = theme != InterfaceTheme::Theme::Light;
    const bool acid = theme == InterfaceTheme::Theme::Acid;
    QPalette palette;
    const auto set = [&palette](QPalette::ColorRole role, const char* color) {
        palette.setColor(QPalette::All, role, QColor(QString::fromLatin1(color)));
    };
    set(QPalette::Window, acid ? "#32005c" : dark ? "#20252b" : "#f3f4f6");
    set(QPalette::WindowText, acid ? "#caff00" : dark ? "#e6edf3" : "#17212b");
    set(QPalette::Base, acid ? "#11001f" : dark ? "#15191e" : "#ffffff");
    set(QPalette::AlternateBase, acid ? "#26003b" : dark ? "#202932" : "#eaf0f6");
    set(QPalette::Text, acid ? "#caff00" : dark ? "#e6edf3" : "#17212b");
    set(QPalette::Button, acid ? "#5b0088" : dark ? "#303740" : "#e5e7eb");
    set(QPalette::ButtonText, acid ? "#00ffff" : dark ? "#e6edf3" : "#17212b");
    set(QPalette::BrightText, acid ? "#ff008c" : dark ? "#fca5a5" : "#b91c1c");
    set(QPalette::Highlight, acid ? "#ff00a8" : "#2563eb");
    set(QPalette::HighlightedText, acid ? "#10001f" : "#ffffff");
    set(QPalette::Link, acid ? "#00ffff" : dark ? "#7dd3fc" : "#1756a9");
    set(QPalette::LinkVisited, acid ? "#ffb000" : dark ? "#c4b5fd" : "#7042a1");
    set(QPalette::ToolTipBase, acid ? "#5b0088" : dark ? "#303740" : "#fffbe6");
    set(QPalette::ToolTipText, acid ? "#caff00" : dark ? "#e6edf3" : "#17212b");
    set(QPalette::Light, acid ? "#faff00" : dark ? "#536170" : "#ffffff");
    set(QPalette::Midlight, acid ? "#00ffff" : dark ? "#404b57" : "#f9fafb");
    set(QPalette::Mid, acid ? "#ff00b7" : dark ? "#303740" : "#c4cbd3");
    set(QPalette::Dark, acid ? "#140022" : dark ? "#101419" : "#9aa5b1");
    set(QPalette::Shadow, acid ? "#050009" : dark ? "#080a0d" : "#6b7280");
    set(QPalette::PlaceholderText, acid ? "#a887bc" : dark ? "#8995a3" : "#6b7280");
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    palette.setColor(QPalette::All, QPalette::Accent, palette.color(QPalette::Highlight));
#endif
    const QColor disabled(acid ? "#a887bc" : dark ? "#8995a3" : "#6b7280");
    for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
        palette.setColor(QPalette::Disabled, role, disabled);
    }
    return palette;
}

void updateChrome(const QPalette& palette)
{
    // Desktop/style integration can leave an explicit palette on existing chrome.
    // Such widgets do not inherit later application palette changes. Clear the
    // override in System mode; do not change window-manager decorations or editors.
    for (auto* widget : QApplication::allWidgets()) {
        if (qobject_cast<QMenuBar*>(widget) || qobject_cast<QMenu*>(widget)
            || qobject_cast<QToolBar*>(widget) || qobject_cast<QToolButton*>(widget)) {
            widget->setPalette(palette);
            widget->update();
        }
    }
}
} // namespace

InterfaceTheme::InterfaceTheme() : QObject(qApp), m_systemStyle(QApplication::style()->objectName())
{
}

InterfaceTheme* InterfaceTheme::instance()
{
    static auto* theme = new InterfaceTheme;
    return theme;
}

QString InterfaceTheme::id(Theme theme)
{
    switch (theme) {
    case Theme::Light: return QStringLiteral("light");
    case Theme::Dark: return QStringLiteral("dark");
    case Theme::Acid: return QStringLiteral("acid");
    default: return QStringLiteral("system");
    }
}

InterfaceTheme::Theme InterfaceTheme::fromId(const QString& id)
{
    if (id == QStringLiteral("light")) return Theme::Light;
    if (id == QStringLiteral("dark")) return Theme::Dark;
    if (id == QStringLiteral("acid")) return Theme::Acid;
    return Theme::System;
}

InterfaceTheme::Theme InterfaceTheme::theme() const { return m_theme; }

void InterfaceTheme::setTheme(Theme theme)
{
    theme = fromId(id(theme));
    if (m_theme == theme) {
        return;
    }
    m_theme = theme;
    // Native desktop styles may ignore a custom palette; Fusion honours it.
    // Restore the original style and an unresolved palette for live system colours.
    const QString style = theme == Theme::System ? m_systemStyle : QStringLiteral("Fusion");
    if (QApplication::style()->objectName().compare(style, Qt::CaseInsensitive) != 0) {
        if (auto* replacement = QStyleFactory::create(style)) {
            QApplication::setStyle(replacement);
        }
    }
    QApplication::setPalette(theme == Theme::System ? QPalette() : themePalette(theme));
    updateChrome(theme == Theme::System ? QPalette() : QApplication::palette());
    emit themeChanged(theme);
}
