#include "expression_syntax.h"

#include <QCoreApplication>

namespace arp {
namespace scada {
namespace {

// NS3000 写法转 Lua 的挂接点。转换规则等现场样例（RTCALCULATION.EXPRESSION、FUNCTABLE.EXPRESSION
// 的原文）给出后写在这里；在那之前不猜规则，一律转不了。
bool ns3000ToLua(ExpressionKind kind, const QByteArray &source, QByteArray *lua, QString *error)
{
    (void)kind;
    (void)source;
    (void)lua;
    *error = QCoreApplication::translate("ExpressionSyntax",
                                         "NS3000 表达式写法的转换规则还没有，这一行不登记");
    return false;
}

}  // namespace

bool parseExpressionSyntax(const QString &name, ExpressionSyntax *out)
{
    if (name == QLatin1String("lua")) {
        *out = ExpressionSyntax::Lua;
        return true;
    }
    if (name == QLatin1String("ns3000")) {
        *out = ExpressionSyntax::Ns3000;
        return true;
    }
    return false;
}

bool toLuaSource(ExpressionSyntax syntax, ExpressionKind kind, const QByteArray &source,
                 QByteArray *lua, QString *error)
{
    QByteArray text = source;
    while (!text.isEmpty() && text.at(text.size() - 1) == '\0') {
        text.chop(1);
    }
    if (text.trimmed().isEmpty()) {
        *error = QCoreApplication::translate("ExpressionSyntax", "表达式为空");
        return false;
    }
    if (syntax == ExpressionSyntax::Ns3000) {
        return ns3000ToLua(kind, text, lua, error);
    }
    *lua = text;
    return true;
}

}  // namespace scada
}  // namespace arp
