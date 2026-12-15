#include "arp/wf/ns3000_rule_translator.h"

#include <QRegularExpression>
#include <QStringList>
#include <QVector>

namespace arp {
namespace wf {

namespace {

bool isIdentStart(QChar ch) {
    return ch.isLetter() || ch == QLatin1Char('_');
}

bool isIdentChar(QChar ch) {
    return ch.isLetterOrNumber() || ch == QLatin1Char('_');
}

bool isPureDigits(const QString &text) {
    if (text.isEmpty()) {
        return false;
    }
    for (int i = 0; i < text.size(); ++i) {
        if (!text.at(i).isDigit()) {
            return false;
        }
    }
    return true;
}

bool containsLuaHelperCall(const QString &expr) {
    static const QRegularExpression kHelper(
        QStringLiteral("\\b(ALL|NEED|EQ|NE|GT|GE|LT|LE)\\s*\\("));
    return kHelper.match(expr).hasMatch();
}

// 严格收紧透传判定：只要出现 NS3000 点位/符号、比较符、逻辑词或大小写混用点位引用，
// 一律进入结构化翻译器，杜绝混用表达式（如 NEED(YX(1001) = 0, 11) 或 EQ(...) AND EQ(...)）误透传。
bool containsNonPassthroughSyntax(const QString &expr) {
    if (expr.contains(QStringLiteral("&&")) || expr.contains(QStringLiteral("||")) ||
        expr.contains(QStringLiteral("!=")) || expr.contains(QStringLiteral("<>")) ||
        expr.contains(QStringLiteral("~=")) || expr.contains(QLatin1Char('!')) ||
        expr.contains(QLatin1Char('=')) || expr.contains(QLatin1Char('<')) ||
        expr.contains(QLatin1Char('>')) || expr.contains(QLatin1Char('@')) ||
        expr.contains(QLatin1Char('['))) {
        return true;
    }
    static const QRegularExpression kLogicWord(
        QStringLiteral("\\b(and|or|not)\\b"), QRegularExpression::CaseInsensitiveOption);
    if (kLogicWord.match(expr).hasMatch()) {
        return true;
    }
    static const QRegularExpression kUpperPoint(
        QStringLiteral("\\b(YX|Yx|yX|YC|Yc|yC)\\s*\\("));
    return kUpperPoint.match(expr).hasMatch();
}

enum class TokenKind {
    End,
    Number,
    String,
    Ident,
    At,
    LParen,
    RParen,
    LBracket,
    RBracket,
    Comma,
    Or,
    And,
    Not,
    Eq,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,
    Plus,
    Minus,
    Star,
    Slash,
    Percent,
    Caret
};

struct Token {
    TokenKind kind;
    QString text;

    Token() : kind(TokenKind::End) {}
    Token(TokenKind k, const QString &t) : kind(k), text(t) {}
};

bool tokenize(const QString &src, QVector<Token> *out, QString *error) {
    out->clear();
    int i = 0;
    const int n = src.size();
    while (i < n) {
        const QChar c = src.at(i);
        if (c.isSpace()) {
            ++i;
            continue;
        }
        const QChar next = (i + 1 < n) ? src.at(i + 1) : QChar();
        if (c == QLatin1Char('\'') || c == QLatin1Char('"')) {
            const QChar quote = c;
            QString lit;
            lit.append(c);
            ++i;
            bool closed = false;
            while (i < n) {
                const QChar ch = src.at(i);
                lit.append(ch);
                ++i;
                if (ch == QLatin1Char('\\') && i < n) {
                    lit.append(src.at(i));
                    ++i;
                    continue;
                }
                if (ch == quote) {
                    closed = true;
                    break;
                }
            }
            if (!closed) {
                if (error != nullptr) {
                    *error = Ns3000RuleTranslator::tr("规则表达式引号或括号未闭合");
                }
                return false;
            }
            out->append(Token(TokenKind::String, lit));
            continue;
        }
        if (c.isDigit() || (c == QLatin1Char('.') && next.isDigit())) {
            const int start = i;
            bool seenDot = false;
            while (i < n) {
                const QChar ch = src.at(i);
                if (ch.isDigit()) {
                    ++i;
                } else if (ch == QLatin1Char('.') && !seenDot) {
                    seenDot = true;
                    ++i;
                } else {
                    break;
                }
            }
            if (i < n && (src.at(i) == QLatin1Char('e') || src.at(i) == QLatin1Char('E'))) {
                const int expStart = i;
                ++i;
                if (i < n && (src.at(i) == QLatin1Char('+') || src.at(i) == QLatin1Char('-'))) {
                    ++i;
                }
                if (i < n && src.at(i).isDigit()) {
                    while (i < n && src.at(i).isDigit()) {
                        ++i;
                    }
                } else {
                    i = expStart;
                }
            }
            out->append(Token(TokenKind::Number, src.mid(start, i - start)));
            continue;
        }
        if (isIdentStart(c)) {
            const int start = i;
            ++i;
            while (i < n && isIdentChar(src.at(i))) {
                ++i;
            }
            out->append(Token(TokenKind::Ident, src.mid(start, i - start)));
            continue;
        }
        if (c == QLatin1Char('&') && next == QLatin1Char('&')) {
            out->append(Token(TokenKind::And, QStringLiteral("&&")));
            i += 2;
            continue;
        }
        if (c == QLatin1Char('|') && next == QLatin1Char('|')) {
            out->append(Token(TokenKind::Or, QStringLiteral("||")));
            i += 2;
            continue;
        }
        if (c == QLatin1Char('!') && next == QLatin1Char('=')) {
            out->append(Token(TokenKind::Ne, QStringLiteral("!=")));
            i += 2;
            continue;
        }
        if (c == QLatin1Char('<') && next == QLatin1Char('>')) {
            out->append(Token(TokenKind::Ne, QStringLiteral("<>")));
            i += 2;
            continue;
        }
        if (c == QLatin1Char('~') && next == QLatin1Char('=')) {
            out->append(Token(TokenKind::Ne, QStringLiteral("~=")));
            i += 2;
            continue;
        }
        if (c == QLatin1Char('=') && next == QLatin1Char('=')) {
            out->append(Token(TokenKind::Eq, QStringLiteral("==")));
            i += 2;
            continue;
        }
        if (c == QLatin1Char('<') && next == QLatin1Char('=')) {
            out->append(Token(TokenKind::Le, QStringLiteral("<=")));
            i += 2;
            continue;
        }
        if (c == QLatin1Char('>') && next == QLatin1Char('=')) {
            out->append(Token(TokenKind::Ge, QStringLiteral(">=")));
            i += 2;
            continue;
        }
        switch (c.unicode()) {
            case '(':
                out->append(Token(TokenKind::LParen, QStringLiteral("(")));
                break;
            case ')':
                out->append(Token(TokenKind::RParen, QStringLiteral(")")));
                break;
            case '[':
                out->append(Token(TokenKind::LBracket, QStringLiteral("[")));
                break;
            case ']':
                out->append(Token(TokenKind::RBracket, QStringLiteral("]")));
                break;
            case ',':
                out->append(Token(TokenKind::Comma, QStringLiteral(",")));
                break;
            case '@':
                out->append(Token(TokenKind::At, QStringLiteral("@")));
                break;
            case '!':
                out->append(Token(TokenKind::Not, QStringLiteral("!")));
                break;
            case '=':
                out->append(Token(TokenKind::Eq, QStringLiteral("=")));
                break;
            case '<':
                out->append(Token(TokenKind::Lt, QStringLiteral("<")));
                break;
            case '>':
                out->append(Token(TokenKind::Gt, QStringLiteral(">")));
                break;
            case '+':
                out->append(Token(TokenKind::Plus, QStringLiteral("+")));
                break;
            case '-':
                out->append(Token(TokenKind::Minus, QStringLiteral("-")));
                break;
            case '*':
                out->append(Token(TokenKind::Star, QStringLiteral("*")));
                break;
            case '/':
                out->append(Token(TokenKind::Slash, QStringLiteral("/")));
                break;
            case '%':
                out->append(Token(TokenKind::Percent, QStringLiteral("%")));
                break;
            case '^':
                out->append(Token(TokenKind::Caret, QStringLiteral("^")));
                break;
            default:
                if (error != nullptr) {
                    *error = Ns3000RuleTranslator::tr("规则表达式包含无法识别的字符「%1」").arg(c);
                }
                return false;
        }
        ++i;
    }
    out->append(Token(TokenKind::End, QString()));
    return true;
}

// 递归下降翻译器：将 NS3000 / 混用逻辑表达式编译为按数值真值求值并严格传播 MISSING 的 Lua 表达式。
// 运算符优先级（由低到高）：OR/|| < AND/&& < NOT/! < 比较(==/=/!=/<>/~=/</<=/>/>=) < +/- < *///% < 一元-/+ < ^。
class ExprParser {
public:
    explicit ExprParser(const QVector<Token> &tokens) : m_tokens(tokens), m_pos(0) {}

    bool parse(QString *luaOut, QString *error) {
        QString expr;
        if (!parseOr(&expr, error)) {
            return false;
        }
        if (peek().kind != TokenKind::End) {
            if (error != nullptr) {
                *error = (peek().kind == TokenKind::RParen)
                             ? Ns3000RuleTranslator::tr("规则表达式括号不匹配")
                             : Ns3000RuleTranslator::tr("规则表达式存在多余记号「%1」")
                                   .arg(peek().text);
            }
            return false;
        }
        *luaOut = expr;
        return true;
    }

private:
    const Token &peek(int offset = 0) const {
        const int idx = m_pos + offset;
        if (idx < 0 || idx >= m_tokens.size()) {
            return m_tokens.last();
        }
        return m_tokens.at(idx);
    }

    const Token &advance() {
        const Token &cur = peek();
        if (m_pos + 1 < m_tokens.size()) {
            ++m_pos;
        }
        return cur;
    }

    bool isWord(const Token &tok, const char *upperWord) const {
        return tok.kind == TokenKind::Ident &&
               tok.text.compare(QLatin1String(upperWord), Qt::CaseInsensitive) == 0;
    }

    bool matchOrOp() {
        if (peek().kind == TokenKind::Or || isWord(peek(), "OR")) {
            advance();
            return true;
        }
        return false;
    }

    bool matchAndOp() {
        if (peek().kind == TokenKind::And || isWord(peek(), "AND")) {
            advance();
            return true;
        }
        return false;
    }

    bool matchNotOp() {
        if (peek().kind == TokenKind::Not || isWord(peek(), "NOT")) {
            advance();
            return true;
        }
        return false;
    }

    bool parseOr(QString *out, QString *error) {
        QString lhs;
        if (!parseAnd(&lhs, error)) {
            return false;
        }
        while (matchOrOp()) {
            QString rhs;
            if (!parseAnd(&rhs, error)) {
                return false;
            }
            lhs = QStringLiteral("WF_OR(%1, %2)").arg(lhs, rhs);
        }
        *out = lhs;
        return true;
    }

    bool parseAnd(QString *out, QString *error) {
        QString lhs;
        if (!parseNot(&lhs, error)) {
            return false;
        }
        while (matchAndOp()) {
            QString rhs;
            if (!parseNot(&rhs, error)) {
                return false;
            }
            lhs = QStringLiteral("WF_AND(%1, %2)").arg(lhs, rhs);
        }
        *out = lhs;
        return true;
    }

    bool parseNot(QString *out, QString *error) {
        if (matchNotOp()) {
            QString inner;
            if (!parseNot(&inner, error)) {
                return false;
            }
            *out = QStringLiteral("WF_NOT(%1)").arg(inner);
            return true;
        }
        return parseComparison(out, error);
    }

    bool parseComparison(QString *out, QString *error) {
        QString lhs;
        if (!parseAdd(&lhs, error)) {
            return false;
        }
        const char *fn = nullptr;
        switch (peek().kind) {
            case TokenKind::Eq:
                fn = "EQ";
                break;
            case TokenKind::Ne:
                fn = "NE";
                break;
            case TokenKind::Lt:
                fn = "LT";
                break;
            case TokenKind::Le:
                fn = "LE";
                break;
            case TokenKind::Gt:
                fn = "GT";
                break;
            case TokenKind::Ge:
                fn = "GE";
                break;
            default:
                break;
        }
        if (fn != nullptr) {
            advance();
            QString rhs;
            if (!parseAdd(&rhs, error)) {
                return false;
            }
            *out = QStringLiteral("%1(%2, %3)").arg(QLatin1String(fn), lhs, rhs);
            return true;
        }
        *out = lhs;
        return true;
    }

    bool parseAdd(QString *out, QString *error) {
        QString lhs;
        if (!parseMul(&lhs, error)) {
            return false;
        }
        while (peek().kind == TokenKind::Plus || peek().kind == TokenKind::Minus) {
            const QString op = advance().text;
            QString rhs;
            if (!parseMul(&rhs, error)) {
                return false;
            }
            lhs = QStringLiteral("(%1 %2 %3)").arg(lhs, op, rhs);
        }
        *out = lhs;
        return true;
    }

    bool parseMul(QString *out, QString *error) {
        QString lhs;
        if (!parseUnary(&lhs, error)) {
            return false;
        }
        while (peek().kind == TokenKind::Star || peek().kind == TokenKind::Slash ||
               peek().kind == TokenKind::Percent) {
            const QString op = advance().text;
            QString rhs;
            if (!parseUnary(&rhs, error)) {
                return false;
            }
            lhs = QStringLiteral("(%1 %2 %3)").arg(lhs, op, rhs);
        }
        *out = lhs;
        return true;
    }

    bool parseUnary(QString *out, QString *error) {
        if (peek().kind == TokenKind::Minus) {
            advance();
            QString inner;
            if (!parseUnary(&inner, error)) {
                return false;
            }
            *out = QStringLiteral("(-%1)").arg(inner);
            return true;
        }
        if (peek().kind == TokenKind::Plus) {
            advance();
            return parseUnary(out, error);
        }
        if (matchNotOp()) {
            QString inner;
            if (!parseUnary(&inner, error)) {
                return false;
            }
            *out = QStringLiteral("WF_NOT(%1)").arg(inner);
            return true;
        }
        return parsePow(out, error);
    }

    bool parsePow(QString *out, QString *error) {
        QString lhs;
        if (!parsePrimary(&lhs, error)) {
            return false;
        }
        if (peek().kind == TokenKind::Caret) {
            advance();
            QString rhs;
            if (!parseUnary(&rhs, error)) {
                return false;
            }
            lhs = QStringLiteral("(%1 ^ %2)").arg(lhs, rhs);
        }
        *out = lhs;
        return true;
    }

    bool parsePrimary(QString *out, QString *error) {
        const Token tok = peek();
        if (tok.kind == TokenKind::Number || tok.kind == TokenKind::String) {
            advance();
            *out = tok.text;
            return true;
        }
        if (tok.kind == TokenKind::At) {
            advance();
            const Token idTok = peek();
            if (idTok.kind != TokenKind::Number || !isPureDigits(idTok.text)) {
                if (error != nullptr) {
                    *error = Ns3000RuleTranslator::tr("@ 点位引用后必须是数字点号");
                }
                return false;
            }
            advance();
            *out = QStringLiteral("yx(%1)").arg(idTok.text);
            return true;
        }
        if (tok.kind == TokenKind::LParen) {
            advance();
            QString inner;
            if (!parseOr(&inner, error)) {
                return false;
            }
            if (peek().kind != TokenKind::RParen) {
                if (error != nullptr) {
                    *error = Ns3000RuleTranslator::tr("规则表达式引号或括号未闭合");
                }
                return false;
            }
            advance();
            *out = QStringLiteral("(%1)").arg(inner);
            return true;
        }
        if (tok.kind == TokenKind::Ident) {
            advance();
            const QString upper = tok.text.toUpper();
            const bool isYx = (upper == QLatin1String("YX"));
            const bool isYc = (upper == QLatin1String("YC"));
            if ((isYx || isYc) && peek().kind == TokenKind::LBracket) {
                advance();
                const Token idTok = peek();
                if (idTok.kind != TokenKind::Number || !isPureDigits(idTok.text)) {
                    if (error != nullptr) {
                        *error = Ns3000RuleTranslator::tr("点位索引内必须是数字点号");
                    }
                    return false;
                }
                advance();
                if (peek().kind != TokenKind::RBracket) {
                    if (error != nullptr) {
                        *error = Ns3000RuleTranslator::tr("规则表达式方括号未闭合");
                    }
                    return false;
                }
                advance();
                *out = QStringLiteral("%1(%2)")
                           .arg(isYx ? QStringLiteral("yx") : QStringLiteral("yc"), idTok.text);
                return true;
            }
            if (peek().kind == TokenKind::LParen) {
                advance();
                QStringList args;
                if (peek().kind != TokenKind::RParen) {
                    for (;;) {
                        QString arg;
                        if (!parseOr(&arg, error)) {
                            return false;
                        }
                        args.append(arg);
                        if (peek().kind == TokenKind::Comma) {
                            advance();
                            continue;
                        }
                        break;
                    }
                }
                if (peek().kind != TokenKind::RParen) {
                    if (error != nullptr) {
                        *error = Ns3000RuleTranslator::tr("规则表达式引号或括号未闭合");
                    }
                    return false;
                }
                advance();
                const QString fnName =
                    isYx ? QStringLiteral("yx") : (isYc ? QStringLiteral("yc") : tok.text);
                *out = QStringLiteral("%1(%2)").arg(fnName, args.join(QStringLiteral(", ")));
                return true;
            }
            if (upper == QLatin1String("AND") || upper == QLatin1String("OR")) {
                if (error != nullptr) {
                    *error = Ns3000RuleTranslator::tr("规则表达式在「%1」处缺少操作数").arg(tok.text);
                }
                return false;
            }
            *out = tok.text;
            return true;
        }
        if (error != nullptr) {
            *error = (tok.kind == TokenKind::End)
                         ? Ns3000RuleTranslator::tr("规则表达式不完整")
                         : Ns3000RuleTranslator::tr("规则表达式在「%1」处语法有误").arg(tok.text);
        }
        return false;
    }

    const QVector<Token> &m_tokens;
    int m_pos;
};

}  // namespace

bool Ns3000RuleTranslator::toLua(const QString &WFEXP, QString *lua, QString *error) const {
    const QString trimmed = WFEXP.trimmed();
    if (trimmed.isEmpty()) {
        if (error != nullptr) {
            *error = tr("五防规则表达式为空");
        }
        return false;
    }

    // 仅纯标准 Lua 规则函数写法（不含 NS3000 点位/中缀逻辑/比较符）时直接透传，保留负提示码语义。
    if (containsLuaHelperCall(trimmed) && !containsNonPassthroughSyntax(trimmed)) {
        *lua = trimmed;
        return true;
    }

    QVector<Token> tokens;
    if (!tokenize(trimmed, &tokens, error)) {
        return false;
    }
    ExprParser parser(tokens);
    QString translated;
    if (!parser.parse(&translated, error)) {
        return false;
    }
    *lua = translated.trimmed();
    return true;
}

}  // namespace wf
}  // namespace arp
