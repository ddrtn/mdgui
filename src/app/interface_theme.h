#pragma once

#include <QObject>
#include <QString>

// One application-wide palette; System releases the override back to Qt.
class InterfaceTheme final : public QObject {
    Q_OBJECT

public:
    enum class Theme { System, Light, Dark, Acid };
    Q_ENUM(Theme)

    static InterfaceTheme* instance();
    static QString id(Theme theme);
    static Theme fromId(const QString& id);
    Theme theme() const;
    void setTheme(Theme theme);

signals:
    void themeChanged(Theme theme);

private:
    InterfaceTheme();
    Theme m_theme = Theme::System;
    QString m_systemStyle;
};
