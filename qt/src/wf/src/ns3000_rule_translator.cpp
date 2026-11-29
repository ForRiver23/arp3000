#include "arp/wf/ns3000_rule_translator.h"

#include <QRegularExpression>

namespace arp {
namespace wf {

namespace {

bool isIdentChar(QChar ch) {
    return ch.isLetterOrNumber() || ch == QLatin1Char('_');
}

bool containsLuaHelperCall(const QString &expr) {
    static const QRegularExpression kHelper(
        QStringLiteral("\\b(ALL|NEED|EQ|NE|GT|GE|LT|LE)\\s*\\("));
    return kHelper.match(expr).hasMatch();
}

}  // namespace

bool Ns3000RuleTranslator::toLua(const QString &WFEXP, QString *lua, QString *error) const {
    const QString trimmed = WFEXP.trimmed();
    if (trimmed.isEmpty()) {
        if (error != nullptr) {
            *error = tr("五防规则表达式为空");
        }
        return false;
    }

    // 已经采用本仓库标准 Lua 规则函数写法时直接透传，避免破坏既有公式与负提示码语义。
    if (containsLuaHelperCall(trimmed) && !trimmed.contains(QStringLiteral("&&")) &&
        !trimmed.contains(QStringLiteral("||")) && !trimmed.contains(QStringLiteral("!=")) &&
        !trimmed.contains(QStringLiteral("<>")) && !trimmed.contains(QLatin1Char('@')) &&
        !trimmed.contains(QLatin1Char('['))) {
        *lua = trimmed;
        return true;
    }

    QString out = trimmed;
    // 1. 点位引用标准化：YX[id] / YX(id) -> yx(id)，YC[id] / YC(id) -> yc(id)，@id -> yx(id)。
    out.replace(QRegularExpression(QStringLiteral("\\b[Yy][Xx]\\s*\\[\\s*(\\d+)\\s*\\]")),
                QStringLiteral("yx(\\1)"));
    out.replace(QRegularExpression(QStringLiteral("\\b[Yy][Xx]\\s*\\(\\s*(\\d+)\\s*\\)")),
                QStringLiteral("yx(\\1)"));
    out.replace(QRegularExpression(QStringLiteral("\\b[Yy][Cc]\\s*\\[\\s*(\\d+)\\s*\\]")),
                QStringLiteral("yc(\\1)"));
    out.replace(QRegularExpression(QStringLiteral("\\b[Yy][Cc]\\s*\\(\\s*(\\d+)\\s*\\)")),
                QStringLiteral("yc(\\1)"));
    out.replace(QRegularExpression(QStringLiteral("@(\\d+)")), QStringLiteral("yx(\\1)"));

    // 2. 逐字符翻译运算符，跳过字符串字面量，并校验括号匹配。
    QString translated;
    translated.reserve(out.size() + 32);
    int parenDepth = 0;
    bool inQuote = false;
    QChar quoteChar;
    for (int i = 0; i < out.size(); ++i) {
        const QChar c = out.at(i);
        const QChar next = (i + 1 < out.size()) ? out.at(i + 1) : QChar();
        if (inQuote) {
            translated.append(c);
            if (c == quoteChar) {
                inQuote = false;
            }
            continue;
        }
        if (c == QLatin1Char('\'') || c == QLatin1Char('"')) {
            inQuote = true;
            quoteChar = c;
            translated.append(c);
            continue;
        }
        if (c == QLatin1Char('(')) {
            ++parenDepth;
            translated.append(c);
            continue;
        }
        if (c == QLatin1Char(')')) {
            --parenDepth;
            if (parenDepth < 0) {
                if (error != nullptr) {
                    *error = tr("规则表达式括号不匹配");
                }
                return false;
            }
            translated.append(c);
            continue;
        }
        if (c == QLatin1Char('&') && next == QLatin1Char('&')) {
            translated.append(QStringLiteral(" and "));
            ++i;
            continue;
        }
        if (c == QLatin1Char('|') && next == QLatin1Char('|')) {
            translated.append(QStringLiteral(" or "));
            ++i;
            continue;
        }
        if (c == QLatin1Char('!') && next == QLatin1Char('=')) {
            translated.append(QStringLiteral(" ~= "));
            ++i;
            continue;
        }
        if (c == QLatin1Char('<') && next == QLatin1Char('>')) {
            translated.append(QStringLiteral(" ~= "));
            ++i;
            continue;
        }
        if (c == QLatin1Char('!')) {
            translated.append(QStringLiteral(" not "));
            continue;
        }
        if (c == QLatin1Char('=')) {
            if (next == QLatin1Char('=')) {
                translated.append(QStringLiteral(" == "));
                ++i;
            } else {
                const QChar prev = (i > 0) ? out.at(i - 1) : QChar();
                if (prev == QLatin1Char('<') || prev == QLatin1Char('>') ||
                    prev == QLatin1Char('~') || prev == QLatin1Char('!')) {
                    translated.append(c);
                } else {
                    translated.append(QStringLiteral(" == "));
                }
            }
            continue;
        }
        if (c.isLetter()) {
            int end = i + 1;
            while (end < out.size() && isIdentChar(out.at(end))) {
                ++end;
            }
            const QString word = out.mid(i, end - i);
            const QString upper = word.toUpper();
            if (upper == QLatin1String("AND")) {
                translated.append(QStringLiteral("and"));
            } else if (upper == QLatin1String("OR")) {
                translated.append(QStringLiteral("or"));
            } else if (upper == QLatin1String("NOT")) {
                translated.append(QStringLiteral("not"));
            } else {
                translated.append(word);
            }
            i = end - 1;
            continue;
        }
        translated.append(c);
    }

    if (inQuote || parenDepth != 0) {
        if (error != nullptr) {
            *error = tr("规则表达式引号或括号未闭合");
        }
        return false;
    }

    // 3. LuaRuleEvaluator 接受真/假或数值（>0 满足，0 不满足，负数 -code 提示码）；
    //    纯逻辑表达式直接返回真/假，或已含 ALL/NEED 返回数值，均无需再包装。
    *lua = translated.trimmed();
    return true;
}

}  // namespace wf
}  // namespace arp
