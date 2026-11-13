#ifndef ARP_CALC_VALUE_H
#define ARP_CALC_VALUE_H

#include <QString>

namespace arp {
namespace calc {

/*
 * 计算结果与参数的值。
 *  - Number：数。
 *  - Missing：缺数（没有数据、品质不可用、引用了空单元格）。参与运算的任一值缺数，结果缺数。
 *  - Error：算不出（语法错、除数为零、超过步数或内存上限），message 是原因。错误优先于缺数。
 *  - Blank：空白，只出现在区域（报表的 A1:B3）里，统计函数跳过它；单独使用时按缺数处理。
 * 报表运行时缺数和错误都显示为 *；ISERROR 对两者都为真。
 */
struct Value {
    enum class Kind { Number, Missing, Error, Blank };

    Kind kind;
    double number;
    QString message;

    Value();

    static Value makeNumber(double value);
    static Value makeMissing();
    static Value makeError(const QString &message);
    static Value makeBlank();

    bool isNumber() const { return kind == Kind::Number; }
};

} // namespace calc
} // namespace arp

#endif
