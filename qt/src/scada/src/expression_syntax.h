#ifndef ARP_SCADA_EXPRESSION_SYNTAX_H
#define ARP_SCADA_EXPRESSION_SYNTAX_H

#include <QByteArray>
#include <QString>

namespace arp {
namespace scada {

// 库里计算表达式（FUNCTABLE.EXPRESSION、RTCALCULATION.EXPRESSION）的写法。arp_calc 只认 Lua，
// 别的写法先在这里转成 Lua 再交给它（与报表的 Excel 写法经 ExcelTranslator 转换同理）。
//   Lua     原文就是 Lua：函数是 `function(a, b) ... end`，计算量是表达式或带 return 的语句块。
//   Ns3000  NS3000 原系统的写法。转换规则要等现场样例，现在每一行都转不了，计算进程报告后不登记。
//           样例到了以后在 expression_syntax.cpp 的 ns3000ToLua 里写规则，调用方不用改。
enum class ExpressionSyntax { Lua, Ns3000 };

// 表达式出自哪张表：函数表的函数定义，或计算量。
enum class ExpressionKind { Function, Calculation };

// 命令行的写法名（lua、ns3000）。认不得时返回假。
bool parseExpressionSyntax(const QString &name, ExpressionSyntax *out);

// 把库里的原文转成 Lua（UTF-8）。原文末尾的 NUL 字节先去掉（C 字符串写进 BLOB 时常带着）。
// 转不了时返回假，error 给出原因，这一行不登记。
bool toLuaSource(ExpressionSyntax syntax, ExpressionKind kind, const QByteArray &source,
                 QByteArray *lua, QString *error);

}  // namespace scada
}  // namespace arp

#endif
