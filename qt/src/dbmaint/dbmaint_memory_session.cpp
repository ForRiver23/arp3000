#include "dbmaint_session.h"

#include "dbmaint_schema.h"
#include "dbmaint_sql.h"
#include "dbmaint_text.h"

#include <QHash>
#include <QtGlobal>

namespace arp {
namespace dbmaint {

namespace {

bool setError(QString *errorMessage, const QString &text)
{
    if (errorMessage != 0) {
        *errorMessage = text;
    }
    return false;
}

enum TokKind {
    TokEnd = 0,
    TokIdent = 1,
    TokString = 2,
    TokNumber = 3,
    TokComma = 4,
    TokLParen = 5,
    TokRParen = 6,
    TokStar = 7,
    TokLt = 8,
    TokGt = 9,
    TokEq = 10,
    TokSemi = 11
};

struct Tok {
    int kind;
    QString text;

    Tok()
        : kind(TokEnd) {
    }
};

class Lexer {
public:
    explicit Lexer(const QString &sql)
        : m_sql(sql)
        , m_index(0) {
    }

    Tok next()
    {
        Tok token;
        while (m_index < m_sql.size() && m_sql.at(m_index).isSpace()) {
            ++m_index;
        }
        if (m_index >= m_sql.size()) {
            token.kind = TokEnd;
            return token;
        }
        const QChar ch = m_sql.at(m_index);
        if (ch == QLatin1Char(',')) {
            ++m_index;
            token.kind = TokComma;
            return token;
        }
        if (ch == QLatin1Char('(')) {
            ++m_index;
            token.kind = TokLParen;
            return token;
        }
        if (ch == QLatin1Char(')')) {
            ++m_index;
            token.kind = TokRParen;
            return token;
        }
        if (ch == QLatin1Char('*')) {
            ++m_index;
            token.kind = TokStar;
            return token;
        }
        if (ch == QLatin1Char('<')) {
            ++m_index;
            token.kind = TokLt;
            return token;
        }
        if (ch == QLatin1Char('>')) {
            ++m_index;
            token.kind = TokGt;
            return token;
        }
        if (ch == QLatin1Char('=')) {
            ++m_index;
            token.kind = TokEq;
            return token;
        }
        if (ch == QLatin1Char(';')) {
            ++m_index;
            token.kind = TokSemi;
            return token;
        }
        if (ch == QLatin1Char('\'')) {
            ++m_index;
            QString text;
            while (m_index < m_sql.size()) {
                if (m_sql.at(m_index) == QLatin1Char('\'')) {
                    if (m_index + 1 < m_sql.size() && m_sql.at(m_index + 1) == QLatin1Char('\'')) {
                        text += QLatin1Char('\'');
                        m_index += 2;
                        continue;
                    }
                    ++m_index;
                    token.kind = TokString;
                    token.text = text;
                    return token;
                }
                text += m_sql.at(m_index);
                ++m_index;
            }
            token.kind = TokEnd;
            token.text = QString::fromLatin1("unclosed");
            return token;
        }
        if (ch == QLatin1Char('"')) {
            ++m_index;
            QString text;
            while (m_index < m_sql.size() && m_sql.at(m_index) != QLatin1Char('"')) {
                text += m_sql.at(m_index);
                ++m_index;
            }
            if (m_index >= m_sql.size()) {
                token.kind = TokEnd;
                token.text = QString::fromLatin1("unclosed");
                return token;
            }
            ++m_index;
            token.kind = TokIdent;
            token.text = text.toUpper();
            return token;
        }
        if (ch.isDigit() || (ch == QLatin1Char('-') && m_index + 1 < m_sql.size()
                             && m_sql.at(m_index + 1).isDigit())) {
            const int start = m_index;
            if (ch == QLatin1Char('-')) {
                ++m_index;
            }
            while (m_index < m_sql.size()
                   && (m_sql.at(m_index).isDigit() || m_sql.at(m_index) == QLatin1Char('.'))) {
                ++m_index;
            }
            token.kind = TokNumber;
            token.text = m_sql.mid(start, m_index - start);
            return token;
        }
        if (ch.isLetter() || ch == QLatin1Char('_')) {
            const int start = m_index;
            while (m_index < m_sql.size()
                   && (m_sql.at(m_index).isLetterOrNumber() || m_sql.at(m_index) == QLatin1Char('_'))) {
                ++m_index;
            }
            token.kind = TokIdent;
            token.text = m_sql.mid(start, m_index - start).toUpper();
            return token;
        }
        token.kind = TokEnd;
        token.text = QString::fromLatin1("bad");
        return token;
    }

private:
    QString m_sql;
    int m_index;
};

enum CmpOp {
    OpEq = 1,
    OpLt = 2,
    OpGt = 3,
    OpLe = 4,
    OpGe = 5,
    OpIsNull = 6,
    OpIsNotNull = 7
};

struct Cond {
    QString column;
    int op;
    SqlValue value;

    Cond()
        : op(OpEq) {
    }
};

enum StmtKind {
    StmtNone = 0,
    StmtSelect = 1,
    StmtInsert = 2,
    StmtUpdate = 3,
    StmtDelete = 4
};

struct Statement {
    int kind;
    bool countStar;
    bool star;
    QString table;
    QStringList columns;
    QVector<SqlValue> values;
    QVector<Cond> where;

    Statement()
        : kind(StmtNone)
        , countStar(false)
        , star(false) {
    }
};

class Parser {
public:
    explicit Parser(const QString &sql)
        : m_pos(0)
        , m_broken(false) {
        Lexer lexer(sql);
        for (;;) {
            Tok token = lexer.next();
            if (token.kind == TokEnd && (token.text == QLatin1String("unclosed")
                                         || token.text == QLatin1String("bad"))) {
                m_broken = true;
                break;
            }
            m_tokens.append(token);
            if (token.kind == TokEnd) {
                break;
            }
        }
    }

    bool parse(Statement *statement, QString *errorMessage)
    {
        if (statement == 0) {
            return setError(errorMessage, trLine("无法解析语句"));
        }
        if (m_broken || m_tokens.isEmpty()) {
            return setError(errorMessage, trLine("无法解析语句"));
        }
        if (!acceptIdent("SELECT") && !acceptIdent("INSERT") && !acceptIdent("UPDATE")
            && !acceptIdent("DELETE")) {
            return setError(errorMessage, trLine("无法解析语句"));
        }
        --m_pos;
        if (checkIdent("SELECT")) {
            return parseSelect(statement, errorMessage);
        }
        if (checkIdent("INSERT")) {
            return parseInsert(statement, errorMessage);
        }
        if (checkIdent("UPDATE")) {
            return parseUpdate(statement, errorMessage);
        }
        return parseDelete(statement, errorMessage);
    }

private:
    bool checkIdent(const char *word) const
    {
        return m_tokens.at(m_pos).kind == TokIdent
            && m_tokens.at(m_pos).text == QLatin1String(word);
    }

    bool acceptKind(int kind)
    {
        if (m_tokens.at(m_pos).kind == kind) {
            ++m_pos;
            return true;
        }
        return false;
    }

    bool acceptIdent(const char *word)
    {
        if (checkIdent(word)) {
            ++m_pos;
            return true;
        }
        return false;
    }

    bool expectIdent(QString *text, QString *errorMessage)
    {
        if (m_tokens.at(m_pos).kind != TokIdent) {
            return setError(errorMessage, trLine("无法解析语句"));
        }
        const QString name = m_tokens.at(m_pos).text;
        if (!isSafeIdent(name)) {
            return setError(errorMessage, trLine("语句里的名字不能使用"));
        }
        ++m_pos;
        if (text != 0) {
            *text = name;
        }
        return true;
    }

    bool expectKind(int kind, QString *errorMessage)
    {
        if (!acceptKind(kind)) {
            return setError(errorMessage, trLine("无法解析语句"));
        }
        return true;
    }

    bool parseValue(SqlValue *value, QString *errorMessage)
    {
        if (acceptIdent("NULL")) {
            *value = SqlValue::null();
            return true;
        }
        if (acceptIdent("TO_DATE")) {
            QString dateText;
            if (!expectKind(TokLParen, errorMessage)) {
                return false;
            }
            if (m_tokens.at(m_pos).kind != TokString) {
                return setError(errorMessage, trLine("无法解析语句"));
            }
            dateText = m_tokens.at(m_pos).text;
            ++m_pos;
            if (!expectKind(TokComma, errorMessage) || m_tokens.at(m_pos).kind != TokString) {
                return setError(errorMessage, trLine("无法解析语句"));
            }
            ++m_pos;
            if (!expectKind(TokRParen, errorMessage)) {
                return false;
            }
            QString normalized;
            if (!normalizeDateTime(dateText, &normalized, errorMessage)) {
                return false;
            }
            *value = SqlValue::fromText(normalized);
            return true;
        }
        if (m_tokens.at(m_pos).kind == TokString || m_tokens.at(m_pos).kind == TokNumber) {
            *value = SqlValue::fromText(m_tokens.at(m_pos).text);
            ++m_pos;
            return true;
        }
        return setError(errorMessage, trLine("无法解析语句"));
    }

    bool parseOp(int *op, QString *errorMessage)
    {
        if (acceptKind(TokLt)) {
            *op = acceptKind(TokEq) ? OpLe : OpLt;
            return true;
        }
        if (acceptKind(TokGt)) {
            *op = acceptKind(TokEq) ? OpGe : OpGt;
            return true;
        }
        if (acceptKind(TokEq)) {
            *op = OpEq;
            return true;
        }
        return setError(errorMessage, trLine("无法解析语句"));
    }

    bool parseCond(Cond *cond, QString *errorMessage)
    {
        if (!expectIdent(&cond->column, errorMessage)) {
            return false;
        }
        if (acceptIdent("IS")) {
            const bool negative = acceptIdent("NOT");
            if (!acceptIdent("NULL")) {
                return setError(errorMessage, trLine("无法解析语句"));
            }
            cond->op = negative ? OpIsNotNull : OpIsNull;
            return true;
        }
        if (!parseOp(&cond->op, errorMessage)) {
            return false;
        }
        return parseValue(&cond->value, errorMessage);
    }

    bool parseWhere(QVector<Cond> *where, bool required, QString *errorMessage)
    {
        if (!acceptIdent("WHERE")) {
            if (required) {
                return setError(errorMessage, trLine("拒绝不带条件的更新或删除"));
            }
            return true;
        }
        for (;;) {
            Cond cond;
            if (!parseCond(&cond, errorMessage)) {
                return false;
            }
            where->append(cond);
            if (!acceptIdent("AND")) {
                break;
            }
        }
        if (where->isEmpty()) {
            return setError(errorMessage, trLine("拒绝不带条件的更新或删除"));
        }
        return true;
    }

    bool finish(QString *errorMessage)
    {
        acceptKind(TokSemi);
        if (m_tokens.at(m_pos).kind != TokEnd) {
            return setError(errorMessage, trLine("无法解析语句"));
        }
        return true;
    }

    bool parseSelect(Statement *statement, QString *errorMessage)
    {
        statement->kind = StmtSelect;
        if (!expectKind(TokIdent, errorMessage)) {
            return false;
        }
        if (checkIdent("COUNT")) {
            ++m_pos;
            if (!expectKind(TokLParen, errorMessage) || !expectKind(TokStar, errorMessage)
                || !expectKind(TokRParen, errorMessage)) {
                return false;
            }
            statement->countStar = true;
        } else if (acceptKind(TokStar)) {
            statement->star = true;
        } else {
            for (;;) {
                QString column;
                if (!expectIdent(&column, errorMessage)) {
                    return false;
                }
                statement->columns.append(column);
                if (!acceptKind(TokComma)) {
                    break;
                }
            }
        }
        if (!acceptIdent("FROM") || !expectIdent(&statement->table, errorMessage)) {
            return setError(errorMessage, trLine("无法解析语句"));
        }
        if (!parseWhere(&statement->where, false, errorMessage)) {
            return false;
        }
        return finish(errorMessage);
    }

    bool parseInsert(Statement *statement, QString *errorMessage)
    {
        statement->kind = StmtInsert;
        if (!acceptIdent("INSERT") || !acceptIdent("INTO") || !expectIdent(&statement->table, errorMessage)
            || !expectKind(TokLParen, errorMessage)) {
            return setError(errorMessage, trLine("无法解析语句"));
        }
        for (;;) {
            QString column;
            if (!expectIdent(&column, errorMessage)) {
                return false;
            }
            statement->columns.append(column);
            if (!acceptKind(TokComma)) {
                break;
            }
        }
        if (!expectKind(TokRParen, errorMessage) || !acceptIdent("VALUES")
            || !expectKind(TokLParen, errorMessage)) {
            return setError(errorMessage, trLine("无法解析语句"));
        }
        for (;;) {
            SqlValue value;
            if (!parseValue(&value, errorMessage)) {
                return false;
            }
            statement->values.append(value);
            if (!acceptKind(TokComma)) {
                break;
            }
        }
        if (!expectKind(TokRParen, errorMessage)) {
            return false;
        }
        if (statement->columns.size() != statement->values.size()) {
            return setError(errorMessage, trLine("写入列和值的数量不一致"));
        }
        return finish(errorMessage);
    }

    bool parseUpdate(Statement *statement, QString *errorMessage)
    {
        statement->kind = StmtUpdate;
        if (!acceptIdent("UPDATE") || !expectIdent(&statement->table, errorMessage) || !acceptIdent("SET")) {
            return setError(errorMessage, trLine("无法解析语句"));
        }
        for (;;) {
            QString column;
            SqlValue value;
            if (!expectIdent(&column, errorMessage) || !expectKind(TokEq, errorMessage)
                || !parseValue(&value, errorMessage)) {
                return false;
            }
            statement->columns.append(column);
            statement->values.append(value);
            if (!acceptKind(TokComma)) {
                break;
            }
        }
        if (!parseWhere(&statement->where, true, errorMessage)) {
            return false;
        }
        return finish(errorMessage);
    }

    bool parseDelete(Statement *statement, QString *errorMessage)
    {
        statement->kind = StmtDelete;
        if (!acceptIdent("DELETE") || !acceptIdent("FROM") || !expectIdent(&statement->table, errorMessage)) {
            return setError(errorMessage, trLine("无法解析语句"));
        }
        if (!parseWhere(&statement->where, true, errorMessage)) {
            return false;
        }
        return finish(errorMessage);
    }

    QVector<Tok> m_tokens;
    int m_pos;
    bool m_broken;
};

typedef QHash<QString, SqlValue> MemRow;

bool compareNumber(const QString &leftText, const QString &rightText, int op, bool *matched)
{
    if (!isNumberText(leftText) || !isNumberText(rightText)) {
        return false;
    }
    bool leftOk = false;
    bool rightOk = false;
    const double left = leftText.toDouble(&leftOk);
    const double right = rightText.toDouble(&rightOk);
    if (!leftOk || !rightOk) {
        return false;
    }
    if (op == OpEq) {
        const double diff = left > right ? left - right : right - left;
        *matched = diff < 0.0000001;
    } else if (op == OpLt) {
        *matched = left < right;
    } else if (op == OpGt) {
        *matched = left > right;
    } else if (op == OpLe) {
        *matched = left < right || (left > right ? left - right : right - left) < 0.0000001;
    } else if (op == OpGe) {
        *matched = left > right || (left > right ? left - right : right - left) < 0.0000001;
    } else {
        *matched = false;
    }
    return true;
}

bool matchCond(const MemRow &row, const Cond &cond)
{
    const SqlValue cell = row.value(cond.column, SqlValue::null());
    if (cond.op == OpIsNull) {
        return cell.isNull;
    }
    if (cond.op == OpIsNotNull) {
        return !cell.isNull;
    }
    if (cell.isNull || cond.value.isNull) {
        return false;
    }
    bool numeric = false;
    if (compareNumber(cell.text, cond.value.text, cond.op, &numeric)) {
        return numeric;
    }
    const int compared = QString::compare(cell.text, cond.value.text);
    if (cond.op == OpEq) {
        return compared == 0;
    }
    if (cond.op == OpLt) {
        return compared < 0;
    }
    if (cond.op == OpGt) {
        return compared > 0;
    }
    if (cond.op == OpLe) {
        return compared <= 0;
    }
    if (cond.op == OpGe) {
        return compared >= 0;
    }
    return false;
}

bool matchWhere(const MemRow &row, const QVector<Cond> &where)
{
    for (int i = 0; i < where.size(); ++i) {
        if (!matchCond(row, where.at(i))) {
            return false;
        }
    }
    return true;
}

bool columnAllowed(const QString &table, const QString &column, QString *errorMessage)
{
    const TableSpec *spec = findTable(table);
    if (spec == 0) {
        return true;
    }
    if (findColumn(*spec, column) == 0) {
        return setError(errorMessage, trLine("语句使用了这张表没有的列"));
    }
    return true;
}

} // namespace

struct MemorySession::Data {
    bool open;
    QHash<QString, QVector<MemRow> > tables;

    Data()
        : open(true) {
    }
};

MemorySession::MemorySession()
    : d(new Data) {
    const QStringList names = knownTableNames();
    for (int i = 0; i < names.size(); ++i) {
        d->tables.insert(names.at(i), QVector<MemRow>());
    }
}

MemorySession::~MemorySession()
{
    delete d;
    d = 0;
}

bool MemorySession::isOpen() const
{
    return d != 0 && d->open;
}

int MemorySession::rowCount(const QString &table) const
{
    const QString key = table.trimmed().toUpper();
    if (!d->tables.contains(key)) {
        return -1;
    }
    return d->tables.value(key).size();
}

QStringList MemorySession::tableNames() const
{
    QStringList names;
    const QList<QString> keys = d->tables.keys();
    for (int i = 0; i < keys.size(); ++i) {
        names.append(keys.at(i));
    }
    return names;
}

bool MemorySession::exec(const QString &sql, QString *errorMessage)
{
    if (!isOpen()) {
        return setError(errorMessage, trLine("会话未打开"));
    }
    Parser parser(sql);
    Statement statement;
    if (!parser.parse(&statement, errorMessage)) {
        return false;
    }
    if (statement.kind == StmtSelect) {
        return setError(errorMessage, trLine("查询请走 query"));
    }
    if (!isKnownTable(statement.table) || !d->tables.contains(statement.table)) {
        return setError(errorMessage, trLine("未知的表"));
    }
    QVector<MemRow> &rows = d->tables[statement.table];
    if (statement.kind == StmtInsert) {
        MemRow row;
        const TableSpec *spec = findTable(statement.table);
        for (int i = 0; i < statement.columns.size(); ++i) {
            if (!columnAllowed(statement.table, statement.columns.at(i), errorMessage)) {
                return false;
            }
            row.insert(statement.columns.at(i), statement.values.at(i));
        }
        if (spec != 0 && spec->primaryKey != 0 && spec->primaryKey[0] != '\0') {
            const QString key = QString::fromLatin1(spec->primaryKey);
            const SqlValue pk = row.value(key, SqlValue::null());
            if (pk.isNull || pk.text.isEmpty()) {
                return setError(errorMessage, trLine("主键不能为空"));
            }
            for (int i = 0; i < rows.size(); ++i) {
                const SqlValue have = rows.at(i).value(key, SqlValue::null());
                if (!have.isNull && have.text == pk.text) {
                    return setError(errorMessage, trLine("主键重复"));
                }
            }
        }
        rows.append(row);
        return true;
    }
    if (statement.kind == StmtUpdate) {
        for (int c = 0; c < statement.columns.size(); ++c) {
            if (!columnAllowed(statement.table, statement.columns.at(c), errorMessage)) {
                return false;
            }
        }
        for (int i = 0; i < rows.size(); ++i) {
            if (!matchWhere(rows.at(i), statement.where)) {
                continue;
            }
            for (int c = 0; c < statement.columns.size(); ++c) {
                rows[i].insert(statement.columns.at(c), statement.values.at(c));
            }
        }
        return true;
    }
    QVector<MemRow> kept;
    for (int i = 0; i < rows.size(); ++i) {
        if (!matchWhere(rows.at(i), statement.where)) {
            kept.append(rows.at(i));
        }
    }
    rows = kept;
    return true;
}

bool MemorySession::query(const QString &sql, RowCallback callback, void *userData, QString *errorMessage)
{
    if (!isOpen()) {
        return setError(errorMessage, trLine("会话未打开"));
    }
    if (callback == 0) {
        return setError(errorMessage, trLine("查询无法执行"));
    }
    Parser parser(sql);
    Statement statement;
    if (!parser.parse(&statement, errorMessage)) {
        return false;
    }
    if (statement.kind != StmtSelect) {
        return setError(errorMessage, trLine("写入请走 exec"));
    }
    if (!isKnownTable(statement.table) || !d->tables.contains(statement.table)) {
        return setError(errorMessage, trLine("未知的表"));
    }
    const QVector<MemRow> rows = d->tables.value(statement.table);
    QVector<MemRow> matched;
    for (int i = 0; i < rows.size(); ++i) {
        if (matchWhere(rows.at(i), statement.where)) {
            matched.append(rows.at(i));
        }
    }
    QStringList columns = statement.columns;
    if (statement.countStar) {
        columns.clear();
        columns.append(QString::fromLatin1("COUNT(*)"));
    } else if (statement.star) {
        const TableSpec *spec = findTable(statement.table);
        if (spec == 0) {
            return setError(errorMessage, trLine("这张表不能用星号查询"));
        }
        columns.clear();
        for (int i = 0; i < spec->columnCount; ++i) {
            columns.append(QString::fromLatin1(spec->columns[i].sqlName));
        }
    } else {
        for (int i = 0; i < columns.size(); ++i) {
            if (!columnAllowed(statement.table, columns.at(i), errorMessage)) {
                return false;
            }
        }
    }

    if (statement.countStar) {
        const QByteArray name = QByteArray("COUNT(*)");
        const QByteArray value = QByteArray::number(matched.size());
        const char *names[1];
        const char *values[1];
        names[0] = name.constData();
        values[0] = value.constData();
        callback(userData, 1, names, values);
        return true;
    }

    QVector<QByteArray> nameBytes;
    QVector<const char *> namePtrs;
    for (int i = 0; i < columns.size(); ++i) {
        nameBytes.append(columns.at(i).toUtf8());
    }
    for (int i = 0; i < nameBytes.size(); ++i) {
        namePtrs.append(nameBytes.at(i).constData());
    }
    for (int r = 0; r < matched.size(); ++r) {
        QVector<QByteArray> valueBytes;
        QVector<const char *> valuePtrs;
        valueBytes.resize(columns.size());
        valuePtrs.resize(columns.size());
        for (int c = 0; c < columns.size(); ++c) {
            const SqlValue cell = matched.at(r).value(columns.at(c), SqlValue::null());
            if (cell.isNull) {
                valuePtrs[c] = 0;
            } else {
                valueBytes[c] = cell.text.toUtf8();
                valuePtrs[c] = valueBytes.at(c).constData();
            }
        }
        const int stop = callback(userData,
                                  columns.size(),
                                  namePtrs.isEmpty() ? 0 : namePtrs.data(),
                                  valuePtrs.isEmpty() ? 0 : valuePtrs.data());
        if (stop != 0) {
            break;
        }
    }
    return true;
}

} // namespace dbmaint
} // namespace arp
