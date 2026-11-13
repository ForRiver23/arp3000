#ifndef ARP_REPORT_REPORT_FORMULA_ENGINE_H
#define ARP_REPORT_REPORT_FORMULA_ENGINE_H

#include "arp/report/report_cell.h"

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

namespace arp {
namespace report {

struct FormulaValue {
    enum Kind { kNumber, kMissing, kError, kText };

    Kind kind;
    double number;
    QString text;

    FormulaValue()
        : kind(kMissing)
        , number(0.0)
    {
    }

    static FormulaValue makeNumber(double v)
    {
        FormulaValue out;
        out.kind = kNumber;
        out.number = v;
        return out;
    }

    static FormulaValue makeMissing()
    {
        FormulaValue out;
        out.kind = kMissing;
        return out;
    }

    static FormulaValue makeError(const QString &message)
    {
        FormulaValue out;
        out.kind = kError;
        out.text = message;
        return out;
    }

    bool isNumeric() const { return kind == kNumber; }
};

class ReportFormulaEngine {
public:
    explicit ReportFormulaEngine(const QHash<QString, ReportCell> *cells);

    FormulaValue evaluate(const QString &expression, QString *detailError) const;

    static QStringList supportedFunctions();
    static QStringList unsupportedFunctionsWithAlternatives();

private:
    const QHash<QString, ReportCell> *m_cells;

    struct ParseContext;

    FormulaValue parseExpression(ParseContext *ctx) const;
    FormulaValue parseTerm(ParseContext *ctx) const;
    FormulaValue parseFactor(ParseContext *ctx) const;
    FormulaValue parsePrimary(ParseContext *ctx) const;
    FormulaValue parseFunction(ParseContext *ctx, const QString &name) const;

    QVector<FormulaValue> parseArgList(ParseContext *ctx) const;
    QVector<FormulaValue> collectRangeValues(const QString &rangeRef) const;
    bool parseRange(const QString &rangeRef, int *r1, int *c1, int *r2, int *c2) const;

    void skipSpaces(ParseContext *ctx) const;
    bool match(ParseContext *ctx, QChar ch) const;
    QString readIdentifier(ParseContext *ctx) const;
    double readNumber(ParseContext *ctx, bool *ok) const;
};

} // namespace report
} // namespace arp

#endif
