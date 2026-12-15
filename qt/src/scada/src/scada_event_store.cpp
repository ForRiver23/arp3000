#include "scada_event_store.h"

#include "arp/db/sql_dialect.h"
#include "arp/db/transaction.h"

#include <QDateTime>
#include <QJsonObject>
#include <QSet>
#include <QStringList>
#include <QVector>

#include <algorithm>

namespace arp {
namespace scada {
namespace {

using Statement = ScadaEventStore::Statement;
using StatementKind = ScadaEventStore::StatementKind;

// 成批事务提交时每批最多包含的语句数，避免告警风暴时逐条提交拖慢写库。
const int kFlushBatch = 256;
// 连续同确认人的变位确认合并为单条 YXID IN (...) UPDATE 时，每条 IN 最多携带的点数（兼顾四大方言上限）。
const int kAckInChunk = 256;

bool isInt(const DbParam &param) { return param.kind == DbParam::Integer; }
bool isText(const DbParam &param) { return param.kind == DbParam::Text; }
bool isOptText(const DbParam &param) {
    return param.kind == DbParam::Null || param.kind == DbParam::Text;
}
bool isReal(const DbParam &param) { return param.kind == DbParam::Real; }

bool validStatement(const Statement &stmt)
{
    const QList<DbParam> &p = stmt.params;
    switch (stmt.kind) {
    case StatementKind::Cos:
        return p.size() == 12 && isInt(p[0]) && isInt(p[1]) && isInt(p[2]) && isText(p[3])
               && isInt(p[4]) && isInt(p[5]) && isText(p[6]) && isInt(p[7]) && isInt(p[8])
               && isInt(p[9]) && isInt(p[10]) && isInt(p[11]);
    case StatementKind::Soe:
        return p.size() == 12 && isInt(p[0]) && isInt(p[1]) && isInt(p[2]) && isText(p[3])
               && isInt(p[4]) && isText(p[5]) && isText(p[6]) && isInt(p[7]) && isInt(p[8])
               && isInt(p[9]) && isInt(p[10]) && isInt(p[11]);
    case StatementKind::Limit:
        return p.size() == 16 && isInt(p[0]) && isInt(p[1]) && isInt(p[2]) && isInt(p[3])
               && isText(p[4]) && isInt(p[5]) && isText(p[6]) && isOptText(p[7]) && isReal(p[8])
               && isReal(p[9]) && isInt(p[10]) && isInt(p[11]) && isInt(p[12]) && isInt(p[13])
               && isInt(p[14]) && isReal(p[15]);
    case StatementKind::Operation:
        return p.size() == 14 && isInt(p[0]) && isInt(p[1]) && isInt(p[2]) && isText(p[3])
               && isOptText(p[4]) && isInt(p[5]) && isInt(p[6]) && isReal(p[7]) && isText(p[8])
               && isOptText(p[9]) && isOptText(p[10]) && isOptText(p[11]) && isText(p[12])
               && isInt(p[13]);
    case StatementKind::Ack:
        return p.size() == 3 && isInt(p[0]) && isText(p[1]) && isInt(p[2]);
    case StatementKind::Sequences:
        return p.size() == 4 && isInt(p[0]) && isInt(p[1]) && isInt(p[2]) && isInt(p[3]);
    }
    return false;
}

QString kindName(StatementKind kind)
{
    switch (kind) {
    case StatementKind::Cos:
        return QStringLiteral("cos");
    case StatementKind::Soe:
        return QStringLiteral("soe");
    case StatementKind::Limit:
        return QStringLiteral("limit");
    case StatementKind::Operation:
        return QStringLiteral("operation");
    case StatementKind::Ack:
        return QStringLiteral("ack");
    case StatementKind::Sequences:
        return QStringLiteral("sequences");
    }
    return QString();
}

bool parseKind(const QString &name, StatementKind *kind)
{
    if (name == QLatin1String("cos")) {
        *kind = StatementKind::Cos;
    } else if (name == QLatin1String("soe")) {
        *kind = StatementKind::Soe;
    } else if (name == QLatin1String("limit")) {
        *kind = StatementKind::Limit;
    } else if (name == QLatin1String("operation")) {
        *kind = StatementKind::Operation;
    } else if (name == QLatin1String("ack")) {
        *kind = StatementKind::Ack;
    } else if (name == QLatin1String("sequences")) {
        *kind = StatementKind::Sequences;
    } else {
        return false;
    }
    return true;
}

// 兼容旧版落地文件：只接受与 6 条固定历史模板完全一致的语句，拒绝任意 SQL。
bool parseLegacySql(const QString &sql, StatementKind *kind)
{
    if (sql == QLatin1String("INSERT INTO HTCOSLOG (LOCALID, REMOTEID, YXID, YXNAME, OLDVALUE, "
                             "NEWVALUE, STARTTIME, MSEC, SITEID, BAYID, EQUIPID, FLAGACK) "
                             "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)")) {
        *kind = StatementKind::Cos;
    } else if (sql == QLatin1String("INSERT INTO HTSOELOG (LOCALID, REMOTEID, YXID, YXNAME, "
                                    "VALUETYPE, EVENTNAME, STARTTIME, STARTMS, FLAGACK, SITEID, "
                                    "BAYID, EQUIPID) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)")) {
        *kind = StatementKind::Soe;
    } else if (sql == QLatin1String("INSERT INTO HTBREAKLIMITLOG (LOCALID, REMOTEID, SIGTYPE, "
                                    "SIGNALID, SIGNALNAME, BREAKLIMITTYPE, STARTTIME, ENDTIME, "
                                    "LIMITVALUE, BREAKVALUE, RECOVERD, FLAGACK, SITEID, BAYID, "
                                    "EQUIPID, RECOVERVALUE) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, "
                                    "?, ?, ?, ?, ?, ?)")) {
        *kind = StatementKind::Limit;
    } else if (sql == QLatin1String("INSERT INTO HTOPERATIONLOG (LOCALID, REMOTEID, CTRLSIGID, "
                                    "CTRLSIGNAME, ORIGSTATION, CTRLTYPE, OPERTYPE, OPERVALUE, "
                                    "STARTTIME, OPERATORNAME, SUPERVISORNAME, OPERATIONMSG, "
                                    "OPERATIONRESULT, FLAGACK) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, "
                                    "?, ?, ?, ?, ?)")) {
        *kind = StatementKind::Operation;
    } else if (sql == QLatin1String("UPDATE HTCOSLOG SET FLAGACK = ?, ACKPERSON = ? WHERE YXID = ? "
                                    "AND REMOTEID = 0 AND (FLAGACK = 0 OR FLAGACK IS NULL)")) {
        *kind = StatementKind::Ack;
    } else if (sql == QLatin1String("UPDATE HTLOCALID SET COSID = ?, SOEID = ?, OVERLIMITID = ?, "
                                    "OPERATIONID = ?")) {
        *kind = StatementKind::Sequences;
    } else {
        return false;
    }
    return true;
}

QString quotedInsert(const char *table, const QStringList &columns, const QStringList &marks)
{
    QStringList quotedColumns;
    quotedColumns.reserve(columns.size());
    for (int i = 0; i < columns.size(); ++i) {
        quotedColumns << arp::db::SqlDialect::quote(columns.at(i));
    }
    return QStringLiteral("INSERT INTO %1 (%2) VALUES (%3)")
        .arg(arp::db::SqlDialect::quote(QString::fromLatin1(table)),
             quotedColumns.join(QStringLiteral(", ")),
             marks.join(QStringLiteral(", ")));
}

// 按当前库方言生成带双引号标识符和 DATE 占位符的固定 SQL。
QString sqlFor(const Statement &statement, const arp::db::SqlDialect &dialect)
{
    const QString date = dialect.dateSlot();
    switch (statement.kind) {
    case StatementKind::Cos:
        return quotedInsert(
            "HTCOSLOG",
            QStringList() << "LOCALID" << "REMOTEID" << "YXID" << "YXNAME" << "OLDVALUE"
                          << "NEWVALUE" << "STARTTIME" << "MSEC" << "SITEID" << "BAYID"
                          << "EQUIPID" << "FLAGACK",
            QStringList() << "?" << "?" << "?" << "?" << "?" << "?" << date << "?" << "?" << "?"
                          << "?" << "?");
    case StatementKind::Soe:
        return quotedInsert(
            "HTSOELOG",
            QStringList() << "LOCALID" << "REMOTEID" << "YXID" << "YXNAME" << "VALUETYPE"
                          << "EVENTNAME" << "STARTTIME" << "STARTMS" << "FLAGACK" << "SITEID"
                          << "BAYID" << "EQUIPID",
            QStringList() << "?" << "?" << "?" << "?" << "?" << "?" << date << "?" << "?" << "?"
                          << "?" << "?");
    case StatementKind::Limit: {
        const QString endSlot = (statement.params.size() > 7
                                 && statement.params.at(7).kind == DbParam::Null)
                                    ? QStringLiteral("?")
                                    : date;
        return quotedInsert(
            "HTBREAKLIMITLOG",
            QStringList() << "LOCALID" << "REMOTEID" << "SIGTYPE" << "SIGNALID" << "SIGNALNAME"
                          << "BREAKLIMITTYPE" << "STARTTIME" << "ENDTIME" << "LIMITVALUE"
                          << "BREAKVALUE" << "RECOVERD" << "FLAGACK" << "SITEID" << "BAYID"
                          << "EQUIPID" << "RECOVERVALUE",
            QStringList() << "?" << "?" << "?" << "?" << "?" << "?" << date << endSlot << "?"
                          << "?" << "?" << "?" << "?" << "?" << "?" << "?");
    }
    case StatementKind::Operation:
        return quotedInsert(
            "HTOPERATIONLOG",
            QStringList() << "LOCALID" << "REMOTEID" << "CTRLSIGID" << "CTRLSIGNAME"
                          << "ORIGSTATION" << "CTRLTYPE" << "OPERTYPE" << "OPERVALUE"
                          << "STARTTIME" << "OPERATORNAME" << "SUPERVISORNAME" << "OPERATIONMSG"
                          << "OPERATIONRESULT" << "FLAGACK",
            QStringList() << "?" << "?" << "?" << "?" << "?" << "?" << "?" << "?" << date << "?"
                          << "?" << "?" << "?" << "?");
    case StatementKind::Ack:
        return QStringLiteral(
            "UPDATE \"HTCOSLOG\" SET \"FLAGACK\" = ?, \"ACKPERSON\" = ? "
            "WHERE \"YXID\" = ? AND \"REMOTEID\" = 0 "
            "AND (\"FLAGACK\" = 0 OR \"FLAGACK\" IS NULL)");
    case StatementKind::Sequences:
        return QStringLiteral(
            "UPDATE \"HTLOCALID\" SET \"COSID\" = ?, \"SOEID\" = ?, \"OVERLIMITID\" = ?, "
            "\"OPERATIONID\" = ?");
    }
    return QString();
}

Statement makeStatement(StatementKind kind, const QList<DbParam> &params)
{
    Statement statement;
    statement.kind = kind;
    statement.params = params;
    return statement;
}

// 空串写 SQL NULL：遥控记录不填操作人、说明，与以前不写这两列一样。
DbParam optionalText(const QString &text)
{
    return text.isEmpty() ? DbParam::nullParam() : DbParam::text(text);
}

QJsonObject encodeParam(const DbParam &param)
{
    QJsonObject object;
    object[QStringLiteral("k")] = static_cast<int>(param.kind);
    object[QStringLiteral("d")] = QString::fromLatin1(param.data.toBase64());
    object[QStringLiteral("i")] = QString::number(param.integer);
    object[QStringLiteral("r")] = QString::number(param.real, 'g', 17);
    return object;
}

bool decodeParam(const QJsonObject &object, DbParam *out)
{
    const int kind = object[QStringLiteral("k")].toInt(-1);
    if (kind < static_cast<int>(DbParam::Null) || kind > static_cast<int>(DbParam::Real)) {
        return false;
    }
    out->kind = static_cast<DbParam::Kind>(kind);
    out->data = QByteArray::fromBase64(object[QStringLiteral("d")].toString().toLatin1());
    out->integer = object[QStringLiteral("i")].toString().toLongLong();
    out->real = object[QStringLiteral("r")].toString().toDouble();
    return true;
}

}  // namespace

ScadaEventStore::ScadaEventStore()
{
}

DbParam ScadaEventStore::dateTime(qint64 epochMs)
{
    return DbParam::text(QDateTime::fromMSecsSinceEpoch(epochMs)
                             .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
}

void ScadaEventStore::addCos(const HtCosLog &row)
{
    // 运行库不携带站名、间隔名、设备名，HTCOSLOG 的这三列不写。
    m_statements << makeStatement(
        StatementKind::Cos,
        QList<DbParam>() << DbParam::integerParam(row.LOCALID)
                         << DbParam::integerParam(row.REMOTEID)
                         << DbParam::integerParam(row.YXID) << DbParam::text(row.YXNAME)
                         << DbParam::integerParam(row.OLDVALUE)
                         << DbParam::integerParam(row.NEWVALUE)
                         << dateTime(row.STARTTIME) << DbParam::integerParam(row.MSEC)
                         << DbParam::integerParam(row.SITEID)
                         << DbParam::integerParam(row.BAYID)
                         << DbParam::integerParam(row.EQUIPID)
                         << DbParam::integerParam(row.FLAGACK));
}

void ScadaEventStore::addSoe(const HtSoeLog &row)
{
    m_statements << makeStatement(
        StatementKind::Soe,
        QList<DbParam>() << DbParam::integerParam(row.LOCALID)
                         << DbParam::integerParam(row.REMOTEID)
                         << DbParam::integerParam(row.YXID) << DbParam::text(row.YXNAME)
                         << DbParam::integerParam(row.VALUETYPE)
                         << DbParam::text(row.EVENTNAME) << dateTime(row.STARTTIME)
                         << DbParam::integerParam(row.STARTMS)
                         << DbParam::integerParam(row.FLAGACK)
                         << DbParam::integerParam(row.SITEID)
                         << DbParam::integerParam(row.BAYID)
                         << DbParam::integerParam(row.EQUIPID));
}

void ScadaEventStore::addLimit(const HtBreakLimitLog &row)
{
    // RECOVERD 为 0 且 ENDTIME 为 0 时，ENDTIME 表示未结束，写 SQL NULL。
    const bool open = row.RECOVERD == 0 && row.ENDTIME == 0;
    m_statements << makeStatement(
        StatementKind::Limit,
        QList<DbParam>() << DbParam::integerParam(row.LOCALID)
                         << DbParam::integerParam(row.REMOTEID)
                         << DbParam::integerParam(row.SIGTYPE)
                         << DbParam::integerParam(row.SIGNALID) << DbParam::text(row.SIGNALNAME)
                         << DbParam::integerParam(row.BREAKLIMITTYPE)
                         << dateTime(row.STARTTIME)
                         << (open ? DbParam::nullParam() : dateTime(row.ENDTIME))
                         << DbParam::realParam(row.LIMITVALUE)
                         << DbParam::realParam(row.BREAKVALUE)
                         << DbParam::integerParam(row.RECOVERD)
                         << DbParam::integerParam(row.FLAGACK)
                         << DbParam::integerParam(row.SITEID)
                         << DbParam::integerParam(row.BAYID)
                         << DbParam::integerParam(row.EQUIPID)
                         << DbParam::realParam(row.RECOVERVALUE));
}

void ScadaEventStore::addOperation(const HtOperationLog &row)
{
    m_statements << makeStatement(
        StatementKind::Operation,
        QList<DbParam>() << DbParam::integerParam(row.LOCALID)
                         << DbParam::integerParam(row.REMOTEID)
                         << DbParam::integerParam(row.CTRLSIGID)
                         << DbParam::text(row.CTRLSIGNAME) << optionalText(row.ORIGSTATION)
                         << DbParam::integerParam(row.CTRLTYPE)
                         << DbParam::integerParam(row.OPERTYPE)
                         << DbParam::realParam(row.OPERVALUE) << dateTime(row.STARTTIME)
                         << optionalText(row.OPERATORNAME) << optionalText(row.SUPERVISORNAME)
                         << optionalText(row.OPERATIONMSG)
                         << DbParam::text(row.OPERATIONRESULT)
                         << DbParam::integerParam(row.FLAGACK));
}

void ScadaEventStore::addAck(qint64 yxSignalId, const QString &person)
{
    m_statements << makeStatement(
        StatementKind::Ack,
        QList<DbParam>() << DbParam::integerParam(1) << DbParam::text(person)
                         << DbParam::integerParam(yxSignalId));
}

void ScadaEventStore::addSequences(qint64 cos, qint64 soe, qint64 limit, qint64 oper)
{
    // 断库期间每轮都可能推进序号：HTLOCALID 是整行覆盖更新，合并掉待写队列里陈旧的序号更新语句，
    // 仅保留尾部最新一条，避免长断库风暴在内存和落地文件里堆积大量冗余 UPDATE HTLOCALID。
    for (int i = m_statements.size() - 1; i >= 0; --i) {
        if (m_statements.at(i).kind == StatementKind::Sequences) {
            m_statements.removeAt(i);
            break;
        }
    }
    m_statements << makeStatement(
        StatementKind::Sequences,
        QList<DbParam>() << DbParam::integerParam(cos) << DbParam::integerParam(soe)
                         << DbParam::integerParam(limit) << DbParam::integerParam(oper));
}

// 将连续同确认人的变位确认合并为单条 YXID IN (...) UPDATE，其余语句按原顺序执行。
bool execOneStep(arp::db::Database *db, const arp::db::SqlDialect &dialect,
                 const QList<Statement> &statements, int start, int limitEnd, int *consumed,
                 QString *error)
{
    const Statement &first = statements.at(start);
    if (first.kind == StatementKind::Ack && first.params.size() == 3) {
        const DbParam &flagParam = first.params.at(0);
        const DbParam &personParam = first.params.at(1);
        QVector<qint64> yxIds;
        QSet<qint64> seen;
        int end = start;
        while (end < limitEnd && yxIds.size() < kAckInChunk) {
            const Statement &cur = statements.at(end);
            if (cur.kind != StatementKind::Ack || cur.params.size() != 3) {
                break;
            }
            if (cur.params.at(0).kind != flagParam.kind
                || cur.params.at(0).integer != flagParam.integer
                || cur.params.at(1).kind != personParam.kind
                || cur.params.at(1).data != personParam.data) {
                break;
            }
            const qint64 yxId = cur.params.at(2).integer;
            if (!seen.contains(yxId)) {
                seen.insert(yxId);
                yxIds.append(yxId);
            }
            end += 1;
        }
        if (yxIds.size() > 1) {
            QStringList marks;
            marks.reserve(yxIds.size());
            QList<DbParam> params;
            params.reserve(2 + yxIds.size());
            params << flagParam << personParam;
            for (int k = 0; k < yxIds.size(); ++k) {
                marks << QStringLiteral("?");
                params << DbParam::integerParam(yxIds.at(k));
            }
            const QString sql = QStringLiteral(
                "UPDATE \"HTCOSLOG\" SET \"FLAGACK\" = ?, \"ACKPERSON\" = ? "
                "WHERE \"YXID\" IN (%1) AND \"REMOTEID\" = 0 "
                "AND (\"FLAGACK\" = 0 OR \"FLAGACK\" IS NULL)")
                                    .arg(marks.join(QStringLiteral(", ")));
            QString message;
            if (!db->execParams(sql, params, &message)) {
                if (error != nullptr) {
                    *error = message.isEmpty() ? QStringLiteral("批量确认语句执行失败") : message;
                }
                return false;
            }
            *consumed = end - start;
            return true;
        }
        // 单点（或多条重复指向同一点）：复用原有固定单点 SQL，跳过重复项。
        QString message;
        const QString sql = sqlFor(first, dialect);
        if (sql.isEmpty() || !db->execParams(sql, first.params, &message)) {
            if (error != nullptr) {
                *error = message.isEmpty() ? QStringLiteral("事件语句无效") : message;
            }
            return false;
        }
        *consumed = end - start;
        return true;
    }
    QString message;
    const QString sql = sqlFor(first, dialect);
    if (sql.isEmpty() || !db->execParams(sql, first.params, &message)) {
        if (error != nullptr) {
            *error = message.isEmpty() ? QStringLiteral("事件语句无效") : message;
        }
        return false;
    }
    *consumed = 1;
    return true;
}

bool ScadaEventStore::flush(arp::db::Database *db, QString *error, int maxBatches)
{
    if (db == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("数据库未连接");
        }
        return false;
    }
    const arp::db::SqlDialect dialect = db->dialect();
    if (db->supportsTransactions()) {
        int batchesRun = 0;
        while (!m_statements.isEmpty() && (maxBatches <= 0 || batchesRun < maxBatches)) {
            const int batch = std::min(m_statements.size(), kFlushBatch);
            QString message;
            arp::db::Transaction tx(db);
            if (!tx.begin(&message)) {
                if (error != nullptr) {
                    *error = message;
                }
                return false;
            }
            for (int i = 0; i < batch;) {
                int consumed = 0;
                if (!execOneStep(db, dialect, m_statements, i, batch, &consumed, &message)) {
                    if (error != nullptr) {
                        *error = message;
                    }
                    return false;
                }
                i += consumed;
            }
            if (!tx.commit(&message)) {
                if (error != nullptr) {
                    *error = message;
                }
                return false;
            }
            m_statements.erase(m_statements.begin(), m_statements.begin() + batch);
            batchesRun += 1;
        }
        return true;
    }
    const int maxStatements = maxBatches > 0 ? maxBatches * kFlushBatch : 0;
    int doneStatements = 0;
    while (!m_statements.isEmpty() && (maxStatements <= 0 || doneStatements < maxStatements)) {
        const int limitEnd = maxStatements > 0
                                 ? std::min(m_statements.size(), maxStatements - doneStatements)
                                 : m_statements.size();
        QString message;
        int consumed = 0;
        if (!execOneStep(db, dialect, m_statements, 0, limitEnd, &consumed, &message)) {
            if (error != nullptr) {
                *error = message;
            }
            return false;
        }
        m_statements.erase(m_statements.begin(), m_statements.begin() + consumed);
        doneStatements += consumed;
    }
    return true;
}

int ScadaEventStore::filterCommitted(QList<Statement> *statements, qint64 maxCos, qint64 maxSoe,
                                     qint64 maxLimit, qint64 maxOper)
{
    if (statements == nullptr || statements->isEmpty()) {
        return 0;
    }
    QList<Statement> kept;
    kept.reserve(statements->size());
    int skipped = 0;
    for (int i = 0; i < statements->size(); ++i) {
        const Statement &stmt = statements->at(i);
        qint64 tableMax = -1;
        switch (stmt.kind) {
        case StatementKind::Cos:
            tableMax = maxCos;
            break;
        case StatementKind::Soe:
            tableMax = maxSoe;
            break;
        case StatementKind::Limit:
            tableMax = maxLimit;
            break;
        case StatementKind::Operation:
            tableMax = maxOper;
            break;
        case StatementKind::Ack:
        case StatementKind::Sequences:
            break;
        }
        if (tableMax > 0 && !stmt.params.isEmpty()
            && stmt.params.first().kind == DbParam::Integer
            && stmt.params.first().integer <= tableMax) {
            skipped += 1;
            continue;
        }
        kept.append(stmt);
    }
    if (skipped > 0) {
        *statements = kept;
    }
    return skipped;
}

int ScadaEventStore::pending() const
{
    return m_statements.size();
}

void ScadaEventStore::prepend(const QList<Statement> &statements)
{
    m_statements = statements + m_statements;
}

const QList<ScadaEventStore::Statement> &ScadaEventStore::statements() const
{
    return m_statements;
}

QJsonArray ScadaEventStore::toJson() const
{
    QJsonArray array;
    for (const Statement &statement : m_statements) {
        QJsonObject object;
        object[QStringLiteral("kind")] = kindName(statement.kind);
        QJsonArray params;
        for (const DbParam &param : statement.params) {
            params.append(encodeParam(param));
        }
        object[QStringLiteral("params")] = params;
        array.append(object);
    }
    return array;
}

bool ScadaEventStore::fromJson(const QJsonArray &array, QList<Statement> *out)
{
    if (out == nullptr) {
        return false;
    }
    QList<Statement> decoded;
    for (const QJsonValue &item : array) {
        if (!item.isObject()) {
            return false;
        }
        const QJsonObject object = item.toObject();
        Statement statement;
        if (object.contains(QStringLiteral("kind"))) {
            if (!parseKind(object[QStringLiteral("kind")].toString(), &statement.kind)) {
                return false;
            }
        } else if (!parseLegacySql(object[QStringLiteral("sql")].toString(), &statement.kind)) {
            return false;
        }
        const QJsonArray params = object[QStringLiteral("params")].toArray();
        for (const QJsonValue &value : params) {
            DbParam param;
            if (!value.isObject() || !decodeParam(value.toObject(), &param)) {
                return false;
            }
            statement.params << param;
        }
        if (!validStatement(statement)) {
            return false;
        }
        decoded << statement;
    }
    *out = decoded;
    return true;
}

}  // namespace scada
}  // namespace arp
