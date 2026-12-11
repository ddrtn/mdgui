#include "mathml_export.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSet>
#include <QUrl>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <zip.h>

static void initializeMathmlResources()
{
    Q_INIT_RESOURCE(export_filters);
}

namespace {
const QString Math = QStringLiteral("http://www.w3.org/1998/Math/MathML");
const QString Xhtml = QStringLiteral("http://www.w3.org/1999/xhtml");
const QString Opf = QStringLiteral("http://www.idpf.org/2007/opf");
constexpr qint64 maximum = 32 * 1024 * 1024;
const QByteArray cssPath("EPUB/styles/mdgui-math.css");
const QByteArray fontPath("EPUB/fonts/mdgui-math.ttf");
const QByteArray licensePath("EPUB/fonts/mdgui-math-LICENSE.txt");

QByteArray resource(const char* path)
{
    static const bool initialized = [] { initializeMathmlResources(); return true; }();
    Q_UNUSED(initialized);
    QFile file(QString::fromLatin1(path));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool read(zip_t* archive, const QByteArray& name, QByteArray* bytes, qint64 limit = maximum)
{
    zip_stat_t info;
    zip_stat_init(&info);
    if (zip_stat(archive, name.constData(), 0, &info) != 0 || info.size > static_cast<quint64>(limit)
        || info.encryption_method != ZIP_EM_NONE) { return false; }
    auto* file = zip_fopen(archive, name.constData(), 0);
    if (!file) { return false; }
    const auto close = qScopeGuard([&] { zip_fclose(file); });
    bytes->resize(static_cast<qsizetype>(info.size));
    qsizetype offset = 0;
    while (offset < bytes->size()) {
        const auto n = zip_fread(file, bytes->data() + offset, static_cast<quint64>(bytes->size() - offset));
        if (n <= 0) { return false; }
        offset += static_cast<qsizetype>(n);
    }
    char extra;
    return zip_fread(file, &extra, 1) == 0;
}

QString safePath(const QString& path)
{
    const auto value = QDir::cleanPath(path);
    return value.startsWith('/') || value.startsWith("../") || value.contains(':') || value == "."
        ? QString() : value;
}

bool safeToken(const QXmlStreamReader& xml)
{
    if (xml.isEntityReference()) { return false; }
    if (xml.isDTD() && !QRegularExpression("\\A<!DOCTYPE\\s+html\\s*>\\z",
        QRegularExpression::CaseInsensitiveOption).match(xml.text().toString().trimmed()).hasMatch()) { return false; }
    if (xml.isStartElement()) {
        QSet<QString> names;
        for (const auto& ns : xml.namespaceDeclarations()) {
            if (names.contains(ns.prefix().toString())) { return false; }
            names.insert(ns.prefix().toString());
        }
    }
    return true;
}

bool fragment(const QByteArray& bytes, const MathmlFormula& expected, const QString& chapter,
              zip_t* archive, bool* native)
{
    // Pandoc HTML5 uses void img elements; only our generated fragment is normalized.
    QString normalized = QString::fromUtf8(bytes);
    normalized.replace(QRegularExpression("(<img\\b(?:[^\"'<>]|\"[^\"]*\"|'[^']*')*?)(?<!/)>",
        QRegularExpression::CaseInsensitiveOption), "\\1 />");
    QXmlStreamReader xml("<root xmlns=\"" + Xhtml + "\">" + normalized + "</root>");
    static const QSet<QString> tags = {"math", "semantics", "annotation", "mrow", "mi", "mn", "mo",
        "mtext", "mspace", "ms", "msqrt", "mroot", "mfrac", "msub", "msup", "msubsup", "munder",
        "mover", "munderover", "mtable", "mtr", "mtd", "menclose", "mpadded", "mstyle", "mphantom"};
    int depth = 0, tokens = 0, maths = 0, images = 0, annotations = 0;
    bool wrapper = false;
    int wrappers = 0;
    while (!xml.atEnd()) {
        xml.readNext();
        if (++tokens > 100000 || !safeToken(xml)) { return false; }
        if (xml.isStartElement()) {
            if (++depth > 128) { return false; }
            if (depth == 2) {
                if (++wrappers > 1) { return false; }
                wrapper = xml.name() == QStringLiteral("span") && xml.attributes().value("id") == QStringLiteral("mdgui-") + expected.name
                    && xml.attributes().value("data-mdgui-source64").toLatin1() == expected.tex.toUtf8().toBase64();
                const auto mode = xml.attributes().value("data-mdgui-mode").toString();
                if (!wrapper || (mode != "mathml" && mode != "png")) { return false; }
                *native = mode == "mathml";
            }
            if (xml.namespaceUri() == Math) {
                if (!tags.contains(xml.name().toString())) { return false; }
                for (const auto& attribute : xml.attributes()) {
                    const auto key = attribute.name().toString().toLower();
                    if (key.startsWith("on") || key == "href" || key == "src") { return false; }
                    if (key == "style" && (xml.name() != QStringLiteral("mtd") || !QRegularExpression(
                        "\\Atext-align: (left|right|center)(; padding-(left|right): 0)?\\z")
                        .match(attribute.value().toString()).hasMatch())) { return false; }
                }
                if (xml.name() == QStringLiteral("math")) {
                    ++maths;
                    if (xml.attributes().value("display") != (expected.display ? QStringLiteral("block") : QStringLiteral("inline"))) { return false; }
                }
                if (xml.name() == QStringLiteral("annotation")) {
                    if (xml.attributes().value("encoding") != QStringLiteral("application/x-tex")
                        || xml.readElementText() != expected.tex) { return false; }
                    ++annotations; --depth;
                }
            } else if (xml.namespaceUri() == Xhtml && xml.name() == QStringLiteral("img")) {
                ++images;
                QByteArray png;
                const auto src = xml.attributes().value("src").toString();
                if (archive) {
                    const auto name = safePath(QFileInfo(chapter).path() + "/" + QUrl::fromPercentEncoding(src.toUtf8()));
                    if (name.isEmpty() || !read(archive, name.toUtf8(), &png, 16 * 1024 * 1024)) { return false; }
                } else {
                    const auto prefix = QStringLiteral("data:image/png;base64,");
                    if (!src.startsWith(prefix)) { return false; }
                    png = QByteArray::fromBase64(src.mid(prefix.size()).toLatin1());
                }
                if (QCryptographicHash::hash(png, QCryptographicHash::Sha256) != expected.pngSha256) { return false; }
            } else if (depth > 1 && (xml.namespaceUri() != Xhtml || xml.name() != QStringLiteral("span"))) { return false; }
        } else if (xml.isEndElement()) { --depth; }
    }
    return !xml.hasError() && wrapper && images == 1 && maths == (*native ? 1 : 0) && annotations == maths;
}

bool markup(QByteArray* bytes, const QString& chapter, zip_t* archive,
            const QList<MathmlFormula>& formulas, QMap<QString, int>* counts,
            QMap<QString, bool>* modes, const std::function<bool()>& cancelled, QString* detail)
{
    for (const auto& f : formulas) {
        if (cancelled()) { return false; }
        const auto begin = "<!--" + f.marker.toUtf8() + "-begin-->";
        const auto end = "<!--" + f.marker.toUtf8() + "-end-->";
        const auto start = bytes->indexOf(begin);
        if (start < 0) { if (bytes->contains(end)) { return false; } continue; }
        const auto stop = bytes->indexOf(end, start + begin.size());
        if (stop < 0 || bytes->indexOf(begin, start + begin.size()) >= 0
            || bytes->indexOf(end, stop + end.size()) >= 0) { return false; }
        bool native = false;
        if (!fragment(bytes->mid(start + begin.size(), stop - start - begin.size()), f, chapter, archive, &native)) {
            *detail += QStringLiteral(": формула %1").arg(f.name);
            return false;
        }
        if (modes->contains(f.name) && modes->value(f.name) != native) { return false; }
        modes->insert(f.name, native);
        if (counts) { ++(*counts)[f.name]; }
        bytes->remove(stop, end.size()); bytes->remove(start, begin.size());
    }
    return true;
}

QByteArray addLink(const QByteArray& bytes, const QString& href, QString* detail)
{
    QXmlStreamReader xml(bytes);
    QByteArray output;
    QXmlStreamWriter writer(&output);
    bool head = false;
    while (!xml.atEnd()) {
        xml.readNext();
        if (!safeToken(xml)) { *detail += QStringLiteral(": DTD/namespace"); return {}; }
        writer.writeCurrentToken(xml);
        if (xml.isStartElement() && xml.namespaceUri() == Xhtml && xml.name() == QStringLiteral("head")) {
            if (head) { return {}; } head = true;
            writer.writeStartElement("link"); writer.writeAttribute("rel", "stylesheet");
            writer.writeAttribute("type", "text/css"); writer.writeAttribute("href", href); writer.writeEndElement();
        }
    }
    if (xml.hasError() || !head || writer.hasError()) {
        *detail += QStringLiteral(": XML %1, head=%2, writer=%3")
            .arg(xml.errorString()).arg(head).arg(writer.hasError());
        return {};
    }
    return output;
}

int cancelZip(zip_t*, void* state) { return (*static_cast<const std::function<bool()>*>(state))() ? 1 : 0; }
} // namespace

QByteArray MathmlExport::font()
{
    static const auto bytes = resource(":/export/math-font.ttf");
    return bytes;
}
QByteArray MathmlExport::license()
{
    static const auto bytes = resource(":/export/math-font-LICENSE.txt");
    return bytes;
}

QByteArray MathmlExport::css(bool epub)
{
    const auto url = epub ? QByteArray("../fonts/mdgui-math.ttf")
                          : QByteArray("data:font/ttf;base64,") + font().toBase64();
    auto css = "/*\n" + license() + "\n*/\n@font-face{font-family:'MDGUI Math';src:url('" + url
        + "') format('truetype');font-weight:normal;font-style:normal;}\n"
          ".mdgui-math{font-size:16px;max-width:100%;}.mdgui-math-native{display:none;}"
          ".mdgui-math-png{display:inline;}.mdgui-math-display .mdgui-math-png{display:inline-block;}"
          ".mdgui-math-png img{max-width:100%;height:auto;}"
          ".mdgui-math-display{display:block;text-align:center;margin:.6em 0;}"
          ".mdgui-math-native math{font-family:'MDGUI Math',math;font-size:16px;"
          "width:max-content;max-width:none;white-space:nowrap;overflow-wrap:normal;}"
          "@supports (math-style:normal){"
          "table.mdgui-math-table{display:table;table-layout:fixed;width:100%;max-width:100%;}"
          ".mdgui-math-table td,.mdgui-math-table th{overflow-wrap:anywhere;}"
          ".mdgui-math[data-mdgui-mode=mathml]>.mdgui-math-native"
          "{display:inline-block;max-width:100%;overflow-x:auto;overflow-y:hidden;padding:.15em .1em;box-sizing:border-box;vertical-align:middle;}"
          ".mdgui-math[data-mdgui-mode=mathml]>.mdgui-math-png{display:none;}"
          ".mdgui-math-table .mdgui-math-png{display:inline-block;max-width:100%;"
          "overflow-x:auto;overflow-y:hidden;}"
          ".mdgui-math-table .mdgui-math-png img{max-width:none!important;}}\n";
    if (!epub) {
        // A paper page cannot scroll. Print the prepared PNG at its logical size,
        // allowing the automatic table layout to share width between columns.
        css += "@media print{"
               ".mdgui-math-native{display:none!important;}"
               ".mdgui-math .mdgui-math-png{display:inline!important;overflow:visible;}"
               "table.mdgui-math-table{table-layout:auto;}"
               ".mdgui-math-table td,.mdgui-math-table th{overflow-wrap:normal;word-break:normal;}"
               "}\n";
    }
    return css;
}

QString MathmlExport::finish(const QString& path, bool epub, const QList<MathmlFormula>& formulas,
                            QStringList* warnings, const std::function<bool()>& cancelled)
{
    QString stage = QStringLiteral("данные формул");
    const auto invalid = [&] { return QStringLiteral("MathML (%1): не подтверждены формулы, PNG или структура "
        "экспорта; результат не опубликован (лимит HTML/XML 32 МиБ).").arg(stage); };
    if (formulas.isEmpty()) { return {}; }
    if (font().isEmpty() || license().isEmpty() || formulas.size() > 128 || !cancelled || cancelled()) { return invalid(); }
    QSet<QString> markers, names;
    for (const auto& f : formulas) {
        if (!QRegularExpression("\\Amdgui-math-[0-9a-f-]+\\z").match(f.marker).hasMatch()
            || !QRegularExpression("\\Aformula-[0-9]{2,3}\\z").match(f.name).hasMatch()
            || markers.contains(f.marker) || names.contains(f.name) || f.tex.isEmpty()
            || f.tex.size() > 4096 || f.pngSha256.size() != 32) { return invalid(); }
        markers.insert(f.marker); names.insert(f.name);
    }
    QMap<QString, int> counts;
    QMap<QString, bool> modes;
    if (!epub) {
        stage = QStringLiteral("HTML");
        QFile source(path);
        if (QFileInfo(path).isSymLink() || !source.open(QIODevice::ReadOnly) || source.size() > maximum) { return invalid(); }
        auto bytes = source.readAll(); source.close();
        if (!markup(&bytes, {}, nullptr, formulas, &counts, &modes, cancelled, &stage)) { return invalid(); }
        for (const auto& f : formulas) { if (counts.value(f.name) != 1) { return invalid(); } }
        const auto head = bytes.indexOf("</head>");
        if (!bytes.contains(font().toBase64()) || head < 0) { return invalid(); }
        // Pandoc --embed-resources removes CSS comments. Attach the complete
        // unmodified font license after conversion so it accompanies the font.
        bytes.insert(head, "<style id=\"mdgui-math-license\">/*\n" + license() + "\n*/</style>\n");
        QSaveFile output(path);
        if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || cancelled()
            || !output.commit()) { return invalid(); }
    } else {
        stage = QStringLiteral("архив EPUB");
        if (QFileInfo(path).isSymLink() || QFileInfo(path).size() > 128 * 1024 * 1024) { return invalid(); }
#ifdef Q_OS_WIN
        const auto encoded = path.toUtf8();
#else
        const auto encoded = QFile::encodeName(path);
#endif
        int error = 0;
        zip_t* archive = zip_open(encoded.constData(), ZIP_CHECKCONS, &error);
        if (!archive) { return invalid(); }
        const auto discard = qScopeGuard([&] { if (archive) { zip_discard(archive); } });
        const auto n = zip_get_num_entries(archive, 0);
        if (n < 3 || n > 2048) { return invalid(); }
        QSet<QByteArray> existing;
        for (zip_int64_t i = 0; i < n; ++i) {
            const auto* name = zip_get_name(archive, static_cast<quint64>(i), 0);
            if (!name || existing.contains(name) || cancelled()) { return invalid(); }
            existing.insert(name);
        }
        if (existing.contains(cssPath) || existing.contains(fontPath) || existing.contains(licensePath)) { return invalid(); }
        QByteArray container, opf;
        stage = QStringLiteral("контейнер EPUB");
        if (!read(archive, "META-INF/container.xml", &container, 65536)) { return invalid(); }
        QXmlStreamReader c(container);
        QString opfPath;
        while (!c.atEnd()) {
            c.readNext(); if (!safeToken(c)) { return invalid(); }
            if (c.isStartElement() && c.name() == QStringLiteral("rootfile")) {
                if (!opfPath.isEmpty()) { return invalid(); }
                opfPath = safePath(c.attributes().value("full-path").toString());
            }
        }
        if (c.hasError() || opfPath != "EPUB/content.opf" || !read(archive, opfPath.toUtf8(), &opf, 1024 * 1024)) {
            return invalid();
        }
        QXmlStreamReader reader(opf);
        stage = QStringLiteral("описание EPUB");
        QByteArray newOpf;
        QXmlStreamWriter writer(&newOpf);
        QMap<QString, QString> chapters;
        QSet<QString> spine, ids, mathChapters;
        bool manifest = false, package = false;
        while (!reader.atEnd()) {
            reader.readNext(); if (!safeToken(reader)) { return invalid(); }
            if (reader.isStartElement() && reader.namespaceUri() == Opf) {
                if (reader.name() == QStringLiteral("package")) {
                    if (package || reader.attributes().value("version") != QStringLiteral("3.0")) { return invalid(); }
                    package = true;
                } else if (reader.name() == QStringLiteral("item")) {
                    const auto id = reader.attributes().value("id").toString();
                    if (id.isEmpty() || ids.contains(id) || id.startsWith("mdgui-math-")) { return invalid(); }
                    ids.insert(id);
                    if (reader.attributes().value("media-type") == QStringLiteral("application/xhtml+xml")) {
                        const auto chapter = safePath("EPUB/" + reader.attributes().value("href").toString());
                        if (chapter.isEmpty() || chapters.contains(id)) { return invalid(); }
                        chapters[id] = chapter;
                        if (reader.attributes().value("properties").toString().split(' ').contains("mathml")) {
                            mathChapters.insert(id);
                        }
                    }
                } else if (reader.name() == QStringLiteral("itemref")) { spine.insert(reader.attributes().value("idref").toString()); }
            }
            if (reader.isEndElement() && reader.namespaceUri() == Opf && reader.name() == QStringLiteral("manifest")) {
                if (manifest) { return invalid(); } manifest = true;
                const QList<QPair<QString, QString>> assets = {{"styles/mdgui-math.css", "text/css"},
                    {"fonts/mdgui-math.ttf", "font/ttf"}, {"fonts/mdgui-math-LICENSE.txt", "text/plain"}};
                for (int i = 0; i < assets.size(); ++i) {
                    writer.writeStartElement("item"); writer.writeAttribute("id", "mdgui-math-" + QString::number(i));
                    writer.writeAttribute("href", assets[i].first); writer.writeAttribute("media-type", assets[i].second);
                    writer.writeEndElement();
                }
            }
            writer.writeCurrentToken(reader);
        }
        if (reader.hasError() || writer.hasError() || !package || !manifest || chapters.isEmpty()
            || spine.isEmpty()) { return invalid(); }
        for (const auto& id : spine) { if (!chapters.contains(id)) { return invalid(); } }
        QMap<QByteArray, QByteArray> replacements{{cssPath, css(true)}, {fontPath, font()}, {licensePath, license()},
                                                {opfPath.toUtf8(), newOpf}};
        qint64 total = 0;
        for (auto it = chapters.cbegin(); it != chapters.cend(); ++it) {
            stage = QStringLiteral("EPUB %1").arg(it.value());
            QByteArray bytes;
            QMap<QString, int> chapterCounts;
            if (!read(archive, it.value().toUtf8(), &bytes, 16 * 1024 * 1024)
                || !markup(&bytes, it.value(), archive, formulas, &chapterCounts,
                           &modes, cancelled, &stage)) { return invalid(); }
            for (auto count = chapterCounts.cbegin(); count != chapterCounts.cend(); ++count) {
                if (modes.value(count.key()) && !mathChapters.contains(it.key())) { return invalid(); }
                if (spine.contains(it.key())) { counts[count.key()] += count.value(); }
            }
            const auto href = QDir("/" + QFileInfo(it.value()).path()).relativeFilePath("/" + QString::fromLatin1(cssPath));
            stage += QStringLiteral(": стили");
            bytes = addLink(bytes, href, &stage);
            total += bytes.size();
            if (bytes.isEmpty() || total > maximum || cancelled()) { return invalid(); }
            replacements[it.value().toUtf8()] = bytes;
        }
        stage = QStringLiteral("количество формул EPUB");
        for (const auto& f : formulas) { if (counts.value(f.name) != 1) { return invalid(); } }
        stage = QStringLiteral("запись EPUB");
        for (auto it = replacements.cbegin(); it != replacements.cend(); ++it) {
            if (it.value().isEmpty() || cancelled()) { return invalid(); }
            auto* data = zip_source_buffer(archive, it.value().constData(), static_cast<quint64>(it.value().size()), 0);
            if (!data) { return invalid(); }
            if (zip_file_add(archive, it.key().constData(), data, ZIP_FL_OVERWRITE) < 0) {
                zip_source_free(data); return invalid();
            }
        }
        if (zip_register_cancel_callback_with_state(archive, cancelZip, nullptr,
            const_cast<std::function<bool()>*>(&cancelled)) != 0 || cancelled() || zip_close(archive) != 0) { return invalid(); }
        archive = nullptr;
    }
    if (warnings) for (qsizetype i = 0; i < formulas.size(); ++i) {
        if (!modes.value(formulas[i].name)) warnings->append(QStringLiteral("Формула %1: MathML недоступен; сохранён PNG.").arg(i + 1));
    }
    return {};
}

MathmlWorker::MathmlWorker(QString path, bool epub, QList<MathmlFormula> formulas)
    : m_path(std::move(path)), m_epub(epub), m_formulas(std::move(formulas)) {}
void MathmlWorker::run()
{
    error = MathmlExport::finish(m_path, m_epub, m_formulas, &warnings, [this] { return isInterruptionRequested(); });
}
