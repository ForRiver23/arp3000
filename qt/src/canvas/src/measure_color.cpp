#include "arp/canvas/measure_color.h"

#include "arp/ui/symbol_colors.h"

#include <QRegularExpression>

namespace arp {
namespace canvas {

namespace {

MeasurePhase phaseOfLetter(QChar letter)
{
    switch (letter.toUpper().toLatin1()) {
    case 'A':
        return MeasurePhase::A;
    case 'B':
        return MeasurePhase::B;
    case 'C':
        return MeasurePhase::C;
    default:
        return MeasurePhase::None;
    }
}

}  // namespace

MeasurePhase measurePhaseOf(const QString &pointName)
{
    const QString name = pointName.trimmed();
    if (name.isEmpty()) {
        return MeasurePhase::None;
    }
    // 符号写法：最后一段是 U 或 I 加一个或两个相别字母，可带「(kV)」这样的单位。
    const QString item = name.section(QLatin1Char(' '), -1).section(QLatin1Char('('), 0, 0);
    static const QRegularExpression symbol(QStringLiteral("^[UI]([ABC])[ABC]?$"),
                                           QRegularExpression::CaseInsensitiveOption);
    QRegularExpressionMatch match = symbol.match(item);
    if (match.hasMatch()) {
        return phaseOfLetter(match.captured(1).at(0));
    }
    // 中文写法：「A相电流」「AB线电压」，相别字母是大写。
    static const QRegularExpression chinese(QString::fromUtf8("([ABC])[ABC]?(相|线电压)"));
    match = chinese.match(name);
    if (match.hasMatch()) {
        return phaseOfLetter(match.captured(1).at(0));
    }
    return MeasurePhase::None;
}

QColor measureTextColor(const QString &pointName)
{
    switch (measurePhaseOf(pointName)) {
    case MeasurePhase::A:
        return ui::SymbolColors::phaseA();
    case MeasurePhase::B:
        return ui::SymbolColors::phaseB();
    case MeasurePhase::C:
        return ui::SymbolColors::phaseC();
    default:
        return ui::SymbolColors::measureText();
    }
}

bool isAutoMeasureColor(const QColor &color)
{
    return !color.isValid() || color == ui::SymbolColors::phaseA() ||
           color == ui::SymbolColors::phaseB() || color == ui::SymbolColors::phaseC() ||
           color == ui::SymbolColors::measureText();
}

}  // namespace canvas
}  // namespace arp
