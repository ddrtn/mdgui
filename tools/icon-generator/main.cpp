#include <QBuffer>
#include <QDataStream>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QSaveFile>
#include <QSvgRenderer>
#include <QTextStream>

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    if (app.arguments().size() != 3) {
        QTextStream(stderr) << "Usage: mdgui_icon_generator source.svg destination.ico\n";
        return 2;
    }
    QSvgRenderer svg(app.arguments().at(1));
    if (!svg.isValid()) { return 3; }
    const QList<int> sizes{16, 24, 32, 48, 64, 128, 256};
    QList<QByteArray> frames;
    for (const int size : sizes) {
        QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        svg.render(&painter, QRectF(0, 0, size, size));
        painter.end();
        QByteArray png;
        QBuffer buffer(&png);
        if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG")) { return 4; }
        frames.append(png);
    }
    QSaveFile file(app.arguments().at(2));
    if (!file.open(QIODevice::WriteOnly)) { return 5; }
    QDataStream stream(&file);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream << quint16(0) << quint16(1) << quint16(sizes.size());
    quint32 offset = 6 + 16 * quint32(sizes.size());
    for (qsizetype i = 0; i < sizes.size(); ++i) {
        const auto dimension = quint8(sizes.at(i) == 256 ? 0 : sizes.at(i));
        stream << dimension << dimension << quint8(0) << quint8(0) << quint16(1) << quint16(32)
               << quint32(frames.at(i).size()) << offset;
        offset += quint32(frames.at(i).size());
    }
    for (const auto& frame : frames) {
        if (stream.writeRawData(frame.constData(), frame.size()) != frame.size()) { return 6; }
    }
    if (stream.status() != QDataStream::Ok || !file.commit()) { return 7; }
    QTextStream(stdout) << "Created ICO: 16, 24, 32, 48, 64, 128, 256 px\n";
    return 0;
}
