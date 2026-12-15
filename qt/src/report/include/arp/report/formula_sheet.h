#ifndef ARP_REPORT_FORMULA_SHEET_H
#define ARP_REPORT_FORMULA_SHEET_H

#include "arp/report/export.h"
#include "arp/report/formula_engine.h"

#include <QVector>

namespace arp {
namespace report {

class Document;

/*
 * 把一张报表的全部公式单元格算出来。每个单元格只算一次（缓存），
 * 循环引用（A1=B1、B1=A1）和过深的引用链得到错误，不会无限递归。
 *
 * 单元格取值：信号单元格取运行结果 runValue（不是舍入后的显示文字），没有结果是缺数；
 * 文本和数值单元格的内容能解析成数字就是数字，否则是空白；时间单元格是空白；
 * 表格以外的单元格是空白。直接引用空白得到缺数，区域里的空白被统计函数跳过。
 */
class ARP_REPORT_EXPORT FormulaSheet : public FormulaCellSource {
public:
    explicit FormulaSheet(Document *document);

    /* 结果写回公式单元格的 runValue、displayText、missing、hasError、runMessage。 */
    void evaluateAll();

    FormulaValue cellValue(int row, int col) override;
    int rowCount() const override;
    int colCount() const override;

private:
    FormulaSheet(const FormulaSheet &) = delete;
    FormulaSheet &operator=(const FormulaSheet &) = delete;

    enum class State { Pending, Running, Done };

    FormulaValue evaluateFormula(int row, int col);

    Document *m_document;
    FormulaEngine m_engine;
    QVector<State> m_states;
    QVector<FormulaValue> m_results;
    QVector<int> m_overflowDepth;
    QVector<FormulaValue> m_overflowErrors;
    int m_depth;
    bool m_hitDepthOverflow;
};

} // namespace report
} // namespace arp

#endif
