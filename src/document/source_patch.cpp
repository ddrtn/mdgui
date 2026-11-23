#include "source_patch.h"

std::optional<QByteArray> SourcePatch::apply(const QByteArray& bytes, const QString& source,
    const QList<SourceEdit>& edits, const QString& lineEnding, qint64 maximumBytes)
{
    const QByteArray bom = bytes.startsWith(QByteArray::fromHex("efbbbf"))
        ? QByteArray::fromHex("efbbbf") : QByteArray();
    QString raw = QString::fromUtf8(bytes.mid(bom.size()));
    if (bom + raw.toUtf8() != bytes
        || (lineEnding != "\n" && lineEnding != "\r\n" && lineEnding != "\r")) { return {}; }
    QList<int> offsets;
    QString normalized;
    for (int i = 0; i < raw.size(); ++i) {
        offsets.append(i);
        QChar c = raw[i];
        if (c == '\r') { if (i + 1 < raw.size() && raw[i + 1] == '\n') { ++i; } c = '\n'; }
        if (c == QChar::ParagraphSeparator) { c = '\n'; }
        normalized += c;
    }
    offsets.append(static_cast<int>(raw.size()));
    if (normalized != source) { return {}; }
    int previous = 0;
    for (const auto& edit : edits) {
        if (edit.start < previous || edit.length < 0 || edit.start > source.size()
            || edit.length > source.size() - edit.start) { return {}; }
        const int end = edit.start + edit.length;
        for (int at : {edit.start, end}) {
            if (at > 0 && at < source.size() && source[at].isLowSurrogate()
                && source[at - 1].isHighSurrogate()) { return {}; }
        }
        previous = end;
    }
    QList<QString> replacements;
    qint64 outputBytes = bytes.size();
    for (const auto& edit : edits) {
        QString replacement = edit.replacement;
        replacement.replace("\r\n", "\n"); replacement.replace('\r', '\n');
        replacement.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
        replacement.replace(QStringLiteral("\n"), lineEnding);
        outputBytes += replacement.toUtf8().size()
            - raw.mid(offsets[edit.start], offsets[edit.start + edit.length] - offsets[edit.start]).toUtf8().size();
        // Remaining edits can remove at most the original byte count. Reject
        // explosive replacements before allocating a large intermediate string.
        if (outputBytes > maximumBytes + bytes.size()) { return {}; }
        replacements.append(replacement);
    }
    if (outputBytes > maximumBytes) { return {}; }
    for (qsizetype i = edits.size(); i-- > 0;) {
        const auto& edit = edits[i];
        raw.replace(offsets[edit.start], offsets[edit.start + edit.length] - offsets[edit.start], replacements[i]);
    }
    return bom + raw.toUtf8();
}
