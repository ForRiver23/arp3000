#include "report_formula.h"

#include <QChar>
#include <QtMath>

namespace arp {
namespace report {

struct ReportFormulaEngine::ParseContext {
    const QString *text;
    int pos;
    QString error;
};

ReportFormulaEngine::ReportFormulaEngine(const QHash<QString, ReportCell> *cells)
    : m_cells(cells)
{
}

QStringList ReportFormulaEngine::supportedFunctions()
{
    return QStringList()
        << QLatin1String("SUM")
        << QLatin1String("AVERAGE")
        << QLatin1String("MAX")
        << QLatin1String("MIN")
        << QLatin1String("COUNT")
        << QLatin1String("IF")
        << QLatin1String("ROUND")
        << QLatin1String("ABS")
        << QLatin1String("AND")
        << QLatin1String("OR")
        << QLatin1String("NOT")
        << QLatin1String("SQRT")
        << QLatin1String("POWER")
        << QLatin1String("MOD");
}

QStringList ReportFormulaEngine::unsupportedFunctionsWithAlternatives()
{
    return QStringList()
        << QString::fromUtf8("IFERROR: use IF(ISERROR(expr), fallback, expr)")
        << QString::fromUtf8("SUMIFS: use SUM(IF(...)) with supported IF, or split into multiple SUM ranges")
        << QString::fromUtf8("COUNTIFS: use COUNT with IF conditions")
        << QString::fromUtf8("AVERAGEIFS: use AVERAGE on a filtered helper column");
}

void ReportFormulaEngine::skipSpaces(ParseContext *ctx) const
{
    while (ctx->pos < ctx->text->size() && ctx->text->at(ctx->pos).isSpace()) {
        ++ctx->pos;
    }
}

bool ReportFormulaEngine::match(ParseContext *ctx, QChar ch) const
{
    skipSpaces(ctx);
    if (ctx->pos < ctx->text->size() && ctx->text->at(ctx->pos) == ch) {
        ++ctx->pos;
        return true;
    }
    return false;
}

QString ReportFormulaEngine::readIdentifier(ParseContext *ctx) const
{
    skipSpaces(ctx);
    const int start = ctx->pos;
    while (ctx->pos < ctx->text->size()) {
        const QChar ch = ctx->text->at(ctx->pos);
        if (ch.isLetter() || ch.isDigit() || ch == QLatin1Char('_')) {
            ++ctx->pos;
        } else {
            break;
        }
    }
    return ctx->text->mid(start, ctx->pos - start);
}

double ReportFormulaEngine::readNumber(ParseContext *ctx, bool *ok) const
{
    skipSpaces(ctx);
    const int start = ctx->pos;
    bool seenDot = false;
    while (ctx->pos < ctx->text->size()) {
        const QChar ch = ctx->text->at(ctx->pos);
        if (ch.isDigit()) {
            ++ctx->pos;
        } else if (ch == QLatin1Char('.') && !seenDot) {
            seenDot = true;
            ++ctx->pos;
        } else {
            break;
        }
    }
    const QString token = ctx->text->mid(start, ctx->pos - start);
    if (token.isEmpty()) {
        if (ok != 0) {
            *ok = false;
        }
        return 0.0;
    }
    bool parsed = false;
    const double value = token.toDouble(&parsed);
    if (ok != 0) {
        *ok = parsed;
    }
    return value;
}

FormulaValue ReportFormulaEngine::evaluate(const QString &expression, QString *detailError) const
{
    QString body = expression.trimmed();
    if (body.startsWith(QLatin1Char('='))) {
        body = body.mid(1).trimmed();
    }
    ParseContext ctx;
    ctx.text = &body;
    ctx.pos = 0;
    const FormulaValue result = parseExpression(&ctx);
    skipSpaces(&ctx);
    if (ctx.pos < body.size()) {
        if (detailError != 0) {
            *detailError = QString::fromUtf8("Unexpected token at position %1").arg(ctx.pos);
        }
        return FormulaValue::makeMissing();
    }
  if (result.kind == FormulaValue::kError && detailError != 0) {
        *detailError = result.text;
    }
    return result;
}

FormulaValue ReportFormulaEngine::parseExpression(ParseContext *ctx) const
{
    FormulaValue value = parseTerm(ctx);
    while (true) {
        skipSpaces(ctx);
        if (ctx->pos >= ctx->text->size()) {
            break;
        }
        const QChar op = ctx->text->at(ctx->pos);
        if (op != QLatin1Char('+') && op != QLatin1Char('-')) {
            break;
        }
        ++ctx->pos;
        const FormulaValue rhs = parseTerm(ctx);
        if (value.kind == FormulaValue::kMissing || rhs.kind == FormulaValue::kMissing) {
            return FormulaValue::makeMissing();
        }
        if (value.kind == FormulaValue::kError) {
            return value;
        }
        if (rhs.kind == FormulaValue::kError) {
            return rhs;
        }
        if (op == QLatin1Char('+')) {
            value = FormulaValue::makeNumber(value.number + rhs.number);
        } else {
            value = FormulaValue::makeNumber(value.number - rhs.number);
        }
    }
    return value;
}

FormulaValue ReportFormulaEngine::parseTerm(ParseContext *ctx) const
{
    FormulaValue value = parseFactor(ctx);
    while (true) {
        skipSpaces(ctx);
        if (ctx->pos >= ctx->text->size()) {
            break;
        }
        const QChar op = ctx->text->at(ctx->pos);
        if (op != QLatin1Char('*') && op != QLatin1Char('/')) {
            break;
        }
        ++ctx->pos;
        const FormulaValue rhs = parseFactor(ctx);
        if (value.kind == FormulaValue::kMissing || rhs.kind == FormulaValue::kMissing) {
            return FormulaValue::makeMissing();
        }
        if (value.kind == FormulaValue::kError) {
            return value;
        }
        if (rhs.kind == FormulaValue::kError) {
            return rhs;
        }
        if (op == QLatin1Char('*')) {
            value = FormulaValue::makeNumber(value.number * rhs.number);
        } else {
            if (qFuzzyIsNull(rhs.number)) {
                return FormulaValue::makeMissing();
            }
            value = FormulaValue::makeNumber(value.number / rhs.number);
        }
    }
    return value;
}

FormulaValue ReportFormulaEngine::parseFactor(ParseContext *ctx) const
{
    skipSpaces(ctx);
    bool negative = false;
    if (match(ctx, QLatin1Char('-'))) {
        negative = true;
    } else if (match(ctx, QLatin1Char('+'))) {
        negative = false;
    }
    FormulaValue value = parsePrimary(ctx);
    if (negative) {
        if (value.kind == FormulaValue::kMissing) {
            return value;
        }
        if (value.kind == FormulaValue::kError) {
            return value;
        }
        value.number = -value.number;
    }
    return value;
}

FormulaValue ReportFormulaEngine::parsePrimary(ParseContext *ctx) const
{
    skipSpaces(ctx);
    if (match(ctx, QLatin1Char('('))) {
        const FormulaValue inner = parseExpression(ctx);
        if (!match(ctx, QLatin1Char(')'))) {
            ctx->error = QString::fromUtf8("Missing ')'");
            return FormulaValue::makeError(ctx->error);
        }
        return inner;
    }

    const int savedPos = ctx->pos;
    bool numberOk = false;
    const double number = readNumber(ctx, &numberOk);
    if (numberOk) {
        return FormulaValue::makeNumber(number);
    }
    ctx->pos = savedPos;

    QString identifier = readIdentifier(ctx);
    if (identifier.isEmpty()) {
        return FormulaValue::makeError(QString::fromUtf8("Expected number, cell or function"));
    }

    if (match(ctx, QLatin1Char('('))) {
        const QString upper = identifier.toUpper();
        const QStringList blocked;
        if (upper == QLatin1String("IFERROR") || upper == QLatin1String("SUMIFS")
            || upper == QLatin1String("COUNTIFS") || upper == QLatin1String("AVERAGEIFS")) {
            const QStringList alts = unsupportedFunctionsWithAlternatives();
            QString hint = upper + QString::fromUtf8(" is not supported.");
            for (int i = 0; i < alts.size(); ++i) {
                if (alts.at(i).startsWith(upper)) {
                    hint = alts.at(i);
                    break;
                }
            }
            return FormulaValue::makeError(hint);
        }
        const FormulaValue fnValue = parseFunction(ctx, upper);
        if (!match(ctx, QLatin1Char(')'))) {
            return FormulaValue::makeError(QString::fromUtf8("Missing ')' after function"));
        }
        return fnValue;
    }

    int row = 0;
    int col = 0;
    if (!ReportCell::parseCellRef(identifier, &row, &col)) {
        return FormulaValue::makeError(QString::fromUtf8("Bad cell reference: %1").arg(identifier));
    }
    const QString key = ReportCell::colLetter(col) + QString::number(row + 1);
    if (m_cells == 0 || !m_cells->contains(key)) {
        return FormulaValue::makeMissing();
    }
    const ReportCell cell = m_cells->value(key);
    if (cell.missing || cell.hasError) {
        return FormulaValue::makeMissing();
    }
    if (cell.cellType == kCellTypeFormula && !cell.formula.isEmpty()) {
        return evaluate(cell.formula, 0);
    }
    bool ok = false;
    const double v = cell.displayText.toDouble(&ok);
    if (!ok) {
        ok = cell.text.toDouble(&ok);
    }
    if (!ok) {
        return FormulaValue::makeMissing();
    }
    return FormulaValue::makeNumber(v);
}

QVector<FormulaValue> ReportFormulaEngine::parseArgList(ParseContext *ctx) const
{
    QVector<FormulaValue> args;
    skipSpaces(ctx);
    if (ctx->pos < ctx->text->size() && ctx->text->at(ctx->pos) == QLatin1Char(')')) {
        return args;
    }
    for (;;) {
        skipSpaces(ctx);
        const int mark = ctx->pos;
        QString token;
        while (ctx->pos < ctx->text->size()) {
            const QChar ch = ctx->text->at(ctx->pos);
            if (ch.isLetterOrNumber() || ch == QLatin1Char(':') || ch == QLatin1Char('_')) {
                token.append(ch);
                ++ctx->pos;
            } else {
                break;
            }
        }
        if (token.contains(QLatin1Char(':')) && parseRange(token, 0, 0, 0, 0)) {
            args += collectRangeValues(token);
        } else if (!token.isEmpty()) {
            int dummyRow = 0;
            int dummyCol = 0;
            if (ReportCell::parseCellRef(token, &dummyRow, &dummyCol)) {
                ctx->pos = mark;
                args.append(parseExpression(ctx));
            } else {
                ctx->pos = mark;
                args.append(parseExpression(ctx));
            }
        } else {
            ctx->pos = mark;
            args.append(parseExpression(ctx));
        }
        skipSpaces(ctx);
        if (ctx->pos >= ctx->text->size() || ctx->text->at(ctx->pos) != QLatin1Char(',')) {
            break;
        }
        ++ctx->pos;
    }
    return args;
}

FormulaValue ReportFormulaEngine::parseFunction(ParseContext *ctx, const QString &name) const
{
    const QVector<FormulaValue> args = parseArgList(ctx);

    if (name == QLatin1String("SUM")) {
        double total = 0.0;
        bool any = false;
        for (int i = 0; i < args.size(); ++i) {
            if (args.at(i).kind == FormulaValue::kMissing) {
                return FormulaValue::makeMissing();
            }
            if (args.at(i).kind == FormulaValue::kError) {
                return args.at(i);
            }
            total += args.at(i).number;
            any = true;
        }
        return any ? FormulaValue::makeNumber(total) : FormulaValue::makeNumber(0.0);
    }
    if (name == QLatin1String("AVERAGE")) {
        double total = 0.0;
        int count = 0;
        for (int i = 0; i < args.size(); ++i) {
            if (args.at(i).kind == FormulaValue::kMissing) {
                return FormulaValue::makeMissing();
            }
            if (args.at(i).kind == FormulaValue::kError) {
                return args.at(i);
            }
            total += args.at(i).number;
            ++count;
        }
        if (count == 0) {
            return FormulaValue::makeMissing();
        }
        return FormulaValue::makeNumber(total / static_cast<double>(count));
    }
    if (name == QLatin1String("MAX") || name == QLatin1String("MIN")) {
        bool any = false;
        double result = 0.0;
        for (int i = 0; i < args.size(); ++i) {
            if (args.at(i).kind == FormulaValue::kMissing) {
                return FormulaValue::makeMissing();
            }
            if (args.at(i).kind == FormulaValue::kError) {
                return args.at(i);
            }
            if (!any) {
                result = args.at(i).number;
                any = true;
            } else if (name == QLatin1String("MAX")) {
                if (args.at(i).number > result) {
                    result = args.at(i).number;
                }
            } else if (args.at(i).number < result) {
                result = args.at(i).number;
            }
        }
        return any ? FormulaValue::makeNumber(result) : FormulaValue::makeMissing();
    }
    if (name == QLatin1String("COUNT")) {
        int count = 0;
        for (int i = 0; i < args.size(); ++i) {
            if (args.at(i).kind == FormulaValue::kNumber) {
                ++count;
            }
        }
        return FormulaValue::makeNumber(static_cast<double>(count));
    }
    if (name == QLatin1String("IF")) {
        if (args.size() < 3) {
            return FormulaValue::makeError(QString::fromUtf8("IF needs 3 arguments"));
        }
        if (args.at(0).kind == FormulaValue::kMissing || args.at(1).kind == FormulaValue::kMissing
            || args.at(2).kind == FormulaValue::kMissing) {
            return FormulaValue::makeMissing();
        }
        const bool cond = !qFuzzyIsNull(args.at(0).number);
        return cond ? args.at(1) : args.at(2);
    }
    if (name == QLatin1String("ROUND")) {
        if (args.isEmpty()) {
            return FormulaValue::makeMissing();
        }
        if (args.at(0).kind == FormulaValue::kMissing) {
            return FormulaValue::makeMissing();
        }
        int digits = 0;
        if (args.size() > 1 && args.at(1).kind == FormulaValue::kNumber) {
            digits = static_cast<int>(args.at(1).number);
        }
        const double factor = qPow(10.0, static_cast<double>(digits));
        return FormulaValue::makeNumber(qRound(args.at(0).number * factor) / factor);
    }
    if (name == QLatin1String("ABS")) {
        if (args.isEmpty() || args.at(0).kind == FormulaValue::kMissing) {
            return FormulaValue::makeMissing();
        }
        return FormulaValue::makeNumber(qAbs(args.at(0).number));
    }
    if (name == QLatin1String("AND")) {
        for (int i = 0; i < args.size(); ++i) {
            if (args.at(i).kind == FormulaValue::kMissing) {
                return FormulaValue::makeMissing();
            }
            if (qFuzzyIsNull(args.at(i).number)) {
                return FormulaValue::makeNumber(0.0);
            }
        }
        return FormulaValue::makeNumber(1.0);
    }
    if (name == QLatin1String("OR")) {
        for (int i = 0; i < args.size(); ++i) {
            if (args.at(i).kind == FormulaValue::kNumber && !qFuzzyIsNull(args.at(i).number)) {
                return FormulaValue::makeNumber(1.0);
            }
        }
        return FormulaValue::makeNumber(0.0);
    }
    if (name == QLatin1String("NOT")) {
        if (args.isEmpty() || args.at(0).kind == FormulaValue::kMissing) {
            return FormulaValue::makeMissing();
        }
        return FormulaValue::makeNumber(qFuzzyIsNull(args.at(0).number) ? 1.0 : 0.0);
    }
    if (name == QLatin1String("SQRT")) {
        if (args.isEmpty() || args.at(0).kind == FormulaValue::kMissing) {
            return FormulaValue::makeMissing();
        }
        if (args.at(0).number < 0.0) {
            return FormulaValue::makeMissing();
        }
        return FormulaValue::makeNumber(qSqrt(args.at(0).number));
    }
    if (name == QLatin1String("POWER")) {
        if (args.size() < 2) {
            return FormulaValue::makeMissing();
        }
        if (args.at(0).kind == FormulaValue::kMissing || args.at(1).kind == FormulaValue::kMissing) {
            return FormulaValue::makeMissing();
        }
        return FormulaValue::makeNumber(qPow(args.at(0).number, args.at(1).number));
    }
    if (name == QLatin1String("MOD")) {
        if (args.size() < 2) {
            return FormulaValue::makeMissing();
        }
        if (args.at(1).kind == FormulaValue::kNumber && qFuzzyIsNull(args.at(1).number)) {
            return FormulaValue::makeMissing();
        }
        const qint64 a = static_cast<qint64>(args.at(0).number);
        const qint64 b = static_cast<qint64>(args.at(1).number);
        return FormulaValue::makeNumber(static_cast<double>(a % b));
    }

    return FormulaValue::makeError(QString::fromUtf8("Unknown function: %1").arg(name));
}

bool ReportFormulaEngine::parseRange(const QString &rangeRef, int *r1, int *c1, int *r2, int *c2) const
{
    const QStringList parts = rangeRef.split(QLatin1Char(':'));
    if (parts.size() != 2) {
        return false;
    }
    return ReportCell::parseCellRef(parts.at(0), r1, c1) && ReportCell::parseCellRef(parts.at(1), r2, c2);
}

QVector<FormulaValue> ReportFormulaEngine::collectRangeValues(const QString &rangeRef) const
{
    QVector<FormulaValue> values;
    int r1 = 0;
    int c1 = 0;
    int r2 = 0;
    int c2 = 0;
    if (!parseRange(rangeRef, &r1, &c1, &r2, &c2)) {
        return values;
    }
    if (r1 > r2) {
        qSwap(r1, r2);
    }
    if (c1 > c2) {
        qSwap(c1, c2);
    }
    for (int row = r1; row <= r2; ++row) {
        for (int col = c1; col <= c2; ++col) {
            const QString key = ReportCell::colLetter(col) + QString::number(row + 1);
            if (m_cells == 0 || !m_cells->contains(key)) {
                values.append(FormulaValue::makeMissing());
                continue;
            }
            const ReportCell cell = m_cells->value(key);
            if (cell.missing || cell.hasError) {
                values.append(FormulaValue::makeMissing());
                continue;
            }
            bool ok = false;
            const double v = cell.displayText.toDouble(&ok);
            if (!ok) {
                values.append(FormulaValue::makeMissing());
            } else {
                values.append(FormulaValue::makeNumber(v));
            }
        }
    }
    return values;
}

} // namespace report
} // namespace arp
