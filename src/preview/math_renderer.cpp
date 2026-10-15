#include "math_renderer.h"
#include "document/markdown_math.h"

#include <QFont>
#include <QFontMetricsF>
#include <QHash>
#include <QLineF>
#include <QPainter>
#include <QStringList>
#include <QtMath>
#include <cmath>

namespace {
struct Mark {
    QString text;
    QFont font;
    QPointF position;
    QLineF line;
};
struct Box {
    qreal width = 0;
    qreal ascent = 0;
    qreal descent = 0;
    QList<Mark> marks;
    bool limits = false;
};
void append(Box& target, const Box& child, qreal x, qreal y = 0)
{
    for (auto mark : child.marks) {
        mark.position += QPointF(x, y);
        mark.line.translate(x, y);
        target.marks.append(std::move(mark));
    }
    target.ascent = qMax(target.ascent, child.ascent - y);
    target.descent = qMax(target.descent, child.descent + y);
}
Box glyph(const QString& text, qreal pixels, bool italic = false, bool bold = false)
{
    QFont font(QStringLiteral("serif"));
    font.setStyleHint(QFont::Serif);
    font.setPixelSize(qMax(5, qRound(pixels)));
    font.setItalic(italic);
    font.setBold(bold);
    const QFontMetricsF metrics(font);
    Box result;
    result.width = qMax(metrics.horizontalAdvance(text), metrics.boundingRect(text).right()) + 1;
    result.ascent = metrics.ascent();
    result.descent = metrics.descent();
    result.marks.append({text, font, {}, {}});
    return result;
}

class Parser {
public:
    Parser(const QString& source, bool display) : m_source(source), m_display(display) {}
    QString error;
    Box parse(qreal size, int style = 0, int depth = 0, bool group = false)
    {
        Box result;
        if (depth > 24) { error = QStringLiteral("слишком глубокая вложенность (24)"); return result; }
        while (m_position < m_source.size() && error.isEmpty()) {
            if (m_source.at(m_position) == QLatin1Char('}')) {
                if (!group) { error = QStringLiteral("лишняя закрывающая скобка }"); }
                else { ++m_position; }
                return result;
            }
            if (m_source.at(m_position).isSpace()) {
                ++m_position;
                if (style == 1) { result.width += size * 0.3; }
                continue;
            }
            Box base = atom(size, style, depth + 1);
            Box sub, super;
            bool hasSub = false, hasSuper = false;
            while (m_position < m_source.size() && error.isEmpty()) {
                const auto previous = m_position;
                skipSpaces();
                if (m_position == m_source.size()) { m_position = previous; break; }
                const QChar marker = m_source.at(m_position);
                if (marker != QLatin1Char('_') && marker != QLatin1Char('^')) {
                    m_position = previous;
                    break;
                }
                ++m_position;
                bool& present = marker == QLatin1Char('_') ? hasSub : hasSuper;
                if (present) { error = QStringLiteral("повторный индекс или степень"); break; }
                present = true;
                (marker == QLatin1Char('_') ? sub : super) = atom(size * 0.7, style, depth + 1);
            }
            if (hasSub || hasSuper) {
                Box combined;
                if (base.limits && m_display) {
                    combined.width = qMax(base.width, qMax(sub.width, super.width));
                    append(combined, base, (combined.width - base.width) / 2);
                    if (hasSuper) { append(combined, super, (combined.width - super.width) / 2,
                        -base.ascent - super.descent - size * 0.08); }
                    if (hasSub) { append(combined, sub, (combined.width - sub.width) / 2,
                        base.descent + sub.ascent + size * 0.08); }
                } else {
                    combined.width = base.width + qMax(sub.width, super.width);
                    append(combined, base, 0);
                    if (hasSuper) { append(combined, super, base.width,
                        -qMax(base.ascent * 0.6, super.descent + size * 0.3)); }
                    if (hasSub) { append(combined, sub, base.width,
                        qMax(size * 0.3, base.descent + sub.ascent * 0.45)); }
                }
                base = std::move(combined);
            }
            append(result, base, result.width);
            result.width += base.width;
            if (result.width > 16384 || result.marks.size() > 4096) {
                error = QStringLiteral("слишком большая формула");
            }
        }
        if (group && error.isEmpty()) { error = QStringLiteral("не закрыта скобка {"); }
        return result;
    }

private:
    void skipSpaces()
    {
        while (m_position < m_source.size() && m_source.at(m_position).isSpace()) { ++m_position; }
    }
    Box atom(qreal size, int style, int depth)
    {
        if (depth > 24) { error = QStringLiteral("слишком глубокая вложенность (24)"); return {}; }
        skipSpaces();
        if (m_position == m_source.size()) { error = QStringLiteral("не хватает аргумента"); return {}; }
        const QChar character = m_source.at(m_position++);
        if (character == QLatin1Char('{')) { return parse(size, style, depth, true); }
        if (character == QLatin1Char('}')) { error = QStringLiteral("не хватает аргумента"); return {}; }
        if (character != QLatin1Char('\\')) {
            if (QStringLiteral("$#%&_^~").contains(character) || !character.isPrint()) {
                error = QStringLiteral("неподдерживаемый знак: %1").arg(character); return {};
            }
            Box result = glyph(QString(character), size, style == 3 || (style == 0 && character.isLetter()),
                               style == 2);
            if (QStringLiteral("=+-<>×÷").contains(character)) {
                Box spaced;
                append(spaced, result, size * 0.17);
                spaced.width = result.width + size * 0.34;
                return spaced;
            }
            return result;
        }
        if (m_position == m_source.size()) { error = QStringLiteral("незавершённая команда"); return {}; }
        const qsizetype begin = m_position;
        while (m_position < m_source.size() && m_source.at(m_position).isLetter()) { ++m_position; }
        if (begin == m_position) {
            const QChar symbol = m_source.at(m_position++);
            if (QStringLiteral(",;:! ").contains(symbol)) {
                Box space; space.width = size * (symbol == QLatin1Char('!') ? 0 : 0.22); return space;
            }
            if (QStringLiteral("{}|_$%#").contains(symbol)) { return glyph(QString(symbol), size); }
            error = QStringLiteral("неподдерживаемая команда: \\%1").arg(symbol); return {};
        }
        const QString name = m_source.mid(begin, m_position - begin);
        if (name == QStringLiteral("frac") || name == QStringLiteral("dfrac") || name == QStringLiteral("tfrac")) {
            const auto numerator = atom(size * 0.85, style, depth + 1);
            const auto denominator = atom(size * 0.85, style, depth + 1);
            Box result;
            result.width = qMax(numerator.width, denominator.width) + size * 0.4;
            const qreal axis = -size * 0.25;
            append(result, numerator, (result.width - numerator.width) / 2,
                   axis - size * 0.15 - numerator.descent);
            append(result, denominator, (result.width - denominator.width) / 2,
                   axis + size * 0.15 + denominator.ascent);
            result.marks.append({{}, {}, {}, QLineF(1, axis, result.width - 1, axis)});
            return result;
        }
        if (name == QStringLiteral("sqrt")) {
            skipSpaces();
            if (m_position < m_source.size() && m_source.at(m_position) == QLatin1Char('[')) {
                error = QStringLiteral("корень с необязательным показателем пока не поддержан"); return {};
            }
            const auto body = atom(size, style, depth + 1);
            const auto radical = glyph(QStringLiteral("√"), qMax(size, body.ascent + body.descent));
            Box result;
            append(result, radical, 0);
            append(result, body, radical.width);
            result.width = radical.width + body.width + 2;
            const qreal top = -body.ascent - 1;
            result.ascent = qMax(result.ascent, -top + 1);
            result.marks.append({{}, {}, {}, QLineF(radical.width - 2, top, result.width, top)});
            return result;
        }
        if (name == QStringLiteral("mathrm") || name == QStringLiteral("text")
            || name == QStringLiteral("operatorname") || name == QStringLiteral("mathbf")
            || name == QStringLiteral("mathit")) {
            return atom(size, name == QStringLiteral("mathbf") ? 2
                : name == QStringLiteral("mathit") ? 3 : 1, depth + 1);
        }
        if (name == QStringLiteral("left") || name == QStringLiteral("right")) {
            return atom(size, style, depth + 1);
        }
        if (name == QStringLiteral("quad") || name == QStringLiteral("qquad")) {
            Box space; space.width = size * (name == QStringLiteral("quad") ? 1 : 2); return space;
        }
        static const QHash<QString, QString> symbols = {
            {"alpha", "α"}, {"beta", "β"}, {"gamma", "γ"}, {"delta", "δ"}, {"epsilon", "ϵ"},
            {"varepsilon", "ε"}, {"zeta", "ζ"}, {"eta", "η"}, {"theta", "θ"}, {"vartheta", "ϑ"},
            {"iota", "ι"}, {"kappa", "κ"}, {"lambda", "λ"}, {"mu", "μ"}, {"nu", "ν"}, {"xi", "ξ"},
            {"pi", "π"}, {"rho", "ρ"}, {"sigma", "σ"}, {"tau", "τ"}, {"upsilon", "υ"},
            {"phi", "ϕ"}, {"varphi", "φ"}, {"chi", "χ"}, {"psi", "ψ"}, {"omega", "ω"},
            {"Gamma", "Γ"}, {"Delta", "Δ"}, {"Theta", "Θ"}, {"Lambda", "Λ"}, {"Xi", "Ξ"},
            {"Pi", "Π"}, {"Sigma", "Σ"}, {"Phi", "Φ"}, {"Psi", "Ψ"}, {"Omega", "Ω"},
            {"sum", "∑"}, {"prod", "∏"}, {"int", "∫"}, {"infty", "∞"}, {"hbar", "ℏ"},
            {"cdot", "·"}, {"times", "×"}, {"div", "÷"}, {"pm", "±"}, {"mp", "∓"},
            {"approx", "≈"}, {"geq", "≥"}, {"ge", "≥"}, {"leq", "≤"}, {"le", "≤"},
            {"neq", "≠"}, {"ne", "≠"}, {"equiv", "≡"}, {"to", "→"}, {"rightarrow", "→"},
            {"leftarrow", "←"}, {"Rightarrow", "⇒"}, {"in", "∈"}, {"notin", "∉"},
            {"partial", "∂"}, {"nabla", "∇"}, {"forall", "∀"}, {"exists", "∃"}, {"ell", "ℓ"},
            {"ldots", "…"}, {"dots", "…"}, {"cdots", "⋯"}, {"vert", "|"}, {"Vert", "‖"}};
        if (symbols.contains(name)) {
            const bool large = name == QStringLiteral("sum") || name == QStringLiteral("prod")
                || name == QStringLiteral("int");
            auto result = glyph(symbols.value(name), size * (large ? (m_display ? 1.6 : 1.2) : 1));
            result.limits = large && name != QStringLiteral("int");
            return result;
        }
        static const QStringList functions = {"sin", "cos", "tan", "log", "ln", "exp", "min", "max", "lim", "det"};
        if (functions.contains(name)) { return glyph(name, size); }
        error = QStringLiteral("неподдерживаемая команда: \\%1").arg(name);
        return {};
    }
    const QString& m_source;
    qsizetype m_position = 0;
    bool m_display;
};
} // namespace

MathResult MathRenderer::render(const QString& tex, bool display, qreal fontPixels,
                                const QColor& color, qreal pixelRatio, qreal maximumWidth)
{
    if (tex.size() > MarkdownMath::MaximumLength || tex.trimmed().isEmpty()) {
        return {{}, {}, QStringLiteral("Формула: пустой исходник или превышен лимит 4096 символов.")};
    }
    if (!std::isfinite(fontPixels) || !std::isfinite(pixelRatio) || !std::isfinite(maximumWidth)
        || fontPixels < 5 || fontPixels > 96 || pixelRatio < 1 || pixelRatio > 4 || maximumWidth < 1) {
        return {{}, {}, QStringLiteral("Формула: некорректные размеры.")};
    }
    Parser parser(tex, display);
    const auto box = parser.parse(fontPixels);
    if (!parser.error.isEmpty()) { return {{}, {}, QStringLiteral("Формула: ") + parser.error}; }
    if (box.marks.isEmpty()) { return {{}, {}, QStringLiteral("Формула: нет отображаемых символов.")}; }
    const qreal scale = qMin(qreal(1), maximumWidth / qMax(qreal(1), box.width + 4));
    const QSizeF size((box.width + 4) * scale, (box.ascent + box.descent + 4) * scale);
    if (scale < 0.5 || size.height() > 1024 || size.width() * size.height() * pixelRatio * pixelRatio > 4 * 1024 * 1024) {
        return {{}, {}, QStringLiteral("Формула: превышен лимит размеров изображения.")};
    }
    QImage image(qMax(1, qCeil(size.width() * pixelRatio)), qMax(1, qCeil(size.height() * pixelRatio)),
                 QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) { return {{}, {}, QStringLiteral("Формула: не удалось выделить память.")}; }
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.scale(pixelRatio * scale, pixelRatio * scale);
    painter.translate(2, box.ascent + 2);
    painter.setPen(QPen(color, qMax(qreal(0.7), fontPixels / 20)));
    for (const auto& mark : box.marks) {
        if (mark.text.isEmpty()) { painter.drawLine(mark.line); }
        else { painter.setFont(mark.font); painter.drawText(mark.position, mark.text); }
    }
    painter.end();
    return {image, size, {}, (box.descent + 2) * scale};
}
