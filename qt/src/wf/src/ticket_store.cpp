#include "arp/wf/ticket_store.h"

#include "sql_support.h"

#include "arp/wf/ticket_builder.h"
#include "arp/wf/wf_convention.h"

#include "arp/db/database.h"

#include <QHash>
#include <QMutex>
#include <QMutexLocker>

namespace arp {
namespace wf {

namespace {

QString ticketSelect(const db::Database &db) {
    return QStringLiteral(
               "SELECT ID, DIRID, NODETYPE, TICKETTYPE, NAME, %1, %2, OPERRESULT "
               "FROM WFTICKET ")
        .arg(sql::dateColumn(db, "CREATETIME"), sql::dateColumn(db, "OPERTIME"));
}

arp::WFTICKET ticketOf(const DbRow &row) {
    sql::Cells c(row);
    arp::WFTICKET t;
    t.ID = c.integer();
    t.DIRID = c.integer();
    t.NODETYPE = c.integer();
    t.TICKETTYPE = c.integer();
    t.NAME = c.text();
    t.CREATETIME = c.date();
    t.OPERTIME = c.date();
    t.OPERRESULT = c.integer();
    return t;
}

QString itemSelect(const db::Database &db) {
    return QStringLiteral(
               "SELECT ID, TICKETID, ITEMINDEX, OPERTERM, YXID, OPERTYPE, OPERRESULT, "
               "EXECUTETYPE, %1 FROM WFTICKETITEM ")
        .arg(sql::dateColumn(db, "OPERTIME"));
}

arp::WFTICKETITEM itemOf(const DbRow &row) {
    sql::Cells c(row);
    arp::WFTICKETITEM item;
    item.ID = c.integer();
    item.TICKETID = c.integer();
    item.ITEMINDEX = c.integer();
    item.OPERTERM = c.text();
    item.YXID = c.integer();
    item.OPERTYPE = c.integer();
    item.OPERRESULT = c.integer();
    item.EXECUTETYPE = c.integer();
    item.OPERTIME = c.date();
    return item;
}

// 执行票与历史票的共同列（历史票没有 CURRENTEXEITEMNO、GUID）。
QString executionSelect(const db::Database &db) {
    return QStringLiteral(
               "SELECT ID, WFEXECUTETICKETNAME, SITEID, BAYID, VOLTAGEID, RUNMODEID, "
               "RUNMODE, OPERATOR, SUPERVISOR, WATCH, %1, %2, CREATETICKETMODE, "
               "TICKETITEMFILEID, CLIENTNODEID, TICKETNO, CURRENTEXEITEMNO, "
               "EXECUTEMODE, EXECUTERESULT, GUID FROM WFEXECUTETICKET ")
        .arg(sql::dateColumn(db, "STARTTIME"), sql::dateColumn(db, "ENDTIME"));
}

arp::WFEXECUTETICKET executionOf(const DbRow &row) {
    sql::Cells c(row);
    arp::WFEXECUTETICKET e;
    e.ID = c.integer();
    e.WFEXECUTETICKETNAME = c.text();
    e.SITEID = c.integer();
    e.BAYID = c.integer();
    e.VOLTAGEID = c.integer();
    e.RUNMODEID = c.integer();
    e.RUNMODE = c.text();
    e.OPERATOR = c.text();
    e.SUPERVISOR = c.text();
    e.WATCH = c.text();
    e.STARTTIME = c.date();
    e.ENDTIME = c.date();
    e.CREATETICKETMODE = c.integer();
    e.TICKETITEMFILEID = c.integer();
    e.CLIENTNODEID = c.integer();
    e.TICKETNO = c.integer();
    e.CURRENTEXEITEMNO = c.integer();
    e.EXECUTEMODE = c.integer();
    e.EXECUTERESULT = c.integer();
    e.GUID = c.text();
    return e;
}

QString historySelect(const db::Database &db) {
    return QStringLiteral(
               "SELECT ID, WFHISTORYTICKETNAME, SITEID, BAYID, VOLTAGEID, RUNMODEID, "
               "RUNMODE, OPERATOR, SUPERVISOR, WATCH, %1, %2, CREATETICKETMODE, "
               "TICKETITEMFILEID, CLIENTNODEID, TICKETNO, EXECUTEMODE, EXECUTERESULT "
               "FROM WFHISTORYTICKET ")
        .arg(sql::dateColumn(db, "STARTTIME"), sql::dateColumn(db, "ENDTIME"));
}

arp::WFHISTORYTICKET historyOf(const DbRow &row) {
    sql::Cells c(row);
    arp::WFHISTORYTICKET h;
    h.ID = c.integer();
    h.WFHISTORYTICKETNAME = c.text();
    h.SITEID = c.integer();
    h.BAYID = c.integer();
    h.VOLTAGEID = c.integer();
    h.RUNMODEID = c.integer();
    h.RUNMODE = c.text();
    h.OPERATOR = c.text();
    h.SUPERVISOR = c.text();
    h.WATCH = c.text();
    h.STARTTIME = c.date();
    h.ENDTIME = c.date();
    h.CREATETICKETMODE = c.integer();
    h.TICKETITEMFILEID = c.integer();
    h.CLIENTNODEID = c.integer();
    h.TICKETNO = c.integer();
    h.EXECUTEMODE = c.integer();
    h.EXECUTERESULT = c.integer();
    return h;
}

bool insertItems(db::Database *db, qint64 ticketId, QList<arp::WFTICKETITEM> *items,
                 QString *error) {
    qint64 maxItem = 0;
    if (!sql::maxOf(db, QStringLiteral("WFTICKETITEM"), QStringLiteral("ID"), &maxItem, error)) {
        return false;
    }
    renumberItems(items);
    const QString statement =
        QStringLiteral(
            "INSERT INTO WFTICKETITEM (ID, TICKETID, ITEMINDEX, OPERTERM, YXID, "
            "OPERTYPE, OPERRESULT, EXECUTETYPE, OPERTIME) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, %1)")
            .arg(sql::dateSlot(*db));
    for (arp::WFTICKETITEM &item : *items) {
        item.ID = ++maxItem;
        item.TICKETID = ticketId;
        QList<DbParam> params;
        params << sql::integerParam(item.ID) << sql::integerParam(item.TICKETID)
               << sql::integerParam(item.ITEMINDEX)
               << sql::textParam(fitUtf8(item.OPERTERM, kOperTermBytes))
               << sql::integerParam(item.YXID) << sql::integerParam(item.OPERTYPE)
               << sql::integerParam(item.OPERRESULT) << sql::integerParam(item.EXECUTETYPE)
               << sql::dateParam(item.OPERTIME);
        if (!db->execParams(statement, params, error)) {
            return false;
        }
    }
    return true;
}

}  // namespace

TicketStore::TicketStore(db::Database *db) : m_db(db) {}

bool TicketStore::create(Ticket *ticket, QString *error) {
    arp::WFTICKET &head = ticket->head;
    head.NAME = fitUtf8(head.NAME.trimmed(), kTicketNameBytes);
    if (head.NAME.isEmpty()) {
        *error = tr("票名不能为空");
        return false;
    }
    sql::Batch batch(m_db);
    if (!batch.begin(error)) {
        return false;
    }
    qint64 maxTicket = 0;
    if (!sql::maxOf(m_db, QStringLiteral("WFTICKET"), QStringLiteral("ID"), &maxTicket, error)) {
        return false;
    }
    head.ID = maxTicket + 1;
    head.NODETYPE = kNodeTypeTicket;
    if (!head.CREATETIME.isValid()) {
        head.CREATETIME = sql::nowToSecond();
    }
    const QString statement =
        QStringLiteral(
            "INSERT INTO WFTICKET (ID, DIRID, NODETYPE, TICKETTYPE, NAME, CREATETIME, "
            "OPERTIME, OPERRESULT) VALUES (?, ?, ?, ?, ?, %1, %1, ?)")
            .arg(sql::dateSlot(*m_db));
    QList<DbParam> params;
    params << sql::integerParam(head.ID) << sql::integerParam(head.DIRID)
           << sql::integerParam(head.NODETYPE) << sql::integerParam(head.TICKETTYPE)
           << sql::textParam(head.NAME) << sql::dateParam(head.CREATETIME)
           << sql::dateParam(head.OPERTIME) << sql::integerParam(head.OPERRESULT);
    if (!m_db->execParams(statement, params, error) ||
        !insertItems(m_db, head.ID, &ticket->items, error)) {
        return false;
    }
    return batch.commit(error);
}

bool TicketStore::copyTicket(qint64 sourceId, qint64 TICKETTYPE, const QString &NAME, Ticket *out,
                             QString *error) {
    Ticket source;
    if (!load(sourceId, &source, error)) {
        return false;
    }
    Ticket copy;
    copy.head.TICKETTYPE = TICKETTYPE;
    copy.head.NAME = NAME;
    copy.head.DIRID = source.head.DIRID;
    copy.head.OPERRESULT = kTicketResultDraft;
    for (arp::WFTICKETITEM item : source.items) {
        item.OPERRESULT = kItemResultNone;
        item.OPERTIME = QDateTime();
        copy.items.append(item);
    }
    if (!create(&copy, error)) {
        return false;
    }
    *out = copy;
    return true;
}

bool TicketStore::load(qint64 ticketId, Ticket *out, QString *error) {
    QList<DbRow> rows;
    QList<DbParam> key;
    key << sql::integerParam(ticketId);
    if (!m_db->queryRows(ticketSelect(*m_db) + QStringLiteral("WHERE ID = ?"), key, &rows, error)) {
        return false;
    }
    if (rows.isEmpty()) {
        *error = tr("找不到该操作票");
        return false;
    }
    Ticket ticket;
    ticket.head = ticketOf(rows.first());
    rows.clear();
    if (!m_db->queryRows(
            itemSelect(*m_db) + QStringLiteral("WHERE TICKETID = ? ORDER BY ITEMINDEX"), key, &rows,
            error)) {
        return false;
    }
    for (const DbRow &row : rows) {
        ticket.items.append(itemOf(row));
    }
    *out = ticket;
    return true;
}

bool TicketStore::list(qint64 TICKETTYPE, QList<arp::WFTICKET> *out, QString *error) {
    QList<DbRow> rows;
    QList<DbParam> params;
    params << sql::integerParam(TICKETTYPE) << sql::integerParam(kNodeTypeTicket);
    if (!m_db->queryRows(ticketSelect(*m_db) +
                             QStringLiteral("WHERE TICKETTYPE = ? AND NODETYPE = ? ORDER BY ID"),
                         params, &rows, error)) {
        return false;
    }
    out->clear();
    for (const DbRow &row : rows) {
        out->append(ticketOf(row));
    }
    return true;
}

bool TicketStore::replaceItems(qint64 ticketId, const QList<arp::WFTICKETITEM> &items,
                               QString *error) {
    Ticket ticket;
    if (!load(ticketId, &ticket, error)) {
        return false;
    }
    if (ticket.state() == TicketState::Executing || ticketFinished(ticket.state())) {
        *error = tr("该票正在执行或已经结束，不能修改");
        return false;
    }
    sql::Batch batch(m_db);
    if (!batch.begin(error)) {
        return false;
    }
    // 事务内先以 CAS 排除执行中与已终结状态，防止读后到开事务之间并发进入执行。
    QList<DbParam> stateParams;
    stateParams << sql::integerParam(kTicketResultDraft) << sql::integerParam(ticketId)
                << sql::integerParam(kTicketResultExecuting)
                << sql::integerParam(kTicketResultCompleted)
                << sql::integerParam(kTicketResultAborted);
    qint64 affected = -1;
    if (!m_db->execParams(QStringLiteral("UPDATE WFTICKET SET OPERRESULT = ? WHERE ID = ? "
                                         "AND OPERRESULT NOT IN (?, ?, ?)"),
                          stateParams, &affected, error)) {
        return false;
    }
    if (affected == 0) {
        if (error != nullptr) {
            *error = tr("该票正在执行或已经结束，不能修改");
        }
        return false;
    }
    QList<DbParam> key;
    key << sql::integerParam(ticketId);
    QList<arp::WFTICKETITEM> fresh = items;
    for (arp::WFTICKETITEM &item : fresh) {
        item.OPERRESULT = kItemResultNone;
        item.OPERTIME = QDateTime();
    }
    if (!m_db->execParams(QStringLiteral("DELETE FROM WFTICKETITEM WHERE TICKETID = ?"), key,
                          error) ||
        !insertItems(m_db, ticketId, &fresh, error)) {
        return false;
    }
    return batch.commit(error);
}

bool TicketStore::setState(qint64 ticketId, TicketState state, QString *error) {
    QList<DbParam> params;
    params << sql::integerParam(operResultOf(state)) << sql::integerParam(ticketId);
    qint64 affected = -1;
    if (!m_db->execParams(QStringLiteral("UPDATE WFTICKET SET OPERRESULT = ? WHERE ID = ?"), params,
                          &affected, error)) {
        return false;
    }
    if (affected == 0) {
        if (error != nullptr) {
            *error = tr("找不到该操作票");
        }
        return false;
    }
    return true;
}

bool TicketStore::compareAndSetState(qint64 ticketId, TicketState expectedState,
                                     TicketState newState, QString *error) {
    QList<DbParam> params;
    params << sql::integerParam(operResultOf(newState)) << sql::integerParam(ticketId)
           << sql::integerParam(operResultOf(expectedState));
    qint64 affected = -1;
    if (!m_db->execParams(
            QStringLiteral("UPDATE WFTICKET SET OPERRESULT = ? WHERE ID = ? AND OPERRESULT = ?"),
            params, &affected, error)) {
        return false;
    }
    if (affected == 0) {
        Ticket current;
        QString loadErr;
        if (error != nullptr) {
            *error = load(ticketId, &current, &loadErr)
                         ? tr("操作票状态已被并发修改，拒绝覆写")
                         : tr("找不到该操作票");
        }
        return false;
    }
    return true;
}

bool TicketStore::finishRehearsalState(qint64 ticketId, TicketState expectedState,
                                       const QList<arp::WFTICKETITEM> &expectedItems,
                                       TicketState newState, QString *error) {
    sql::Batch batch(m_db);
    if (!batch.begin(error)) {
        return false;
    }
    QList<DbRow> itemRows;
    QList<DbParam> key;
    key << sql::integerParam(ticketId);
    if (!m_db->queryRows(
            itemSelect(*m_db) + QStringLiteral("WHERE TICKETID = ? ORDER BY ITEMINDEX"), key,
            &itemRows, error)) {
        return false;
    }
    if (itemRows.size() != expectedItems.size()) {
        if (error != nullptr) {
            *error = tr("预演期间操作票内容已被修改，请重新预演");
        }
        return false;
    }
    for (int i = 0; i < itemRows.size(); ++i) {
        const arp::WFTICKETITEM cur = itemOf(itemRows.at(i));
        const arp::WFTICKETITEM &exp = expectedItems.at(i);
        if (cur.ITEMINDEX != exp.ITEMINDEX || cur.YXID != exp.YXID ||
            cur.OPERTYPE != exp.OPERTYPE || cur.EXECUTETYPE != exp.EXECUTETYPE ||
            cur.OPERTERM != fitUtf8(exp.OPERTERM, kOperTermBytes)) {
            if (error != nullptr) {
                *error = tr("预演期间操作票内容已被修改，请重新预演");
            }
            return false;
        }
    }
    QList<DbParam> casParams;
    casParams << sql::integerParam(operResultOf(newState)) << sql::integerParam(ticketId)
              << sql::integerParam(operResultOf(expectedState));
    qint64 affected = -1;
    if (!m_db->execParams(
            QStringLiteral("UPDATE WFTICKET SET OPERRESULT = ? WHERE ID = ? AND OPERRESULT = ?"),
            casParams, &affected, error)) {
        return false;
    }
    if (affected == 0) {
        if (error != nullptr) {
            *error = tr("预演期间操作票状态已被修改，拒绝覆写");
        }
        return false;
    }
    return batch.commit(error);
}

bool TicketStore::submitForReview(qint64 ticketId, QString *error) {
    Ticket ticket;
    if (!load(ticketId, &ticket, error)) {
        return false;
    }
    if (ticket.items.isEmpty()) {
        if (error != nullptr) {
            *error = tr("该票没有票项，不能提交审核");
        }
        return false;
    }
    const TicketState st = ticket.state();
    if (st != TicketState::Draft && st != TicketState::Rehearsed) {
        if (error != nullptr) {
            *error = tr("当前状态不允许提交审核");
        }
        return false;
    }
    return compareAndSetState(ticketId, st, TicketState::PendingReview, error);
}

bool TicketStore::approve(qint64 ticketId, QString *error) {
    Ticket ticket;
    if (!load(ticketId, &ticket, error)) {
        return false;
    }
    if (ticket.state() != TicketState::PendingReview) {
        if (error != nullptr) {
            *error = tr("只有待审核状态的操作票才能批准");
        }
        return false;
    }
    return compareAndSetState(ticketId, TicketState::PendingReview, TicketState::Approved, error);
}

bool TicketStore::rejectReview(qint64 ticketId, QString *error) {
    Ticket ticket;
    if (!load(ticketId, &ticket, error)) {
        return false;
    }
    const TicketState st = ticket.state();
    if (st != TicketState::PendingReview && st != TicketState::Approved &&
        st != TicketState::ReadyToExecute) {
        if (error != nullptr) {
            *error = tr("当前状态不能退回修改");
        }
        return false;
    }
    return compareAndSetState(ticketId, st, TicketState::Draft, error);
}

bool TicketStore::remove(qint64 ticketId, QString *error) {
    Ticket ticket;
    if (!load(ticketId, &ticket, error)) {
        return false;
    }
    if (ticket.state() == TicketState::Executing) {
        if (error != nullptr) {
            *error = tr("执行中的票不能删除");
        }
        return false;
    }
    sql::Batch batch(m_db);
    if (!batch.begin(error)) {
        return false;
    }
    QList<DbParam> delHeadParams;
    delHeadParams << sql::integerParam(ticketId) << sql::integerParam(kTicketResultExecuting);
    qint64 affected = -1;
    if (!m_db->execParams(
            QStringLiteral("DELETE FROM WFTICKET WHERE ID = ? AND OPERRESULT <> ?"), delHeadParams,
            &affected, error)) {
        return false;
    }
    if (affected == 0) {
        if (error != nullptr) {
            *error = tr("执行中的票不能删除");
        }
        return false;
    }
    QList<DbParam> key;
    key << sql::integerParam(ticketId);
    if (!m_db->execParams(QStringLiteral("DELETE FROM WFTICKETITEM WHERE TICKETID = ?"), key,
                          error)) {
        return false;
    }
    return batch.commit(error);
}

namespace {

struct TicketPeriodAnchor {
    qint64 lastWrittenNo = 0;
    QDate lastDate;
};

QMutex &ticketNoMutex() {
    static QMutex s_mutex;
    return s_mutex;
}

QHash<QString, TicketPeriodAnchor> &ticketPeriodAnchors() {
    static QHash<QString, TicketPeriodAnchor> s_anchors;
    return s_anchors;
}

QString ticketPeriodCacheKey(const db::Database &db, qint64 templateId) {
    return QStringLiteral("%1|%2|%3|%4")
        .arg(db.host(), QString::number(db.port()), db.databaseName(),
             QString::number(templateId));
}

qint64 periodOrdinal(const QDate &d, qint64 growMode) {
    if (!d.isValid()) {
        return -1;
    }
    if (growMode == kTicketNoGrowMonthly) {
        return static_cast<qint64>(d.year()) * 12 + d.month();
    }
    if (growMode == kTicketNoGrowYearly) {
        return static_cast<qint64>(d.year());
    }
    return 0;
}

bool latestTicketStartTime(db::Database *db, QDateTime *latest, QString *error) {
    *latest = QDateTime();
    const QString maxCol = sql::dateColumn(*db, "MAX(STARTTIME)");
    const char *tables[] = {"WFEXECUTETICKET", "WFHISTORYTICKET"};
    for (int t = 0; t < 2; ++t) {
        QList<DbRow> rows;
        if (!db->queryRows(QStringLiteral("SELECT %1 FROM %2 WHERE STARTTIME IS NOT NULL")
                               .arg(maxCol, QLatin1String(tables[t])),
                           QList<DbParam>(), &rows, error)) {
            return false;
        }
        if (!rows.isEmpty() && !rows.first().isEmpty()) {
            sql::Cells c(rows.first());
            const QDateTime dt = c.date();
            if (dt.isValid() && (!latest->isValid() || dt > *latest)) {
                *latest = dt;
            }
        }
    }
    return true;
}

bool maxTicketNoInCurrentPeriod(db::Database *db, qint64 growMode, const QDate &today,
                                qint64 *maxNo, QString *error) {
    *maxNo = 0;
    if (!today.isValid() ||
        (growMode != kTicketNoGrowMonthly && growMode != kTicketNoGrowYearly)) {
        return true;
    }
    const QDate startDate = (growMode == kTicketNoGrowMonthly)
                                ? QDate(today.year(), today.month(), 1)
                                : QDate(today.year(), 1, 1);
    const QDate endDate = (growMode == kTicketNoGrowMonthly) ? startDate.addMonths(1)
                                                             : startDate.addYears(1);
    const QDateTime startDt(startDate, QTime(0, 0, 0));
    const QDateTime endDt(endDate, QTime(0, 0, 0));
    const QString slot = sql::dateSlot(*db);
    const char *tables[] = {"WFEXECUTETICKET", "WFHISTORYTICKET"};
    for (int t = 0; t < 2; ++t) {
        QList<DbRow> rows;
        QList<DbParam> params;
        params << sql::dateParam(startDt) << sql::dateParam(endDt);
        if (!db->queryRows(
                QStringLiteral("SELECT MAX(TICKETNO) FROM %1 "
                               "WHERE STARTTIME >= %2 AND STARTTIME < %2")
                    .arg(QLatin1String(tables[t]), slot),
                params, &rows, error)) {
            return false;
        }
        if (!rows.isEmpty() && !rows.first().isEmpty() && !rows.first().first().isNull()) {
            const qint64 v = rows.first().first().toInteger();
            if (v > *maxNo) {
                *maxNo = v;
            }
        }
    }
    return true;
}

QString expandTicketPrefix(QString prefix, const QDateTime &when) {
    const QDate date = when.isValid() ? when.date() : QDate::currentDate();
    const QString yyyy = QString::number(date.year()).rightJustified(4, QLatin1Char('0'));
    const QString mm = QString::number(date.month()).rightJustified(2, QLatin1Char('0'));
    prefix.replace(QStringLiteral("{YYYYMM}"), yyyy + mm);
    prefix.replace(QStringLiteral("{YYYY}"), yyyy);
    prefix.replace(QStringLiteral("{MM}"), mm);
    return prefix;
}

bool allocateTicketNoImpl(db::Database *db, const QDateTime &when, qint64 *TICKETNO,
                          QString *display, QString *error) {
    QMutexLocker locker(&ticketNoMutex());
    const bool ownTx = db->supportsTransactions() && !db->inTransaction();
    sql::Batch batch(ownTx ? db : nullptr);
    if (ownTx && !batch.begin(error)) {
        return false;
    }

    const QDateTime now = when.isValid() ? when : sql::nowToSecond();
    QList<DbRow> rows;
    if (!db->queryRows(QStringLiteral("SELECT ID, TICKETNO, TICKETNOLENGTH, PREFIXOFTICKETNO, "
                                      "TICKETNOGROWMODE FROM CFGWFTICKETTEMPLATEPARA ORDER BY ID"),
                       QList<DbParam>(), &rows, error)) {
        return false;
    }
    if (rows.isEmpty()) {
        qint64 executing = 0;
        qint64 archived = 0;
        if (!sql::maxOf(db, QStringLiteral("WFEXECUTETICKET"), QStringLiteral("TICKETNO"),
                        &executing, error) ||
            !sql::maxOf(db, QStringLiteral("WFHISTORYTICKET"), QStringLiteral("TICKETNO"),
                        &archived, error)) {
            return false;
        }
        *TICKETNO = qMax(executing, archived) + 1;
        if (ownTx && !batch.commit(error)) {
            return false;
        }
        if (display != nullptr) {
            *display = QString::number(*TICKETNO);
        }
        return true;
    }
    sql::Cells c(rows.first());
    const qint64 id = c.integer();
    const qint64 prevNo = qMax<qint64>(0, c.integer());
    const qint64 length = c.integer();
    const QString rawPrefix = c.text();
    const qint64 growMode = c.integer();

    const QString cacheKey = ticketPeriodCacheKey(*db, id);
    qint64 next = prevNo + 1;
    QDate highWaterDate = now.date();
    if (growMode == kTicketNoGrowMonthly || growMode == kTicketNoGrowYearly) {
        QDateTime lastTime;
        if (!latestTicketStartTime(db, &lastTime, error)) {
            return false;
        }
        QDate anchorDate = lastTime.isValid() ? lastTime.date() : QDate();
        const auto cacheIt = ticketPeriodAnchors().constFind(cacheKey);
        if (cacheIt != ticketPeriodAnchors().constEnd() &&
            cacheIt.value().lastWrittenNo == prevNo && cacheIt.value().lastDate.isValid()) {
            if (!anchorDate.isValid() || cacheIt.value().lastDate > anchorDate) {
                anchorDate = cacheIt.value().lastDate;
            }
        }
        if (anchorDate.isValid()) {
            if (!highWaterDate.isValid() || anchorDate > highWaterDate) {
                highWaterDate = anchorDate;
            }
            const qint64 lastOrd = periodOrdinal(anchorDate, growMode);
            const qint64 nowOrd = periodOrdinal(now.date(), growMode);
            // 仅在期次严格单调前进（nowOrd > lastOrd）时重置为 1；时钟回拨绝不回退撞号。
            if (nowOrd > lastOrd) {
                next = 1;
            }
        }
        qint64 periodMax = 0;
        if (!maxTicketNoInCurrentPeriod(db, growMode, now.date(), &periodMax, error)) {
            return false;
        }
        if (periodMax >= next) {
            next = periodMax + 1;
        }
    }

    QList<DbParam> params;
    params << sql::integerParam(next) << sql::integerParam(id);
    if (!db->execParams(
            QStringLiteral("UPDATE CFGWFTICKETTEMPLATEPARA SET TICKETNO = ? WHERE ID = ?"), params,
            error)) {
        return false;
    }
    if (ownTx && !batch.commit(error)) {
        return false;
    }

    TicketPeriodAnchor updatedAnchor;
    updatedAnchor.lastWrittenNo = next;
    updatedAnchor.lastDate = highWaterDate;
    ticketPeriodAnchors().insert(cacheKey, updatedAnchor);

    *TICKETNO = next;
    if (display != nullptr) {
        const int width = static_cast<int>(qBound<qint64>(0, length, 18));
        *display = expandTicketPrefix(rawPrefix, now) +
                   QString::number(next).rightJustified(width, QLatin1Char('0'));
    }
    return true;
}

bool writeBeginExecutionStatements(db::Database *db, const arp::WFEXECUTETICKET &row,
                                   QString *error) {
    const QString slot = sql::dateSlot(*db);
    QList<DbParam> head;
    head << sql::integerParam(kTicketResultExecuting) << sql::dateParam(row.STARTTIME)
         << sql::integerParam(row.ID) << sql::integerParam(kTicketResultExecuting)
         << sql::integerParam(kTicketResultCompleted) << sql::integerParam(kTicketResultAborted);
    qint64 affected = -1;
    if (!db->execParams(
            QStringLiteral("UPDATE WFTICKET SET OPERRESULT = ?, OPERTIME = %1 "
                           "WHERE ID = ? AND OPERRESULT NOT IN (?, ?, ?)")
                .arg(slot),
            head, &affected, error)) {
        return false;
    }
    if (affected == 0) {
        if (error != nullptr) {
            *error = QCoreApplication::translate("arp::wf::TicketStore",
                                                 "该票已在执行或已结束，不能重复启动执行");
        }
        return false;
    }
    const QString insert =
        QStringLiteral(
            "INSERT INTO WFEXECUTETICKET (ID, WFEXECUTETICKETNAME, SITEID, BAYID, "
            "VOLTAGEID, RUNMODEID, RUNMODE, OPERATOR, SUPERVISOR, WATCH, STARTTIME, "
            "ENDTIME, CREATETICKETMODE, TICKETITEMFILEID, CLIENTNODEID, TICKETNO, "
            "CURRENTEXEITEMNO, EXECUTEMODE, EXECUTERESULT, GUID) VALUES (?, ?, ?, ?, "
            "?, ?, ?, ?, ?, ?, %1, %1, ?, ?, ?, ?, ?, ?, ?, ?)")
            .arg(slot);
    QList<DbParam> params;
    params << sql::integerParam(row.ID) << sql::textParam(row.WFEXECUTETICKETNAME)
           << sql::integerParam(row.SITEID) << sql::integerParam(row.BAYID)
           << sql::integerParam(row.VOLTAGEID) << sql::integerParam(row.RUNMODEID)
           << sql::textParam(row.RUNMODE) << sql::textParam(row.OPERATOR)
           << sql::textParam(row.SUPERVISOR) << sql::textParam(row.WATCH)
           << sql::dateParam(row.STARTTIME) << sql::dateParam(row.ENDTIME)
           << sql::integerParam(row.CREATETICKETMODE) << DbParam::nullParam()
           << sql::integerParam(row.CLIENTNODEID) << sql::integerParam(row.TICKETNO)
           << sql::integerParam(row.CURRENTEXEITEMNO) << sql::integerParam(row.EXECUTEMODE)
           << sql::integerParam(row.EXECUTERESULT) << sql::textParam(row.GUID);
    return db->execParams(insert, params, error);
}

bool writeFinishExecutionStatements(db::Database *db, const arp::WFEXECUTETICKET &execution,
                                    TicketState finalState, const QDateTime &ENDTIME,
                                    QString *error) {
    const bool completed = finalState == TicketState::Completed;
    const QString slot = sql::dateSlot(*db);
    QList<DbParam> key;
    key << sql::integerParam(execution.ID);
    QList<DbParam> head;
    head << sql::integerParam(operResultOf(finalState)) << sql::dateParam(ENDTIME)
         << sql::integerParam(execution.ID) << sql::integerParam(kTicketResultExecuting);
    qint64 headAffected = -1;
    if (!db->execParams(
            QStringLiteral("UPDATE WFTICKET SET OPERRESULT = ?, OPERTIME = %1 "
                           "WHERE ID = ? AND OPERRESULT = ?")
                .arg(slot),
            head, &headAffected, error)) {
        return false;
    }
    if (headAffected == 0) {
        if (error != nullptr) {
            *error = QCoreApplication::translate("arp::wf::TicketStore", "该票不在执行中");
        }
        return false;
    }
    const QString insert =
        QStringLiteral(
            "INSERT INTO WFHISTORYTICKET (ID, WFHISTORYTICKETNAME, SITEID, BAYID, "
            "VOLTAGEID, RUNMODEID, RUNMODE, OPERATOR, SUPERVISOR, WATCH, STARTTIME, "
            "ENDTIME, CREATETICKETMODE, TICKETITEMFILEID, CLIENTNODEID, TICKETNO, "
            "EXECUTEMODE, EXECUTERESULT) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, %1, %1, "
            "?, ?, ?, ?, ?, ?)")
            .arg(slot);
    QList<DbParam> history;
    history << sql::integerParam(execution.ID) << sql::textParam(execution.WFEXECUTETICKETNAME)
            << sql::integerParam(execution.SITEID) << sql::integerParam(execution.BAYID)
            << sql::integerParam(execution.VOLTAGEID) << sql::integerParam(execution.RUNMODEID)
            << sql::textParam(execution.RUNMODE) << sql::textParam(execution.OPERATOR)
            << sql::textParam(execution.SUPERVISOR) << sql::textParam(execution.WATCH)
            << sql::dateParam(execution.STARTTIME) << sql::dateParam(ENDTIME)
            << sql::integerParam(execution.CREATETICKETMODE) << DbParam::nullParam()
            << sql::integerParam(execution.CLIENTNODEID) << sql::integerParam(execution.TICKETNO)
            << sql::integerParam(execution.EXECUTEMODE)
            << sql::integerParam(completed ? kExecuteResultCompleted : kExecuteResultAborted);
    return db->execParams(QStringLiteral("DELETE FROM WFHISTORYTICKET WHERE ID = ?"), key, error) &&
           db->execParams(insert, history, error) &&
           db->execParams(QStringLiteral("DELETE FROM WFEXECUTETICKET WHERE ID = ?"), key, error);
}

}  // namespace

QString TicketStore::formatTicketNo(const arp::CFGWFTICKETTEMPLATEPARA *para, qint64 TICKETNO,
                                    const QDateTime &when) {
    if (TICKETNO <= 0) {
        return QString();
    }
    if (para == nullptr) {
        return QString::number(TICKETNO);
    }
    const int width = static_cast<int>(qBound<qint64>(0, para->TICKETNOLENGTH, 18));
    return expandTicketPrefix(para->PREFIXOFTICKETNO, when) +
           QString::number(TICKETNO).rightJustified(width, QLatin1Char('0'));
}

bool TicketStore::nextTicketNo(qint64 *TICKETNO, QString *display, QString *error) {
    return nextTicketNoAt(sql::nowToSecond(), TICKETNO, display, error);
}

bool TicketStore::nextTicketNoAt(const QDateTime &when, qint64 *TICKETNO, QString *display,
                                 QString *error) {
    return allocateTicketNoImpl(m_db, when, TICKETNO, display, error);
}

bool TicketStore::loadPrintTemplate(arp::WFTICKETTEMPLATEPARA *out, bool *found, QString *error) {
    *found = false;
    QList<DbRow> rows;
    const QString query = QStringLiteral(
        "SELECT ID, TEMPLATENAME, TEMPLATEDIR, PAGENOBEGINX, PAGENOBEGINY, ITEMNOBEGINX, "
        "ITEMNOBEGINY, PAGEROWS, PAGECOLS, TASKNAMEBEGINX, TASKNAMEBEGINY, TASKNAMEROWS, "
        "TASKNAMECOLS, ITEMBEGINX, ITEMBEGINY, ITEMROWS, ITEMCOLS, REMARKBEGINX, REMARKBEGINY, "
        "REMARKROWS, REMARKCOLS, TASKNAMEPARA, PAGENOBEGIN, PAGENOADDPARA, PAGENOPREFIX, "
        "PAGENODIGIT, UPFOLLOW, UPFOLLOWPOSPARA, DOWNFOLLOW, DOWNFOLLOWPOSPARA "
        "FROM WFTICKETTEMPLATEPARA ORDER BY ID");
    if (!m_db->queryRows(query, QList<DbParam>(), &rows, error)) {
        return false;
    }
    if (rows.isEmpty()) {
        return true;
    }
    sql::Cells c(rows.first());
    arp::WFTICKETTEMPLATEPARA tpl;
    tpl.ID = c.integer();
    tpl.TEMPLATENAME = c.text();
    tpl.TEMPLATEDIR = c.text();
    tpl.PAGENOBEGINX = c.integer();
    tpl.PAGENOBEGINY = c.integer();
    tpl.ITEMNOBEGINX = c.integer();
    tpl.ITEMNOBEGINY = c.integer();
    tpl.PAGEROWS = c.integer();
    tpl.PAGECOLS = c.integer();
    tpl.TASKNAMEBEGINX = c.integer();
    tpl.TASKNAMEBEGINY = c.integer();
    tpl.TASKNAMEROWS = c.integer();
    tpl.TASKNAMECOLS = c.integer();
    tpl.ITEMBEGINX = c.integer();
    tpl.ITEMBEGINY = c.integer();
    tpl.ITEMROWS = c.integer();
    tpl.ITEMCOLS = c.integer();
    tpl.REMARKBEGINX = c.integer();
    tpl.REMARKBEGINY = c.integer();
    tpl.REMARKROWS = c.integer();
    tpl.REMARKCOLS = c.integer();
    tpl.TASKNAMEPARA = c.integer();
    tpl.PAGENOBEGIN = c.integer();
    tpl.PAGENOADDPARA = c.integer();
    tpl.PAGENOPREFIX = c.text();
    tpl.PAGENODIGIT = c.integer();
    tpl.UPFOLLOW = c.text();
    tpl.UPFOLLOWPOSPARA = c.integer();
    tpl.DOWNFOLLOW = c.text();
    tpl.DOWNFOLLOWPOSPARA = c.integer();
    *out = tpl;
    *found = true;
    return true;
}

bool TicketStore::loadTicketTemplatePara(arp::CFGWFTICKETTEMPLATEPARA *out, bool *found,
                                         QString *error) {
    *found = false;
    QList<DbRow> rows;
    const QString query = QStringLiteral(
        "SELECT ID, TICKETNO, TICKETNOLENGTH, PREFIXOFTICKETNO, TICKETNOGROWMODE, TASKNAMESHOW, "
        "UPFOLLOWPROP, UPFOLLOWDESC, DOWNFOLLOWPROP, DOWNFOLLOWDESC, TICKETPRINTFILEID "
        "FROM CFGWFTICKETTEMPLATEPARA ORDER BY ID");
    if (!m_db->queryRows(query, QList<DbParam>(), &rows, error)) {
        return false;
    }
    if (rows.isEmpty()) {
        return true;
    }
    sql::Cells c(rows.first());
    arp::CFGWFTICKETTEMPLATEPARA para;
    para.ID = c.integer();
    para.TICKETNO = c.integer();
    para.TICKETNOLENGTH = c.integer();
    para.PREFIXOFTICKETNO = c.text();
    para.TICKETNOGROWMODE = c.integer();
    para.TASKNAMESHOW = c.integer();
    para.UPFOLLOWPROP = c.integer();
    para.UPFOLLOWDESC = c.text();
    para.DOWNFOLLOWPROP = c.integer();
    para.DOWNFOLLOWDESC = c.text();
    para.TICKETPRINTFILEID = c.integer();
    *out = para;
    *found = true;
    return true;
}

bool TicketStore::beginExecution(const arp::WFEXECUTETICKET &row, QString *error) {
    sql::Batch batch(m_db);
    if (!batch.begin(error)) {
        return false;
    }
    if (!writeBeginExecutionStatements(m_db, row, error)) {
        return false;
    }
    return batch.commit(error);
}

bool TicketStore::allocateAndBeginExecution(arp::WFEXECUTETICKET *row, QString *display,
                                            QString *error) {
    sql::Batch batch(m_db);
    if (!batch.begin(error)) {
        return false;
    }
    const QDateTime when = row->STARTTIME.isValid() ? row->STARTTIME : sql::nowToSecond();
    row->STARTTIME = when;
    if (!allocateTicketNoImpl(m_db, when, &row->TICKETNO, display, error) ||
        !writeBeginExecutionStatements(m_db, *row, error)) {
        return false;
    }
    return batch.commit(error);
}

bool TicketStore::cancelUnstartedExecution(qint64 ticketId, TicketState restoreState,
                                           QString *error) {
    sql::Batch batch(m_db);
    if (!batch.begin(error)) {
        return false;
    }
    QList<DbParam> delParams;
    delParams << sql::integerParam(ticketId);
    qint64 deleted = -1;
    if (!m_db->execParams(QStringLiteral("DELETE FROM WFEXECUTETICKET WHERE ID = ? "
                                         "AND (CURRENTEXEITEMNO IS NULL OR CURRENTEXEITEMNO <= 0)"),
                          delParams, &deleted, error)) {
        return false;
    }
    if (deleted == 0) {
        if (error != nullptr) {
            *error = tr("该执行票已推进步骤，不能自动回滚");
        }
        return false;
    }
    QList<DbParam> updParams;
    updParams << sql::integerParam(operResultOf(restoreState)) << sql::integerParam(ticketId)
              << sql::integerParam(kTicketResultExecuting);
    if (!m_db->execParams(
            QStringLiteral("UPDATE WFTICKET SET OPERRESULT = ? WHERE ID = ? AND OPERRESULT = ?"),
            updParams, error)) {
        return false;
    }
    return batch.commit(error);
}

bool TicketStore::updateExecutionContext(const arp::WFEXECUTETICKET &row, QString *error) {
    QList<DbParam> params;
    params << sql::textParam(row.OPERATOR) << sql::textParam(row.SUPERVISOR)
           << sql::textParam(row.WATCH) << sql::integerParam(row.EXECUTEMODE)
           << sql::integerParam(row.CLIENTNODEID) << sql::integerParam(row.ID);
    qint64 affected = -1;
    if (!m_db->execParams(
            QStringLiteral("UPDATE WFEXECUTETICKET SET OPERATOR = ?, SUPERVISOR = ?, WATCH = ?, "
                           "EXECUTEMODE = ?, CLIENTNODEID = ? WHERE ID = ?"),
            params, &affected, error)) {
        return false;
    }
    if (affected == 0) {
        if (error != nullptr) {
            *error = tr("该票不在执行中");
        }
        return false;
    }
    return true;
}

bool TicketStore::loadExecution(qint64 ticketId, arp::WFEXECUTETICKET *out, bool *found,
                                QString *error) {
    QList<DbRow> rows;
    QList<DbParam> key;
    key << sql::integerParam(ticketId);
    if (!m_db->queryRows(executionSelect(*m_db) + QStringLiteral("WHERE ID = ?"), key, &rows,
                         error)) {
        return false;
    }
    *found = !rows.isEmpty();
    if (*found) {
        *out = executionOf(rows.first());
    }
    return true;
}

bool TicketStore::listExecutions(QList<arp::WFEXECUTETICKET> *out, QString *error) {
    QList<DbRow> rows;
    if (!m_db->queryRows(executionSelect(*m_db) + QStringLiteral("ORDER BY ID"), QList<DbParam>(),
                         &rows, error)) {
        return false;
    }
    out->clear();
    for (const DbRow &row : rows) {
        out->append(executionOf(row));
    }
    return true;
}

bool TicketStore::recordItem(qint64 ticketId, const arp::WFTICKETITEM &item, qint64 currentItem,
                             QString *error) {
    sql::Batch batch(m_db);
    if (!batch.begin(error)) {
        return false;
    }
    QList<DbParam> itemParams;
    itemParams << sql::integerParam(item.OPERRESULT) << sql::dateParam(item.OPERTIME)
               << sql::integerParam(ticketId) << sql::integerParam(item.ITEMINDEX);
    QList<DbParam> current;
    current << sql::integerParam(currentItem) << sql::integerParam(ticketId);
    if (!m_db->execParams(QStringLiteral("UPDATE WFTICKETITEM SET OPERRESULT = ?, OPERTIME = %1 "
                                         "WHERE TICKETID = ? AND ITEMINDEX = ?")
                              .arg(sql::dateSlot(*m_db)),
                          itemParams, error) ||
        !m_db->execParams(
            QStringLiteral("UPDATE WFEXECUTETICKET SET CURRENTEXEITEMNO = ? WHERE ID = ?"), current,
            error)) {
        return false;
    }
    return batch.commit(error);
}

bool TicketStore::finishExecution(qint64 ticketId, TicketState finalState, const QDateTime &ENDTIME,
                                  QString *error) {
    arp::WFEXECUTETICKET execution;
    bool found = false;
    if (!loadExecution(ticketId, &execution, &found, error)) {
        return false;
    }
    if (!found) {
        *error = tr("该票不在执行中");
        return false;
    }
    sql::Batch batch(m_db);
    if (!batch.begin(error)) {
        return false;
    }
    if (!writeFinishExecutionStatements(m_db, execution, finalState, ENDTIME, error)) {
        return false;
    }
    return batch.commit(error);
}

bool TicketStore::reconcileAndFinishExecution(qint64 ticketId,
                                              const QList<arp::WFTICKETITEM> &updatedItems,
                                              qint64 lastItemIndex, TicketState finalState,
                                              const QDateTime &ENDTIME, QString *error) {
    return reconcileAndFinishExecution(ticketId, updatedItems, lastItemIndex, finalState, ENDTIME,
                                       std::function<bool(QString *)>(), error);
}

bool TicketStore::reconcileAndFinishExecution(
    qint64 ticketId, const QList<arp::WFTICKETITEM> &updatedItems, qint64 lastItemIndex,
    TicketState finalState, const QDateTime &ENDTIME,
    const std::function<bool(QString *)> &beforeCommit, QString *error) {
    arp::WFEXECUTETICKET execution;
    bool found = false;
    if (!loadExecution(ticketId, &execution, &found, error)) {
        return false;
    }
    if (!found) {
        if (error != nullptr) {
            *error = tr("该票不在执行中");
        }
        return false;
    }
    sql::Batch batch(m_db);
    if (!batch.begin(error)) {
        return false;
    }
    const QString updateItemSql =
        QStringLiteral("UPDATE WFTICKETITEM SET OPERRESULT = ?, OPERTIME = %1 "
                       "WHERE TICKETID = ? AND ITEMINDEX = ?")
            .arg(sql::dateSlot(*m_db));
    for (int i = 0; i < updatedItems.size(); ++i) {
        const arp::WFTICKETITEM &item = updatedItems.at(i);
        QList<DbParam> itemParams;
        itemParams << sql::integerParam(item.OPERRESULT) << sql::dateParam(item.OPERTIME)
                   << sql::integerParam(ticketId) << sql::integerParam(item.ITEMINDEX);
        if (!m_db->execParams(updateItemSql, itemParams, error)) {
            return false;
        }
    }
    if (lastItemIndex > 0) {
        QList<DbParam> current;
        current << sql::integerParam(lastItemIndex) << sql::integerParam(ticketId);
        if (!m_db->execParams(
                QStringLiteral("UPDATE WFEXECUTETICKET SET CURRENTEXEITEMNO = ? WHERE ID = ?"),
                current, error)) {
            return false;
        }
    }
    if (!writeFinishExecutionStatements(m_db, execution, finalState, ENDTIME, error)) {
        return false;
    }
    if (beforeCommit && !beforeCommit(error)) {
        return false;
    }
    return batch.commit(error);
}

bool TicketStore::loadHistory(qint64 ticketId, arp::WFHISTORYTICKET *out, bool *found,
                              QString *error) {
    QList<DbRow> rows;
    QList<DbParam> key;
    key << sql::integerParam(ticketId);
    if (!m_db->queryRows(historySelect(*m_db) + QStringLiteral("WHERE ID = ?"), key, &rows,
                         error)) {
        return false;
    }
    *found = !rows.isEmpty();
    if (*found) {
        *out = historyOf(rows.first());
    }
    return true;
}

bool TicketStore::listHistory(QList<arp::WFHISTORYTICKET> *out, QString *error) {
    QList<DbRow> rows;
    if (!m_db->queryRows(historySelect(*m_db) + QStringLiteral("ORDER BY ID"), QList<DbParam>(),
                         &rows, error)) {
        return false;
    }
    out->clear();
    for (const DbRow &row : rows) {
        out->append(historyOf(row));
    }
    return true;
}

}  // namespace wf
}  // namespace arp
