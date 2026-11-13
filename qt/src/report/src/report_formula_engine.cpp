#include "arp/report/report_formula_engine.h"

#include "arp/report/report_cell.h"

#include <QChar>
#include <QObject>

#include <cmath>

namespace arp {
namespace report {

namespace {

/* 括号与函数嵌套的上限。COMMENT1 只有 50 个字符，正常公式远到不了，只防止异常输入压爆栈。 */
const int kMaxNestingDepth = 64;

typedef FormulaValue::Kind Kind;

/* 两个操作数中先出现的错误或缺数；都是数字时返回空指针。错误优先于缺数。 */
const FormulaValue *firstProblem(const FormulaValue &a, const FormulaValue &b)
{
    if (a.kind == Kind::Error) {
        return &a;
    }
    if (b.kind == Kind::Error) {
        return &b;
    }
    if (a.kind != Kind::Number) {
        return &a;
    }
    if (b.kind != Kind::Number) {
        return &b;
    }
    return nullptr;
}

/* 区域外的单独操作数里，空白按缺数处理：直接引用空单元格不能当 0 参与计算。 */
FormulaValue scalar(const FormulaValue &value)
{
    return value.kind == Kind::Blank ? FormulaValue::makeMissing() : value;
}

/* 比较用的相等：按量级取相对容差，避免 0.1+0.2 与 0.3 比不等。 */
bool nearlyEqual(double a, double b)
{
    const double scale = qMax(1.0, qMax(std::fabs(a), std::fabs(b)));
    return std::fabs(a - b) <= scale * 1e-12;
}

FormulaValue argumentCountError(const QString &name)
{
    return FormulaValue::makeError(QObject::tr("%1 的参数个数不对。").arg(name));
}

} // namespace

FormulaValue::FormulaValue()
    : kind(Kind::Missing)
    , number(0.0)
{
}

FormulaValue FormulaValue::makeNumber(double value)
{
    FormulaValue out;
    out.kind = Kind::Number;
    out.number = value;
    return out;
}

FormulaValue FormulaValue::makeMissing()
{
    return FormulaValue();
}

FormulaValue FormulaValue::makeError(const QString &message)
{
    FormulaValue out;
    out.kind = Kind::Error;
    out.message = message;
    return out;
}

FormulaValue FormulaValue::makeBlank()
{
    FormulaValue out;
    out.kind = Kind::Blank;
    return out;
}

FormulaCellSource::~FormulaCellSource()
{
}

struct ReportFormulaEngine::ParseContext {
    QString text;
    int pos;
    int depth;

    void skipSpaces()
    {
        while (pos < text.size() && text.at(pos).isSpace()) {
            ++pos;
        }
    }

    QChar peek()
    {
        skipSpaces();
        return pos < text.size() ? text.at(pos) : QChar();
    }

    bool match(QChar ch)
    {
        if (peek() == ch) {
            ++pos;
            return true;
        }
        return false;
    }

    bool matchText(const char *token)
    {
        skipSpaces();
        const QString expected = QString::fromLatin1(token);
        if (text.midRef(pos, expected.size()) == expected) {
            pos += expected.size();
            return true;
        }
        return false;
    }
};

ReportFormulaEngine::ReportFormulaEngine(FormulaCellSource *cells)
    : m_cells(cells)
{
}

QStringList ReportFormulaEngine::supportedFunctions()
{
    return QStringList() << QLatin1String("SUM") << QLatin1String("AVERAGE")
                         << QLatin1String("MAX") << QLatin1String("MIN")
                         << QLatin1String("COUNT") << QLatin1String("IF")
                         << QLatin1String("AND") << QLatin1String("OR")
                         << QLatin1String("NOT") << QLatin1String("ISERROR")
                         << QLatin1String("ROUND") << QLatin1String("ABS")
                         << QLatin1String("SQRT") << QLatin1String("POWER")
                         << QLatin1String("MOD");
}

QStringList ReportFormulaEngine::unsupportedFunctionsWithAlternatives()
{
    return QStringList()
           << QObject::tr("IFERROR：不支持。可改用 IF(ISERROR(表达式), 替代值, 表达式)。")
           << QObject::tr("SUMIFS：不支持。可用 SUM 与 IF 组合，或拆成多段 SUM 区域。")
           << QObject::tr("COUNTIFS：不支持。可用 COUNT 与 IF 条件。")
           << QObject::tr("AVERAGEIFS：不支持。可用辅助列再调用 AVERAGE。");
}

FormulaValue ReportFormulaEngine::evaluate(const QString &expression) const
{
    ParseContext ctx;
    ctx.text = expression.trimmed();
    if (ctx.text.startsWith(QLatin1Char('='))) {
        ctx.text = ctx.text.mid(1);
    }
    ctx.pos = 0;
    ctx.depth = 0;
    if (ctx.text.trimmed().isEmpty()) {
        return FormulaValue::makeError(QObject::tr("公式为空。"));
    }
    const FormulaValue result = parseComparison(&ctx);
    ctx.skipSpaces();
    if (result.kind != Kind::Error && ctx.pos < ctx.text.size()) {
        return FormulaValue::makeError(QObject::tr("第 %1 个字符处有多余的内容。").arg(ctx.pos + 1));
    }
    return scalar(result);
}

FormulaValue ReportFormulaEngine::parseComparison(ParseContext *ctx) const
{
    FormulaValue left = parseAdditive(ctx);
    for (;;) {
        int op = 0;
        if (ctx->matchText("<=")) {
            op = 1;
        } else if (ctx->matchText(">=")) {
            op = 2;
        } else if (ctx->matchText("<>")) {
            op = 3;
        } else if (ctx->match(QLatin1Char('<'))) {
            op = 4;
        } else if (ctx->match(QLatin1Char('>'))) {
            op = 5;
        } else if (ctx->match(QLatin1Char('='))) {
            op = 6;
        } else {
            return left;
        }
        const FormulaValue right = scalar(parseAdditive(ctx));
        left = scalar(left);
        const FormulaValue *problem = firstProblem(left, right);
        if (problem != nullptr) {
            left = *problem;
            continue;
        }
        const double a = left.number;
        const double b = right.number;
        const bool equal = nearlyEqual(a, b);
        bool result = false;
        switch (op) {
        case 1: result = a < b || equal; break;
        case 2: result = a > b || equal; break;
        case 3: result = !equal; break;
        case 4: result = a < b && !equal; break;
        case 5: result = a > b && !equal; break;
        default: result = equal; break;
        }
        left = FormulaValue::makeNumber(result ? 1.0 : 0.0);
    }
}

FormulaValue ReportFormulaEngine::parseAdditive(ParseContext *ctx) const
{
    FormulaValue left = parseTerm(ctx);
    for (;;) {
        const QChar op = ctx->peek();
        if (op != QLatin1Char('+') && op != QLatin1Char('-')) {
            return left;
        }
        ++ctx->pos;
        const FormulaValue right = scalar(parseTerm(ctx));
        left = scalar(left);
        const FormulaValue *problem = firstProblem(left, right);
        if (problem != nullptr) {
            left = *problem;
            continue;
        }
        left = FormulaValue::makeNumber(op == QLatin1Char('+') ? left.number + right.number
                                                               : left.number - right.number);
    }
}

FormulaValue ReportFormulaEngine::parseTerm(ParseContext *ctx) const
{
    FormulaValue left = parsePower(ctx);
    for (;;) {
        const QChar op = ctx->peek();
        if (op != QLatin1Char('*') && op != QLatin1Char('/')) {
            return left;
        }
        ++ctx->pos;
        const FormulaValue right = scalar(parsePower(ctx));
        left = scalar(left);
        const FormulaValue *problem = firstProblem(left, right);
        if (problem != nullptr) {
            left = *problem;
            continue;
        }
        if (op == QLatin1Char('*')) {
            left = FormulaValue::makeNumber(left.number * right.number);
        } else if (right.number == 0.0) {
            left = FormulaValue::makeError(QObject::tr("除数为零。"));
        } else {
            left = FormulaValue::makeNumber(left.number / right.number);
        }
    }
}

FormulaValue ReportFormulaEngine::parsePower(ParseContext *ctx) const
{
    FormulaValue left = parseUnary(ctx);
    while (ctx->match(QLatin1Char('^'))) {
        const FormulaValue right = scalar(parseUnary(ctx));
        left = scalar(left);
        const FormulaValue *problem = firstProblem(left, right);
        if (problem != nullptr) {
            left = *problem;
            continue;
        }
        const double result = std::pow(left.number, right.number);
        left = std::isfinite(result) ? FormulaValue::makeNumber(result)
                                     : FormulaValue::makeError(QObject::tr("乘方结果无效。"));
    }
    return left;
}

FormulaValue ReportFormulaEngine::parseUnary(ParseContext *ctx) const
{
    if (ctx->match(QLatin1Char('-'))) {
        FormulaValue value = scalar(parseUnary(ctx));
        if (value.isNumber()) {
            value.number = -value.number;
        }
        return value;
    }
    if (ctx->match(QLatin1Char('+'))) {
        return scalar(parseUnary(ctx));
    }
    return parsePrimary(ctx);
}

bool ReportFormulaEngine::readReference(ParseContext *ctx, int *row, int *col) const
{
    ctx->skipSpaces();
    const int start = ctx->pos;
    QString token;
    while (ctx->pos < ctx->text.size()) {
        const QChar ch = ctx->text.at(ctx->pos);
        if (!ch.isLetterOrNumber() && ch != QLatin1Char('$')) {
            break;
        }
        token.append(ch);
        ++ctx->pos;
    }
    token.remove(QLatin1Char('$'));
    if (ReportCell::parseCellRef(token, row, col)) {
        return true;
    }
    ctx->pos = start;
    return false;
}

FormulaValue ReportFormulaEngine::referenceValue(const QString &reference) const
{
    int row = 0;
    int col = 0;
    QString plain = reference;
    plain.remove(QLatin1Char('$'));
    if (!ReportCell::parseCellRef(plain, &row, &col)) {
        return FormulaValue::makeError(QObject::tr("无法识别：%1").arg(reference));
    }
    if (m_cells == nullptr) {
        return FormulaValue::makeMissing();
    }
    return m_cells->cellValue(row, col);
}

FormulaValue ReportFormulaEngine::parsePrimary(ParseContext *ctx) const
{
    const QChar first = ctx->peek();
    if (first.isNull()) {
        return FormulaValue::makeError(QObject::tr("公式不完整。"));
    }
    if (first == QLatin1Char('(')) {
        ++ctx->pos;
        if (++ctx->depth > kMaxNestingDepth) {
            return FormulaValue::makeError(QObject::tr("括号嵌套过深。"));
        }
        const FormulaValue inner = parseComparison(ctx);
        --ctx->depth;
        if (!ctx->match(QLatin1Char(')'))) {
            return FormulaValue::makeError(QObject::tr("缺少右括号。"));
        }
        return inner;
    }
    if (first.isDigit() || first == QLatin1Char('.')) {
        const int start = ctx->pos;
        while (ctx->pos < ctx->text.size()
               && (ctx->text.at(ctx->pos).isDigit() || ctx->text.at(ctx->pos) == QLatin1Char('.'))) {
            ++ctx->pos;
        }
        if (ctx->pos < ctx->text.size()
            && (ctx->text.at(ctx->pos) == QLatin1Char('e') || ctx->text.at(ctx->pos) == QLatin1Char('E'))) {
            int probe = ctx->pos + 1;
            if (probe < ctx->text.size()
                && (ctx->text.at(probe) == QLatin1Char('+') || ctx->text.at(probe) == QLatin1Char('-'))) {
                ++probe;
            }
            if (probe < ctx->text.size() && ctx->text.at(probe).isDigit()) {
                ctx->pos = probe;
                while (ctx->pos < ctx->text.size() && ctx->text.at(ctx->pos).isDigit()) {
                    ++ctx->pos;
                }
            }
        }
        bool ok = false;
        const double value = ctx->text.mid(start, ctx->pos - start).toDouble(&ok);
        if (!ok) {
            return FormulaValue::makeError(QObject::tr("数字写法不对。"));
        }
        return FormulaValue::makeNumber(value);
    }
    if (!first.isLetter() && first != QLatin1Char('$')) {
        return FormulaValue::makeError(QObject::tr("第 %1 个字符处需要数字、单元格或函数。")
                                           .arg(ctx->pos + 1));
    }
    const int start = ctx->pos;
    while (ctx->pos < ctx->text.size()
           && (ctx->text.at(ctx->pos).isLetterOrNumber() || ctx->text.at(ctx->pos) == QLatin1Char('$')
               || ctx->text.at(ctx->pos) == QLatin1Char('_'))) {
        ++ctx->pos;
    }
    const QString identifier = ctx->text.mid(start, ctx->pos - start);
    if (ctx->match(QLatin1Char('('))) {
        if (++ctx->depth > kMaxNestingDepth) {
            return FormulaValue::makeError(QObject::tr("函数嵌套过深。"));
        }
        const FormulaValue value = parseFunctionCall(ctx, identifier.toUpper());
        --ctx->depth;
        return value;
    }
    if (ctx->peek() == QLatin1Char(':')) {
        return FormulaValue::makeError(QObject::tr("区域 %1:… 只能用作函数参数。").arg(identifier));
    }
    return referenceValue(identifier);
}

bool ReportFormulaEngine::parseArgument(ParseContext *ctx, QVector<FormulaValue> *values,
                                        bool *fromRange) const
{
    *fromRange = false;
    const int start = ctx->pos;
    int row1 = 0;
    int col1 = 0;
    if (readReference(ctx, &row1, &col1) && ctx->match(QLatin1Char(':'))) {
        int row2 = 0;
        int col2 = 0;
        if (!readReference(ctx, &row2, &col2)) {
            values->append(FormulaValue::makeError(QObject::tr("区域的终点写法不对。")));
            return false;
        }
        const QChar next = ctx->peek();
        if (next == QLatin1Char(',') || next == QLatin1Char(')')) {
            *fromRange = true;
            for (int row = qMin(row1, row2); row <= qMax(row1, row2); ++row) {
                for (int col = qMin(col1, col2); col <= qMax(col1, col2); ++col) {
                    values->append(m_cells == nullptr ? FormulaValue::makeMissing()
                                                      : m_cells->cellValue(row, col));
                }
            }
            return true;
        }
        values->append(FormulaValue::makeError(QObject::tr("区域不能参与运算。")));
        return false;
    }
    ctx->pos = start;
    values->append(scalar(parseComparison(ctx)));
    return values->last().kind != Kind::Error || ctx->peek() == QLatin1Char(',')
           || ctx->peek() == QLatin1Char(')');
}

FormulaValue ReportFormulaEngine::parseFunctionCall(ParseContext *ctx, const QString &name) const
{
    /* 每个参数一组值：普通参数一个值，区域是区域内每个单元格的值。 */
    QVector<QVector<FormulaValue> > args;
    QVector<bool> ranges;
    if (!ctx->match(QLatin1Char(')'))) {
        for (;;) {
            QVector<FormulaValue> values;
            bool fromRange = false;
            if (!parseArgument(ctx, &values, &fromRange)) {
                return values.isEmpty() ? FormulaValue::makeError(QObject::tr("参数写法不对。"))
                                        : values.last();
            }
            args.append(values);
            ranges.append(fromRange);
            if (ctx->match(QLatin1Char(','))) {
                continue;
            }
            if (ctx->match(QLatin1Char(')'))) {
                break;
            }
            return FormulaValue::makeError(QObject::tr("%1 缺少右括号。").arg(name));
        }
    }

    const QStringList alternatives = unsupportedFunctionsWithAlternatives();
    for (int i = 0; i < alternatives.size(); ++i) {
        if (alternatives.at(i).startsWith(name + QObject::tr("："))) {
            return FormulaValue::makeError(alternatives.at(i));
        }
    }

    /* 统计类函数：区域里的空白跳过；缺数、错误让结果成为缺数、错误，报表不拿残缺数据出数。 */
    if (name == QLatin1String("SUM") || name == QLatin1String("AVERAGE")
        || name == QLatin1String("MAX") || name == QLatin1String("MIN")
        || name == QLatin1String("COUNT")) {
        if (args.isEmpty()) {
            return argumentCountError(name);
        }
        const bool count = name == QLatin1String("COUNT");
        double total = 0.0;
        double best = 0.0;
        int numbers = 0;
        FormulaValue problem;
        bool hasProblem = false;
        for (int i = 0; i < args.size(); ++i) {
            for (int j = 0; j < args.at(i).size(); ++j) {
                const FormulaValue &value = args.at(i).at(j);
                if (value.kind == Kind::Blank) {
                    continue;
                }
                if (value.kind != Kind::Number) {
                    if (!hasProblem || value.kind == Kind::Error) {
                        problem = value;
                        hasProblem = true;
                    }
                    continue;
                }
                total += value.number;
                if (numbers == 0 || (name == QLatin1String("MAX") && value.number > best)
                    || (name == QLatin1String("MIN") && value.number < best)) {
                    best = value.number;
                }
                ++numbers;
            }
        }
        if (count) {
            return FormulaValue::makeNumber(static_cast<double>(numbers));
        }
        if (hasProblem) {
            return problem;
        }
        if (name == QLatin1String("SUM")) {
            return FormulaValue::makeNumber(total);
        }
        if (numbers == 0) {
            return name == QLatin1String("AVERAGE")
                       ? FormulaValue::makeError(QObject::tr("AVERAGE 没有可平均的数。"))
                       : FormulaValue::makeNumber(0.0);
        }
        return name == QLatin1String("AVERAGE")
                   ? FormulaValue::makeNumber(total / static_cast<double>(numbers))
                   : FormulaValue::makeNumber(best);
    }

    /* 其余函数的参数都是单个值，区域不能用。 */
    QVector<FormulaValue> values;
    for (int i = 0; i < args.size(); ++i) {
        if (ranges.at(i)) {
            return FormulaValue::makeError(QObject::tr("%1 的参数不能是区域。").arg(name));
        }
        values.append(args.at(i).first());
    }

    if (name == QLatin1String("ISERROR")) {
        if (values.size() != 1) {
            return argumentCountError(name);
        }
        return FormulaValue::makeNumber(values.at(0).isNumber() ? 0.0 : 1.0);
    }
    if (name == QLatin1String("IF")) {
        if (values.size() < 2 || values.size() > 3) {
            return argumentCountError(name);
        }
        if (!values.at(0).isNumber()) {
            return values.at(0);
        }
        if (values.at(0).number != 0.0) {
            return values.at(1);
        }
        return values.size() == 3 ? values.at(2) : FormulaValue::makeNumber(0.0);
    }
    if (name == QLatin1String("AND") || name == QLatin1String("OR")) {
        if (values.isEmpty()) {
            return argumentCountError(name);
        }
        bool result = name == QLatin1String("AND");
        for (int i = 0; i < values.size(); ++i) {
            if (!values.at(i).isNumber()) {
                return values.at(i);
            }
            const bool truth = values.at(i).number != 0.0;
            result = name == QLatin1String("AND") ? (result && truth) : (result || truth);
        }
        return FormulaValue::makeNumber(result ? 1.0 : 0.0);
    }

    const bool unary = name == QLatin1String("NOT") || name == QLatin1String("ABS")
                       || name == QLatin1String("SQRT");
    const bool binary = name == QLatin1String("ROUND") || name == QLatin1String("POWER")
                        || name == QLatin1String("MOD");
    if (!unary && !binary) {
        return FormulaValue::makeError(QObject::tr("未知函数：%1").arg(name));
    }
    if (values.size() != (unary ? 1 : 2)) {
        return argumentCountError(name);
    }
    for (int i = 0; i < values.size(); ++i) {
        if (!values.at(i).isNumber()) {
            return values.at(i);
        }
    }
    const double a = values.at(0).number;
    if (name == QLatin1String("NOT")) {
        return FormulaValue::makeNumber(a == 0.0 ? 1.0 : 0.0);
    }
    if (name == QLatin1String("ABS")) {
        return FormulaValue::makeNumber(std::fabs(a));
    }
    if (name == QLatin1String("SQRT")) {
        return a < 0.0 ? FormulaValue::makeError(QObject::tr("SQRT 的参数为负。"))
                       : FormulaValue::makeNumber(std::sqrt(a));
    }
    const double b = values.at(1).number;
    if (name == QLatin1String("ROUND")) {
        return FormulaValue::makeNumber(roundReportNumber(a, static_cast<int>(std::trunc(b))));
    }
    if (name == QLatin1String("POWER")) {
        const double result = std::pow(a, b);
        return std::isfinite(result) ? FormulaValue::makeNumber(result)
                                     : FormulaValue::makeError(QObject::tr("乘方结果无效。"));
    }
    /* MOD：结果与除数同号，与 Excel 一致；不截成整数。 */
    if (b == 0.0) {
        return FormulaValue::makeError(QObject::tr("MOD 的除数为零。"));
    }
    return FormulaValue::makeNumber(a - b * std::floor(a / b));
}

} // namespace report
} // namespace arp
