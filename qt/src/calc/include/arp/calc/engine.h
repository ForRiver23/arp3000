#ifndef ARP_CALC_ENGINE_H
#define ARP_CALC_ENGINE_H

#include "arp/calc/excel_translator.h"
#include "arp/calc/value.h"

#include <QByteArray>
#include <QSet>
#include <QString>
#include <QVector>
#include <QtGlobal>

#include <cstddef>

struct lua_Debug;
struct lua_State;

namespace arp {
namespace calc {

class PointSource;

/*
 * 计算引擎：一个 Lua 5.4 沙箱。报表公式和计算量共用它和同一份公共函数库。
 *
 * 沙箱：
 *  - 只开 base、math、string、table 四个库；不开 io、os、package、debug、coroutine、utf8，没有 require。
 *  - base 里去掉 dofile、loadfile、print、collectgarbage、rawset、pcall、xpcall
 *    （pcall 会吞掉步数上限的错误，让死循环逃出上限）；load 换成只收文本的版本，拒绝字节码。
 *  - string 里去掉 dump（产生字节码）和 find、match、gmatch、gsub（模式匹配在 C 里回溯，
 *    步数上限管不到，构造的模式能让它跑很久）。
 *  - math、string、table 和库表对脚本只读；每个编译出的脚本有自己的全局表，写全局变量不影响别的脚本。
 *  - 步数上限：每执行 1000 条指令检查一次，超过 Limits::maxSteps 就停下并报错。
 *  - 内存上限：自定义分配器，超过 Limits::maxMemoryBytes 时分配失败，Lua 报内存错误，引擎仍可用。
 *
 * 用法：一次编译，多次执行。compileLua 编 Lua 表达式或语句块（计算量），compileExcel 编 Excel 写法的
 * 报表公式（先由 ExcelTranslator 翻译）。execute 返回 Value：数、缺数或错误。
 *
 * Lua 里可用：公共函数库（SUM AVERAGE AVG MAX MIN COUNT IF AND OR NOT ISERROR ISMISSING ROUND ABS SQRT
 * POWER MOD ERROR，运算函数 ADD SUB MUL DIV POW NEG EQ NE LT LE GT GE，常量 MISSING），
 * 取点函数 yc(id)、yx(id)、ym(id)、calc(id)（遥测、遥信、遥脉、计算量；返回值和品质，
 * 找不到或品质不可用时值是 MISSING），以及 defineFunction 定义的函数。
 *
 * 不是线程安全的：一个线程用一个引擎。
 */
class ARP_CALC_EXPORT Engine {
public:
    struct Limits {
        qint64 maxSteps;
        qint64 maxMemoryBytes;

        Limits()
            : maxSteps(1000000)
            , maxMemoryBytes(16 * 1024 * 1024)
        {
        }
    };

    explicit Engine(const Limits &limits = Limits());
    ~Engine();

    /* 建沙箱失败（内存上限太小等）时为假，原因见 initError。 */
    bool isReady() const;
    QString initError() const;
    const Limits &limits() const;

    /* 取点接口，可为空（这时取点函数都返回 MISSING）。引擎不拥有它。 */
    void setPointSource(PointSource *source);

    /*
     * 是否允许返回文字结果（Value::Kind::Text）。
     * 缺省为 false，保证计算量脚本返回字符串时仍报错；报表公式引擎设为 true，支持 IF(..., "超限", "正常")、TEXT 等。
     */
    void setAllowTextResult(bool allow);
    bool allowTextResult() const;

    /*
     * 编译 Lua：先当表达式（自动加 return），不行再当语句块（用 return 给出结果）。
     * 只收文本。成功返回句柄（大于 0），失败返回 0 并写 error。
     */
    int compileLua(const QString &source, QString *error);

    /* 编译 Excel 写法的公式。translation 带回引用表（可为空指针）；语法错时返回 0，error 是原因。 */
    int compileExcel(const QString &formula, ExcelTranslation *translation, QString *error);

    /*
     * 执行。cells、ranges 与 compileExcel 带回的引用表一一对应（Lua 脚本不用传）。
     * 每次执行重新计步。
     */
    Value execute(int handle, const QVector<Value> &cells = QVector<Value>(),
                  const QVector<QVector<Value> > &ranges = QVector<QVector<Value> >());

    void release(int handle);

    /*
     * 定义一个公共函数（计算量的函数表 FUNCTABLE 一行）：name 是函数名（字母、数字、下划线，
     * 不能与内置函数重名），definition 是 Lua 的函数定义 `function(a, b) ... end`。
     * 之后编译和已编译的脚本都能调用它。同名再定义时替换。
     */
    bool defineFunction(const QString &name, const QString &definition, QString *error);

    qint64 memoryInUse() const;

private:
    Engine(const Engine &) = delete;
    Engine &operator=(const Engine &) = delete;

    static void *allocate(void *ud, void *ptr, size_t oldSize, size_t newSize);
    static void countHook(lua_State *state, lua_Debug *debug);
    static int pointFunction(lua_State *state);
    static int initTrampoline(lua_State *state);
    static int compileTrampoline(lua_State *state);
    static int executeTrampoline(lua_State *state);
    static int defineTrampoline(lua_State *state);
    static void pushValue(lua_State *state, const Value &value);
    static void classify(lua_State *state, int index, bool failed);

    int compileChunk(const QByteArray &source, bool tryExpression, QString *error);
    /* 在保护模式下调用 trampoline，结果按 classify 的四个值读出。 */
    Value runProtected(int (*trampoline)(lua_State *), void *data);
    QString errorMessage(const QString &code, const QString &arg) const;

    Limits m_limits;
    lua_State *m_state;
    PointSource *m_points;
    qint64 m_memory;
    qint64 m_steps;
    bool m_stepLimitHit;
    bool m_ready;
    bool m_allowTextResult;
    QString m_initError;
    QSet<QString> m_builtins;
};

} // namespace calc
} // namespace arp

#endif
