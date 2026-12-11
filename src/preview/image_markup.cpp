#include "image_markup.h"
#include "document/markdown_fences.h"

#include <QCryptographicHash>
#include <QHash>
#include <QSet>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextFragment>
#include <QTextImageFormat>
#include <algorithm>

namespace {
struct Caption {
    QString token;
    QString raw;
    QString original;
    QString replacement;
};

bool escaped(const QString& source, qsizetype position)
{
    qsizetype count = 0;
    while (position > 0 && source.at(--position) == QLatin1Char('\\')) { ++count; }
    return count % 2;
}

struct ImageLabel { qsizetype start; qsizetype end; };

QList<ImageLabel> imageLabels(const QString& source)
{
    const auto fences = MarkdownFences::parse(source);
    qsizetype fence = 0;
    struct Bracket { qsizetype position; bool image; };
    QList<Bracket> brackets;
    QList<ImageLabel> labels;
    for (qsizetype i = 0; i < source.size(); ++i) {
        while (fence < fences.size() && i >= fences[fence].end) { ++fence; }
        if (fence < fences.size() && i >= fences[fence].start) {
            brackets.clear();
            i = fences[fence].end - 1;
            continue;
        }
        if (source[i] != QLatin1Char('`') && source[i] != QLatin1Char('[')
            && source[i] != QLatin1Char(']')) { continue; }
        if (escaped(source, i)) { continue; }
        if (source[i] == QLatin1Char('`')) {
            qsizetype end = i + 1;
            while (end < source.size() && source[end] == QLatin1Char('`')) { ++end; }
            const auto run = source.mid(i, end - i);
            const auto limit = fence < fences.size() ? fences[fence].start : source.size();
            auto close = end;
            while ((close = source.indexOf(run, close)) >= 0 && close < limit) {
                const auto after = close + run.size();
                if (source[close - 1] != QLatin1Char('`')
                    && (after == source.size() || source[after] != QLatin1Char('`'))) {
                    end = after;
                    break;
                }
                close = after;
            }
            i = end - 1;
            continue;
        }
        if (source[i] == QLatin1Char('[')) {
            brackets.append({i, i > 0 && source[i - 1] == QLatin1Char('!') && !escaped(source, i - 1)});
        } else if (source[i] == QLatin1Char(']') && !brackets.isEmpty()) {
            const auto bracket = brackets.takeLast();
            if (bracket.image) { labels.append({bracket.position - 1, i}); }
        }
    }
    std::sort(labels.begin(), labels.end(), [](const auto& left, const auto& right) {
        return left.start < right.start;
    });
    return labels;
}

QString plainCaption(QString raw, QTextDocument::MarkdownFeatures features)
{
    raw.replace(QLatin1Char('\r'), QLatin1Char(' '));
    raw.replace(QLatin1Char('\n'), QLatin1Char(' '));
    QTextDocument caption;
    caption.setUndoRedoEnabled(false);
    caption.setLayoutEnabled(false);
    // Keep heading/list syntax inside the caption in an inline context.
    caption.setMarkdown(QStringLiteral("x ") + raw + QStringLiteral(" y"), features);
    QString text;
    for (auto block = caption.begin(); block.isValid(); block = block.next()) {
        if (!text.isEmpty()) { text += QLatin1Char(' '); }
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            const auto format = fragment.charFormat();
            text += format.isImageFormat()
                ? format.property(QTextFormat::ImageAltText).toString() : fragment.text();
        }
    }
    return text.startsWith("x ") && text.endsWith(" y") ? text.mid(2, text.size() - 4) : raw;
}

bool inlineCaption(const QString& raw, QTextDocument::MarkdownFeatures features)
{
    if (!raw.contains(QLatin1Char('\n')) && !raw.contains(QLatin1Char('\r'))) { return true; }
    // Do not turn a broken label spanning paragraphs/headings into a valid image
    // by hiding its block structure inside a single-line marker.
    QTextDocument probe;
    probe.setLayoutEnabled(false);
    probe.setMarkdown(QStringLiteral("![x ") + raw
        + QStringLiteral("](mdgui-caption-validation)"), features);
    for (auto block = probe.begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto format = it.fragment().charFormat();
            if (format.isImageFormat() && format.toImageFormat().name() == QStringLiteral("mdgui-caption-validation")) {
                return true;
            }
        }
    }
    return false;
}
} // namespace

bool ImageMarkup::setMarkdown(QTextDocument& document, const QString& source,
                               QTextDocument::MarkdownFeatures features,
                               const std::function<bool()>& cancelled)
{
    if (!source.contains(QStringLiteral("!["))) {
        document.setMarkdown(source, features);
        return !cancelled();
    }
    QString prefix = QStringLiteral("MDGUIIMAGE")
        + QString::fromLatin1(QCryptographicHash::hash(source.toUtf8(), QCryptographicHash::Sha256).toHex());
    while (source.contains(prefix)) { prefix += QLatin1Char('Q'); }
    QString normalized;
    QList<Caption> captions;
    qsizetype previous = 0;
    for (const auto& label : imageLabels(source)) {
        if (cancelled()) { return false; }
        if (label.start < previous) { continue; } // A nested image belongs to the outer caption.
        const QString raw = source.mid(label.start + 2, label.end - label.start - 2);
        if (!inlineCaption(raw, features)) { continue; }
        const QString token = prefix + QString::number(captions.size()) + QStringLiteral("END");
        auto end = label.end + 1;
        auto look = end;
        int newlines = 0;
        while (look < source.size() && source[look].isSpace()) {
            if (source[look] == QLatin1Char('\n') && ++newlines > 1) { break; }
            ++look;
        }
        QString replacement = QStringLiteral("![%1]").arg(token);
        if (look < source.size() && source[look] == QLatin1Char('[') && newlines <= 1) {
            if (source.mid(look, 2) == "[]") {
                end = look + 2;
                replacement += "[" + raw + "]"; // Preserve the identifier of a collapsed reference.
            }
        } else if (end >= source.size() || source[end] != QLatin1Char('(')) {
            replacement += "[" + raw + "]"; // Preserve a shortcut reference's identifier.
        }
        captions.append({token, raw, source.mid(label.start, end - label.start), replacement});
        normalized += source.mid(previous, label.start - previous) + replacement;
        previous = end;
    }
    normalized += source.mid(previous);
    document.setMarkdown(normalized, features);
    if (captions.isEmpty()) { return !cancelled(); }
    QSet<QString> imported;
    for (auto block = document.begin(); block.isValid(); block = block.next()) {
        if (cancelled()) { return false; }
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto format = it.fragment().charFormat();
            if (format.isImageFormat()) { imported.insert(format.property(QTextFormat::ImageAltText).toString()); }
        }
    }
    bool restored = false;
    for (const auto& caption : captions) {
        if (!imported.contains(caption.token)) {
            // Indented code, undefined references and incomplete syntax are interpreted by Qt.
            // Reparse their original source so neither markers nor altered formatting can escape.
            normalized.replace(caption.replacement, caption.original);
            restored = true;
        }
    }
    if (restored) { document.setMarkdown(normalized, features); }
    QHash<QString, QString> descriptions;
    for (const auto& caption : captions) {
        if (cancelled()) { return false; }
        if (imported.contains(caption.token)) { descriptions.insert(caption.token, plainCaption(caption.raw, features)); }
    }
    struct Image { int position; int length; QTextImageFormat format; };
    QList<Image> images;
    for (auto block = document.begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            if (!fragment.charFormat().isImageFormat()) { continue; }
            auto format = fragment.charFormat().toImageFormat();
            const auto description = descriptions.constFind(format.property(QTextFormat::ImageAltText).toString());
            if (description == descriptions.cend()) { continue; }
            format.setProperty(QTextFormat::ImageAltText, *description);
            if (format.toolTip().isEmpty()) { format.setToolTip(*description); }
            images.append({fragment.position(), fragment.length(), format});
        }
    }
    for (const auto& image : images) {
        if (cancelled()) { return false; }
        QTextCursor cursor(&document);
        cursor.setPosition(image.position);
        cursor.setPosition(image.position + image.length, QTextCursor::KeepAnchor);
        cursor.setCharFormat(image.format);
    }
    return !cancelled();
}
