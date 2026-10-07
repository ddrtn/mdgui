#include "action_icons.h"

#include <QAction>
#include <QApplication>
#include <QFile>
#include <QIconEngine>
#include <QPainter>
#include <QPalette>
#include <QSvgRenderer>

// Explicit initialization also keeps the resource object in our static library.
static void initializeIcons()
{
    Q_INIT_RESOURCE(actions);
}

namespace {
class ActionIconEngine final : public QIconEngine {
public:
    explicit ActionIconEngine(QByteArray artwork) : m_artwork(std::move(artwork)) {}

    QIconEngine* clone() const override { return new ActionIconEngine(m_artwork); }
    QString key() const override { return QStringLiteral("mdgui-action-svg"); }
    bool isNull() override { return m_artwork.isEmpty(); }

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State) override
    {
        if (rect.isEmpty()) {
            return;
        }
        const qreal ratio = painter->device()->devicePixelRatioF();
        QImage image(rect.size() * ratio, QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(ratio);
        image.fill(Qt::transparent);
        QPainter imagePainter(&image);
        QSvgRenderer renderer(m_artwork);
        renderer.render(&imagePainter, QRectF(QPointF(), rect.size()));
        imagePainter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        const QPalette palette = QApplication::palette();
        const QColor color = mode == QIcon::Disabled
            ? palette.color(QPalette::Disabled, QPalette::WindowText)
            : palette.color(mode == QIcon::Selected ? QPalette::HighlightedText
                                                   : QPalette::WindowText);
        imagePainter.fillRect(QRectF(QPointF(), rect.size()), color);
        imagePainter.end();
        painter->drawImage(rect.topLeft(), image);
    }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override
    {
        QPixmap result(size);
        result.fill(Qt::transparent);
        QPainter painter(&result);
        paint(&painter, QRect(QPoint(), size), mode, state);
        return result;
    }

private:
    QByteArray m_artwork;
};
} // namespace

QIcon actionIcon(const QString& name)
{
    static const bool initialized = [] { initializeIcons(); return true; }();
    Q_UNUSED(initialized);
    QFile file(QStringLiteral(":/icons/actions/%1.svg").arg(name));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QIcon(new ActionIconEngine(file.readAll()));
}

void setActionIcon(QAction* action, const QString& name)
{
    action->setIcon(actionIcon(name));
    action->setIconVisibleInMenu(true);
    action->setProperty("actionIcon", name);
    QString tooltip = action->text();
    tooltip.remove(QLatin1Char('&'));
    if (!action->shortcut().isEmpty()) {
        tooltip += QStringLiteral(" (%1)").arg(action->shortcut().toString(QKeySequence::NativeText));
    }
    action->setToolTip(tooltip);
}
