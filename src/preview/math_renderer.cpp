#include "math_renderer.h"
#include "document/markdown_math.h"

#include <core/formula.h>
#include <core/parser.h>
#include <fonts/fonts.h>
#include <latex.h>
#include <platform/qt/graphic_qt.h>
#include <utils/render_limits.h>

#include <QMutex>
#include <QPainter>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QtMath>
#include <cmath>
#include <memory>
#include <mutex>

// Keep this outside an anonymous namespace: rcc exports a global symbol.
static void initializeMathResources()
{
    Q_INIT_RESOURCE(microtex);
}

namespace {
QMutex engineMutex;
bool initialized = false; // Accessed only while engineMutex is locked.

// Validate document boundaries and disable commands which mutate process-wide state.
// Mathematical parsing, layout, font selection and drawing belong to MicroTeX.
QString validateSource(const QString& source, QString& normalized)
{
    static const QSet<QString> blocked = {
        "newcommand", "renewcommand", "newenvironment", "renewenvironment", "def", "gdef",
        "edef", "xdef", "input", "include", "includegraphics", "write", "immediate", "openout",
        "read", "catcode", "csname", "makeatletter", "makeatother", "dynamic", "externalFont",
        "XML", "definecolor", "newcolumntype", "DeclareMathSizes", "magnification",
        "fatalIfCmdConflict", "breakEverywhere", "arrayrulecolor", "cornersize", "debug", "undebug",
        "hdotsfor", "multicolumn", "multirow", "longdiv", "resizebox", "scalebox", "rotatebox"
    };
    static const QSet<QString> environments = {
        "matrix", "pmatrix", "bmatrix", "Bmatrix", "vmatrix", "Vmatrix", "smallmatrix",
        "array", "cases", "aligned", "alignedat", "align", "alignat", "gathered", "gather",
        "split", "multline"
    };
    static const QSet<QString> delimiters = {
        "langle", "rangle", "lbrace", "rbrace", "vert", "Vert", "lvert", "rvert", "lVert", "rVert"
    };
    int group = 0;
    int cells = 0;
    int rows = 0;
    QList<int> leftGroups;
    QStringList envStack;
    const auto skipSpaces = [&source](qsizetype& at) {
        while (at < source.size() && source.at(at).isSpace()) { ++at; }
    };
    for (qsizetype i = 0; i < source.size();) {
        const QChar c = source.at(i++);
        if (c == QLatin1Char('%')) {
            while (i < source.size() && source.at(i) != QLatin1Char('\n')) { ++i; }
            continue;
        }
        if (c == QLatin1Char('{')) {
            if (++group > 24) { return QStringLiteral("слишком глубокая вложенность (24)"); }
        } else if (c == QLatin1Char('}')) {
            if (group == 0) { return QStringLiteral("лишняя закрывающая скобка }"); }
            if (!leftGroups.isEmpty() && leftGroups.last() == group) {
                return QStringLiteral("не закрыта команда \\left");
            }
            --group;
        } else if (c == QLatin1Char('&') && ++cells > 256) {
            return QStringLiteral("слишком много ячеек матрицы (256)");
        } else if ((c == QLatin1Char('^') || c == QLatin1Char('_'))) {
            auto at = i;
            skipSpaces(at);
            if (at == source.size() || source.at(at) == QLatin1Char('}')) {
                return QStringLiteral("не хватает аргумента индекса или степени");
            }
        } else if (!c.isPrint() && !c.isSpace()) {
            return QStringLiteral("неподдерживаемый управляющий символ");
        }
        if (c != QLatin1Char('\\')) { normalized += c; continue; }
        if (i == source.size()) { return QStringLiteral("незавершённая команда"); }
        if (source.at(i).isSpace()) {
            const QChar space = source.at(i++);
            if (space == QLatin1Char('\r') && i < source.size() && source.at(i) == QLatin1Char('\n')) { ++i; }
            normalized += QStringLiteral("\\ ");
            continue;
        }
        const auto begin = i;
        while (i < source.size() && source.at(i).isLetter()) { ++i; }
        if (begin == i) {
            if (source.at(i) == QLatin1Char('\\') && ++rows > 64) {
                return QStringLiteral("слишком много строк формулы (64)");
            }
            normalized += c;
            normalized += source.at(i++);
            continue;
        }
        const QString name = source.mid(begin, i - begin);
        if (blocked.contains(name)) {
            return QStringLiteral("неподдерживаемая команда: \\%1").arg(name);
        }
        if (name == QStringLiteral("left") || name == QStringLiteral("right")
            || name == QStringLiteral("big") || name == QStringLiteral("Big")
            || name == QStringLiteral("bigg") || name == QStringLiteral("Bigg")
            || name == QStringLiteral("bigl") || name == QStringLiteral("bigr")
            || name == QStringLiteral("Bigl") || name == QStringLiteral("Bigr")
            || name == QStringLiteral("biggl") || name == QStringLiteral("biggr")
            || name == QStringLiteral("Biggl") || name == QStringLiteral("Biggr")) {
            auto at = i;
            skipSpaces(at);
            bool valid = at < source.size() && QStringLiteral("()[]|.").contains(source.at(at));
            if (at < source.size() && source.at(at++) == QLatin1Char('\\') && at < source.size()) {
                const auto start = at;
                while (at < source.size() && source.at(at).isLetter()) { ++at; }
                valid = start == at ? QStringLiteral("{}|").contains(source.at(at))
                                    : delimiters.contains(source.mid(start, at - start));
            }
            if (!valid) { return QStringLiteral("неподдерживаемый разделитель после \\%1").arg(name); }
            if (name == QStringLiteral("left")) { leftGroups.append(group); }
            if (name == QStringLiteral("right")) {
                if (leftGroups.isEmpty() || leftGroups.last() != group) {
                    return QStringLiteral("команда \\right без \\left");
                }
                leftGroups.removeLast();
            }
        }
        if (name == QStringLiteral("begin") || name == QStringLiteral("end")) {
            auto at = i;
            skipSpaces(at);
            static const QRegularExpression environment(QStringLiteral("^\\{([A-Za-z]+)\\}"));
            const auto match = environment.match(source.mid(at));
            const QString env = match.captured(1);
            if (!match.hasMatch() || !environments.contains(env)) {
                return QStringLiteral("неподдерживаемое окружение: %1").arg(env);
            }
            if (name == QStringLiteral("begin")) {
                if (envStack.size() >= 24) {
                    return QStringLiteral("слишком глубокая вложенность окружений");
                }
                envStack.append(env);
                if (env == QStringLiteral("array") || env == QStringLiteral("alignedat")
                    || env == QStringLiteral("alignat")) {
                    at += match.capturedLength();
                    skipSpaces(at);
                    const auto end = source.indexOf(QLatin1Char('}'), at);
                    const QString spec = source.mid(at + 1, end - at - 1);
                    static const QRegularExpression columns(QStringLiteral("^[lcr|\\s]{1,64}$"));
                    bool valid = at < source.size() && source.at(at) == QLatin1Char('{') && end > at;
                    valid = valid && (env == QStringLiteral("array") ? columns.match(spec).hasMatch()
                        : spec.toInt() >= 1 && spec.toInt() <= 16);
                    if (!valid) { return QStringLiteral("неподдерживаемое описание столбцов: %1").arg(env); }
                }
            } else {
                if (envStack.isEmpty() || envStack.last() != env) {
                    return QStringLiteral("непарное окончание окружения: %1").arg(env);
                }
                envStack.removeLast();
            }
        }
        normalized += c;
        normalized += name;
    }
    if (group != 0) { return QStringLiteral("не закрыта скобка {"); }
    if (!leftGroups.isEmpty()) { return QStringLiteral("не закрыта команда \\left"); }
    if (!envStack.isEmpty()) { return QStringLiteral("не закрыто окружение: %1").arg(envStack.last()); }
    return {};
}
struct FormulaOutput {
    QImage image;
    QSizeF size;
    QString error;
    qreal descent = 0;
    QPicture picture{};
    qreal scale = 1;
};

FormulaOutput renderFormula(const QString& source, bool display, qreal fontPixels,
                            const QColor& color, qreal pixelRatio, qreal maximumWidth,
                            const std::function<bool()>& cancelled, bool vector)
{
    const auto failure = [](const QString& error) -> FormulaOutput {
        return {{}, {}, QStringLiteral("Формула: ") + error};
    };
    if (source.size() > MarkdownMath::MaximumLength || source.trimmed().isEmpty()) {
        return failure(QStringLiteral("пустой исходник или превышен лимит 4096 символов."));
    }
    if (!std::isfinite(fontPixels) || !std::isfinite(pixelRatio) || !std::isfinite(maximumWidth)
        || fontPixels < 5 || fontPixels > 96 || pixelRatio < 1 || pixelRatio > 4 || maximumWidth < 1) {
        return failure(QStringLiteral("некорректные размеры."));
    }
    QString normalized;
    if (const auto error = validateSource(source, normalized); !error.isEmpty()) { return failure(error); }
    while (!engineMutex.tryLock(20)) {
        if (cancelled && cancelled()) { return failure(QStringLiteral("отменено")); }
    }
    std::unique_lock<QMutex> lock(engineMutex, std::adopt_lock);
    if (cancelled && cancelled()) { return failure(QStringLiteral("отменено")); }
    try {
        if (!initialized) {
            initializeMathResources();
            tex::LaTeX::init(":/mdgui/microtex");
            tex::CyrillicRegistration cyrillic;
            tex::GreekRegistration greek;
            tex::DefaultTeXFont::addAlphabet(&cyrillic);
            tex::DefaultTeXFont::addAlphabet(&greek);
            initialized = true;
        }
        tex::RenderScope limits(cancelled);
        tex::Formula formula;
        tex::TeXParser parser(false, normalized.toStdWString(), &formula);
        parser.parse();
        tex::TeXRenderBuilder builder;
        std::unique_ptr<tex::TeXRender> rendered(builder
            .setStyle(display ? tex::TexStyle::display : tex::TexStyle::text)
            .setTextSize(static_cast<float>(fontPixels)).setForeground(color.rgba()).build(formula));
        const qreal width = rendered->getWidthF() + 4;
        const qreal height = rendered->getHeightF() + 4;
        const qreal descent = rendered->getDepthF() + 2;
        if (!std::isfinite(width) || !std::isfinite(height) || !std::isfinite(descent)
            || width <= 4 || height <= 4 || descent < 0 || descent > height
            || width > 16384 || height > 16384) {
            return failure(QStringLiteral("нет отображаемых символов или превышен лимит размеров."));
        }
        const qreal scale = qMin(qreal(1), maximumWidth / width);
        const QSizeF size(width * scale, height * scale);
        if (scale < 0.5 || size.height() > 1024
            || size.width() * size.height() * pixelRatio * pixelRatio > 4 * 1024 * 1024) {
            return failure(QStringLiteral("превышен лимит размеров изображения."));
        }
        QImage image;
        QPicture picture;
        QPainter painter;
        if (vector) {
            if (!painter.begin(&picture)) { return failure(QStringLiteral("не удалось начать запись.")); }
        } else {
            image = QImage(qCeil(size.width() * pixelRatio), qCeil(size.height() * pixelRatio),
                           QImage::Format_ARGB32_Premultiplied);
            if (image.isNull()) { return failure(QStringLiteral("не удалось выделить память.")); }
            image.fill(Qt::transparent);
            if (!painter.begin(&image)) { return failure(QStringLiteral("не удалось начать рисование.")); }
        }
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::TextAntialiasing);
        painter.scale(pixelRatio * scale, pixelRatio * scale);
        painter.translate(2, 2);
        tex::Graphics2D_qt graphics(&painter);
        rendered->draw(graphics, 0, 0);
        if (!painter.end()) { return failure(QStringLiteral("не удалось завершить рисование.")); }
        if (cancelled && cancelled()) { return failure(QStringLiteral("отменено")); }
        if (vector && picture.size() > 8 * 1024 * 1024) {
            return failure(QStringLiteral("превышен лимит векторной записи."));
        }
        return {image, size, {}, descent * scale, picture, scale};
    } catch (const std::exception& error) {
        QString message = QString::fromUtf8(error.what()).left(512);
        if (message.contains(QStringLiteral("Unknown symbol or command"))) {
            message.prepend(QStringLiteral("неподдерживаемая команда: "));
        }
        if (message.contains(QStringLiteral("MicroTeX: cancelled"))) { message = QStringLiteral("отменено"); }
        if (message.contains(QStringLiteral("Missing argument"))) {
            message = QStringLiteral("не хватает аргумента");
        }
        if (message.contains(QStringLiteral("Repeated script"))) {
            message = QStringLiteral("повторный индекс или степень");
        }
        if (message.contains(QStringLiteral("limit exceeded"))) {
            message = QStringLiteral("превышен лимит работы или вложенности MicroTeX");
        }
        return failure(message);
    }
}
} // namespace

MathResult MathRenderer::render(const QString& source, bool display, qreal fontPixels,
                               const QColor& color, qreal pixelRatio, qreal maximumWidth,
                               const std::function<bool()>& cancelled)
{
    auto result = renderFormula(source, display, fontPixels, color, pixelRatio, maximumWidth,
                                cancelled, false);
    return {std::move(result.image), result.size, std::move(result.error), result.descent, result.scale};
}

MathVectorResult MathRenderer::renderVector(const QString& source, bool display, qreal fontPixels,
                                         const QColor& color, qreal maximumWidth,
                                         const std::function<bool()>& cancelled)
{
    auto result = renderFormula(source, display, fontPixels, color, 1, maximumWidth, cancelled, true);
    return {std::move(result.picture), result.size, std::move(result.error), result.descent};
}
