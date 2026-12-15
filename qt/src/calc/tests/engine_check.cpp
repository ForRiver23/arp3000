/*
 * arp_calc_engine_check：计算引擎的自检。
 * 核对沙箱（os、io、require、字节码、dofile 等都被拒，内置表只读，脚本之间的全局变量互不影响）、
 * 步数上限停下死循环、内存上限报错不崩且引擎仍可用、公共函数库逐项、缺数与品质、
 * Excel 公式翻译、函数表与计算量接口，最后打印 10 万次求值的耗时。
 */

#include "arp/calc/calculation_program.h"
#include "arp/calc/engine.h"
#include "arp/calc/excel_translator.h"
#include "arp/calc/point_source.h"
#include "arp/core/cli.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHash>
#include <QPair>
#include <QString>
#include <QTextStream>

#include <cmath>
#include <cstdio>

namespace {

using arp::calc::Engine;
using arp::calc::PointType;
using arp::calc::PointValue;
using arp::calc::Value;

const char kProgram[] = "arp_calc_engine_check";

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

/* 内存里的点表：遥测 1 = 60，遥测 2 品质无效，遥测 3 = 5，遥信 5 = 1，计算量 1 = 7。 */
class TablePoints : public arp::calc::PointSource {
public:
    TablePoints()
    {
        add(PointType::Analog, 1, 60.0, 0, true);
        add(PointType::Analog, 2, 99.0, 0x80, false);
        add(PointType::Analog, 3, 5.0, 0, true);
        add(PointType::Digital, 5, 1.0, 0, true);
        add(PointType::Calculation, 1, 7.0, 0, true);
    }

    bool readPoint(PointType type, qint64 id, PointValue *out) override
    {
        const QPair<int, qint64> key(static_cast<int>(type), id);
        if (!m_points.contains(key)) {
            return false;
        }
        *out = m_points.value(key);
        return true;
    }

private:
    void add(PointType type, qint64 id, double value, qint64 quality, bool usable)
    {
        PointValue point;
        point.value = value;
        point.quality = quality;
        point.usable = usable;
        m_points.insert(QPair<int, qint64>(static_cast<int>(type), id), point);
    }

    QHash<QPair<int, qint64>, PointValue> m_points;
};

Value run(Engine *engine, const QString &source)
{
    QString error;
    const int handle = engine->compileLua(source, &error);
    if (handle == 0) {
        return Value::makeError(error);
    }
    const Value value = engine->execute(handle);
    engine->release(handle);
    return value;
}

void expectNumber(Engine *engine, const QString &source, double expected)
{
    const Value value = run(engine, source);
    expect(value.isNumber() && std::fabs(value.number - expected) < 1e-9,
           QStringLiteral("%1 应为 %2，实际 %3 %4").arg(source).arg(expected).arg(value.number).arg(value.message));
}

void expectKind(Engine *engine, const QString &source, Value::Kind kind, const QString &messagePart = QString())
{
    const Value value = run(engine, source);
    expect(value.kind == kind && (messagePart.isEmpty() || value.message.contains(messagePart)),
           QStringLiteral("%1 的结果不对：类别 %2，%3").arg(source).arg(static_cast<int>(value.kind)).arg(value.message));
}

void checkSandbox(Engine *engine)
{
    const Value::Kind error = Value::Kind::Error;
    expectKind(engine, QStringLiteral("os.execute('echo escaped')"), error);
    expectKind(engine, QStringLiteral("io.open('/etc/passwd')"), error);
    expectKind(engine, QStringLiteral("require('os')"), error);
    expectKind(engine, QStringLiteral("package.loadlib('x', 'y')"), error);
    expectKind(engine, QStringLiteral("debug.getinfo(1)"), error);
    expectKind(engine, QStringLiteral("load(string.dump(function() end))"), error);
    expectNumber(engine, QStringLiteral("local f, why = load('\\27LuaT\\0') return f == nil and 1 or 0"), 1.0);
    expectNumber(engine, QStringLiteral("local f = load('return 1 + 1') return f()"), 2.0);
    QString compileError;
    expect(engine->compileLua(QString::fromLatin1("\x1bLuaT\x00\x19\x93", 9), &compileError) == 0
               && !compileError.isEmpty(),
           QStringLiteral("编译字节码被拒：") + compileError);
    expectKind(engine, QStringLiteral("dofile('x')"), error);
    expectKind(engine, QStringLiteral("loadfile('x')"), error);
    expectKind(engine, QStringLiteral("collectgarbage('stop')"), error);
    expectKind(engine, QStringLiteral("print(1)"), error);
    expectKind(engine, QStringLiteral("pcall(function() end)"), error);
    expectKind(engine, QStringLiteral("rawset(math, 'x', 1)"), error);
    expectKind(engine, QStringLiteral("getmetatable('').__index"), error);
    expectKind(engine, QStringLiteral("('abc'):find('b')"), error);
    expectKind(engine, QStringLiteral("string.gsub('a', 'a', 'b')"), error);
    expectKind(engine, QStringLiteral("coroutine.create(function() end)"), error);
    expectKind(engine, QStringLiteral("math.floor = nil return 1"), error, QStringLiteral("不能修改"));
    expectNumber(engine, QStringLiteral("return math.floor(2.5)"), 2.0);
    expectNumber(engine, QStringLiteral("SUM = nil return 1"), 1.0);
    expectNumber(engine, QStringLiteral("SUM(1, 2)"), 3.0);
    expectNumber(engine, QStringLiteral("('ab'):rep(3):len()"), 6.0);
    /* 同一编译句柄多次求值时全局变量必须清零隔离，不能跨周期残留。 */
    QString isoError;
    const int stateful = engine->compileLua(QStringLiteral("x = (x or 0) + 1 return x"), &isoError);
    expect(stateful > 0, QStringLiteral("编译带全局变量的脚本：") + isoError);
    if (stateful > 0) {
        const Value first = engine->execute(stateful);
        const Value second = engine->execute(stateful);
        expect(first.isNumber() && first.number == 1.0 && second.isNumber() && second.number == 1.0,
               QStringLiteral("脚本多次执行间全局变量不残留"));
        engine->release(stateful);
    }
    /* CALC-03：沙箱禁止通过 setmetatable 注册 __gc 终结器，保留普通元表与受保护元表拦截。 */
    expectKind(engine,
               QStringLiteral("local t = setmetatable({}, { __gc = function() while true do end end }) return 1"),
               error, QStringLiteral("__gc"));
    expectKind(engine, QStringLiteral("setmetatable(MISSING, {}) return 1"), error);
    expectNumber(engine,
                 QStringLiteral("local mt = { __add = function(a, b) return a.v + b.v end } "
                                "return (setmetatable({v = 3}, mt) + setmetatable({v = 4}, mt))"),
                 7.0);
    {
        Engine::Limits gcLimits;
        gcLimits.maxSteps = 50000;
        Engine gcEngine(gcLimits);
        /* 事后往元表塞 __gc 再触发步数超限 GC 与 ~Engine() 析构，绝不执行死循环终结器。 */
        expectKind(&gcEngine,
                   QStringLiteral("local mt = {} local t = setmetatable({}, mt) "
                                  "mt.__gc = function() while true do end end "
                                  "while true do end"),
                   error, QStringLiteral("步数上限"));
    }
    /* 非法点号（NaN、越界大数）按缺数返回，不触发浮点转整数未定义行为。 */
    expectKind(engine, QStringLiteral("yc(0 / 0)"), Value::Kind::Missing);
    expectKind(engine, QStringLiteral("yc(1e30)"), Value::Kind::Missing);
    expect(engine->compileLua(QStringLiteral("1 +"), nullptr) == 0, QStringLiteral("error 为空指针时不崩"));
}

void checkLimits()
{
    Engine::Limits limits;
    limits.maxSteps = 200000;
    Engine engine(limits);
    expectKind(&engine, QStringLiteral("while true do end"), Value::Kind::Error, QStringLiteral("步数上限"));
    expectKind(&engine, QStringLiteral("local function f() return f() end return f()"), Value::Kind::Error,
               QStringLiteral("步数上限"));
    expectKind(&engine, QStringLiteral("local function f() return 1 + f() end return f()"), Value::Kind::Error);
    expectNumber(&engine, QStringLiteral("1 + 1"), 2.0);

    Engine::Limits small;
    small.maxSteps = 1000000000;
    small.maxMemoryBytes = 4 * 1024 * 1024;
    Engine tight(small);
    expect(tight.isReady(), QStringLiteral("4 MB 内存上限的引擎建得起来：") + tight.initError());
    expectKind(&tight, QStringLiteral("#string.rep('x', 64 * 1024 * 1024)"), Value::Kind::Error,
               QStringLiteral("内存上限"));
    expectKind(&tight, QStringLiteral("local t = {} for i = 1, 10000000 do t[i] = i end return #t"),
               Value::Kind::Error, QStringLiteral("内存上限"));
    expectNumber(&tight, QStringLiteral("2 * 3"), 6.0);
    expect(tight.memoryInUse() < small.maxMemoryBytes / 2, QStringLiteral("超限后内存收回"));
}

void checkLibrary(Engine *engine)
{
    expectNumber(engine, QStringLiteral("SUM(1, 2, 3)"), 6.0);
    expectNumber(engine, QStringLiteral("SUM({1, 2, 3}, 4)"), 10.0);
    expectKind(engine, QStringLiteral("SUM(1, MISSING)"), Value::Kind::Missing);
    expectKind(engine, QStringLiteral("SUM()"), Value::Kind::Error, QStringLiteral("参数个数"));
    expectNumber(engine, QStringLiteral("AVERAGE(2, 4)"), 3.0);
    expectNumber(engine, QStringLiteral("AVG(2, 4, 6)"), 4.0);
    expectNumber(engine, QStringLiteral("MAX(1, 5, 3)"), 5.0);
    expectNumber(engine, QStringLiteral("MIN(4, -2, 3)"), -2.0);
    expectNumber(engine, QStringLiteral("COUNT(1, MISSING, 3)"), 2.0);
    expectNumber(engine, QStringLiteral("IF(GT(yc(1), 50), 1, 2)"), 1.0);
    expectNumber(engine, QStringLiteral("IF(0, 1)"), 0.0);
    expectNumber(engine, QStringLiteral("AND(1, 0)"), 0.0);
    expectNumber(engine, QStringLiteral("OR(0, 1)"), 1.0);
    expectNumber(engine, QStringLiteral("NOT(0)"), 1.0);
    expectNumber(engine, QStringLiteral("ROUND(2.675, 2)"), 2.68);
    expectNumber(engine, QStringLiteral("ROUND(-2.5, 0)"), -3.0);
    expectNumber(engine, QStringLiteral("ROUND(1234, -2)"), 1200.0);
    expectNumber(engine, QStringLiteral("ABS(-3)"), 3.0);
    expectNumber(engine, QStringLiteral("MOD(-5, 3)"), 1.0);
    expectNumber(engine, QStringLiteral("MOD(5.5, 2)"), 1.5);
    expectKind(engine, QStringLiteral("MOD(5, 0)"), Value::Kind::Error, QStringLiteral("除数为零"));
    expectKind(engine, QStringLiteral("SQRT(-1)"), Value::Kind::Error);
    expectNumber(engine, QStringLiteral("POWER(2, 10)"), 1024.0);
    expectNumber(engine, QStringLiteral("ISERROR(DIV(1, 0))"), 1.0);
    expectNumber(engine, QStringLiteral("ISERROR(MISSING)"), 1.0);
    expectNumber(engine, QStringLiteral("ISERROR(5)"), 0.0);
    expectNumber(engine, QStringLiteral("EQ(ADD(0.1, 0.2), 0.3)"), 1.0);
    expectKind(engine, QStringLiteral("DIV(1, 0)"), Value::Kind::Error, QStringLiteral("除数为零"));
    expectKind(engine, QStringLiteral("ERROR('自定义原因')"), Value::Kind::Error, QStringLiteral("自定义原因"));

    /* CALC-04：四则运算与舍入类函数溢出返回 ERR("num")，可被 ISERROR / ERROR.TYPE 捕获，不抛裸 Lua 错误。 */
    expectKind(engine, QStringLiteral("ADD(1e308, 1e308)"), Value::Kind::Error, QStringLiteral("超出范围"));
    expectKind(engine, QStringLiteral("SUB(-1e308, 1e308)"), Value::Kind::Error, QStringLiteral("超出范围"));
    expectKind(engine, QStringLiteral("MUL(1e308, 10)"), Value::Kind::Error, QStringLiteral("超出范围"));
    expectKind(engine, QStringLiteral("DIV(1e308, 1e-308)"), Value::Kind::Error, QStringLiteral("超出范围"));
    expectNumber(engine, QStringLiteral("ISERROR(ADD(1e308, 1e308))"), 1.0);
    expectNumber(engine, QStringLiteral("ISERROR(MUL(1e308, 10))"), 1.0);
    expectNumber(engine, QStringLiteral("ISERROR(DIV(1e308, 1e-308))"), 1.0);
    expectNumber(engine, QStringLiteral("ERROR_TYPE(MUL(1e308, 10))"), 6.0);
    expectKind(engine, QStringLiteral("ROUND(1.5, 400)"), Value::Kind::Error, QStringLiteral("超出范围"));
    expectKind(engine, QStringLiteral("ROUND(0, 400)"), Value::Kind::Error, QStringLiteral("超出范围"));
    expectKind(engine, QStringLiteral("ROUND(1.5, -400)"), Value::Kind::Error, QStringLiteral("超出范围"));
    expectKind(engine, QStringLiteral("ROUNDUP(1.5, 400)"), Value::Kind::Error, QStringLiteral("超出范围"));
    expectKind(engine, QStringLiteral("ROUNDDOWN(1.5, 400)"), Value::Kind::Error, QStringLiteral("超出范围"));
    expectKind(engine, QStringLiteral("TRUNC(1.5, 400)"), Value::Kind::Error, QStringLiteral("超出范围"));
    expectKind(engine, QStringLiteral("CEILING(1e308, 1e-308)"), Value::Kind::Error, QStringLiteral("超出范围"));
    expectKind(engine, QStringLiteral("FLOOR(1e308, 1e-308)"), Value::Kind::Error, QStringLiteral("超出范围"));
    expectNumber(engine, QStringLiteral("ISERROR(ROUND(1.5, 400))"), 1.0);
    expectNumber(engine, QStringLiteral("ISERROR(ROUND(0, 400))"), 1.0);
    expectNumber(engine, QStringLiteral("ISERROR(CEILING(1e308, 1e-308))"), 1.0);
    expectNumber(engine, QStringLiteral("ISERROR(FLOOR(1e308, 1e-308))"), 1.0);

    /* 取点：值带品质，找不到或品质不可用时是缺数，缺数参与 Lua 运算照样传播。 */
    expectNumber(engine, QStringLiteral("yc(1) * 2 + yc(3)"), 125.0);
    expectKind(engine, QStringLiteral("yc(2) * 2"), Value::Kind::Missing);
    expectKind(engine, QStringLiteral("yc(99) + 1"), Value::Kind::Missing);
    expectKind(engine, QStringLiteral("-yc(99)"), Value::Kind::Missing);
    expectNumber(engine, QStringLiteral("select(2, yc(2))"), 128.0);
    expectNumber(engine, QStringLiteral("ISMISSING(yc(2)) and 1 or 0"), 1.0);
    expectNumber(engine, QStringLiteral("yx(5) == 1"), 1.0);
    expectNumber(engine, QStringLiteral("calc(1) + 1"), 8.0);
    expectNumber(engine, QStringLiteral("ISMISSING(calc(1) + ym(9)) and 1 or 0"), 1.0);
    expectKind(engine, QStringLiteral("yc(99) > 1"), Value::Kind::Error, QStringLiteral("比较"));
    expectKind(engine, QStringLiteral("local x = 1"), Value::Kind::Error, QStringLiteral("return"));
    expectKind(engine, QStringLiteral("1 / 0"), Value::Kind::Error, QStringLiteral("有限"));
    expectKind(engine, QStringLiteral("'abc'"), Value::Kind::Error);
}

void checkExcel(Engine *engine)
{
    arp::calc::ExcelTranslation translation;
    QString error;
    const int handle = engine->compileExcel(QStringLiteral("=SUM(A1:A3)*2+B1"), &translation, &error);
    expect(handle > 0 && translation.ranges.size() == 1 && translation.cells.size() == 1
               && translation.ranges.at(0).lastRow == 2 && translation.cells.at(0).col == 1,
           QStringLiteral("Excel 公式翻译出一个区域、一个单元格：") + error);
    QVector<Value> cells;
    cells << Value::makeNumber(1.0);
    QVector<QVector<Value> > ranges;
    ranges << (QVector<Value>() << Value::makeNumber(1.0) << Value::makeNumber(2.0) << Value::makeBlank());
    const Value value = engine->execute(handle, cells, ranges);
    expect(value.isNumber() && value.number == 7.0, QStringLiteral("区域里的空白跳过：%1").arg(value.number));
    ranges[0][2] = Value::makeMissing();
    expect(engine->execute(handle, cells, ranges).kind == Value::Kind::Missing, QStringLiteral("区域里有缺数"));
    ranges[0][2] = Value::makeError(QStringLiteral("上游错误"));
    const Value upstream = engine->execute(handle, cells, ranges);
    expect(upstream.kind == Value::Kind::Error && upstream.message == QStringLiteral("上游错误"),
           QStringLiteral("传进去的错误原样传出"));
    engine->release(handle);
    expect(arp::calc::ExcelTranslator::translate(QStringLiteral("=A1+A1+$A$1")).cells.size() == 1,
           QStringLiteral("同一个单元格只传一次"));
    expect(engine->compileExcel(QStringLiteral("=1+"), nullptr, &error) == 0 && !error.isEmpty(),
           QStringLiteral("语法错不编译：") + error);
    const int unsupported = engine->compileExcel(QStringLiteral("=IFERROR(A1,0)"), nullptr, &error);
    const Value hint = engine->execute(unsupported, QVector<Value>() << Value::makeNumber(1.0));
    expect(hint.kind == Value::Kind::Error && hint.message.contains(QStringLiteral("ISERROR")),
           QStringLiteral("IFERROR 提示用 ISERROR：") + hint.message);
    engine->release(unsupported);

    /* 扩展 Excel 97 函数与文字结果模式（报表公式模式）。 */
    Engine textEngine;
    textEngine.setAllowTextResult(true);
    auto evalExcel = [&textEngine](const QString &formula, const QVector<Value> &c = QVector<Value>(),
                                   const QVector<QVector<Value> > &r = QVector<QVector<Value> >()) -> Value {
        QString err;
        const int h = textEngine.compileExcel(formula, nullptr, &err);
        if (h == 0) {
            return Value::makeError(err);
        }
        const Value v = textEngine.execute(h, c, r);
        textEngine.release(h);
        return v;
    };
    const Value condText = evalExcel(QStringLiteral("=IF(A1>50, \"超限\", \"正常\")"),
                                     QVector<Value>() << Value::makeNumber(60.0));
    expect(condText.isText() && condText.text == QStringLiteral("超限"),
           QStringLiteral("IF 返回中文文字：%1").arg(condText.text));
    const Value pctText = evalExcel(QStringLiteral("=\"合格率:\" & TEXT(0.956, \"0.0%\")"));
    expect(pctText.isText() && pctText.text == QStringLiteral("合格率:95.6%"),
           QStringLiteral("TEXT 百分比与 & 拼接：%1").arg(pctText.text));
    const Value utf8Mid = evalExcel(QStringLiteral("=MID(\"变电站母线\", 2, 2)"));
    expect(utf8Mid.isText() && utf8Mid.text == QStringLiteral("电站"),
           QStringLiteral("MID 正确按 UTF-8 字符切分：%1").arg(utf8Mid.text));
    expect(std::fabs(evalExcel(QStringLiteral("=LEN(\"变电站\")")).number - 3.0) < 1e-9,
           QStringLiteral("LEN 按 UTF-8 字符计数"));
    expect(std::fabs(evalExcel(QStringLiteral("=50%+TRUE")).number - 1.5) < 1e-9,
           QStringLiteral("百分号后缀与 TRUE 常量"));
    expect(std::fabs(evalExcel(QStringLiteral("=ISNUMBER(A1)"),
                               QVector<Value>() << Value::makeMissing())
                         .number)
               < 1e-9,
           QStringLiteral("ISNUMBER 对缺数返回 0"));
    expect(std::fabs(evalExcel(QStringLiteral("=ERROR.TYPE(1/0)")).number - 2.0) < 1e-9,
           QStringLiteral("ERROR.TYPE(#DIV/0!) 为 2"));
    expect(std::fabs(evalExcel(QStringLiteral("=ROUNDUP(1.21,1)+ROUNDDOWN(1.29,1)+TRUNC(2.675,2)+INT(-2.3)"))
                         .number
                     - (1.3 + 1.2 + 2.67 - 3.0))
               < 1e-9,
           QStringLiteral("ROUNDUP/ROUNDDOWN/TRUNC/INT 正确"));
    expect(std::fabs(evalExcel(QStringLiteral("=CEILING(4.2,0.5)+FLOOR(4.7,0.5)+EVEN(1.5)+ODD(2)")).number
                     - (4.5 + 4.5 + 2.0 + 3.0))
               < 1e-9,
           QStringLiteral("CEILING/FLOOR/EVEN/ODD 正确"));
    expect(std::fabs(evalExcel(QStringLiteral("=LOG(8,2)+LOG10(100)+LN(EXP(2))+FACT(5)+COMBIN(5,2)")).number
                     - (3.0 + 2.0 + 2.0 + 120.0 + 10.0))
               < 1e-9,
           QStringLiteral("对数与组合函数正确"));
    expect(std::fabs(evalExcel(QStringLiteral("=DEGREES(ATAN2(1,1))")).number - 45.0) < 1e-9,
           QStringLiteral("Excel ATAN2(x,y) 与 DEGREES 正确"));

    QVector<QVector<Value> > statRanges;
    statRanges << (QVector<Value>() << Value::makeNumber(10.0) << Value::makeNumber(60.0)
                                    << Value::makeNumber(80.0) << Value::makeMissing());
    expect(std::fabs(evalExcel(QStringLiteral("=COUNTIF(A1:A4, \">50\")"), QVector<Value>(), statRanges).number - 2.0)
               < 1e-9,
           QStringLiteral("COUNTIF 条件计数"));
    expect(std::fabs(evalExcel(QStringLiteral("=SUMIF(A1:A4, \">50\")"), QVector<Value>(), statRanges).number - 140.0)
               < 1e-9,
           QStringLiteral("SUMIF 条件求和"));
    expect(std::fabs(evalExcel(QStringLiteral("=SUBTOTAL(9, A1:A3)"), QVector<Value>(),
                               QVector<QVector<Value> >()
                                   << (QVector<Value>() << Value::makeNumber(1.0) << Value::makeNumber(2.0)
                                                        << Value::makeNumber(3.0)))
                         .number
                     - 6.0)
               < 1e-9,
           QStringLiteral("SUBTOTAL(9, ...) 求和"));

    /* VLOOKUP / INDEX / MATCH（2x2 区域） */
    QVector<QVector<Value> > lookupRanges;
    lookupRanges << (QVector<Value>() << Value::makeText(QStringLiteral("甲")) << Value::makeNumber(100.0)
                                      << Value::makeText(QStringLiteral("乙")) << Value::makeNumber(200.0));
    expect(std::fabs(evalExcel(QStringLiteral("=VLOOKUP(\"乙\", A1:B2, 2, 0)"), QVector<Value>(), lookupRanges).number
                     - 200.0)
               < 1e-9,
           QStringLiteral("VLOOKUP 精确查找"));
    expect(std::fabs(evalExcel(QStringLiteral("=INDEX(A1:B2, 1, 2)"), QVector<Value>(), lookupRanges).number - 100.0)
               < 1e-9,
           QStringLiteral("INDEX 二维索引"));
    expect(std::fabs(evalExcel(QStringLiteral("=MATCH(\"乙\", A1:A2, 0)"), QVector<Value>(),
                               QVector<QVector<Value> >()
                                   << (QVector<Value>() << Value::makeText(QStringLiteral("甲"))
                                                        << Value::makeText(QStringLiteral("乙"))))
                         .number
                     - 2.0)
               < 1e-9,
           QStringLiteral("MATCH 精确匹配"));
}

void checkPrograms(Engine *engine)
{
    QString error;
    expect(engine->defineFunction(QStringLiteral("TWICE"), QStringLiteral("function(x) return MUL(x, 2) end"), &error),
           QStringLiteral("定义函数：") + error);
    expectNumber(engine, QStringLiteral("TWICE(yc(3))"), 10.0);
    expect(!engine->defineFunction(QStringLiteral("SUM"), QStringLiteral("function() return 0 end"), &error),
           QStringLiteral("不许覆盖内置函数"));
    expect(!engine->defineFunction(QStringLiteral("1x"), QStringLiteral("function() return 0 end"), &error),
           QStringLiteral("函数名不合法"));
    expect(!engine->defineFunction(QStringLiteral("NOTFN"), QStringLiteral("1 + 1"), &error),
           QStringLiteral("定义的不是函数"));

    arp::calc::CalculationProgram program(engine);
    expect(program.addFunction(QStringLiteral("SCALE"), QByteArray("function(x, k) return x * k end"), &error),
           QStringLiteral("函数表一行：") + error);
    expect(program.addCalculation(1, QByteArray("yc(1) + yc(3)"), &error)
               && program.addCalculation(2, QByteArray("local a = yc(1)\nif a > 50 then return 1 end\nreturn 0"), &error)
               && program.addCalculation(3, QByteArray("SCALE(yc(3), 3)"), &error),
           QStringLiteral("计算量表达式与语句块：") + error);
    expect(!program.addCalculation(4, QByteArray("yc(1) +"), &error) && error.contains(QStringLiteral("写法有错")),
           QStringLiteral("写错的计算量不登记：") + error);
    expect(program.addScript(10, QStringLiteral("local v = TWICE(calc(1))\nreturn v + 1"), &error),
           QStringLiteral("脚本：") + error);
    expect(program.calculationIds() == (QList<qint64>() << 1 << 2 << 3), QStringLiteral("登记了 3 个计算量"));
    expect(program.evaluateCalculation(1).number == 65.0 && program.evaluateCalculation(2).number == 1.0
               && program.evaluateCalculation(3).number == 15.0 && program.evaluateScript(10).number == 15.0,
           QStringLiteral("计算量与脚本求值"));
    expect(program.evaluateCalculation(99).kind == Value::Kind::Error, QStringLiteral("没登记的编号报错"));

    /* CALC-03：自定义函数 _ENV 只读保护，禁止写入全局变量造成跨周期状态污染。 */
    expect(engine->defineFunction(QStringLiteral("LEAKY"),
                                  QStringLiteral("function(x) leaked = (leaked or 0) + x return leaked end"),
                                  &error),
           QStringLiteral("定义尝试写全局的函数：") + error);
    expectKind(engine, QStringLiteral("LEAKY(5)"), Value::Kind::Error, QStringLiteral("不能修改"));
    expect(engine->defineFunction(QStringLiteral("PURE_LOCAL"),
                                  QStringLiteral("function(x) local acc = TWICE(x) + 1 return acc end"),
                                  &error),
           QStringLiteral("定义使用局部变量与已登记函数的纯函数：") + error);
    expectNumber(engine, QStringLiteral("PURE_LOCAL(4)"), 9.0);
    expectNumber(engine, QStringLiteral("PURE_LOCAL(4)"), 9.0);
}

void reportTiming(Engine *engine)
{
    const int rounds = 100000;
    QString error;
    const int lua = engine->compileLua(QStringLiteral("yc(1) * 2 + yc(3)"), &error);
    QElapsedTimer timer;
    timer.start();
    Value last;
    for (int i = 0; i < rounds; ++i) {
        last = engine->execute(lua);
    }
    const qint64 luaMs = timer.elapsed();
    expect(last.isNumber() && last.number == 125.0, QStringLiteral("计时循环的结果正确"));
    engine->release(lua);

    const int excel = engine->compileExcel(QStringLiteral("=SUM(A1:A3)*2+B1"), nullptr, &error);
    const QVector<Value> cells = QVector<Value>() << Value::makeNumber(1.0);
    QVector<QVector<Value> > ranges;
    ranges << (QVector<Value>() << Value::makeNumber(1.0) << Value::makeNumber(2.0) << Value::makeNumber(3.0));
    timer.restart();
    for (int i = 0; i < rounds; ++i) {
        last = engine->execute(excel, cells, ranges);
    }
    const qint64 excelMs = timer.elapsed();
    expect(last.isNumber() && last.number == 13.0, QStringLiteral("Excel 计时循环的结果正确"));
    engine->release(excel);
    std::printf("%s: 10 万次求值：Lua 表达式 yc(1)*2+yc(3) 用时 %lld ms（每次 %.2f 微秒），"
                "Excel 公式 =SUM(A1:A3)*2+B1 用时 %lld ms（每次 %.2f 微秒）\n",
                kProgram, static_cast<long long>(luaMs), luaMs * 1000.0 / rounds,
                static_cast<long long>(excelMs), excelMs * 1000.0 / rounds);
}

} // namespace

int main(int argc, char **argv)
{
    arp::core::Cli cli(kProgram, "用法：arp_calc_engine_check\n核对计算引擎的沙箱、上限、函数库和计算量接口，打印求值耗时。");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (!cli.positional().empty()) {
        std::fprintf(stderr, "%s: 不接受位置参数，用 --help 查看用法\n", kProgram);
        return arp::core::kExitUsage;
    }
    QCoreApplication app(argc, argv);
    TablePoints points;
    Engine engine;
    expect(engine.isReady(), QStringLiteral("引擎建好：") + engine.initError());
    engine.setPointSource(&points);
    checkSandbox(&engine);
    checkLimits();
    checkLibrary(&engine);
    checkExcel(&engine);
    checkPrograms(&engine);
    reportTiming(&engine);
    if (g_failures > 0) {
        errorStream() << kProgram << ": " << g_failures << QStringLiteral(" 项失败，共 ") << g_checks << QStringLiteral(" 项\n");
        return 1;
    }
    std::printf("%s: %d 项核对通过\n", kProgram, g_checks);
    return 0;
}
