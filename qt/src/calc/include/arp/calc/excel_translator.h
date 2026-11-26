#ifndef ARP_CALC_EXCEL_TRANSLATOR_H
#define ARP_CALC_EXCEL_TRANSLATOR_H

#include "arp/calc/export.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace arp {
namespace calc {

/* 公式里引用的一个单元格或区域，行列从 0 起。单元格的 lastRow、lastCol 与 row、col 相同。 */
struct ExcelReference {
    int row = 0;
    int col = 0;
    int lastRow = 0;
    int lastCol = 0;
};

/*
 * 翻译结果。lua 是一段 Lua 语句块：`local C, R = ...` 后 `return __SCALAR(表达式)`，
 * 单元格引用写成 C[i]（对应 cells 第 i 项，从 1 起），区域写成 R[j]（对应 ranges 第 j 项）。
 * 执行时由调用方按 cells、ranges 的顺序把值传进去（Engine::execute）。
 * ok 为假时 error 是语法错误的原因，这个公式的值就是这个错误。
 */
struct ExcelTranslation {
    bool ok = false;
    QString lua;
    QList<ExcelReference> cells;
    QList<ExcelReference> ranges;
    QString error;
};

/*
 * 把 Excel 97 写法的公式翻译成 Lua，由 arp_calc 的公共函数库执行，语义与报表一致：
 *  - 运算符优先级从高到低：负号、%、^、* /、+ -、&、比较（= <> < > <= >=，结果 1 或 0）；
 *    运算符一律翻成函数调用（ADD、DIV、GT、CONCAT…），缺数与错误的传播、除数为零由函数库处理。
 *  - 字面量：数字、双引号文字（"" 转义）、TRUE / FALSE；引用：A1、$A$1；区域 A1:B3 只能作函数参数。
 *  - 函数：常用 Excel 97 统计、条件汇总、数学、三角、查表与文本函数（见 supportedFunctions）。
 *    不支持的 IFERROR、SUMIFS、COUNTIFS、AVERAGEIFS 和未知函数翻成返回错误的调用，
 *    所以 ISERROR(FOO(1)) 仍是 1。
 */
class ARP_CALC_EXPORT ExcelTranslator {
public:
    static ExcelTranslation translate(const QString &formula);

    /* 「字母在前、数字在后」的单元格引用：A1、ab12。列最多 3 个字母、行最多 7 位。 */
    static bool parseCellRef(const QString &ref, int *row, int *col);

    static QStringList supportedFunctions();
    /* 不支持的函数及替代写法，「IFERROR：…」这样以函数名开头。 */
    static QStringList unsupportedFunctionsWithAlternatives();
};

} // namespace calc
} // namespace arp

#endif
