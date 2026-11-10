#include "scada_event_store.h"

#include "arp_db.h"

namespace arp {
namespace scada {
namespace {

QString number(qint64 value)
{
    return QString::number(value);
}

QString real(double value)
{
    return QString::number(value, 'g', 17);
}

// 列名与值一一对应，列名沿 oracle_structure.sql 的原大写写法。
QString insertInto(const char *table, const QStringList &columns, const QStringList &values)
{
    return QStringLiteral("INSERT INTO %1 (%2) VALUES (%3)")
        .arg(QString::fromLatin1(table),
             columns.join(QStringLiteral(", ")),
             values.join(QStringLiteral(", ")));
}

}  // namespace

ScadaEventStore::ScadaEventStore()
{
}

QString ScadaEventStore::literal(const QString &text)
{
    QString out;
    out.reserve(text.size() + 2);
    out.append(QLatin1Char('\''));
    for (const QChar ch : text) {
        if (ch.unicode() < 0x20) {
            out.append(QLatin1Char(' '));
        } else if (ch == QLatin1Char('\'')) {
            out.append(QStringLiteral("''"));
        } else {
            out.append(ch);
        }
    }
    out.append(QLatin1Char('\''));
    return out;
}

void ScadaEventStore::addCos(const HtCosLog &row)
{
    // 运行库不携带站名、间隔名、设备名，HTCOSLOG 的这三列留空。
    m_statements << insertInto(
        "HTCOSLOG",
        QStringList() << "LOCALID" << "REMOTEID" << "YXID" << "YXNAME" << "OLDVALUE"
                      << "NEWVALUE" << "STARTTIME" << "MSEC" << "SITEID" << "BAYID"
                      << "EQUIPID" << "FLAGACK",
        QStringList() << number(row.LOCALID) << number(row.REMOTEID) << number(row.YXID)
                      << literal(row.YXNAME) << number(row.OLDVALUE) << number(row.NEWVALUE)
                      << number(row.STARTTIME) << number(row.MSEC) << number(row.SITEID)
                      << number(row.BAYID) << number(row.EQUIPID) << number(row.FLAGACK));
}

void ScadaEventStore::addSoe(const HtSoeLog &row)
{
    m_statements << insertInto(
        "HTSOELOG",
        QStringList() << "LOCALID" << "REMOTEID" << "YXID" << "YXNAME" << "VALUETYPE"
                      << "EVENTNAME" << "STARTTIME" << "STARTMS" << "FLAGACK" << "SITEID"
                      << "BAYID" << "EQUIPID",
        QStringList() << number(row.LOCALID) << number(row.REMOTEID) << number(row.YXID)
                      << literal(row.YXNAME) << number(row.VALUETYPE)
                      << literal(row.EVENTNAME) << number(row.STARTTIME)
                      << number(row.STARTMS) << number(row.FLAGACK) << number(row.SITEID)
                      << number(row.BAYID) << number(row.EQUIPID));
}

void ScadaEventStore::addLimit(const HtBreakLimitLog &row)
{
    // RECOVERD 为 0 且 ENDTIME 为 0 时，ENDTIME 表示未结束，写 SQL NULL。
    const bool open = row.RECOVERD == 0 && row.ENDTIME == 0;
    const QString endTime = open ? QStringLiteral("NULL") : number(row.ENDTIME);
    m_statements << insertInto(
        "HTBREAKLIMITLOG",
        QStringList() << "LOCALID" << "REMOTEID" << "SIGTYPE" << "SIGNALID" << "SIGNALNAME"
                      << "BREAKLIMITTYPE" << "STARTTIME" << "ENDTIME" << "LIMITVALUE"
                      << "BREAKVALUE" << "RECOVERD" << "FLAGACK" << "SITEID" << "BAYID"
                      << "EQUIPID" << "RECOVERVALUE",
        QStringList() << number(row.LOCALID) << number(row.REMOTEID) << number(row.SIGTYPE)
                      << number(row.SIGNALID) << literal(row.SIGNALNAME)
                      << number(row.BREAKLIMITTYPE) << number(row.STARTTIME) << endTime
                      << real(row.LIMITVALUE) << real(row.BREAKVALUE) << number(row.RECOVERD)
                      << number(row.FLAGACK) << number(row.SITEID) << number(row.BAYID)
                      << number(row.EQUIPID) << real(row.RECOVERVALUE));
}

void ScadaEventStore::addOperation(const HtOperationLog &row)
{
    m_statements << insertInto(
        "HTOPERATIONLOG",
        QStringList() << "LOCALID" << "REMOTEID" << "CTRLSIGID" << "CTRLSIGNAME" << "CTRLTYPE"
                      << "OPERTYPE" << "OPERVALUE" << "STARTTIME" << "OPERATIONRESULT"
                      << "FLAGACK",
        QStringList() << number(row.LOCALID) << number(row.REMOTEID) << number(row.CTRLSIGID)
                      << literal(row.CTRLSIGNAME) << number(row.CTRLTYPE)
                      << number(row.OPERTYPE) << real(row.OPERVALUE) << number(row.STARTTIME)
                      << literal(row.OPERATIONRESULT) << number(row.FLAGACK));
}

void ScadaEventStore::addSequences(qint64 cos, qint64 soe, qint64 limit, qint64 oper)
{
    m_statements << QStringLiteral(
        "UPDATE HTLOCALID SET COSID = %1, SOEID = %2, OVERLIMITID = %3, OPERATIONID = %4")
        .arg(number(cos), number(soe), number(limit), number(oper));
}

bool ScadaEventStore::flush(ArpDb *db, QString *error)
{
    if (db == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("数据库未连接");
        }
        return false;
    }
    while (!m_statements.isEmpty()) {
        QString message;
        if (!db->exec(m_statements.first(), &message)) {
            if (error != nullptr) {
                *error = message;
            }
            return false;
        }
        m_statements.removeFirst();
    }
    return true;
}

int ScadaEventStore::pending() const
{
    return m_statements.size();
}

}  // namespace scada
}  // namespace arp
