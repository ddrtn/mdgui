#include "svg_routes.h"

#include <QDomDocument>
#include <QRegularExpression>
#include <QSvgRenderer>
#include <cmath>

namespace {
struct Command {
    QList<QString> text;
    QList<double> values;
    qsizetype end = 0;
};

QString straightened(const QString& route)
{
    // mmdr sometimes starts two edges leaving one flowchart node with a tiny
    // U-turn. Match only its seven-command stub, not arbitrary SVG paths.
    static const QRegularExpression token(QStringLiteral(
        "[MLQ]|[-+]?(?:\\d+(?:\\.\\d*)?|\\.\\d+)(?:[eE][-+]?\\d+)?"));
    auto matches = token.globalMatch(route);
    const QList<QChar> operations{'M', 'L', 'Q', 'L', 'Q', 'L', 'Q'};
    QList<Command> commands;
    qsizetype end = 0;
    for (const QChar expected : operations) {
        if (!matches.hasNext()) { return route; }
        const auto operation = matches.next();
        if (!route.mid(end, operation.capturedStart() - end).trimmed().isEmpty()
            || operation.captured().size() != 1 || operation.captured().at(0) != expected) {
            return route;
        }
        end = operation.capturedEnd();
        Command command;
        const int count = expected == QLatin1Char('Q') ? 4 : 2;
        for (int i = 0; i < count; ++i) {
            if (!matches.hasNext()) { return route; }
            const auto value = matches.next();
            QString separator = route.mid(end, value.capturedStart() - end);
            separator.remove(QLatin1Char(','));
            if (!separator.trimmed().isEmpty()) { return route; }
            bool valid = false;
            const double number = value.captured().toDouble(&valid);
            if (!valid || !std::isfinite(number)) { return route; }
            command.text.append(value.captured());
            command.values.append(number);
            end = value.capturedEnd();
        }
        command.end = end;
        commands.append(command);
    }
    const auto& m = commands.at(0).values;
    const auto& l1 = commands.at(1).values;
    const auto& q1 = commands.at(2).values;
    const auto& l2 = commands.at(3).values;
    const auto& q2 = commands.at(4).values;
    const auto& l3 = commands.at(5).values;
    const auto& q3 = commands.at(6).values;
    const auto near = [](double a, double b) { return qAbs(a - b) < 0.05; };
    const double side = l1.at(1) - m.at(1);
    if (qAbs(side) < 2 || qAbs(side) > 12 || qAbs(q1.at(3) - m.at(1)) > 20
        || !near(l1.at(0), m.at(0)) || !near(q1.at(0), m.at(0))
        || !near(q1.at(1), q1.at(3)) || !near(l2.at(1), q1.at(3))
        || !near(q2.at(1), q1.at(3)) || !near(q2.at(0), q2.at(2))
        || !near(q2.at(3), l1.at(1)) || !near(l3.at(0), q2.at(2))
        || !near(q3.at(0), q2.at(2)) || !near(q3.at(1), m.at(1))
        || q2.at(2) - m.at(0) < 8 || q2.at(2) - m.at(0) > 30
        || q3.at(2) <= q2.at(2) || q3.at(2) - q2.at(2) > 15
        || (q1.at(3) - m.at(1)) * side <= 0) {
        return route;
    }
    return QStringLiteral("M %1,%2 L %3,%4")
        .arg(commands.at(0).text.at(0), commands.at(0).text.at(1),
             commands.at(6).text.at(2), commands.at(6).text.at(3))
        + route.mid(commands.at(6).end);
}
} // namespace

QByteArray SvgRoutes::straightenBranchStubs(const QByteArray& svg)
{
    QDomDocument document;
    if (!document.setContent(svg)) { return svg; }
    bool changed = false;
    const auto paths = document.elementsByTagName(QStringLiteral("path"));
    for (int i = 0; i < paths.size(); ++i) {
        QDomElement path = paths.at(i).toElement();
        if (path.attribute(QStringLiteral("class")) != QStringLiteral("edgePath")) {
            continue;
        }
        const QString route = path.attribute(QStringLiteral("d"));
        const QString replacement = straightened(route);
        if (replacement != route) {
            path.setAttribute(QStringLiteral("d"), replacement);
            changed = true;
        }
    }
    if (!changed) { return svg; }
    const QByteArray result = document.toByteArray(-1);
    return QSvgRenderer(result).isValid() ? result : svg;
}
