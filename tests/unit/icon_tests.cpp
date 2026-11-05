#include "mdgui_version.h"

#include <QDir>
#include <QFile>
#include <QIcon>
#include <QImage>
#include <QPainter>
#include <QTest>
#include <QtEndian>
#include <stdexcept>

namespace {
QByteArray read(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
class Bytes {
public:
    explicit Bytes(QByteArray data) : data(std::move(data)) {}
    QByteArray data;
    QByteArray slice(qsizetype offset, qsizetype length) const
    {
        if (offset < 0 || length < 0 || offset > data.size() || length > data.size() - offset) {
            throw std::runtime_error("Truncated resource");
        }
        return data.mid(offset, length);
    }
    quint16 u16(qsizetype offset) const
    {
        const auto bytes = slice(offset, 2);
        return qFromLittleEndian<quint16>(bytes.constData());
    }
    quint32 u32(qsizetype offset) const
    {
        const auto bytes = slice(offset, 4);
        return qFromLittleEndian<quint32>(bytes.constData());
    }
};

// Read PE resources on Linux. No Windows loader or executable is invoked.
class PeResources {
public:
    explicit PeResources(QByteArray data) : m_bytes(std::move(data))
    {
        if (m_bytes.slice(0, 2) != "MZ") { throw std::runtime_error("Not a PE file"); }
        const qsizetype pe = m_bytes.u32(0x3c);
        if (m_bytes.u32(pe) != 0x4550 || m_bytes.u16(pe + 4) != 0x8664) {
            throw std::runtime_error("Not Windows x64");
        }
        const qsizetype optional = pe + 24;
        if (m_bytes.u16(optional) != 0x20b || m_bytes.u32(optional + 108) < 3) {
            throw std::runtime_error("Missing PE32+ directories");
        }
        const int count = m_bytes.u16(pe + 6);
        if (count > 96) { throw std::runtime_error("Invalid section count"); }
        const qsizetype table = optional + m_bytes.u16(pe + 20);
        for (int i = 0; i < count; ++i) {
            const qsizetype row = table + i * 40;
            m_sections.append({m_bytes.u32(row + 12), m_bytes.u32(row + 16), m_bytes.u32(row + 20)});
        }
        m_root = fileOffset(m_bytes.u32(optional + 128));
        m_length = m_bytes.u32(optional + 132);
        m_bytes.slice(m_root, m_length);
    }
    QByteArray resource(quint32 type, quint32 id) const
    {
        const quint32 languages = directory(directory(0, type), id);
        const qsizetype table = relative(languages, 24);
        if (m_bytes.u16(table + 12) + m_bytes.u16(table + 14) != 1) {
            throw std::runtime_error("Expected one resource language");
        }
        const quint32 leaf = m_bytes.u32(table + 20);
        if (leaf & 0x80000000u) { throw std::runtime_error("Expected a resource leaf"); }
        const auto entry = relative(leaf, 16);
        return m_bytes.slice(fileOffset(m_bytes.u32(entry)), m_bytes.u32(entry + 4));
    }

private:
    struct Section { quint32 address; quint32 size; quint32 offset; };
    qsizetype fileOffset(quint32 address) const
    {
        for (const auto& section : m_sections) {
            if (address >= section.address && address - section.address < section.size) {
                return qsizetype(section.offset) + address - section.address;
            }
        }
        throw std::runtime_error("Unmapped resource RVA");
    }
    qsizetype relative(quint32 offset, quint32 size) const
    {
        if (offset > m_length || size > m_length - offset) {
            throw std::runtime_error("Resource outside its directory");
        }
        return m_root + offset;
    }
    quint32 directory(quint32 offset, quint32 id) const
    {
        const auto header = relative(offset, 16);
        const int count = m_bytes.u16(header + 12) + m_bytes.u16(header + 14);
        if (count > 256) { throw std::runtime_error("Invalid resource count"); }
        relative(offset, quint32(16 + count * 8));
        for (int i = 0; i < count; ++i) {
            const auto entry = header + 16 + i * 8;
            if (m_bytes.u32(entry) == id) {
                const quint32 value = m_bytes.u32(entry + 4);
                if (!(value & 0x80000000u)) { throw std::runtime_error("Expected a directory"); }
                return value & 0x7fffffffu;
            }
        }
        throw std::runtime_error("Icon resource not found");
    }
    Bytes m_bytes;
    QList<Section> m_sections;
    qsizetype m_root = 0;
    quint32 m_length = 0;
};
const QList<int> sizes{16, 24, 32, 48, 64, 128, 256};
} // namespace

class IconTests : public QObject {
    Q_OBJECT
private slots:
    void embeddedIcon_data();
    void embeddedIcon();
    void icoFrames();
    void windowsResources();
    void rejectsInvalidPE();
};

void IconTests::embeddedIcon_data()
{
    QTest::addColumn<int>("size");
    for (const int size : sizes) {
        QTest::newRow(qPrintable(QString::number(size))) << size;
    }
}

void IconTests::embeddedIcon()
{
    QFETCH(int, size);
    for (const auto& name : {QString(":/app/mdgui.svg"), QString(":/app/mdgui.ico")}) {
        QVERIFY(QFile::exists(name));
        const QIcon icon(name);
        QVERIFY(!icon.isNull());
        const QImage image = icon.pixmap(QSize(size, size)).toImage();
        QVERIFY(!image.isNull());
        QVERIFY(image.width() >= size);
        QVERIFY(image.height() >= size);
        bool ink = false;
        for (int y = 0; y < image.height() && !ink; ++y) {
            for (int x = 0; x < image.width(); ++x) {
                ink |= image.pixelColor(x, y).alpha() > 200;
            }
        }
        QVERIFY(ink);
    }
}

void IconTests::icoFrames()
{
    const Bytes ico(read(QStringLiteral(MDGUI_ASSET_DIR) + "/windows/mdgui.ico"));
    QCOMPARE(ico.u16(0), 0);
    QCOMPARE(ico.u16(2), 1);
    QCOMPARE(ico.u16(4), sizes.size());
    for (qsizetype i = 0; i < sizes.size(); ++i) {
        const qsizetype row = 6 + 16 * i;
        const auto png = ico.slice(ico.u32(row + 12), ico.u32(row + 8));
        QVERIFY(png.startsWith(QByteArray::fromHex("89504e470d0a1a0a")));
        const QImage image = QImage::fromData(png, "PNG");
        QCOMPARE(image.size(), QSize(sizes.at(i), sizes.at(i)));
        QCOMPARE(image.pixelColor(0, 0).alpha(), 0);
        QCOMPARE(ico.u16(row + 4), 1);
        QCOMPARE(ico.u16(row + 6), 32);
    }
    const QString output = qEnvironmentVariable("MDGUI_UI_ARTIFACT_DIR");
    if (!output.isEmpty()) {
        QVERIFY(QDir().mkpath(output));
        QImage sheet(640, 280, QImage::Format_ARGB32_Premultiplied);
        sheet.fill(QColor("#e9eef2"));
        QPainter painter(&sheet);
        int x = 8;
        for (qsizetype i = 0; i < sizes.size(); ++i) {
            const qsizetype row = 6 + 16 * i;
            const auto png = ico.slice(ico.u32(row + 12), ico.u32(row + 8));
            painter.drawImage(QPointF(x, 8), QImage::fromData(png, "PNG"));
            x += sizes.at(i) + 8;
        }
        painter.end();
        QVERIFY(sheet.save(output + "/application-icons.png"));
    }
}

void IconTests::windowsResources()
{
    const QString path = qEnvironmentVariable("MDGUI_WINDOWS_EXE");
    if (path.isEmpty()) { QSKIP("Set MDGUI_WINDOWS_EXE for a read-only PE resource check"); }
    try {
        const PeResources pe(read(path));
        const Bytes version(pe.resource(16, 1)); // RT_VERSION.
        qsizetype fixed = 6;
        while (version.u16(fixed) != 0) { fixed += 2; }
        fixed = (fixed + 2 + 3) & ~qsizetype(3);
        QCOMPARE(version.u32(fixed), 0xfeef04bdu);
        const auto parts = QStringLiteral(MDGUI_VERSION).split(QLatin1Char('.'));
        const quint32 majorMinor = (parts.at(0).toUInt() << 16) | parts.at(1).toUInt();
        const quint32 patch = parts.at(2).toUInt() << 16;
        QCOMPARE(version.u32(fixed + 8), majorMinor);
        QCOMPARE(version.u32(fixed + 12), patch);
        QCOMPARE(version.u32(fixed + 16), majorMinor);
        QCOMPARE(version.u32(fixed + 20), patch);
        const Bytes group(pe.resource(14, 1)); // RT_GROUP_ICON, IDI_MDGUI.
        const Bytes ico(read(QStringLiteral(MDGUI_ASSET_DIR) + "/windows/mdgui.ico"));
        QCOMPARE(group.u16(0), 0);
        QCOMPARE(group.u16(2), 1);
        QCOMPARE(group.u16(4), sizes.size());
        for (qsizetype i = 0; i < sizes.size(); ++i) {
            const qsizetype row = 6 + 14 * i;
            const qsizetype source = 6 + 16 * i;
            QCOMPARE(group.slice(row, 12), ico.slice(source, 12));
            const auto png = pe.resource(3, group.u16(row + 12)); // RT_ICON.
            QCOMPARE(png, ico.slice(ico.u32(source + 12), ico.u32(source + 8)));
            QCOMPARE(QImage::fromData(png, "PNG").size(), QSize(sizes.at(i), sizes.at(i)));
        }
    } catch (const std::exception& error) {
        QFAIL(error.what());
    }
}

void IconTests::rejectsInvalidPE()
{
    bool rejected = false;
    try { const PeResources invalid(QByteArray(128, '\0')); }
    catch (const std::exception&) { rejected = true; }
    QVERIFY(rejected);
}

QTEST_MAIN(IconTests)
#include "icon_tests.moc"
