#include "odt_styles.h"

#include <QDomDocument>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#include <QSet>
#include <QXmlStreamReader>
#include <zip.h>

namespace {
const QString Style = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:style:1.0");
const QString Text = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:text:1.0");
const QString Draw = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:drawing:1.0");
const QString Fo = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0");
const QString Office = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:office:1.0");
const QString Svg = QStringLiteral("urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0");
constexpr qsizetype maximumStyles = 1024 * 1024;
constexpr qsizetype maximumContent = 16 * 1024 * 1024;

bool readEntry(zip_t* archive, const char* name, qsizetype limit, QByteArray* bytes)
{
    zip_stat_t info;
    if (zip_stat(archive, name, 0, &info) != 0 || info.size > static_cast<zip_uint64_t>(limit)
        || info.encryption_method != ZIP_EM_NONE) {
        return false;
    }
    zip_file_t* file = zip_fopen(archive, name, 0);
    if (!file) {
        return false;
    }
    const auto close = qScopeGuard([file] { zip_fclose(file); });
    bytes->resize(static_cast<qsizetype>(info.size));
    qsizetype offset = 0;
    while (offset < bytes->size()) {
        const auto read = zip_fread(file, bytes->data() + offset,
                                   static_cast<zip_uint64_t>(bytes->size() - offset));
        if (read <= 0) {
            return false;
        }
        offset += static_cast<qsizetype>(read);
    }
    char extra;
    return zip_fread(file, &extra, 1) == 0; // Also checks the entry's CRC at EOF.
}

bool validateXml(const QByteArray& bytes, int figures,
                 const std::function<bool()>& cancelled, int* bodyParagraphs = nullptr,
                 int* textSpans = nullptr, int* inlineCaptions = nullptr)
{
    QXmlStreamReader xml(bytes);
    int depth = 0;
    int tokens = 0;
    int images = 0;
    int captions = 0;
    int inlineCount = 0;
    int paragraphCaptions = 0;
    int paragraphBreaks = 0;
    bool imageParagraph = false;
    bool captionParagraph = false;
    int paragraphDepth = 0;
    int paragraphFrames = 0;
    bool bodyText = false;
    int ordinary = 0;
    int fonts = 0;
    while (!xml.atEnd()) {
        xml.readNext();
        if (++tokens > 400000 || (tokens % 1024 == 0 && cancelled())
            || xml.isDTD() || xml.isEntityReference()) {
            return false;
        }
        if (xml.isStartElement()) {
            if (++depth > 128) {
                return false;
            }
            if (depth == 1 && (xml.namespaceUri() != Office
                || xml.name() != (figures < 0 ? QStringLiteral("document-styles")
                                              : QStringLiteral("document-content")))) {
                return false;
            }
            if (depth == 3) {
                bodyText = xml.namespaceUri() == Office && xml.name() == QStringLiteral("text");
            }
            if (xml.namespaceUri() == Text && xml.name() == QStringLiteral("p")) {
                const auto style = xml.attributes().value(Text, QStringLiteral("style-name"));
                if (style == QStringLiteral("MDGUIBodyParagraph")) {
                    if (depth != 4 || !bodyText) { return false; }
                    ++ordinary;
                }
                imageParagraph = style == QStringLiteral("MDGUIDiagramImage");
                captionParagraph = style == QStringLiteral("MDGUIDiagramCaption");
                paragraphDepth = depth;
                paragraphFrames = 0;
                paragraphCaptions = 0;
                paragraphBreaks = 0;
                captions += style == QStringLiteral("MDGUIDiagramCaption") ? 1 : 0;
            }
            if (imageParagraph && xml.namespaceUri() == Text
                && xml.name() == QStringLiteral("line-break") && depth == paragraphDepth + 1) {
                ++paragraphBreaks;
            }
            if (xml.namespaceUri() == Text && xml.name() == QStringLiteral("span")
                && xml.attributes().value(Text, QStringLiteral("style-name"))
                    == QStringLiteral("MDGUIDiagramCaptionText")) {
                if (!imageParagraph || depth != paragraphDepth + 1 || paragraphFrames != 1
                    || paragraphBreaks != 1
                    || ++paragraphCaptions != 1) { return false; }
                ++captions;
                ++inlineCount;
            }
            if (xml.namespaceUri() == Text && xml.name() == QStringLiteral("span")
                && xml.attributes().value(Text, QStringLiteral("style-name")) == QStringLiteral("MDGUIBodyText")) {
                if (!bodyText || depth != 5 || paragraphDepth != 4
                    || imageParagraph || captionParagraph) { return false; }
                ++fonts;
            }
            if (imageParagraph && xml.namespaceUri() == Draw
                && xml.name() == QStringLiteral("frame")) {
                ++images;
                ++paragraphFrames;
            }
        } else if (xml.isEndElement()) {
            if (depth == paragraphDepth) {
                if (imageParagraph && paragraphFrames != 1) {
                    return false;
                }
                imageParagraph = false;
            }
            --depth;
        }
    }
    if (bodyParagraphs) { *bodyParagraphs = ordinary; }
    if (textSpans) { *textSpans = fonts; }
    if (inlineCaptions) { *inlineCaptions = inlineCount; }
    return !xml.hasError() && (figures < 0 || (images == figures && captions == figures));
}

QDomElement properties(QDomDocument& document, QDomElement style, const QString& name)
{
    for (auto node = style.firstChild(); !node.isNull(); node = node.nextSibling()) {
        const auto element = node.toElement();
        if (element.namespaceURI() == Style && element.localName() == name) {
            return element;
        }
    }
    auto element = document.createElementNS(Style, QStringLiteral("style:") + name);
    style.appendChild(element);
    return element;
}

int cancelZip(zip_t*, void* state)
{
    return (*static_cast<const std::function<bool()>*>(state))() ? 1 : 0;
}
} // namespace

QString OdtStyles::apply(const QString& path, const PageOptions& page, int figures,
                        const std::function<bool()>& cancelled, const ParagraphOptions& paragraph,
                        const OdtTextOptions& text, int expectedTextSpans)
{
    QString error;
    if (!page.isValid(&error) || !paragraph.isValid(&error) || !text.isValid(&error)) {
        return error;
    }
    if (paragraph.enabled && paragraph.firstLineMm >= page.contentSizeMm().width()) {
        return QStringLiteral("ODT: отступ первой строки должен быть меньше ширины области текста.");
    }
    const auto unsupported = [] {
        return QStringLiteral("ODT: неподдерживаемый или повреждённый ZIP/XML-профиль; результат не опубликован.");
    };
    if (figures < 0 || figures > 544 || cancelled()) {
        return QStringLiteral("ODT: оформление отменено или превышен лимит рисунков.");
    }
    const QFileInfo info(path);
    if (!info.isFile() || info.isSymLink() || info.size() > 128 * 1024 * 1024) {
        return unsupported();
    }
    int zipError = 0;
#ifdef Q_OS_WIN
    const QByteArray archivePath = path.toUtf8(); // libzip's Windows API expects UTF-8.
#else
    const QByteArray archivePath = QFile::encodeName(path);
#endif
    zip_t* archive = zip_open(archivePath.constData(), ZIP_CHECKCONS, &zipError);
    if (!archive) {
        return unsupported();
    }
    const auto discard = qScopeGuard([&] { if (archive) { zip_discard(archive); } });
    const auto entries = zip_get_num_entries(archive, 0);
    if (entries < 3 || entries > 2048) {
        return unsupported();
    }
    QSet<QByteArray> names;
    for (zip_int64_t index = 0; index < entries; ++index) {
        const char* name = zip_get_name(archive, static_cast<zip_uint64_t>(index), 0);
        if (!name || names.contains(QByteArray(name)) || cancelled()) {
            return unsupported();
        }
        names.insert(QByteArray(name));
    }
    QByteArray mime, styles, content;
    int bodyParagraphs = 0, fontSpans = 0, inlineCaptions = 0;
    if (!readEntry(archive, "mimetype", 128, &mime)
        || mime != QByteArrayLiteral("application/vnd.oasis.opendocument.text")
        || !readEntry(archive, "styles.xml", maximumStyles, &styles)
        || !readEntry(archive, "content.xml", maximumContent, &content)
        || !validateXml(styles, -1, cancelled)
        || !validateXml(content, figures, cancelled, &bodyParagraphs, &fontSpans, &inlineCaptions)
        || (inlineCaptions != 0 && inlineCaptions != figures)
        || (!paragraph.enabled && bodyParagraphs != 0)
        || (!text.enabled && fontSpans != 0)
        || (text.enabled && expectedTextSpans >= 0 && fontSpans != expectedTextSpans)
        || expectedTextSpans < -1 || expectedTextSpans > 100000) {
        return unsupported();
    }
    QDomDocument document;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    const bool parsed = static_cast<bool>(document.setContent(styles,
        QDomDocument::ParseOption::UseNamespaceProcessing));
#else
    const bool parsed = document.setContent(styles, true);
#endif
    if (!parsed) {
        return unsupported();
    }
    if (document.documentElement().namespaceURI() != Office
        || document.documentElement().localName() != QStringLiteral("document-styles")) {
        return unsupported();
    }
    const auto layouts = document.elementsByTagNameNS(Style, QStringLiteral("page-layout-properties"));
    if (layouts.size() != 1) {
        return unsupported(); // Only the known single-page-style Pandoc profile.
    }
    auto layout = layouts.at(0).toElement();
    const auto mm = [](double value) { return QString::number(value, 'f', 3) + QStringLiteral("mm"); };
    layout.setAttributeNS(Fo, QStringLiteral("fo:page-width"), mm(page.sizeMm().width()));
    layout.setAttributeNS(Fo, QStringLiteral("fo:page-height"), mm(page.sizeMm().height()));
    layout.setAttributeNS(Fo, QStringLiteral("fo:margin-left"), mm(page.leftMm));
    layout.setAttributeNS(Fo, QStringLiteral("fo:margin-right"), mm(page.rightMm));
    layout.setAttributeNS(Fo, QStringLiteral("fo:margin-top"), mm(page.topMm));
    layout.setAttributeNS(Fo, QStringLiteral("fo:margin-bottom"), mm(page.bottomMm));
    layout.setAttributeNS(Style, QStringLiteral("style:print-orientation"),
                          page.landscape ? QStringLiteral("landscape") : QStringLiteral("portrait"));
    if (figures > 0) {
        const auto containers = document.elementsByTagNameNS(Office, QStringLiteral("styles"));
        if (containers.size() != 1) {
            return unsupported();
        }
        // Pandoc 3.11 references custom styles but does not create their
        // definitions in the default ODT. Add only our two reserved styles.
        for (const QString& name : {QStringLiteral("MDGUIDiagramImage"),
                                    QStringLiteral("MDGUIDiagramCaption")}) {
            bool found = false;
            const auto existing = document.elementsByTagNameNS(Style, QStringLiteral("style"));
            for (int index = 0; index < existing.size(); ++index) {
                found |= existing.at(index).toElement().attributeNS(Style, QStringLiteral("name")) == name;
            }
            if (!found) {
                auto element = document.createElementNS(Style, QStringLiteral("style:style"));
                element.setAttributeNS(Style, QStringLiteral("style:name"), name);
                element.setAttributeNS(Style, QStringLiteral("style:family"), QStringLiteral("paragraph"));
                element.setAttributeNS(Style, QStringLiteral("style:parent-style-name"), QStringLiteral("Standard"));
                containers.at(0).appendChild(element);
            }
        }
        // The caption remains an ordinary escaped AST span inside the figure
        // paragraph; the postprocessor still only rewrites styles.xml.
        if (inlineCaptions > 0) {
            const auto existing = document.elementsByTagNameNS(Style, QStringLiteral("style"));
            QDomElement captionText;
            for (int index = 0; index < existing.size(); ++index) {
                auto element = existing.at(index).toElement();
                if (element.attributeNS(Style, QStringLiteral("name"))
                    != QStringLiteral("MDGUIDiagramCaptionText")) { continue; }
                if (!captionText.isNull() || element.parentNode() != containers.at(0)
                    || element.attributeNS(Style, QStringLiteral("family")) != QStringLiteral("text")) {
                    return unsupported();
                }
                captionText = element;
            }
            if (captionText.isNull()) {
                captionText = document.createElementNS(Style, QStringLiteral("style:style"));
                captionText.setAttributeNS(Style, QStringLiteral("style:name"), QStringLiteral("MDGUIDiagramCaptionText"));
                captionText.setAttributeNS(Style, QStringLiteral("style:family"), QStringLiteral("text"));
                containers.at(0).appendChild(captionText);
            }
            properties(document, captionText, QStringLiteral("text-properties"))
                .setAttributeNS(Fo, QStringLiteral("fo:font-size"), QStringLiteral("8pt"));
        }
    }
    int imageStyles = 0, captionStyles = 0;
    const auto namedStyles = document.elementsByTagNameNS(Style, QStringLiteral("style"));
    for (int index = 0; index < namedStyles.size(); ++index) {
        auto style = namedStyles.at(index).toElement();
        const QString name = style.attributeNS(Style, QStringLiteral("name"));
        const bool image = name == QStringLiteral("MDGUIDiagramImage");
        const bool caption = name == QStringLiteral("MDGUIDiagramCaption");
        if (!image && !caption) {
            continue;
        }
        if (style.attributeNS(Style, QStringLiteral("family")) != QStringLiteral("paragraph")) {
            return unsupported();
        }
        imageStyles += image ? 1 : 0;
        captionStyles += caption ? 1 : 0;
        auto diagramParagraph = properties(document, style, QStringLiteral("paragraph-properties"));
        diagramParagraph.setAttributeNS(Fo, QStringLiteral("fo:keep-together"), QStringLiteral("always"));
        diagramParagraph.setAttributeNS(Fo, QStringLiteral("fo:keep-with-next"),
            image && inlineCaptions == 0 ? QStringLiteral("always") : QStringLiteral("auto"));
        diagramParagraph.setAttributeNS(Fo, QStringLiteral("fo:text-align"), QStringLiteral("center"));
        diagramParagraph.setAttributeNS(Fo, QStringLiteral("fo:margin-top"), image ? "0mm" : "1mm");
        diagramParagraph.setAttributeNS(Fo, QStringLiteral("fo:margin-bottom"),
            image && inlineCaptions == 0 ? "0mm" : "2mm");
        diagramParagraph.setAttributeNS(Fo, QStringLiteral("fo:line-height"), QStringLiteral("100%"));
        auto diagramText = properties(document, style, QStringLiteral("text-properties"));
        diagramText.setAttributeNS(Fo, QStringLiteral("fo:font-size"), QStringLiteral("8pt"));
    }
    if (figures > 0 && (imageStyles != 1 || captionStyles != 1)) {
        return unsupported();
    }
    if (paragraph.enabled) {
        const auto containers = document.elementsByTagNameNS(Office, QStringLiteral("styles"));
        if (containers.size() != 1) { return unsupported(); }
        QDomElement bodyStyle;
        const auto existing = document.elementsByTagNameNS(Style, QStringLiteral("style"));
        for (int index = 0; index < existing.size(); ++index) {
            auto element = existing.at(index).toElement();
            if (element.attributeNS(Style, QStringLiteral("name")) == QStringLiteral("MDGUIBodyParagraph")) {
                if (!bodyStyle.isNull() || element.parentNode() != containers.at(0)
                    || element.attributeNS(Style, QStringLiteral("family")) != QStringLiteral("paragraph")) {
                    return unsupported();
                }
                bodyStyle = element;
            }
        }
        if (bodyStyle.isNull()) {
            bodyStyle = document.createElementNS(Style, QStringLiteral("style:style"));
            bodyStyle.setAttributeNS(Style, QStringLiteral("style:name"), QStringLiteral("MDGUIBodyParagraph"));
            bodyStyle.setAttributeNS(Style, QStringLiteral("style:family"), QStringLiteral("paragraph"));
            containers.at(0).appendChild(bodyStyle);
        }
        bodyStyle.setAttributeNS(Style, QStringLiteral("style:parent-style-name"), QStringLiteral("Standard"));
        auto propertiesElement = properties(document, bodyStyle, QStringLiteral("paragraph-properties"));
        const QStringList alignments = {QStringLiteral("left"), QStringLiteral("justify"),
                                       QStringLiteral("center"), QStringLiteral("right")};
        propertiesElement.setAttributeNS(Fo, QStringLiteral("fo:text-align"),
            alignments.at(static_cast<int>(paragraph.alignment)));
        propertiesElement.setAttributeNS(Fo, QStringLiteral("fo:text-indent"), mm(paragraph.firstLineMm));
        propertiesElement.setAttributeNS(Style, QStringLiteral("style:auto-text-indent"), QStringLiteral("false"));
        propertiesElement.setAttributeNS(Fo, QStringLiteral("fo:margin-top"),
            QString::number(paragraph.beforePt, 'f', 3) + QStringLiteral("pt"));
        propertiesElement.setAttributeNS(Fo, QStringLiteral("fo:margin-bottom"),
            QString::number(paragraph.afterPt, 'f', 3) + QStringLiteral("pt"));
        propertiesElement.setAttributeNS(Fo, QStringLiteral("fo:line-height"),
            QString::number(paragraph.lineSpacing * 100, 'f', 3) + QStringLiteral("%"));
        propertiesElement.setAttributeNS(Fo, QStringLiteral("fo:keep-together"), QStringLiteral("auto"));
        propertiesElement.setAttributeNS(Fo, QStringLiteral("fo:keep-with-next"), QStringLiteral("auto"));
    }
    if (text.enabled) {
        const auto containers = document.elementsByTagNameNS(Office, QStringLiteral("styles"));
        const auto declarations = document.elementsByTagNameNS(Office, QStringLiteral("font-face-decls"));
        if (containers.size() != 1 || declarations.size() != 1
            || declarations.at(0).parentNode() != document.documentElement()) { return unsupported(); }
        QDomElement textStyle, face;
        const auto stylesList = document.elementsByTagNameNS(Style, QStringLiteral("style"));
        for (int index = 0; index < stylesList.size(); ++index) {
            auto element = stylesList.at(index).toElement();
            if (element.attributeNS(Style, QStringLiteral("name")) != QStringLiteral("MDGUIBodyText")) { continue; }
            if (!textStyle.isNull() || element.parentNode() != containers.at(0)
                || element.attributeNS(Style, QStringLiteral("family")) != QStringLiteral("text")) { return unsupported(); }
            int propertiesCount = 0;
            for (auto child = element.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
                if (child.namespaceURI() != Style || child.localName() != QStringLiteral("text-properties")
                    || ++propertiesCount > 1) { return unsupported(); }
            }
            textStyle = element;
        }
        const auto faces = document.elementsByTagNameNS(Style, QStringLiteral("font-face"));
        for (int index = 0; index < faces.size(); ++index) {
            auto element = faces.at(index).toElement();
            if (element.attributeNS(Style, QStringLiteral("name")) != QStringLiteral("MDGUIBodyFont")) { continue; }
            if (!face.isNull() || element.parentNode() != declarations.at(0)) { return unsupported(); }
            face = element;
        }
        if (face.isNull()) {
            face = document.createElementNS(Style, QStringLiteral("style:font-face"));
            face.setAttributeNS(Style, QStringLiteral("style:name"), QStringLiteral("MDGUIBodyFont"));
            declarations.at(0).appendChild(face);
        }
        face.setAttributeNS(Svg, QStringLiteral("svg:font-family"), QLatin1Char('\'') + text.family + QLatin1Char('\''));
        if (textStyle.isNull()) {
            textStyle = document.createElementNS(Style, QStringLiteral("style:style"));
            textStyle.setAttributeNS(Style, QStringLiteral("style:name"), QStringLiteral("MDGUIBodyText"));
            textStyle.setAttributeNS(Style, QStringLiteral("style:family"), QStringLiteral("text"));
            containers.at(0).appendChild(textStyle);
        }
        auto font = properties(document, textStyle, QStringLiteral("text-properties"));
        font.setAttributeNS(Style, QStringLiteral("style:font-name"), QStringLiteral("MDGUIBodyFont"));
        font.setAttributeNS(Style, QStringLiteral("style:font-name-asian"), QStringLiteral("MDGUIBodyFont"));
        font.setAttributeNS(Style, QStringLiteral("style:font-name-complex"), QStringLiteral("MDGUIBodyFont"));
        const QString size = QString::number(text.sizePt, 'f', 3) + QStringLiteral("pt");
        font.setAttributeNS(Fo, QStringLiteral("fo:font-size"), size);
        font.setAttributeNS(Style, QStringLiteral("style:font-size-asian"), size);
        font.setAttributeNS(Style, QStringLiteral("style:font-size-complex"), size);
    }
    const QByteArray replacement = document.toByteArray(-1);
    if (replacement.size() > maximumStyles || !validateXml(replacement, -1, cancelled) || cancelled()) {
        return unsupported();
    }
    zip_source_t* source = zip_source_buffer(archive, replacement.constData(),
                                            static_cast<zip_uint64_t>(replacement.size()), 0);
    const auto styleIndex = zip_name_locate(archive, "styles.xml", 0);
    if (!source) {
        return unsupported();
    }
    if (zip_file_replace(archive, static_cast<zip_uint64_t>(styleIndex), source, 0) != 0) {
        zip_source_free(source);
        return unsupported();
    }
    if (zip_register_cancel_callback_with_state(archive, cancelZip, nullptr,
                                                const_cast<std::function<bool()>*>(&cancelled)) != 0
        || cancelled() || zip_close(archive) != 0) {
        return QStringLiteral("ODT: не удалось сохранить стили или оформление отменено.");
    }
    archive = nullptr; // zip_close consumed the archive; buffers stayed alive until now.
    return {};
}

OdtStyleWorker::OdtStyleWorker(QString path, PageOptions page, int figures, ParagraphOptions paragraph,
                               OdtTextOptions text, int expectedTextSpans,
                               QList<OdtMathFormula> math, QByteArray sourceSha256)
    : m_path(std::move(path)), m_page(page), m_paragraph(paragraph), m_text(std::move(text)),
      m_expectedTextSpans(expectedTextSpans), m_figures(figures), m_math(std::move(math)),
      m_sourceSha256(std::move(sourceSha256))
{
}

void OdtStyleWorker::run()
{
    error = OdtStyles::apply(m_path, m_page, m_figures, [this] { return isInterruptionRequested(); },
                             m_paragraph, m_text, m_expectedTextSpans);
    if (error.isEmpty() && !m_math.isEmpty()) {
        error = OdtMath::apply(m_path, m_math, m_sourceSha256, &warnings,
                               [this] { return isInterruptionRequested(); });
    }
}
