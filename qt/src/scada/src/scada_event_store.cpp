#include "scada_event_store.h"

#include "arp/db/transaction.h"

#include <QDateTime>
#include <QJsonObject>
#include <QStringList>

#include <algorithm>

namespace arp {
namespace scada {
namespace {

using Statement = ScadaEventStore::Statement;

// 成批事务提交时每批最多包含的语句数，避免告警风暴时逐条提交拖慢写库。
const int kFlushBatch = 256;

// 列名沿 oracle_structure.sql 的原大写写法，取值全部走绑定参数。
Statement insertRow(const char *table, const QStringList &columns, const QList<DbParam> &params)
{
    QStringList marks;
    for (int i = 0; i < columns.size(); ++i) {
        marks << QStringLiteral("?");
    }
    Statement statement;
    statement.sql = QStringLiteral("INSERT INTO %1 (%2) VALUES (%3)")
                        .arg(QString::fromLatin1(table),
                             columns.join(QStringLiteral(", ")),
                             marks.join(QStringLiteral(", ")));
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
                             .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")));
}

void ScadaEventStore::addCos(const HtCosLog &row)
{
    // 运行库不携带站名、间隔名、设备名，HTCOSLOG 的这三列不写。
    m_statements << insertRow(
        "HTCOSLOG",
        QStringList() << "LOCALID" << "REMOTEID" << "YXID" << "YXNAME" << "OLDVALUE"
                      << "NEWVALUE" << "STARTTIME" << "MSEC" << "SITEID" << "BAYID"
                      << "EQUIPID" << "FLAGACK",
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
    m_statements << insertRow(
        "HTSOELOG",
        QStringList() << "LOCALID" << "REMOTEID" << "YXID" << "YXNAME" << "VALUETYPE"
                      << "EVENTNAME" << "STARTTIME" << "STARTMS" << "FLAGACK" << "SITEID"
                      << "BAYID" << "EQUIPID",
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
    m_statements << insertRow(
        "HTBREAKLIMITLOG",
        QStringList() << "LOCALID" << "REMOTEID" << "SIGTYPE" << "SIGNALID" << "SIGNALNAME"
                      << "BREAKLIMITTYPE" << "STARTTIME" << "ENDTIME" << "LIMITVALUE"
                      << "BREAKVALUE" << "RECOVERD" << "FLAGACK" << "SITEID" << "BAYID"
                      << "EQUIPID" << "RECOVERVALUE",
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
    m_statements << insertRow(
        "HTOPERATIONLOG",
        QStringList() << "LOCALID" << "REMOTEID" << "CTRLSIGID" << "CTRLSIGNAME" << "ORIGSTATION"
                      << "CTRLTYPE" << "OPERTYPE" << "OPERVALUE" << "STARTTIME" << "OPERATORNAME"
                      << "SUPERVISORNAME" << "OPERATIONMSG" << "OPERATIONRESULT" << "FLAGACK",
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
    Statement statement;
    statement.sql = QStringLiteral(
        "UPDATE HTCOSLOG SET FLAGACK = ?, ACKPERSON = ? WHERE YXID = ? AND REMOTEID = 0 "
        "AND (FLAGACK = 0 OR FLAGACK IS NULL)");
    statement.params = QList<DbParam>() << DbParam::integerParam(1) << DbParam::text(person)
                                        << DbParam::integerParam(yxSignalId);
    m_statements << statement;
}

void ScadaEventStore::addSequences(qint64 cos, qint64 soe, qint64 limit, qint64 oper)
{
    Statement statement;
    statement.sql = QStringLiteral(
        "UPDATE HTLOCALID SET COSID = ?, SOEID = ?, OVERLIMITID = ?, OPERATIONID = ?");
    statement.params = QList<DbParam>() << DbParam::integerParam(cos)
                                        << DbParam::integerParam(soe)
                                        << DbParam::integerParam(limit)
                                        << DbParam::integerParam(oper);
    m_statements << statement;
}

bool ScadaEventStore::flush(arp::db::Database *db, QString *error)
{
    if (db == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("数据库未连接");
        }
        return false;
    }
    if (db->supportsTransactions()) {
        while (!m_statements.isEmpty()) {
            const int batch = std::min(m_statements.size(), kFlushBatch);
            QString message;
            arp::db::Transaction tx(db);
            if (!tx.begin(&message)) {
                if (error != nullptr) {
                    *error = message;
                }
                return false;
            }
            for (int i = 0; i < batch; ++i) {
                const Statement &statement = m_statements.at(i);
                if (!db->execParams(statement.sql, statement.params, &message)) {
                    if (error != nullptr) {
                        *error = message;
                    }
                    return false;
                }
            }
            if (!tx.commit(&message)) {
                if (error != nullptr) {
                    *error = message;
                }
                return false;
            }
            m_statements.erase(m_statements.begin(), m_statements.begin() + batch);
        }
        return true;
    }
    while (!m_statements.isEmpty()) {
        QString message;
        const Statement &statement = m_statements.first();
        if (!db->execParams(statement.sql, statement.params, &message)) {
            if (error != nullptr) {
                *error = message;
            }
            return false;
        }
        m_statements.removeFirst();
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
        if (stmt.sql.startsWith(QLatin1String("INSERT INTO HTCOSLOG "))) {
            tableMax = maxCos;
        } else if (stmt.sql.startsWith(QLatin1String("INSERT INTO HTSOELOG "))) {
            tableMax = maxSoe;
        } else if (stmt.sql.startsWith(QLatin1String("INSERT INTO HTBREAKLIMITLOG "))) {
            tableMax = maxLimit;
        } else if (stmt.sql.startsWith(QLatin1String("INSERT INTO HTOPERATIONLOG "))) {
            tableMax = maxOper;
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
        object[QStringLiteral("sql")] = statement.sql;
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
        statement.sql = object[QStringLiteral("sql")].toString();
        const QJsonArray params = object[QStringLiteral("params")].toArray();
        for (const QJsonValue &value : params) {
            DbParam param;
            if (!value.isObject() || !decodeParam(value.toObject(), &param)) {
                return false;
            }
            statement.params << param;
        }
        if (statement.sql.isEmpty()) {
            return false;
        }
        decoded << statement;
    }
    *out = decoded;
    return true;
}

}  // namespace scada
}  // namespace arp
