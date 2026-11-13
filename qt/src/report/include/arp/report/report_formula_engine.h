#ifndef ARP_REPORT_REPORT_FORMULA_ENGINE_H
#define ARP_REPORT_REPORT_FORMULA_ENGINE_H

#include <QString>
#include <QStringList>
#include <QVector>

namespace arp {
namespace report {

/*
 * 公式的取值。Missing 是缺数（历史没有数据、引用空单元格），Error 是公式本身算不出
 * （语法错、除数为零、循环引用）。两者在运行显示里都是 kMissingDisplay，ISERROR 对两者都为真。
 * Blank 只出现在区域里：空单元格和非数字文字，SUM 等函数跳过它，与 Excel 一致。
 */
struct FormulaValue {
    enum class Kind { Number, Missing, Error, Blank };

    Kind kind;
    double number;
    QString message;

    FormulaValue();

    static FormulaValue makeNumber(double value);
    static FormulaValue makeMissing();
    static FormulaValue makeError(const QString &message);
    static FormulaValue makeBlank();

    bool isNumber() const { return kind == Kind::Number; }
};

/* 公式取单元格值的来源。行列从 0 起。 */
class FormulaCellSource {
public:
    virtual ~FormulaCellSource();
    /* 单元格的值：数字、缺数、错误，或空白（空单元格、非数字文字）。 */
    virtual FormulaValue cellValue(int row, int col) = 0;
};

/*
 * Excel 97 风格的公式子集。每次 evaluate 直接按递归下降求值，不缓存；
 * 缓存与循环引用检测由 FormulaCellSource 的实现负责（见 ReportFormulaSheet）。
 *
 * 运算符优先级从高到低：负号、^、* /、+ -、比较（= <> < > <= >=，结果为 1 或 0）。
 * 引用：A1、$A$1，区域 A1:B3 只能作函数参数。
 */
class ReportFormulaEngine {
public:
    explicit ReportFormulaEngine(FormulaCellSource *cells);

    FormulaValue evaluate(const QString &expression) const;

    static QStringList supportedFunctions();
    static QStringList unsupportedFunctionsWithAlternatives();

private:
    struct ParseContext;

    FormulaValue parseComparison(ParseContext *ctx) const;
    FormulaValue parseAdditive(ParseContext *ctx) const;
    FormulaValue parseTerm(ParseContext *ctx) const;
    FormulaValue parsePower(ParseContext *ctx) const;
    FormulaValue parseUnary(ParseContext *ctx) const;
    FormulaValue parsePrimary(ParseContext *ctx) const;
    FormulaValue parseFunctionCall(ParseContext *ctx, const QString &name) const;
    FormulaValue referenceValue(const QString &reference) const;
    bool parseArgument(ParseContext *ctx, QVector<FormulaValue> *values, bool *fromRange) const;
    bool readReference(ParseContext *ctx, int *row, int *col) const;

    FormulaCellSource *m_cells;
};

} // namespace report
} // namespace arp

#endif
