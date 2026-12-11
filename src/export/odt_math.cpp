#include "odt_math.h"

#include <QCryptographicHash>
#include <QDomDocument>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QXmlStreamReader>
#include <zip.h>
#include <utility>

namespace {
const QString Office = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:office:1.0");
const QString Text = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:text:1.0");
const QString Draw = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:drawing:1.0");
const QString Style = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:style:1.0");
const QString Fo = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0");
const QString Config = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:config:1.0");
const QString Meta = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:meta:1.0");
const QString Svg = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0");
const QString Manifest = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:manifest:1.0");
const QString Xlink = QStringLiteral("http://www.w3.org/1999/xlink");
const QString Math = QStringLiteral("http://www.w3.org/1998/Math/MathML");

bool read(zip_t* archive, const QByteArray& name, qsizetype limit, QByteArray* bytes)
{
    zip_stat_t info;
    if (zip_stat(archive, name.constData(), 0, &info) != 0
        || info.size > static_cast<zip_uint64_t>(limit) || info.encryption_method != ZIP_EM_NONE) {
        return false;
    }
    zip_file_t* file = zip_fopen(archive, name.constData(), 0);
    if (!file) { return false; }
    const auto close = qScopeGuard([&] { zip_fclose(file); });
    bytes->resize(static_cast<qsizetype>(info.size));
    qsizetype offset = 0;
    while (offset < bytes->size()) {
        const auto count = zip_fread(file, bytes->data() + offset,
                                    static_cast<zip_uint64_t>(bytes->size() - offset));
        if (count <= 0) { return false; }
        offset += static_cast<qsizetype>(count);
    }
    char extra;
    return zip_fread(file, &extra, 1) == 0;
}

bool xml(const QByteArray& bytes, QDomDocument* document, const QString& space,
         const QString& root, const std::function<bool()>& cancelled)
{
    QXmlStreamReader reader(bytes);
    QDomNode parent = *document;
    int depth = 0, tokens = 0;
    while (!reader.atEnd()) {
        reader.readNext();
        if (++tokens > 400000 || (tokens % 1024 == 0 && cancelled())
            || reader.isDTD() || reader.isEntityReference()) { return false; }
        if (reader.isStartElement()) {
            if (++depth > 128) { return false; }
            auto element = document->createElementNS(reader.namespaceUri().toString(),
                                                     reader.qualifiedName().toString());
            QSet<QString> generatedPrefixes{reader.prefix().toString()};
            for (const auto& attribute : reader.attributes()) {
                if (!attribute.namespaceUri().isEmpty()) { generatedPrefixes.insert(attribute.prefix().toString()); }
            }
            QSet<QString> declaredPrefixes;
            for (const auto& declaration : reader.namespaceDeclarations()) {
                const auto prefix = declaration.prefix().toString();
                if (declaredPrefixes.contains(prefix)) { return false; }
                declaredPrefixes.insert(prefix);
                // QDom emits declarations for element/attribute namespaces itself.
                // Copy only other bindings, including QName-valued config names.
                if (generatedPrefixes.contains(prefix)) { continue; }
                const auto name = declaration.prefix().isEmpty() ? QStringLiteral("xmlns")
                    : QStringLiteral("xmlns:") + declaration.prefix().toString();
                element.setAttribute(name, declaration.namespaceUri().toString());
            }
            for (const auto& attribute : reader.attributes()) {
                if (space == Math && (attribute.name() == QStringLiteral("href") || attribute.name() == QStringLiteral("src"))) {
                    return false;
                }
                element.setAttributeNS(attribute.namespaceUri().toString(),
                    attribute.qualifiedName().toString(), attribute.value().toString());
            }
            if (depth == 1) { document->appendChild(element); }
            else { parent.appendChild(element); }
            parent = element;
        } else if (reader.isEndElement()) {
            --depth; parent = parent.parentNode();
        } else if (reader.isCharacters() && !parent.isDocument()) {
            // DOM's default parser drops whitespace-only nodes, joining adjacent
            // formulas/words. Build from the stream so text is preserved on Qt 6.4+.
            parent.appendChild(document->createTextNode(reader.text().toString()));
        } else if (reader.isComment()) {
            auto comment = document->createComment(reader.text().toString());
            if (parent.isNull()) { document->appendChild(comment); }
            else { parent.appendChild(comment); }
        } else if (reader.isProcessingInstruction()) {
            return false;
        }
    }
    if (reader.hasError() || cancelled()) { return false; }
    return document->documentElement().namespaceURI() == space
        && document->documentElement().localName() == root;
}

QDomElement child(QDomNode parent, const QString& space, const QString& local)
{
    for (auto node = parent.firstChild(); !node.isNull(); node = node.nextSibling()) {
        const auto element = node.toElement();
        if (element.namespaceURI() == space && element.localName() == local) { return element; }
    }
    return {};
}

QDomElement append(QDomDocument& document, QDomNode parent, const QString& space,
                   const QString& qualified)
{
    auto element = document.createElementNS(space, qualified);
    parent.appendChild(element);
    return element;
}

bool configure(QDomDocument& settings, bool display)
{
    auto sets = settings.elementsByTagNameNS(Config, QStringLiteral("config-item-set"));
    QDomElement set;
    for (int i = 0; i < sets.size(); ++i) {
        if (sets.at(i).toElement().attributeNS(Config, QStringLiteral("name"))
            == QStringLiteral("ooo:configuration-settings")) {
            if (!set.isNull()) { return false; }
            set = sets.at(i).toElement();
        }
    }
    if (set.isNull()) { return false; }
    settings.documentElement().setAttribute(QStringLiteral("xmlns:ooo"),
                                          QStringLiteral("http://openoffice.org/2004/office"));
    const auto put = [&](const QString& name, const QString& type, const QString& value) {
        QDomElement item;
        for (auto node = set.firstChild(); !node.isNull(); node = node.nextSibling()) {
            auto candidate = node.toElement();
            if (candidate.namespaceURI() == Config && candidate.localName() == "config-item"
                && candidate.attributeNS(Config, "name") == name) {
                if (!item.isNull()) { return false; }
                item = candidate;
            }
        }
        if (item.isNull()) { item = append(settings, set, Config, "config:config-item"); }
        item.setAttributeNS(Config, "config:name", name);
        item.setAttributeNS(Config, "config:type", type);
        while (item.hasChildNodes()) { item.removeChild(item.firstChild()); }
        item.appendChild(settings.createTextNode(value));
        return true;
    };
    return put("BaseFontHeight", "short", "12")
        && put("IsTextMode", "boolean", display ? "false" : "true");
}

int cancelZip(zip_t*, void* state)
{
    return (*static_cast<const std::function<bool()>*>(state))() ? 1 : 0;
}
} // namespace

QString OdtMath::apply(const QString& path, const QList<OdtMathFormula>& formulas,
                       const QByteArray& sourceSha256, QStringList* warnings,
                       const std::function<bool()>& cancelled)
{
    const auto invalid = [] {
        return QStringLiteral("ODT: не подтверждены объекты формул, их идентификаторы или ресурсы; "
                              "результат не опубликован.");
    };
    if (formulas.isEmpty()) { return {}; }
    if (formulas.size() > 128 || !cancelled || cancelled()
        || !QRegularExpression("\\A[0-9a-f]{64}\\z").match(QString::fromLatin1(sourceSha256)).hasMatch()) {
        return invalid();
    }
    const QFileInfo info(path);
    if (!info.isFile() || info.isSymLink() || info.size() > 128 * 1024 * 1024) { return invalid(); }
#ifdef Q_OS_WIN
    const auto encoded = path.toUtf8();
#else
    const auto encoded = QFile::encodeName(path);
#endif
    int error = 0;
    zip_t* archive = zip_open(encoded.constData(), ZIP_CHECKCONS, &error);
    if (!archive) { return invalid(); }
    const auto discard = qScopeGuard([&] { if (archive) { zip_discard(archive); } });
    const auto entries = zip_get_num_entries(archive, 0);
    if (entries < 4 || entries > 2048) { return invalid(); }
    QSet<QByteArray> names;
    for (zip_int64_t i = 0; i < entries; ++i) {
        const auto* name = zip_get_name(archive, static_cast<zip_uint64_t>(i), 0);
        if (!name || names.contains(name) || cancelled()) { return invalid(); }
        names.insert(name);
    }
    QByteArray bytes;
    QDomDocument content, meta, manifest;
    if (!read(archive, "mimetype", 128, &bytes)
        || bytes != "application/vnd.oasis.opendocument.text"
        || !read(archive, "content.xml", 16 * 1024 * 1024, &bytes)
        || !xml(bytes, &content, Office, "document-content", cancelled)
        || !read(archive, "meta.xml", 4 * 1024 * 1024, &bytes)
        || !xml(bytes, &meta, Office, "document-meta", cancelled)
        || !read(archive, "META-INF/manifest.xml", 1024 * 1024, &bytes)
        || !xml(bytes, &manifest, Manifest, "manifest", cancelled)) { return invalid(); }

    QMap<QString, QString> media;
    const auto manifestEntries = manifest.elementsByTagNameNS(Manifest, "file-entry");
    for (int i = 0; i < manifestEntries.size(); ++i) {
        const auto element = manifestEntries.at(i).toElement();
        const auto name = element.attributeNS(Manifest, "full-path");
        const auto type = element.attributeNS(Manifest, "media-type");
        // Pandoc repeats formula directory declarations. Conflicting types fail closed.
        if (media.contains(name) && media[name] != type) { return invalid(); }
        media[name] = type;
    }
    auto automatic = child(content.documentElement(), Office, "automatic-styles");
    auto metadata = child(meta.documentElement(), Office, "meta");
    if (automatic.isNull() || metadata.isNull()) { return invalid(); }
    const auto existingStyles = content.elementsByTagNameNS(Style, "style");
    for (int i = 0; i < existingStyles.size(); ++i) {
        if (existingStyles.at(i).toElement().attributeNS(Style, "name").startsWith("MDGUIFormula")) {
            return invalid();
        }
    }
    auto displayStyle = append(content, automatic, Style, "style:style");
    displayStyle.setAttributeNS(Style, "style:name", "MDGUIFormulaDisplay");
    displayStyle.setAttributeNS(Style, "style:family", "paragraph");
    auto paragraph = append(content, displayStyle, Style, "style:paragraph-properties");
    paragraph.setAttributeNS(Fo, "fo:text-align", "center");
    paragraph.setAttributeNS(Fo, "fo:margin-top", "0.15cm");
    paragraph.setAttributeNS(Fo, "fo:margin-bottom", "0.15cm");
    paragraph.setAttributeNS(Fo, "fo:keep-together", "always");
    for (const auto& name : {QString("Object"), QString("Image")}) {
        auto style = append(content, automatic, Style, "style:style");
        style.setAttributeNS(Style, "style:name", "MDGUIFormula" + name);
        style.setAttributeNS(Style, "style:family", "graphic");
        style.setAttributeNS(Style, "style:parent-style-name", name == "Object" ? "Formula" : "Graphics");
        auto properties = append(content, style, Style, "style:graphic-properties");
        properties.setAttributeNS(Style, "style:vertical-pos", "middle");
        properties.setAttributeNS(Style, "style:vertical-rel", "text");
    }
    QMap<QString, QDomElement> starts;
    QMap<QString, int> ends;
    const auto closing = content.elementsByTagNameNS(Text, "bookmark-end");
    for (int i = 0; i < closing.size(); ++i) {
        ++ends[closing.at(i).toElement().attributeNS(Text, "name")];
    }
    const auto bookmarks = content.elementsByTagNameNS(Text, "bookmark-start");
    for (int i = 0; i < bookmarks.size(); ++i) {
        auto element = bookmarks.at(i).toElement();
        const auto name = element.attributeNS(Text, "name");
        if (starts.contains(name)) { return invalid(); }
        starts[name] = element;
    }
    QMap<QByteArray, QByteArray> replacements;
    qint64 replacementBytes = 0;
    const auto replaceXml = [&](QByteArray name, QByteArray data) {
        if (data.size() > 16 * 1024 * 1024 || data.size() > 32 * 1024 * 1024 - replacementBytes) {
            return false;
        }
        replacementBytes += data.size();
        replacements.insert(std::move(name), std::move(data));
        return true;
    };
    QSet<QByteArray> removable;
    QSet<QString> formulaPaths, markers, frameNames;
    QSet<QString> nativeNames;
    QStringList pendingWarnings;
    QJsonArray snapshot;
    for (qsizetype index = 0; index < formulas.size(); ++index) {
        if (cancelled()) { return invalid(); }
        const auto& item = formulas[index];
        if (!QRegularExpression("\\Amdgui-math-[0-9a-f-]+\\z").match(item.marker).hasMatch()
            || !QRegularExpression("\\Aformula-[0-9]{2,3}\\z").match(item.name).hasMatch()
            || markers.contains(item.marker) || frameNames.contains(item.name)
            || item.tex.isEmpty() || item.tex.size() > 4096 || item.pngSha256.size() != 32) { return invalid(); }
        markers.insert(item.marker); frameNames.insert(item.name);
        auto start = starts.value(item.marker);
        if (start.isNull() || ends.value(item.marker) != 1) { return invalid(); }
        QList<QDomNode> region;
        QDomElement end, fallback, native;
        for (auto node = start.nextSibling(); !node.isNull(); node = node.nextSibling()) {
            const auto element = node.toElement();
            if (element.namespaceURI() == Text && element.localName() == "bookmark-end") {
                if (element.attributeNS(Text, "name") != item.marker) { return invalid(); }
                end = element; break;
            }
            if (element.namespaceURI() == Text && element.localName() == "bookmark-start") { return invalid(); }
            region.append(node);
            if (element.namespaceURI() != Draw || element.localName() != "frame") { continue; }
            const bool image = !child(element, Draw, "image").isNull();
            const bool object = !child(element, Draw, "object").isNull();
            if (image == object || (image && !fallback.isNull()) || (object && !native.isNull())) {
                return invalid();
            }
            if (image) { fallback = element; } else { native = element; }
        }
        if (end.isNull() || fallback.isNull()) { return invalid(); }
        const auto png = child(fallback, Draw, "image").attributeNS(Xlink, "href");
        if (!QRegularExpression("\\APictures/[A-Za-z0-9_.-]+\\.png\\z").match(png).hasMatch()
            || media.value(png) != "image/png"
            || !read(archive, png.toUtf8(), 16 * 1024 * 1024, &bytes)
            || QCryptographicHash::hash(bytes, QCryptographicHash::Sha256) != item.pngSha256) {
            return invalid();
        }
        bool editable = false;
        if (item.widthLimited && !native.isNull()) { return invalid(); }
        if (!native.isNull()) {
            const auto href = child(native, Draw, "object").attributeNS(Xlink, "href");
            if (!QRegularExpression("\\AFormula-[0-9]+/\\z").match(href).hasMatch()
                || formulaPaths.contains(href) || media.value(href) != "application/vnd.oasis.opendocument.formula") {
                return invalid();
            }
            formulaPaths.insert(href);
            QDomDocument math, settings;
            if (!read(archive, (href + "content.xml").toUtf8(), 1024 * 1024, &bytes)
                || !xml(bytes, &math, Math, "math", cancelled)
                || !read(archive, (href + "settings.xml").toUtf8(), 64 * 1024, &bytes)
                || !xml(bytes, &settings, Office, "document-settings", cancelled)) { return invalid(); }
            const auto annotations = math.elementsByTagNameNS(Math, "annotation");
            int starMath = 0;
            for (int i = 0; i < annotations.size(); ++i) {
                const auto annotation = annotations.at(i).toElement();
                if (annotation.attribute("encoding") == "StarMath 5.0" && !annotation.text().trimmed().isEmpty()) {
                    ++starMath;
                }
            }
            auto semantics = child(math.documentElement(), Math, "semantics");
            editable = starMath == 1 && !semantics.isNull()
                && math.elementsByTagNameNS(Math, "merror").isEmpty();
            if (editable) {
                if (!configure(settings, item.display)) { return invalid(); }
                auto annotation = append(math, semantics, Math, "annotation");
                annotation.setAttribute("encoding", "application/x-tex");
                annotation.appendChild(math.createTextNode(item.tex));
                if (!replaceXml((href + "content.xml").toUtf8(), math.toByteArray(-1))
                    || !replaceXml((href + "settings.xml").toUtf8(), settings.toByteArray(-1))) { return invalid(); }
                removable.insert(png.toUtf8());
            } else {
                removable.insert(href.toUtf8());
                removable.insert((href + "content.xml").toUtf8());
                removable.insert((href + "settings.xml").toUtf8());
            }
        }
        if (!editable) {
            pendingWarnings.append(item.widthLimited
                ? QStringLiteral("Формула %1: сохранён уменьшенный PNG для надёжного размещения "
                                 "на странице.").arg(index + 1)
                : QStringLiteral("Формула %1: Pandoc не создал редактируемый объект; "
                                 "использован PNG.").arg(index + 1));
        }
        if (editable) { nativeNames.insert("mdgui-" + item.name); }
        auto chosen = editable ? native : fallback;
        chosen.setAttributeNS(Draw, "draw:name", "mdgui-" + item.name);
        chosen.setAttributeNS(Text, "text:anchor-type", "as-char");
        chosen.setAttributeNS(Draw, "draw:style-name", editable ? "MDGUIFormulaObject" : "MDGUIFormulaImage");
        auto description = append(content, chosen, Svg, "svg:desc");
        description.appendChild(content.createTextNode("Original export TeX: " + item.tex));
        auto parent = start.parentNode();
        for (const auto& node : region) { if (node != chosen) { parent.removeChild(node); } }
        parent.removeChild(start); parent.removeChild(end);
        if (item.display) {
            for (auto node = chosen.parentNode(); !node.isNull(); node = node.parentNode()) {
                auto element = node.toElement();
                if (element.namespaceURI() == Text && element.localName() == "p") {
                    element.setAttributeNS(Text, "text:style-name", "MDGUIFormulaDisplay"); break;
                }
            }
        }
        QJsonObject provenance{{"name", item.name}, {"tex", item.tex}, {"display", item.display},
                                {"mode", editable ? "starmath" : "png"}};
        if (item.widthLimited) { provenance.insert("reason", "page-width"); }
        snapshot.append(provenance);
    }
    // Delete only unreferenced fallback resources; ordinary images/diagrams are preserved.
    const auto images = content.elementsByTagNameNS(Draw, "image");
    for (int i = 0; i < images.size(); ++i) {
        removable.remove(images.at(i).toElement().attributeNS(Xlink, "href").toUtf8());
    }
    const auto objects = content.elementsByTagNameNS(Draw, "object");
    if (objects.size() != nativeNames.size()) { return invalid(); }
    for (int i = 0; i < objects.size(); ++i) {
        if (!nativeNames.remove(objects.at(i).parentNode().toElement().attributeNS(Draw, "name"))) {
            return invalid();
        }
    }
    const auto properties = meta.elementsByTagNameNS(Meta, "user-defined");
    for (int i = 0; i < properties.size(); ++i) {
        if (properties.at(i).toElement().attributeNS(Meta, "name") == "MDGUI.OriginalMath") { return invalid(); }
    }
    auto property = append(meta, metadata, Meta, "meta:user-defined");
    property.setAttributeNS(Meta, "meta:name", "MDGUI.OriginalMath");
    property.setAttributeNS(Meta, "meta:value-type", "string");
    const auto data = QJsonDocument(QJsonObject{{"kind", "original-export-source"},
        {"sourceSha256", QString::fromLatin1(sourceSha256)}, {"fontPt", 12}, {"formulas", snapshot}})
        .toJson(QJsonDocument::Compact);
    property.appendChild(meta.createTextNode(QString::fromUtf8(data)));
    QList<QDomNode> removedEntries;
    for (int i = 0; i < manifestEntries.size(); ++i) {
        auto entry = manifestEntries.at(i).toElement();
        if (removable.contains(entry.attributeNS(Manifest, "full-path").toUtf8())) { removedEntries.append(entry); }
    }
    for (auto entry : removedEntries) { entry.parentNode().removeChild(entry); }
    if (!replaceXml("content.xml", content.toByteArray(-1))
        || !replaceXml("meta.xml", meta.toByteArray(-1))
        || !replaceXml("META-INF/manifest.xml", manifest.toByteArray(-1))) { return invalid(); }
    qint64 total = 0;
    for (auto it = replacements.cbegin(); it != replacements.cend(); ++it) {
        total += it.value().size();
        if (total > 32 * 1024 * 1024 || it.value().size() > 16 * 1024 * 1024 || cancelled()) {
            return invalid();
        }
        QXmlStreamReader generated(it.value());
        while (!generated.atEnd()) {
            generated.readNext();
            if (generated.isDTD() || generated.isEntityReference() || cancelled()) { return invalid(); }
            if (generated.isStartElement()) {
                QSet<QString> prefixes;
                for (const auto& declaration : generated.namespaceDeclarations()) {
                    const auto prefix = declaration.prefix().toString();
                    if (prefixes.contains(prefix)) { return invalid(); }
                    prefixes.insert(prefix);
                }
            }
        }
        if (generated.hasError()) { return invalid(); }
        auto* source = zip_source_buffer(archive, it.value().constData(),
                                         static_cast<zip_uint64_t>(it.value().size()), 0);
        if (!source) { return invalid(); }
        const auto position = zip_name_locate(archive, it.key().constData(), 0);
        if (position < 0 || zip_file_replace(archive, static_cast<zip_uint64_t>(position), source, 0) != 0) {
            zip_source_free(source); return invalid();
        }
    }
    for (const auto& name : removable) {
        const auto position = zip_name_locate(archive, name.constData(), 0);
        if (position >= 0 && zip_delete(archive, static_cast<zip_uint64_t>(position)) != 0) { return invalid(); }
    }
    if (zip_register_cancel_callback_with_state(archive, cancelZip, nullptr,
        const_cast<std::function<bool()>*>(&cancelled)) != 0 || cancelled() || zip_close(archive) != 0) {
        return invalid();
    }
    archive = nullptr;
    if (warnings) { warnings->append(pendingWarnings); }
    return {};
}
