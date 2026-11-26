#include "arp/calc/excel_translator.h"

#include <QObject>

#include <cmath>

namespace arp {
namespace calc {

namespace {

/* 括号与函数嵌套的上限，防止异常输入压爆栈。 */
const int kMaxNestingDepth = 64;

QString luaString(const QString &text)
{
    QString out = text;
    out.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    out.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    out.replace(QLatin1Char('\n'), QStringLiteral("\\n"));
    out.replace(QLatin1Char('\r'), QStringLiteral("\\r"));
    return QLatin1Char('"') + out + QLatin1Char('"');
}

/* Lua 数字字面量。一律写成浮点（带小数点或指数），避免 Lua 的整数运算溢出回绕。 */
QString luaNumber(double value)
{
    QString text = QString::number(value, 'g', 17);
    if (!text.contains(QLatin1Char('.')) && !text.contains(QLatin1Char('e'))) {
        text += QStringLiteral(".0");
    }
    return text;
}

class Parser {
public:
    explicit Parser(const QString &text)
        : m_text(text)
        , m_pos(0)
        , m_depth(0)
        , m_usesRangeMeta(false)
    {
    }

    bool translate(QString *lua)
    {
        if (m_text.trimmed().isEmpty()) {
            return fail(QObject::tr("公式为空。"));
        }
        QString expression;
        if (!comparison(&expression)) {
            return false;
        }
        skipSpaces();
        if (m_pos < m_text.size()) {
            return fail(QObject::tr("第 %1 个字符处有多余的内容。").arg(m_pos + 1));
        }
        QString header = QStringLiteral("local C, R = ...\n");
        if (m_usesRangeMeta && !ranges.isEmpty()) {
            for (int i = 0; i < ranges.size(); ++i) {
                const ExcelReference &ref = ranges.at(i);
                const int rows = ref.lastRow - ref.row + 1;
                const int cols = ref.lastCol - ref.col + 1;
                header += QStringLiteral("if R and R[%1] then R[%1].rows=%2 R[%1].cols=%3 end\n")
                              .arg(i + 1)
                              .arg(rows)
                              .arg(cols);
            }
        }
        *lua = header + QStringLiteral("return __RESULT(%1)\n").arg(expression);
        return true;
    }

    QList<ExcelReference> cells;
    QList<ExcelReference> ranges;
    QString error;

private:
    bool fail(const QString &message)
    {
        if (error.isEmpty()) {
            error = message;
        }
        return false;
    }

    void skipSpaces()
    {
        while (m_pos < m_text.size() && m_text.at(m_pos).isSpace()) {
            ++m_pos;
        }
    }

    QChar peek()
    {
        skipSpaces();
        return m_pos < m_text.size() ? m_text.at(m_pos) : QChar();
    }

    bool match(QChar ch)
    {
        if (peek() == ch) {
            ++m_pos;
            return true;
        }
        return false;
    }

    bool matchText(const char *token)
    {
        skipSpaces();
        const QString expected = QString::fromLatin1(token);
        if (m_text.midRef(m_pos, expected.size()) == expected) {
            m_pos += expected.size();
            return true;
        }
        return false;
    }

    bool comparison(QString *out)
    {
        if (!concat(out)) {
            return false;
        }
        for (;;) {
            const char *name = nullptr;
            if (matchText("<=")) {
                name = "LE";
            } else if (matchText(">=")) {
                name = "GE";
            } else if (matchText("<>")) {
                name = "NE";
            } else if (match(QLatin1Char('<'))) {
                name = "LT";
            } else if (match(QLatin1Char('>'))) {
                name = "GT";
            } else if (match(QLatin1Char('='))) {
                name = "EQ";
            } else {
                return true;
            }
            QString right;
            if (!concat(&right)) {
                return false;
            }
            *out = QStringLiteral("%1(%2, %3)").arg(QLatin1String(name), *out, right);
        }
    }

    bool concat(QString *out)
    {
        if (!additive(out)) {
            return false;
        }
        while (match(QLatin1Char('&'))) {
            QString right;
            if (!additive(&right)) {
                return false;
            }
            *out = QStringLiteral("CONCAT(%1, %2)").arg(*out, right);
        }
        return true;
    }

    bool additive(QString *out)
    {
        if (!term(out)) {
            return false;
        }
        for (;;) {
            const QChar op = peek();
            if (op != QLatin1Char('+') && op != QLatin1Char('-')) {
                return true;
            }
            ++m_pos;
            QString right;
            if (!term(&right)) {
                return false;
            }
            *out = QStringLiteral("%1(%2, %3)").arg(op == QLatin1Char('+') ? QStringLiteral("ADD") : QStringLiteral("SUB"),
                                                   *out, right);
        }
    }

    bool term(QString *out)
    {
        if (!power(out)) {
            return false;
        }
        for (;;) {
            const QChar op = peek();
            if (op != QLatin1Char('*') && op != QLatin1Char('/')) {
                return true;
            }
            ++m_pos;
            QString right;
            if (!power(&right)) {
                return false;
            }
            *out = QStringLiteral("%1(%2, %3)").arg(op == QLatin1Char('*') ? QStringLiteral("MUL") : QStringLiteral("DIV"),
                                                   *out, right);
        }
    }

    bool power(QString *out)
    {
        if (!unary(out)) {
            return false;
        }
        while (match(QLatin1Char('^'))) {
            QString right;
            if (!unary(&right)) {
                return false;
            }
            *out = QStringLiteral("POW(%1, %2)").arg(*out, right);
        }
        return true;
    }

    bool unary(QString *out)
    {
        if (match(QLatin1Char('-'))) {
            QString inner;
            if (!unary(&inner)) {
                return false;
            }
            *out = QStringLiteral("NEG(%1)").arg(inner);
            return true;
        }
        if (match(QLatin1Char('+'))) {
            QString inner;
            if (!unary(&inner)) {
                return false;
            }
            *out = QStringLiteral("__SCALAR(%1)").arg(inner);
            return true;
        }
        return postfix(out);
    }

    bool postfix(QString *out)
    {
        if (!primary(out)) {
            return false;
        }
        while (match(QLatin1Char('%'))) {
            *out = QStringLiteral("MUL(%1, 0.01)").arg(*out);
        }
        return true;
    }

    /* 读一个单元格引用（可带 $）；不是引用时位置不动。 */
    bool readReference(int *row, int *col)
    {
        skipSpaces();
        const int start = m_pos;
        QString token;
        while (m_pos < m_text.size() && (m_text.at(m_pos).isLetterOrNumber() || m_text.at(m_pos) == QLatin1Char('$'))) {
            token.append(m_text.at(m_pos));
            ++m_pos;
        }
        token.remove(QLatin1Char('$'));
        if (ExcelTranslator::parseCellRef(token, row, col)) {
            return true;
        }
        m_pos = start;
        return false;
    }

    int cellIndex(int row, int col)
    {
        for (int i = 0; i < cells.size(); ++i) {
            if (cells.at(i).row == row && cells.at(i).col == col) {
                return i + 1;
            }
        }
        ExcelReference reference;
        reference.row = reference.lastRow = row;
        reference.col = reference.lastCol = col;
        cells.append(reference);
        return cells.size();
    }

    int rangeIndex(int row1, int col1, int row2, int col2)
    {
        ExcelReference reference;
        reference.row = qMin(row1, row2);
        reference.col = qMin(col1, col2);
        reference.lastRow = qMax(row1, row2);
        reference.lastCol = qMax(col1, col2);
        for (int i = 0; i < ranges.size(); ++i) {
            const ExcelReference &known = ranges.at(i);
            if (known.row == reference.row && known.col == reference.col && known.lastRow == reference.lastRow
                && known.lastCol == reference.lastCol) {
                return i + 1;
            }
        }
        ranges.append(reference);
        return ranges.size();
    }

    bool number(QString *out)
    {
        const int start = m_pos;
        while (m_pos < m_text.size() && (m_text.at(m_pos).isDigit() || m_text.at(m_pos) == QLatin1Char('.'))) {
            ++m_pos;
        }
        if (m_pos < m_text.size() && (m_text.at(m_pos) == QLatin1Char('e') || m_text.at(m_pos) == QLatin1Char('E'))) {
            int probe = m_pos + 1;
            if (probe < m_text.size() && (m_text.at(probe) == QLatin1Char('+') || m_text.at(probe) == QLatin1Char('-'))) {
                ++probe;
            }
            if (probe < m_text.size() && m_text.at(probe).isDigit()) {
                m_pos = probe;
                while (m_pos < m_text.size() && m_text.at(m_pos).isDigit()) {
                    ++m_pos;
                }
            }
        }
        bool ok = false;
        const double value = m_text.mid(start, m_pos - start).toDouble(&ok);
        if (!ok) {
            return fail(QObject::tr("数字写法不对。"));
        }
        *out = std::isfinite(value) ? luaNumber(value) : QStringLiteral("__NUM()");
        return true;
    }

    bool stringLiteral(QString *out)
    {
        ++m_pos; // 跳过起始双引号
        QString value;
        while (m_pos < m_text.size()) {
            const QChar ch = m_text.at(m_pos);
            ++m_pos;
            if (ch == QLatin1Char('"')) {
                if (m_pos < m_text.size() && m_text.at(m_pos) == QLatin1Char('"')) {
                    value.append(QLatin1Char('"'));
                    ++m_pos;
                    continue;
                }
                *out = luaString(value);
                return true;
            }
            value.append(ch);
        }
        return fail(QObject::tr("文字缺少右引号。"));
    }

    bool primary(QString *out)
    {
        const QChar first = peek();
        if (first.isNull()) {
            return fail(QObject::tr("公式不完整。"));
        }
        if (first == QLatin1Char('(')) {
            ++m_pos;
            if (++m_depth > kMaxNestingDepth) {
                return fail(QObject::tr("括号嵌套过深。"));
            }
            if (!comparison(out)) {
                return false;
            }
            --m_depth;
            return match(QLatin1Char(')')) || fail(QObject::tr("缺少右括号。"));
        }
        if (first == QLatin1Char('"')) {
            return stringLiteral(out);
        }
        if (first.isDigit() || first == QLatin1Char('.')) {
            return number(out);
        }
        if (!first.isLetter() && first != QLatin1Char('$')) {
            return fail(QObject::tr("第 %1 个字符处需要数字、单元格或函数。").arg(m_pos + 1));
        }
        const int start = m_pos;
        while (m_pos < m_text.size()) {
            const QChar ch = m_text.at(m_pos);
            if (ch.isLetterOrNumber() || ch == QLatin1Char('$') || ch == QLatin1Char('_')) {
                ++m_pos;
            } else if (ch == QLatin1Char('.') && m_pos + 1 < m_text.size() && m_text.at(m_pos + 1).isLetter()) {
                ++m_pos;
            } else {
                break;
            }
        }
        const QString identifier = m_text.mid(start, m_pos - start);
        if (match(QLatin1Char('('))) {
            if (++m_depth > kMaxNestingDepth) {
                return fail(QObject::tr("函数嵌套过深。"));
            }
            if (!functionCall(identifier.toUpper(), out)) {
                return false;
            }
            --m_depth;
            return true;
        }
        if (peek() == QLatin1Char(':')) {
            return fail(QObject::tr("区域 %1:… 只能用作函数参数。").arg(identifier));
        }
        const QString upper = identifier.toUpper();
        if (upper == QLatin1String("TRUE")) {
            *out = QStringLiteral("1.0");
            return true;
        }
        if (upper == QLatin1String("FALSE")) {
            *out = QStringLiteral("0.0");
            return true;
        }
        QString plain = identifier;
        plain.remove(QLatin1Char('$'));
        int row = 0;
        int col = 0;
        if (!ExcelTranslator::parseCellRef(plain, &row, &col)) {
            *out = QStringLiteral("__BADREF(%1)").arg(luaString(identifier));
            return true;
        }
        *out = QStringLiteral("C[%1]").arg(cellIndex(row, col));
        return true;
    }

    bool argument(QString *out)
    {
        const int start = m_pos;
        int row1 = 0;
        int col1 = 0;
        if (readReference(&row1, &col1) && match(QLatin1Char(':'))) {
            int row2 = 0;
            int col2 = 0;
            if (!readReference(&row2, &col2)) {
                return fail(QObject::tr("区域的终点写法不对。"));
            }
            const QChar next = peek();
            if (next != QLatin1Char(',') && next != QLatin1Char(')')) {
                return fail(QObject::tr("区域不能参与运算。"));
            }
            *out = QStringLiteral("R[%1]").arg(rangeIndex(row1, col1, row2, col2));
            return true;
        }
        m_pos = start;
        return comparison(out);
    }

    bool functionCall(const QString &name, QString *out)
    {
        QStringList args;
        if (!match(QLatin1Char(')'))) {
            for (;;) {
                QString arg;
                if (!argument(&arg)) {
                    return false;
                }
                args.append(arg);
                if (match(QLatin1Char(','))) {
                    continue;
                }
                if (match(QLatin1Char(')'))) {
                    break;
                }
                return fail(QObject::tr("%1 缺少右括号。").arg(name));
            }
        }
        const QStringList alternatives = ExcelTranslator::unsupportedFunctionsWithAlternatives();
        for (int i = 0; i < alternatives.size(); ++i) {
            if (alternatives.at(i).startsWith(name + QObject::tr("："))) {
                *out = QStringLiteral("__UNSUPPORTED(%1)").arg(luaString(name));
                return true;
            }
        }
        if (!ExcelTranslator::supportedFunctions().contains(name)) {
            *out = QStringLiteral("__UNKNOWN(%1)").arg(luaString(name));
            return true;
        }
        if (name == QLatin1String("VLOOKUP") || name == QLatin1String("INDEX")
            || name == QLatin1String("MATCH") || name == QLatin1String("ROWS")
            || name == QLatin1String("COLUMNS")) {
            m_usesRangeMeta = true;
        }
        QString luaName = name;
        luaName.replace(QLatin1Char('.'), QLatin1Char('_'));
        *out = QStringLiteral("%1(%2)").arg(luaName, args.join(QStringLiteral(", ")));
        return true;
    }

    QString m_text;
    int m_pos;
    int m_depth;
    bool m_usesRangeMeta;
};

} // namespace

ExcelTranslation ExcelTranslator::translate(const QString &formula)
{
    QString text = formula.trimmed();
    if (text.startsWith(QLatin1Char('='))) {
        text = text.mid(1);
    }
    Parser parser(text);
    ExcelTranslation out;
    out.ok = parser.translate(&out.lua);
    out.error = parser.error;
    out.cells = parser.cells;
    out.ranges = parser.ranges;
    if (!out.ok) {
        out.lua.clear();
    }
    return out;
}

bool ExcelTranslator::parseCellRef(const QString &ref, int *row, int *col)
{
    if (row == nullptr || col == nullptr) {
        return false;
    }
    int i = 0;
    int column = 0;
    while (i < ref.size() && ref.at(i).unicode() < 128 && ref.at(i).isLetter()) {
        column = column * 26 + (ref.at(i).toUpper().unicode() - static_cast<ushort>('A') + 1);
        ++i;
    }
    const int letters = i;
    int line = 0;
    while (i < ref.size() && ref.at(i).unicode() < 128 && ref.at(i).isDigit()) {
        line = line * 10 + (ref.at(i).unicode() - static_cast<ushort>('0'));
        ++i;
    }
    const int digits = i - letters;
    if (i != ref.size() || letters == 0 || letters > 3 || digits == 0 || digits > 7 || line == 0) {
        return false;
    }
    *col = column - 1;
    *row = line - 1;
    return true;
}

QStringList ExcelTranslator::supportedFunctions()
{
    return QStringList()
           /* 统计与条件汇总 */
           << QStringLiteral("SUM") << QStringLiteral("AVERAGE") << QStringLiteral("MAX")
           << QStringLiteral("MIN") << QStringLiteral("COUNT") << QStringLiteral("COUNTA")
           << QStringLiteral("COUNTBLANK") << QStringLiteral("PRODUCT") << QStringLiteral("MEDIAN")
           << QStringLiteral("STDEV") << QStringLiteral("VAR") << QStringLiteral("SUBTOTAL")
           << QStringLiteral("COUNTIF") << QStringLiteral("SUMIF") << QStringLiteral("SUMPRODUCT")
           /* 逻辑与信息 */
           << QStringLiteral("IF") << QStringLiteral("AND") << QStringLiteral("OR")
           << QStringLiteral("NOT") << QStringLiteral("TRUE") << QStringLiteral("FALSE")
           << QStringLiteral("ISERROR") << QStringLiteral("ISNUMBER") << QStringLiteral("ISBLANK")
           << QStringLiteral("ISTEXT") << QStringLiteral("ERROR.TYPE")
           /* 舍入与数学 */
           << QStringLiteral("ROUND") << QStringLiteral("ROUNDUP") << QStringLiteral("ROUNDDOWN")
           << QStringLiteral("INT") << QStringLiteral("TRUNC") << QStringLiteral("CEILING")
           << QStringLiteral("FLOOR") << QStringLiteral("EVEN") << QStringLiteral("ODD")
           << QStringLiteral("ABS") << QStringLiteral("SIGN") << QStringLiteral("SQRT")
           << QStringLiteral("POWER") << QStringLiteral("MOD") << QStringLiteral("PI")
           /* 指数、对数、三角与组合 */
           << QStringLiteral("EXP") << QStringLiteral("LN") << QStringLiteral("LOG")
           << QStringLiteral("LOG10") << QStringLiteral("SIN") << QStringLiteral("COS")
           << QStringLiteral("TAN") << QStringLiteral("ASIN") << QStringLiteral("ACOS")
           << QStringLiteral("ATAN") << QStringLiteral("ATAN2") << QStringLiteral("RADIANS")
           << QStringLiteral("DEGREES") << QStringLiteral("FACT") << QStringLiteral("COMBIN")
           /* 查找与引用 */
           << QStringLiteral("VLOOKUP") << QStringLiteral("INDEX") << QStringLiteral("MATCH")
           << QStringLiteral("ROWS") << QStringLiteral("COLUMNS")
           /* 文本 */
           << QStringLiteral("TEXT") << QStringLiteral("LEN") << QStringLiteral("LEFT")
           << QStringLiteral("RIGHT") << QStringLiteral("MID") << QStringLiteral("CONCATENATE")
           << QStringLiteral("TRIM");
}

QStringList ExcelTranslator::unsupportedFunctionsWithAlternatives()
{
    return QStringList()
           << QObject::tr("IFERROR：不支持。可改用 IF(ISERROR(表达式), 替代值, 表达式)。")
           << QObject::tr("SUMIFS：不支持。可用 SUM 与 IF 组合，或拆成多段 SUM 区域。")
           << QObject::tr("COUNTIFS：不支持。可用 COUNT 与 IF 条件。")
           << QObject::tr("AVERAGEIFS：不支持。可用辅助列再调用 AVERAGE。");
}

} // namespace calc
} // namespace arp
