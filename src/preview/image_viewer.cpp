#include "image_viewer.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>
#include <memory>

namespace {
class ImageCanvas : public QWidget {
public:
    ImageCanvas(const QImage& image, QWidget* parent) : QWidget(parent), m_image(image)
    {
        setObjectName(QStringLiteral("imageCanvas"));
        setAutoFillBackground(true);
        setBackgroundRole(QPalette::Base);
        m_image.setDevicePixelRatio(1);
        setScale(100);
    }
    void setScale(int percent)
    {
        QSizeF size = m_image.size() * (percent / 100.0);
        const qreal longest = qMax(size.width(), size.height());
        if (longest > 16384) { size *= 16384 / longest; }
        setFixedSize(qMax(1, qRound(size.width())), qMax(1, qRound(size.height())));
        update();
    }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(rect(), m_image);
    }
private:
    QImage m_image;
};
} // namespace

ImageViewer::ImageViewer(const QImage& image, const QString& description, QWidget* parent)
    : QDialog(parent)
{
    setObjectName(QStringLiteral("imageViewer"));
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Изображение — масштабирование"));
    resize(820, 560);
    auto* layout = new QVBoxLayout(this);
    auto* title = new QLabel(description, this);
    title->setObjectName(QStringLiteral("imageDescription"));
    title->setTextFormat(Qt::PlainText);
    title->setWordWrap(true);
    title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(title);
    auto* scroll = new QScrollArea(this);
    auto* canvas = new ImageCanvas(image, scroll);
    scroll->setWidget(canvas);
    scroll->setAlignment(Qt::AlignCenter);
    layout->addWidget(scroll, 1);
    auto* controls = new QHBoxLayout;
    auto* fit = new QPushButton(tr("Подогнать"), this);
    fit->setObjectName(QStringLiteral("fitImage"));
    auto* original = new QPushButton(tr("100%"), this);
    original->setObjectName(QStringLiteral("originalImageSize"));
    auto* zoom = new QSpinBox(this);
    zoom->setObjectName(QStringLiteral("imageZoom"));
    zoom->setAccessibleName(tr("Масштаб изображения в процентах"));
    const int maximum = qMax(1, qMin(400, static_cast<int>(std::floor(
        16384.0 * 100 / qMax(1, qMax(image.width(), image.height()))))));
    zoom->setRange(1, maximum);
    zoom->setSuffix(QStringLiteral("%"));
    zoom->setValue(qMin(100, maximum));
    canvas->setScale(zoom->value());
    original->setEnabled(maximum >= 100);
    controls->addWidget(fit);
    controls->addWidget(original);
    controls->addWidget(zoom);
    controls->addStretch();
    controls->addWidget(new QLabel(tr("%1 × %2 пикселей").arg(image.width()).arg(image.height()), this));
    layout->addLayout(controls);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    layout->addWidget(buttons);
    auto scale = std::make_shared<int>(zoom->value());
    connect(zoom, &QSpinBox::valueChanged, this, [=](int percent) {
        const QPointF center((scroll->horizontalScrollBar()->value() + scroll->viewport()->width() / 2.0) / *scale,
                             (scroll->verticalScrollBar()->value() + scroll->viewport()->height() / 2.0) / *scale);
        canvas->setScale(percent);
        *scale = percent;
        scroll->horizontalScrollBar()->setValue(qRound(center.x() * percent - scroll->viewport()->width() / 2.0));
        scroll->verticalScrollBar()->setValue(qRound(center.y() * percent - scroll->viewport()->height() / 2.0));
    });
    const auto fitImage = [=] {
        const qreal ratio = qMin(scroll->viewport()->width() / qMax(1.0, static_cast<double>(image.width())),
                                 scroll->viewport()->height() / qMax(1.0, static_cast<double>(image.height())));
        zoom->setValue(qBound(1, static_cast<int>(std::floor(ratio * 100)), qMin(100, maximum)));
    };
    connect(fit, &QPushButton::clicked, this, fitImage);
    connect(original, &QPushButton::clicked, this, [=] { zoom->setValue(100); });
    auto* fitShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+0")), this);
    connect(fitShortcut, &QShortcut::activated, this, fitImage);
    QTimer::singleShot(0, this, fitImage);
}
