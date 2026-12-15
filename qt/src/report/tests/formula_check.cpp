/*
 * arp_report_formula_check：公式引擎与整表求值的自检。不连数据库，不建界面。
 * 覆盖：运算优先级与比较、文本数字单元格、区域、缺数与错误的传播、ISERROR、
 * MOD 除数为零不崩溃、Excel 式舍入、单元格引用写法、循环引用和长引用链。
 */

#include "arp/core/cli.h"
#include "arp/report/cell.h"
#include "arp/report/constants.h"
#include "arp/report/document.h"
#include "arp/report/formula_engine.h"
#include "arp/report/formula_sheet.h"

#include <QCoreApplication>
#include <QHash>
#include <QString>
#include <QTextStream>

#include <cmath>
#include <cstdio>

namespace {

using arp::report::FormulaValue;
using arp::report::Cell;
using arp::report::Document;
using arp::report::FormulaEngine;
using arp::report::FormulaSheet;

const char kProgram[] = "arp_report_formula_check";

int g_failures = 0;
int g_checks = 0;

QTextStream &errorStream()
{
    static QTextStream stream(stderr);
    stream.setCodec("UTF-8");
    return stream;
}

void expect(bool condition, const QString &what)
{
    ++g_checks;
    if (!condition) {
        errorStream() << kProgram << QStringLiteral(": 失败：") << what << "\n";
        errorStream().flush();
        ++g_failures;
    }
}

/* 用一张散列表当单元格来源，键是 "A1" 这样的引用。 */
class MapSource : public arp::report::FormulaCellSource {
public:
    QHash<QString, FormulaValue> values;

    FormulaValue cellValue(int row, int col) override
    {
        const QString key = Cell::colLetter(col) + QString::number(row + 1);
        return values.contains(key) ? values.value(key) : FormulaValue::makeBlank();
    }
};

void expectNumber(FormulaEngine *engine, const QString &formula, double expected)
{
    const FormulaValue value = engine->evaluate(formula);
    expect(value.isNumber() && std::fabs(value.number - expected) < 1e-9,
           QStringLiteral("%1 应为 %2，实际 %3 %4")
               .arg(formula)
               .arg(expected)
               .arg(value.number)
               .arg(value.message));
}

void expectKind(FormulaEngine *engine, const QString &formula, FormulaValue::Kind kind)
{
    const FormulaValue value = engine->evaluate(formula);
    expect(value.kind == kind, QStringLiteral("%1 的结果类别不对：%2 %3")
                                   .arg(formula)
                                   .arg(static_cast<int>(value.kind))
                                   .arg(value.message));
}

void checkOperators()
{
    MapSource source;
    FormulaEngine engine(&source);
    expectNumber(&engine, QStringLiteral("=1+2*3"), 7.0);
    expectNumber(&engine, QStringLiteral("=(1+2)*3"), 9.0);
    expectNumber(&engine, QStringLiteral("=10/4"), 2.5);
    expectNumber(&engine, QStringLiteral("=-2^2"), 4.0);
    expectNumber(&engine, QStringLiteral("=2^3^2"), 64.0);
    expectNumber(&engine, QStringLiteral("=1.5e3+1"), 1501.0);
    expectNumber(&engine, QStringLiteral("=1<2"), 1.0);
    expectNumber(&engine, QStringLiteral("=2<>2"), 0.0);
    expectNumber(&engine, QStringLiteral("=3>=3"), 1.0);
    expectNumber(&engine, QStringLiteral("=0.1+0.2=0.3"), 1.0);
    expectNumber(&engine, QStringLiteral("=1+1>1"), 1.0);
    expectKind(&engine, QStringLiteral("=1/0"), FormulaValue::Kind::Error);
    expectKind(&engine, QStringLiteral("=1+"), FormulaValue::Kind::Error);
    expectKind(&engine, QStringLiteral("=(1+2"), FormulaValue::Kind::Error);
    expectKind(&engine, QStringLiteral("=1 2"), FormulaValue::Kind::Error);
    expectKind(&engine, QStringLiteral("="), FormulaValue::Kind::Error);
}

void checkFunctions()
{
    MapSource source;
    source.values.insert(QStringLiteral("A1"), FormulaValue::makeNumber(1.0));
    source.values.insert(QStringLiteral("A2"), FormulaValue::makeNumber(2.0));
    source.values.insert(QStringLiteral("A3"), FormulaValue::makeNumber(3.0));
    source.values.insert(QStringLiteral("B1"), FormulaValue::makeMissing());
    source.values.insert(QStringLiteral("C1"), FormulaValue::makeNumber(150.0));
    FormulaEngine engine(&source);

    expectNumber(&engine, QStringLiteral("=SUM(A1:A3)"), 6.0);
    expectNumber(&engine, QStringLiteral("=SUM(A3:A1)"), 6.0);
    expectNumber(&engine, QStringLiteral("=SUM(A1:A5)"), 6.0);
    expectNumber(&engine, QStringLiteral("=sum($A$1:A3, 4)"), 10.0);
    expectNumber(&engine, QStringLiteral("=AVERAGE(A1:A3)"), 2.0);
    expectNumber(&engine, QStringLiteral("=MAX(A1:A3)"), 3.0);
    expectNumber(&engine, QStringLiteral("=MIN(A1:A3,0.5)"), 0.5);
    expectNumber(&engine, QStringLiteral("=COUNT(A1:A3,B1)"), 3.0);
    expectKind(&engine, QStringLiteral("=SUM(A1:B1)"), FormulaValue::Kind::Missing);
    expectKind(&engine, QStringLiteral("=B1+1"), FormulaValue::Kind::Missing);
    expectKind(&engine, QStringLiteral("=D9+1"), FormulaValue::Kind::Missing);
    expectNumber(&engine, QStringLiteral("=ISERROR(B1)"), 1.0);
    expectNumber(&engine, QStringLiteral("=ISERROR(1/0)"), 1.0);
    expectNumber(&engine, QStringLiteral("=ISERROR(A1)"), 0.0);
    expectNumber(&engine, QStringLiteral("=IF(ISERROR(B1),0,B1)"), 0.0);
    expectNumber(&engine, QStringLiteral("=IF(C1>100,1,2)"), 1.0);
    expectNumber(&engine, QStringLiteral("=IF(C1<100,1)"), 0.0);
    expectNumber(&engine, QStringLiteral("=IF(A1=1,A2,B1)"), 2.0);
    expectNumber(&engine, QStringLiteral("=AND(A1,A2>1)"), 1.0);
    expectNumber(&engine, QStringLiteral("=OR(0,A1>5)"), 0.0);
    expectNumber(&engine, QStringLiteral("=NOT(0)"), 1.0);
    expectNumber(&engine, QStringLiteral("=ABS(-2.5)"), 2.5);
    expectNumber(&engine, QStringLiteral("=SQRT(16)"), 4.0);
    expectNumber(&engine, QStringLiteral("=POWER(2,10)"), 1024.0);
    expectNumber(&engine, QStringLiteral("=MOD(-5,3)"), 1.0);
    expectNumber(&engine, QStringLiteral("=MOD(5.5,2)"), 1.5);
    expectKind(&engine, QStringLiteral("=MOD(5,0)"), FormulaValue::Kind::Error);
    expectKind(&engine, QStringLiteral("=MOD(5,B1)"), FormulaValue::Kind::Missing);
    expectNumber(&engine, QStringLiteral("=ROUND(-2.5,0)"), -3.0);
    expectNumber(&engine, QStringLiteral("=ROUND(2.675,2)"), 2.68);
    expectNumber(&engine, QStringLiteral("=ROUND(3000000000.5,0)"), 3000000001.0);
    expectNumber(&engine, QStringLiteral("=ROUND(1234,-2)"), 1200.0);
    expectKind(&engine, QStringLiteral("=SQRT(-1)"), FormulaValue::Kind::Error);
    expectKind(&engine, QStringLiteral("=ROUND(1)"), FormulaValue::Kind::Error);
    expectKind(&engine, QStringLiteral("=A1:A3"), FormulaValue::Kind::Error);
    expectKind(&engine, QStringLiteral("=ABS(A1:A3)"), FormulaValue::Kind::Error);
    expectKind(&engine, QStringLiteral("=SUM(A1:A3"), FormulaValue::Kind::Error);
    expectKind(&engine, QStringLiteral("=FOO(1)"), FormulaValue::Kind::Error);
    /* 公式在计算引擎的沙箱里执行：翻译只认 Excel 写法，碰不到 Lua 的库和内部函数。 */
    expectKind(&engine, QStringLiteral("=OS(1)"), FormulaValue::Kind::Error);
    expectKind(&engine, QStringLiteral("=__SCALAR(1)"), FormulaValue::Kind::Error);
    expectKind(&engine, QStringLiteral("=A1+\"x\""), FormulaValue::Kind::Error);
    expectNumber(&engine, QStringLiteral("=SUM(A1:A3000)"), 6.0);
    const FormulaValue iferror = engine.evaluate(QStringLiteral("=IFERROR(B1,0)"));
    expect(iferror.kind == FormulaValue::Kind::Error && iferror.message.contains(QStringLiteral("ISERROR")),
           QStringLiteral("IFERROR 不支持，并提示用 IF(ISERROR(...))"));
}

void checkReferences()
{
    int row = -1;
    int col = -1;
    expect(Cell::parseCellRef(QStringLiteral("AB12"), &row, &col) && row == 11 && col == 27,
           QStringLiteral("AB12 是第 12 行第 28 列"));
    expect(Cell::parseCellRef(QStringLiteral("a1"), &row, &col) && row == 0 && col == 0,
           QStringLiteral("小写 a1 可用"));
    expect(!Cell::parseCellRef(QStringLiteral("1A"), &row, &col), QStringLiteral("1A 不是引用"));
    expect(!Cell::parseCellRef(QStringLiteral("A1B2"), &row, &col), QStringLiteral("A1B2 不是引用"));
    expect(!Cell::parseCellRef(QStringLiteral("A0"), &row, &col), QStringLiteral("A0 不是引用"));
    expect(!Cell::parseCellRef(QStringLiteral("ABCD1"), &row, &col),
           QStringLiteral("四个字母的列不是引用"));
    expect(!Cell::parseCellRef(QStringLiteral("A12345678"), &row, &col),
           QStringLiteral("八位行号不是引用"));
    expect(arp::report::formatReportNumber(2.5, 0) == QStringLiteral("2"),
           QStringLiteral("NS3000-S 截断显示：2.5 保留 0 位显示 2"));
    expect(arp::report::formatReportNumber(2.675, 2) == QStringLiteral("2.67"),
           QStringLiteral("NS3000-S 截断显示：2.675 保留两位显示 2.67"));
    expect(arp::report::formatReportNumber(45.8, 2) == QStringLiteral("45.80"),
           QStringLiteral("15 位有效数字规整避免 45.8 被截成 45.79"));
    expect(arp::report::formatReportNumber(-0.004, 2) == QStringLiteral("0.00"),
           QStringLiteral("-0.004 保留两位显示 0.00，不带负号"));
    expect(arp::report::formatReportNumber(12.0, 0) == QStringLiteral("12"),
           QStringLiteral("小数位 0 显示整数"));
    /* RPT-05 回归：超 15 位有效数字的大整数截断不因 double 舍入进位，极大浮点数 10 位小数截断不溢出为 Inf。 */
    expect(arp::report::formatReportNumber(99999999999999.9, 0) == QStringLiteral("99999999999999"),
           QStringLiteral("RPT-05：99999999999999.9 保留 0 位向零截断不进位成 100000000000000"));
    expect(std::isfinite(arp::report::truncateReportNumber(1e305, 10)),
           QStringLiteral("RPT-05：1e305 截断 10 位小数不发生 10^10 乘法溢出"));
    expect(std::fabs(arp::report::roundReportNumber(2.5, 0) - 3.0) < 1e-9
               && std::fabs(arp::report::roundReportNumber(2.675, 2) - 2.68) < 1e-9,
           QStringLiteral("Excel 舍入工具 roundReportNumber 保持半数远离零"));
}

Cell &setText(Document *doc, int row, int col, const QString &text)
{
    Cell &cell = doc->cellAt(row, col);
    cell.cellType = arp::report::kCellTypeText;
    cell.text = text;
    return cell;
}

Cell &setFormula(Document *doc, int row, int col, const QString &formula)
{
    Cell &cell = doc->cellAt(row, col);
    cell.cellType = arp::report::kCellTypeFormula;
    cell.formula = formula;
    return cell;
}

void checkSheet()
{
    Document doc;
    doc.setRowCount(10);
    doc.setColCount(6);
    /* 旧实现把 "5" 读成 0、把 "0" 读成缺数（toDouble 的结果赋给了 bool）。 */
    setText(&doc, 0, 0, QStringLiteral("5"));
    setText(&doc, 1, 0, QStringLiteral("0"));
    setText(&doc, 2, 0, QStringLiteral("备注"));
    setFormula(&doc, 0, 1, QStringLiteral("=A1+1"));
    setFormula(&doc, 1, 1, QStringLiteral("=A2+1"));
    setFormula(&doc, 2, 1, QStringLiteral("=SUM(A1:A3)"));
    setFormula(&doc, 3, 1, QStringLiteral("=SUM(B1:B3)"));
    setFormula(&doc, 4, 1, QStringLiteral("=A3+1"));
    /* 信号单元格用运行结果的原值，不用舍入后的显示文字。 */
    Cell &signal = doc.cellAt(5, 0);
    signal.cellType = arp::report::kCellTypeSignal;
    signal.hasRunValue = true;
    signal.runValue = 1.25;
    signal.displayText = QStringLiteral("1.3");
    setFormula(&doc, 5, 1, QStringLiteral("=A6*4")).decimalPlaces = 0;
    Cell &missingSignal = doc.cellAt(6, 0);
    missingSignal.cellType = arp::report::kCellTypeSignal;
    missingSignal.missing = true;
    setFormula(&doc, 6, 1, QStringLiteral("=A7+1"));
    /* 扩展公式：文字结果、COUNTIF/COUNTA/ISTEXT/VLOOKUP。 */
    setFormula(&doc, 7, 1, QStringLiteral("=IF(A1>3, \"超限\", \"正常\")"));
    setFormula(&doc, 8, 1, QStringLiteral("=TEXT(A1/10, \"0.0%\")"));
    setFormula(&doc, 9, 1, QStringLiteral("=COUNTIF(A1:A3, \">0\")+COUNTA(A1:A3)+ISTEXT(A3)"));
    /* 循环引用与自引用。 */
    setFormula(&doc, 0, 3, QStringLiteral("=E1"));
    setFormula(&doc, 0, 4, QStringLiteral("=D1"));
    setFormula(&doc, 1, 3, QStringLiteral("=D2+1"));
    setFormula(&doc, 2, 3, QStringLiteral("=D1+1"));

    FormulaSheet sheet(&doc);
    sheet.evaluateAll();

    expect(doc.cellAt(0, 1).hasRunValue && doc.cellAt(0, 1).runValue == 6.0,
           QStringLiteral("文本 \"5\" 加 1 得 6"));
    expect(doc.cellAt(1, 1).hasRunValue && doc.cellAt(1, 1).runValue == 1.0,
           QStringLiteral("文本 \"0\" 加 1 得 1"));
    expect(doc.cellAt(2, 1).runValue == 5.0, QStringLiteral("区域里的非数字文字跳过"));
    expect(doc.cellAt(3, 1).runValue == 12.0, QStringLiteral("区域里的公式单元格先求值"));
    expect(doc.cellAt(4, 1).hasError && doc.cellAt(4, 1).runDisplay() == QStringLiteral("*"),
           QStringLiteral("直接对非数字文字单元格做加法报错并显示 *"));
    expect(doc.cellAt(5, 1).runValue == 5.0 && doc.cellAt(5, 1).displayText == QStringLiteral("5"),
           QStringLiteral("信号单元格按原值 1.25 参与计算"));
    expect(doc.cellAt(6, 1).missing, QStringLiteral("缺数信号让公式缺数"));
    expect(doc.cellAt(7, 1).hasRunText && doc.cellAt(7, 1).runDisplay() == QStringLiteral("超限"),
           QStringLiteral("公式返回中文文字：") + doc.cellAt(7, 1).runDisplay());
    expect(doc.cellAt(8, 1).hasRunText && doc.cellAt(8, 1).runDisplay() == QStringLiteral("50.0%"),
           QStringLiteral("TEXT 百分比格式：") + doc.cellAt(8, 1).runDisplay());
    expect(doc.cellAt(9, 1).hasRunValue && doc.cellAt(9, 1).runValue == 5.0,
           QStringLiteral("COUNTIF(1)+COUNTA(3)+ISTEXT(1)=5"));
    for (int row = 0; row < 3; ++row) {
        const Cell &cell = doc.cellAt(row, 3);
        expect(cell.hasError && cell.runMessage.contains(QStringLiteral("循环引用"))
                   && cell.runDisplay() == QStringLiteral("*"),
               QStringLiteral("%1 是循环引用").arg(cell.cellKey()));
    }
    expect(doc.cellAt(0, 4).hasError, QStringLiteral("E1 是循环引用"));
}

void checkChains()
{
    /* 正向长链（每行引用上一行）：按行求值时上一行已缓存，不受层数上限影响。 */
    Document forward;
    forward.setRowCount(400);
    forward.setColCount(1);
    setText(&forward, 0, 0, QStringLiteral("1"));
    for (int row = 1; row < 400; ++row) {
        setFormula(&forward, row, 0, QStringLiteral("=A%1+1").arg(row));
    }
    FormulaSheet forwardSheet(&forward);
    forwardSheet.evaluateAll();
    expect(forward.cellAt(399, 0).runValue == 400.0, QStringLiteral("400 行的正向链得 400"));

    /* 反向链（每行引用下一行）100 层以内正常算出。 */
    Document backward;
    backward.setRowCount(100);
    backward.setColCount(1);
    for (int row = 0; row < 99; ++row) {
        setFormula(&backward, row, 0, QStringLiteral("=A%1+1").arg(row + 2));
    }
    setText(&backward, 99, 0, QStringLiteral("0"));
    FormulaSheet backwardSheet(&backward);
    backwardSheet.evaluateAll();
    expect(backward.cellAt(0, 0).runValue == 99.0, QStringLiteral("100 行的反向链得 99"));

    /* 超过层数上限的反向链得到错误而不是栈溢出。 */
    Document deep;
    deep.setRowCount(600);
    deep.setColCount(1);
    for (int row = 0; row < 599; ++row) {
        setFormula(&deep, row, 0, QStringLiteral("=A%1+1").arg(row + 2));
    }
    setText(&deep, 599, 0, QStringLiteral("0"));
    FormulaSheet deepSheet(&deep);
    deepSheet.evaluateAll();
    expect(deep.cellAt(0, 0).hasError && deep.cellAt(0, 0).runMessage.contains(QStringLiteral("层次")),
           QStringLiteral("600 层的反向链报引用层次过深"));
    /* RPT-04 回归：中间曾因上层调用栈过深触发超限的单元格（如第 344..512 行，距链尾 <= 256 步）不得被缓存污染。 */
    expect(!deep.cellAt(343, 0).hasError && deep.cellAt(343, 0).runValue == 256.0,
           QStringLiteral("RPT-04：距链尾恰好 256 步的 A344 顶层求值成功得 256"));
    expect(!deep.cellAt(511, 0).hasError && deep.cellAt(511, 0).runValue == 88.0,
           QStringLiteral("RPT-04：曾被上层超深访问到的 A512 顶层求值成功得 88"));
    expect(deep.cellAt(598, 0).runValue == 1.0, QStringLiteral("链尾附近的单元格仍正常算出"));

    /* RPT-04 回归：反向区域端点 A5:A2 在插入/删除行平移公式引用时先规整顺序，删中间行正确收缩而不误判整段 #REF!。 */
    Document revRange;
    revRange.resize(8, 2);
    setFormula(&revRange, 0, 1, QStringLiteral("=SUM(A5:A2)"));
    expect(revRange.removeRows(2, 1), QStringLiteral("删除反向区域中间第 3 行"));
    expect(revRange.cellAt(0, 1).formula == QStringLiteral("=SUM(A2:A4)"),
           QStringLiteral("RPT-04：反向区域 A5:A2 删除第 3 行后平移规整为 =SUM(A2:A4)，实际：")
               + revRange.cellAt(0, 1).formula);
}

/* RPT-01 回归：公式超大范围先裁剪并受硬上限约束，Document::pasteArea 负坐标不越界且对齐裁剪源偏移。 */
void checkLargeRangesAndPaste()
{
    /* 未限定边界的单元格来源：超大范围立即报公式错误，不 OOM / 不卡死。 */
    MapSource unbounded;
    unbounded.values.insert(QStringLiteral("A1"), FormulaValue::makeNumber(1.0));
    FormulaEngine engine(&unbounded);
    const FormulaValue huge = engine.evaluate(QStringLiteral("=SUM(A1:ZZ999999)"));
    expect(huge.kind == FormulaValue::Kind::Error && huge.message.contains(QStringLiteral("范围过大")),
           QStringLiteral("无边界源展开 A1:ZZ999999 应返回范围过大错误"));
    const FormulaValue overLimit = engine.evaluate(QStringLiteral("=SUM(A1:Z3000)"));
    expect(overLimit.kind == FormulaValue::Kind::Error,
           QStringLiteral("超过 65536 格的区域引用应返回公式错误"));

    /* 有文档边界：小文档先裁剪到实际边界正常求值；整段落在边界外返回 0；VLOOKUP 超限报错。 */
    Document smallDoc;
    smallDoc.resize(10, 6);
    setText(&smallDoc, 0, 0, QStringLiteral("10"));
    setText(&smallDoc, 1, 0, QStringLiteral("25"));
    setFormula(&smallDoc, 0, 1, QStringLiteral("=SUM(A1:A999999)"));
    setFormula(&smallDoc, 1, 1, QStringLiteral("=SUM(Z100:ZZ999999)"));
    setFormula(&smallDoc, 2, 1, QStringLiteral("=VLOOKUP(10,A1:ZZ999999,2,0)"));
    FormulaSheet smallSheet(&smallDoc);
    smallSheet.evaluateAll();
    expect(smallDoc.cellAt(0, 1).hasRunValue && smallDoc.cellAt(0, 1).runValue == 35.0,
           QStringLiteral("小文档裁剪 A1:A999999 后求得 35"));
    expect(smallDoc.cellAt(1, 1).hasRunValue && smallDoc.cellAt(1, 1).runValue == 0.0,
           QStringLiteral("完全越界范围 Z100:ZZ999999 裁剪后求得 0"));
    expect(smallDoc.cellAt(2, 1).hasError,
           QStringLiteral("VLOOKUP 超大范围应报公式错误"));

    /* 大文档裁剪后仍超硬上限（500 * 199 = 99500 > 65536）：应报公式错误。 */
    Document bigDoc;
    bigDoc.resize(500, 200);
    setText(&bigDoc, 0, 1, QStringLiteral("7"));
    setFormula(&bigDoc, 0, 0, QStringLiteral("=SUM(B1:ZZ999999)"));
    FormulaSheet bigSheet(&bigDoc);
    bigSheet.evaluateAll();
    expect(bigDoc.cellAt(0, 0).hasError && bigDoc.cellAt(0, 0).runMessage.contains(QStringLiteral("范围过大")),
           QStringLiteral("大文档裁剪后仍超硬上限应返回范围过大错误"));

    /* pasteArea 负坐标与完全越界回归。 */
    Document block;
    block.resize(3, 3);
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            setText(&block, r, c, QStringLiteral("%1,%2").arg(r).arg(c));
        }
    }
    block.cellAt(1, 1).formula = QStringLiteral("=D4+1");
    block.mergeCells(QRect(1, 1, 2, 2));

    Document target;
    target.resize(4, 4);
    expect(target.pasteArea(block, 2, 2, -5, -5) == 0, QStringLiteral("完全在左上角外的粘贴应粘贴 0 格"));
    expect(target.pasteArea(block, 2, 2, -3, 0) == 0, QStringLiteral("紧贴上边界外的粘贴应粘贴 0 格"));
    expect(target.pasteArea(block, 2, 2, 0, -3) == 0, QStringLiteral("紧贴左边界外的粘贴应粘贴 0 格"));
    expect(target.pasteArea(block, 2, 2, 4, 4) == 0, QStringLiteral("完全在右下角外的粘贴应粘贴 0 格"));

    const int pasted = target.pasteArea(block, 2, 2, -1, -1);
    expect(pasted == 4, QStringLiteral("3x3 贴到 (-1,-1) 应裁剪粘贴右下角 2x2 共 4 格"));
    expect(target.cellAt(0, 0).text == QStringLiteral("1,1")
               && target.cellAt(0, 1).text == QStringLiteral("1,2")
               && target.cellAt(1, 0).text == QStringLiteral("2,1")
               && target.cellAt(1, 1).text == QStringLiteral("2,2"),
           QStringLiteral("负坐标粘贴应按 target 裁剪偏移写入 block 的 (1..2,1..2)"));
    expect(target.cellAt(0, 0).row == 0 && target.cellAt(0, 0).col == 0
               && target.cellAt(1, 1).row == 1 && target.cellAt(1, 1).col == 1,
           QStringLiteral("粘贴后单元格内部行列号与目标格一致"));
    expect(target.cellAt(0, 0).formula == QStringLiteral("=A1+1"),
           QStringLiteral("负坐标粘贴后相对引用按 (-1-2, -1-2) 正确平移为 A1"));
    expect(target.spanAt(0, 0) == arp::report::CellSpan(0, 0, 2, 2),
           QStringLiteral("块内合并区域随负坐标裁剪对齐到 (0,0,2,2)"));
    expect(target.cellAt(2, 2).text.isEmpty() && target.cellAt(3, 3).text.isEmpty(),
           QStringLiteral("粘贴范围外的单元格不受影响"));

    const int bottomRightPasted = target.pasteArea(block, 0, 0, 3, 3);
    expect(bottomRightPasted == 1 && target.cellAt(3, 3).text == QStringLiteral("0,0"),
           QStringLiteral("右下角越界裁剪只粘贴 (0,0) 到 (3,3)"));
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    arp::core::Cli cli(kProgram, "用法：arp_report_formula_check [选项]\n"
                                 "核对报表公式引擎与整表求值，不连数据库。");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (!cli.positional().empty()) {
        std::fprintf(stderr, "%s: 不接受位置参数，用 --help 查看用法\n", kProgram);
        return arp::core::kExitUsage;
    }
    checkOperators();
    checkFunctions();
    checkReferences();
    checkSheet();
    checkChains();
    checkLargeRangesAndPaste();
    if (g_failures > 0) {
        errorStream() << kProgram << ": " << g_failures << QStringLiteral(" 项失败，共 ") << g_checks << QStringLiteral(" 项\n");
        return 1;
    }
    std::printf("%s: %d 项核对通过\n", kProgram, g_checks);
    return 0;
}
