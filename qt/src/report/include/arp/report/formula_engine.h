#ifndef ARP_REPORT_FORMULA_ENGINE_H
#define ARP_REPORT_FORMULA_ENGINE_H

#include "arp/report/export.h"
#include "arp/calc/value.h"

#include <QHash>
#include <QString>
#include <QStringList>

#include <memory>

namespace arp {

namespace calc {
class Engine;
struct ExcelTranslation;
}

namespace report {

/*
 * 公式的取值，就是计算引擎的值：数、缺数（Missing）、错误（Error）、空白（Blank，只在区域里）。
 * 缺数和错误在运行显示里都是 kMissingDisplay，ISERROR 对两者都为真。
 */
typedef calc::Value FormulaValue;

/* 公式取单元格值的来源。行列从 0 起。 */
class ARP_REPORT_EXPORT FormulaCellSource {
public:
    virtual ~FormulaCellSource();
    /* 单元格的值：数、缺数、错误，或空白（空单元格、非数字文字）。 */
    virtual FormulaValue cellValue(int row, int col) = 0;
    /* 文档实际边界（>= 0 时区域引用先裁剪到文档范围再展开；默认 -1 表示未限定）。 */
    virtual int rowCount() const;
    virtual int colCount() const;
};

/*
 * 报表公式：Excel 97 写法（=SUM(A1:B3)*2），由 arp_calc 翻译成 Lua 后在它的沙箱里执行，
 * 函数库与计算量共用一份（见 qt/src/calc/README.md）。每个不同的公式只编译一次。
 * 求值前先向 FormulaCellSource 取齐公式引用的单元格和区域，再执行一次；
 * 所以引用其他公式单元格时的递归发生在取值一侧（FormulaSheet 负责缓存和循环引用检测），
 * Lua 执行不会嵌套。
 */
class ARP_REPORT_EXPORT FormulaEngine {
public:
    explicit FormulaEngine(FormulaCellSource *cells);
    ~FormulaEngine();

    FormulaValue evaluate(const QString &expression);

    static QStringList supportedFunctions();
    static QStringList unsupportedFunctionsWithAlternatives();

private:
    FormulaEngine(const FormulaEngine &) = delete;
    FormulaEngine &operator=(const FormulaEngine &) = delete;

    struct Compiled;

    const Compiled &compiled(const QString &expression);

    FormulaCellSource *m_cells;
    std::unique_ptr<calc::Engine> m_engine;
    QHash<QString, std::shared_ptr<Compiled> > m_compiled;
};

} // namespace report
} // namespace arp

#endif
