#include "arp/canvas/analog_text.h"

#include "arp/canvas/canvas_scene_data.h"

#include <cmath>

namespace arp {
namespace canvas {

namespace {

const int kDefaultDecimals = 3;

bool isDigitMark(QChar c) {
    return c == QLatin1Char('d') || c == QLatin1Char('D') || c == QLatin1Char('#');
}

/* 小数点前整数位的最少位数：只数旧写法的 d（补 0）；# 只占位、不补；d+ 或没写整数部分时为 0。 */
int integerWidth(const QString &format) {
    const QString head = format.section(QLatin1Char('.'), 0, 0).trimmed();
    if (head.contains(QLatin1Char('+'))) {
        return 0;
    }
    int width = 0;
    for (int i = 0; i < head.size(); ++i) {
        const QChar c = head.at(i);
        width += (c == QLatin1Char('d') || c == QLatin1Char('D')) ? 1 : 0;
    }
    return width;
}

}  // namespace

AnalogTextFormat analogTextFormatOf(const ShapeStyle &style) {
    AnalogTextFormat format;
    format.format = style.valueFormat;
    format.prefix = style.prefix;
    format.suffix = style.suffix;
    format.showPlus = style.showPlus;
    format.showMinus = style.showMinus;
    format.showValue = style.showValue;
    return format;
}

bool analogFormatIsBcd(const QString &format) {
    return format.trimmed().compare(QLatin1String("BCD"), Qt::CaseInsensitive) == 0;
}

bool decodeBcd8421(double raw, qint64 *value) {
    // 15 位十进制已到 double 能精确表示的整数的边上，再长的不认。
    if (!(raw >= 0.0) || raw > 1.0e15 || std::fabs(raw - std::floor(raw + 0.5)) > 1e-6) {
        return false;
    }
    quint64 code = static_cast<quint64>(std::floor(raw + 0.5));
    qint64 decoded = 0;
    qint64 place = 1;
    for (int digit = 0; digit < 15 && code != 0; ++digit) {
        const quint64 nibble = code & 0xFu;
        if (nibble > 9u) {
            return false;
        }
        decoded += static_cast<qint64>(nibble) * place;
        place *= 10;
        code >>= 4;
    }
    if (code != 0) {
        return false;
    }
    *value = decoded;
    return true;
}

QString bcdErrorText() { return QStringLiteral("Err"); }

bool analogFormatValid(const QString &format) {
    const QString text = format.trimmed();
    if (text.isEmpty() || analogFormatIsBcd(text)) {
        return true;
    }
    if (text.count(QLatin1Char('.')) > 1) {
        return false;
    }
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (!isDigitMark(c) && c != QLatin1Char('.') && c != QLatin1Char('+')) {
            return false;
        }
    }
    return true;
}

int analogFormatDecimals(const QString &format) {
    const QString text = format.trimmed();
    if (analogFormatIsBcd(text)) {
        return 0;
    }
    if (text.isEmpty() || !analogFormatValid(text)) {
        return kDefaultDecimals;
    }
    const int dot = text.indexOf(QLatin1Char('.'));
    if (dot < 0) {
        return 0;
    }
    int decimals = 0;
    for (int i = dot + 1; i < text.size(); ++i) {
        decimals += isDigitMark(text.at(i)) ? 1 : 0;
    }
    return decimals;
}

QString formatAnalogText(double value, const AnalogTextFormat &format) {
    if (!format.showValue) {
        return format.prefix + format.suffix;
    }
    if (analogFormatIsBcd(format.format)) {
        qint64 decoded = 0;
        return format.prefix +
               (decodeBcd8421(value, &decoded) ? QString::number(decoded) : bcdErrorText()) +
               format.suffix;
    }
    const int decimals = analogFormatDecimals(format.format);
    QString digits = QString::number(std::fabs(value), 'f', decimals);
    const int width = analogFormatValid(format.format) ? integerWidth(format.format) : 0;
    const int point = digits.indexOf(QLatin1Char('.'));
    const int whole = point < 0 ? digits.size() : point;
    if (whole < width) {
        digits.prepend(QString(width - whole, QLatin1Char('0')));
    }
    // 舍入后是 0 的不带符号，免得出现「-0.00」。
    const bool zero =
        QString::number(0.0, 'f', decimals) == QString::number(std::fabs(value), 'f', decimals);
    QString sign;
    if (!zero && value < 0.0 && format.showMinus) {
        sign = QStringLiteral("-");
    } else if (!zero && value > 0.0 && format.showPlus) {
        sign = QStringLiteral("+");
    }
    return format.prefix + sign + digits + format.suffix;
}

}  // namespace canvas
}  // namespace arp
