#include "arp/history/event_query.h"

#include "arp/db/database.h"
#include "arp/history/history_text.h"
#include "arp/history/sample_data.h"
#include "arp/history/sql_dialect.h"

#include <QStringList>

#include <algorithm>

namespace arp {
namespace history {
namespace {

/*
 * 类别表（docs/ui/history-query.md 第 3 节）。每类查询的列依次是：时间、毫秒（没有时 0）、
 * 厂站名、间隔名、设备名、确认、确认人、厂站号、间隔号、设备号（没有的写 NULL），再是 extra。
 * 名称列和编号列用于显示和筛选：有编号列时按编号筛，只有名称列时按名称等值筛，都没有时不筛。
 */
struct CategorySpec {
    EventCategory category;
    const char *from;
    const char *time;
    const char *ms;
    const char *tieKey;
    const char *siteName;
    const char *bayName;
    const char *equipName;
    const char *siteId;
    const char *bayId;
    const char *equipId;
    const char *ack;
    bool ackNotNull;
    const char *ackPerson;
    const char *level;
    const char *keywords;
    const char *extra;
};

const CategorySpec kSpecs[kEventCategoryCount] = {
    {EventCategory::Cos, "HTCOSLOG", "STARTTIME", "MSEC", "LOCALID", "SITENAME", "BAYNAME",
     "EQUIPNAME", "SITEID", "BAYID", "EQUIPID", "FLAGACK", true, "ACKPERSON", "YXID", "YXNAME",
     "YXID, YXNAME, OLDVALUE, NEWVALUE"},
    {EventCategory::Soe, "HTSOELOG", "STARTTIME", "STARTMS", "LOCALID", "SITENAME", "BAYNAME",
     "EQUIPNAME", "SITEID", "BAYID", "EQUIPID", "FLAGACK", false, "ACKPERSON", "YXID",
     "YXNAME,EVENTNAME", "YXID, YXNAME, EVENTNAME, VALUETYPE"},
    {EventCategory::Limit, "HTBREAKLIMITLOG", "STARTTIME", nullptr, "LOCALID", "SITENAME",
     "BAYNAME", "EQUIPNAME", "SITEID", "BAYID", "EQUIPID", "FLAGACK", false, "ACKPERSON", nullptr,
     "SIGNALNAME,EVENTNAME",
     "SIGTYPE, SIGNALID, SIGNALNAME, BREAKLIMITTYPE, BREAKVALUE, LIMITVALUE, ENDTIME, RECOVERD, "
     "RECOVERVALUE, EVENTNAME"},
    {EventCategory::Protection, "HTRLYSOELOG", "STARTTIME", "STARTMS", "LOCALID", "SITENAME",
     "BAYNAME", "EQUIPNAME", nullptr, nullptr, nullptr, "FLAGACK", false, "ACKPERSON", nullptr,
     "EVENTNAME,FAULTNAME,UNITNAME", "UNITNAME, EVENTNAME, FAULTNAME, FAULTVALUE, MEASURE"},
    {EventCategory::SelfCheck, "HTRLYSELFCHECKLOG", "STARTTIME", "STARTMS", "LOCALID", "SITENAME",
     "BAYNAME", "EQUIPNAME", nullptr, nullptr, nullptr, "FLAGACK", false, "ACKPERSON", nullptr,
     "CHECKNAME,UNITNAME", "UNITNAME, CHECKNAME"},
    {EventCategory::Operation, "HTOPERATIONLOG", "STARTTIME", nullptr, "LOCALID", "SITENAME",
     "BAYNAME", "EQUIPNAME", nullptr, nullptr, nullptr, "FLAGACK", false, "ACKPERSON", nullptr,
     "CTRLSIGNAME,OPERATIONMSG,OPERATORNAME",
     "CTRLSIGID, CTRLSIGNAME, OPERTYPE, OPERVALUE, OPERATIONMSG, OPERATIONRESULT, OPERATORNAME, "
     "SUPERVISORNAME, CTRLTYPE"},
    {EventCategory::System, "SYSERRORINFO", "STARTTIME", nullptr, "LOCALID", "SITENAME", nullptr,
     nullptr, nullptr, nullptr, nullptr, "FLAGACK", false, "ACKPERSON", nullptr,
     "ERRORINFO,SOURCENAME", "SOURCENAME, ERRORINFO, ERRTYPE, ERRSTATE"},
    {EventCategory::UserOperation, "HTUSERLOG", "STARTTIME", nullptr, "LOCALID", nullptr, nullptr,
     nullptr, nullptr, nullptr, nullptr, nullptr, false, nullptr, nullptr, "USERNAME,LOGTYPENAME",
     "USERNAME, LOGTYPENAME, LOGTYPE"},
    {EventCategory::UserLogin, "USERLOGINFO", "LOGTIME", nullptr, "LOGID", nullptr, nullptr,
     nullptr, nullptr, nullptr, nullptr, nullptr, false, nullptr, nullptr, "USERNAME",
     "USERNAME, LOGSTATUS, USERID"},
    {EventCategory::Ticket, "WFHISTORYTICKET", "STARTTIME", nullptr, "ID", nullptr, nullptr,
     nullptr, "SITEID", "BAYID", nullptr, nullptr, false, nullptr, nullptr,
     "WFHISTORYTICKETNAME,TICKETNO",
     "WFHISTORYTICKETNAME, TICKETNO, EXECUTERESULT, ENDTIME, OPERATOR, SUPERVISOR, WATCH"},
    {EventCategory::Vqc, "HTVQCLOG", "ACTTIME", nullptr, "LOCALID", "SITENAME", nullptr, nullptr,
     "SITEID", nullptr, nullptr, "FLAGACK", false, "ACKPERSON", nullptr,
     "ACTDEVICENAME,ACTTACTIC,ACTRESULT",
     "ACTDEVICENAME, ACTTACTIC, ACTRESULT, ACTINFOBEFORE, ACTINFOAFTER, OPERATORNAME"},
    {EventCategory::ServerExit, "SERVEREXITLOG", "EXITDATE", nullptr, "ID", nullptr, nullptr,
     nullptr, nullptr, nullptr, nullptr, nullptr, false, nullptr, nullptr, nullptr, "ID"},
    {EventCategory::Sign, "HISSIGNDATA", "CREATETIME", nullptr, "ID", nullptr, nullptr, nullptr,
     nullptr, nullptr, "EQUIPID", nullptr, false, nullptr, nullptr, "CREATEPERSON,OVERPERSON",
     "MODELID, CREATEPERSON, OVERTIME, OVERPERSON"},
    // CFGMODIFYLOG 经 INDEXID 连 CFGMODIFYINDEXLOG（两表同名列；连接列待查证，见设计稿第 3 节）。
    {EventCategory::ConfigChange,
     "CFGMODIFYLOG L JOIN CFGMODIFYINDEXLOG I ON L.INDEXID = I.INDEXID", "I.MODIFYTIME", nullptr,
     "L.ID", nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, false, nullptr, nullptr,
     "I.MODIFYCONTENT,I.MODIFYUSER",
     "I.MODIFYCONTENT, L.TABLETYPE, L.RECORDID, L.CONTENTBEFORE, L.CONTENTAFTER, I.MODIFYUSER, "
     "I.SAVEUSER"},
};

const int kExtra = 11;

const CategorySpec &specOf(EventCategory category) { return kSpecs[static_cast<int>(category)]; }

QString column(const char *name) {
    return name == nullptr ? QStringLiteral("NULL") : QString::fromLatin1(name);
}

QString escapeLikePattern(const QString &raw) {
    QString out;
    out.reserve(raw.size() + 8);
    for (int i = 0; i < raw.size(); ++i) {
        const QChar c = raw.at(i);
        if (c == QLatin1Char('\\') || c == QLatin1Char('%') || c == QLatin1Char('_')) {
            out.append(QLatin1Char('\\'));
        }
        out.append(c);
    }
    return out;
}

/* 一类的 WHERE：时间区间、厂站间隔设备、级别、确认、关键字，参数按顺序追加到 params。 */
QString whereOf(const CategorySpec &spec, const EventFilter &filter, const SqlDialect &dialect,
                const NameLookup *names, QList<DbParam> *params) {
    QStringList parts;
    const QString time = QString::fromLatin1(spec.time);
    parts << QStringLiteral("%1 >= %2").arg(time, dialect.dateSlot())
          << QStringLiteral("%1 < %2").arg(time, dialect.dateSlot());
    *params << SqlDialect::dateParam(filter.from) << SqlDialect::dateParam(filter.to);

    const QString resolvedSiteName =
        (!filter.siteName.isEmpty() || names == nullptr || filter.siteId < 0)
            ? filter.siteName
            : names->sites.value(filter.siteId);
    const QString resolvedBayName =
        (!filter.bayName.isEmpty() || names == nullptr || filter.bayId < 0)
            ? filter.bayName
            : names->bays.value(filter.bayId);
    const QString resolvedEquipName =
        (!filter.equipName.isEmpty() || names == nullptr || filter.equipId < 0)
            ? filter.equipName
            : names->equips.value(filter.equipId);

    if (filter.siteId >= 0) {
        if (spec.siteId != nullptr) {
            parts << QStringLiteral("%1 = ?").arg(column(spec.siteId));
            *params << DbParam::integerParam(filter.siteId);
        } else if (spec.siteName != nullptr) {
            parts << QStringLiteral("%1 = ?").arg(column(spec.siteName));
            *params << DbParam::text(resolvedSiteName);
        } else if (spec.equipId != nullptr) {
            parts << QStringLiteral("%1 IN (SELECT E.EQUIPID FROM CFGEQUIP E "
                                    "JOIN CFGBAY B ON E.BAYID = B.BAYID WHERE B.SITEID = ?)")
                         .arg(column(spec.equipId));
            *params << DbParam::integerParam(filter.siteId);
        } else {
            parts << QStringLiteral("1 = 0");
        }
    }
    if (filter.bayId >= 0) {
        if (spec.bayId != nullptr) {
            parts << QStringLiteral("%1 = ?").arg(column(spec.bayId));
            *params << DbParam::integerParam(filter.bayId);
        } else if (spec.bayName != nullptr) {
            parts << QStringLiteral("%1 = ?").arg(column(spec.bayName));
            *params << DbParam::text(resolvedBayName);
        } else if (spec.equipId != nullptr) {
            parts << QStringLiteral("%1 IN (SELECT EQUIPID FROM CFGEQUIP WHERE BAYID = ?)")
                         .arg(column(spec.equipId));
            *params << DbParam::integerParam(filter.bayId);
        } else {
            parts << QStringLiteral("1 = 0");
        }
    }
    if (filter.equipId >= 0) {
        if (spec.equipId != nullptr) {
            parts << QStringLiteral("%1 = ?").arg(column(spec.equipId));
            *params << DbParam::integerParam(filter.equipId);
        } else if (spec.equipName != nullptr) {
            parts << QStringLiteral("%1 = ?").arg(column(spec.equipName));
            *params << DbParam::text(resolvedEquipName);
        } else {
            parts << QStringLiteral("1 = 0");
        }
    }
    if (filter.level != EventLevel::Any && spec.level != nullptr) {
        parts << QStringLiteral(
                     "%1 IN (SELECT YXSIGNALID FROM RTDIGITAL WHERE ALARMSIGNALTYPE = ?)")
                     .arg(column(spec.level));
        *params << DbParam::integerParam(alarmSignalTypeOf(filter.level));
    }
    if (filter.ack == AckFilter::Acked && spec.ack != nullptr) {
        parts << QStringLiteral("%1 = 1").arg(column(spec.ack));
    } else if (filter.ack == AckFilter::Unacked && spec.ack != nullptr) {
        // HTCOSLOG.FLAGACK 为 NOT NULL，直接用 = 0 命中 SQLite 部分索引及各库复合索引前导列。
        if (spec.ackNotNull) {
            parts << QStringLiteral("%1 = 0").arg(column(spec.ack));
        } else {
            parts << QStringLiteral("(%1 = 0 OR %1 IS NULL)").arg(column(spec.ack));
        }
    }
    const QString keyword = filter.keyword.trimmed();
    if (!keyword.isEmpty()) {
        if (spec.keywords == nullptr) {
            parts << QStringLiteral("1 = 0");
        } else {
            const QString escaped = escapeLikePattern(keyword.toUpper());
            QStringList any;
            const QStringList columns = QString::fromLatin1(spec.keywords).split(QLatin1Char(','));
            for (int i = 0; i < columns.size(); ++i) {
                any << QStringLiteral("UPPER(%1) LIKE ? ESCAPE '\\'").arg(columns.at(i));
                *params << DbParam::text(QLatin1Char('%') + escaped + QLatin1Char('%'));
            }
            parts << QLatin1Char('(') + any.join(QStringLiteral(" OR ")) + QLatin1Char(')');
        }
    }
    return parts.join(QStringLiteral(" AND "));
}

QString selectOf(const CategorySpec &spec, const EventFilter &filter, const SqlDialect &dialect,
                 const NameLookup *names, QList<DbParam> *params) {
    const QString order = filter.ascending ? QStringLiteral("ASC") : QStringLiteral("DESC");
    const QString timeCol = column(spec.time);
    const QString tieCol = column(spec.tieKey);
    const QString orderBy = spec.ms == nullptr
        ? QStringLiteral("%1 %3, %2 %3").arg(timeCol, tieCol, order)
        : QStringLiteral("%1 %4, %2 %4, %3 %4").arg(timeCol, column(spec.ms), tieCol, order);
    return QStringLiteral(
               "SELECT %1 AS EVT_TIME, %2 AS EVT_MS, %3 AS EVT_SITENAME, %4 AS EVT_BAYNAME, "
               "%5 AS EVT_EQUIPNAME, %6 AS EVT_ACK, %7 AS EVT_ACKPERSON, %8 AS EVT_SITEID, "
               "%9 AS EVT_BAYID, %10 AS EVT_EQUIPID, %11 AS EVT_TIE, %12 "
               "FROM %13 WHERE %14 ORDER BY %15")
        .arg(dialect.dateText(timeCol), spec.ms == nullptr ? QStringLiteral("0") : column(spec.ms),
             column(spec.siteName), column(spec.bayName), column(spec.equipName), column(spec.ack),
             column(spec.ackPerson), column(spec.siteId), column(spec.bayId))
        .arg(column(spec.equipId), tieCol, QString::fromLatin1(spec.extra),
             QString::fromLatin1(spec.from), whereOf(spec, filter, dialect, names, params),
             orderBy);
}

QString text(const DbRow &row, int index) { return SqlDialect::textOf(row.value(index)).trimmed(); }

QString arrow(const QString &before, const QString &after) {
    return before + QStringLiteral(" → ") + after;
}

QString spaced(const QStringList &parts) {
    QStringList kept;
    for (int i = 0; i < parts.size(); ++i) {
        if (!parts.at(i).trimmed().isEmpty()) {
            kept << parts.at(i).trimmed();
        }
    }
    return kept.join(QLatin1Char(' '));
}

typedef QPair<QString, QString> Detail;

/* 各类的内容一行和详情。数值列的取值含义没查证前照原值写（第 8 节第 5 条的缺省），
 * 越限类型按 scada 的定义写文字。 */
void fillContent(EventCategory category, const DbRow &row, const NameLookup *names,
                 EventRow *event) {
    const int x = kExtra;
    QList<Detail> &d = event->details;
    switch (category) {
        case EventCategory::Cos:
            event->content = spaced(QStringList() << text(row, x + 1)
                                                  << arrow(text(row, x + 2), text(row, x + 3)));
            event->pointKind = PointKind::Digital;
            event->pointId = SqlDialect::longOf(row.value(x));
            d << Detail(HistoryText::tr("遥信"), text(row, x + 1))
              << Detail(HistoryText::tr("变位前"), text(row, x + 2))
              << Detail(HistoryText::tr("变位后"), text(row, x + 3));
            break;
        case EventCategory::Soe:
            event->content = spaced(QStringList() << text(row, x + 1) << text(row, x + 2));
            event->pointKind = PointKind::Digital;
            event->pointId = SqlDialect::longOf(row.value(x));
            d << Detail(HistoryText::tr("遥信"), text(row, x + 1))
              << Detail(HistoryText::tr("事件"), text(row, x + 2))
              << Detail(HistoryText::tr("取值类型"), text(row, x + 3));
            break;
        case EventCategory::Limit: {
            const qint64 type = SqlDialect::longOf(row.value(x + 3));
            event->content =
                HistoryText::tr("%1 %2 %3（限值 %4）")
                    .arg(text(row, x + 2), limitTypeText(type), text(row, x + 4), text(row, x + 5));
            if (SqlDialect::longOf(row.value(x)) == kSigTypeAnalog) {
                event->pointKind = PointKind::Analog;
                event->pointId = SqlDialect::longOf(row.value(x + 1));
            }
            const QDateTime end = SqlDialect::timeOf(row.value(x + 6));
            d << Detail(HistoryText::tr("越限值"), text(row, x + 4))
              << Detail(HistoryText::tr("限值"), text(row, x + 5))
              << Detail(HistoryText::tr("恢复时间"),
                        end.isValid() ? end.toString(QStringLiteral("yyyy-MM-dd hh:mm:ss"))
                                      : HistoryText::tr("未恢复"))
              << Detail(HistoryText::tr("恢复值"), text(row, x + 8))
              << Detail(HistoryText::tr("事件"), text(row, x + 9));
            break;
        }
        case EventCategory::Protection:
            event->content = spaced(QStringList() << text(row, x) << text(row, x + 1)
                                                  << text(row, x + 2) << text(row, x + 3));
            d << Detail(HistoryText::tr("装置"), text(row, x))
              << Detail(HistoryText::tr("事件"), text(row, x + 1))
              << Detail(HistoryText::tr("故障"), text(row, x + 2))
              << Detail(HistoryText::tr("故障值"), text(row, x + 3))
              << Detail(HistoryText::tr("测量值"), text(row, x + 4));
            break;
        case EventCategory::SelfCheck:
            event->content = spaced(QStringList() << text(row, x) << text(row, x + 1));
            d << Detail(HistoryText::tr("装置"), text(row, x))
              << Detail(HistoryText::tr("自检"), text(row, x + 1));
            break;
        case EventCategory::Operation: {
            event->content = spaced(QStringList() << text(row, x + 1) << text(row, x + 4));
            // 人工操作写 HTOPERATIONLOG 的 CTRLTYPE 为 100 + 点表类型（101 遥测、102 遥信、103 遥脉），
            // ARPSET 遥设写 HTOPERATIONLOG 的 CTRLTYPE 为 200 + control_type（204..206），
            // 与遥控/设点（0..7）分开映射 PointKind，避免历史查询双击人工操作或遥设记录误按遥控号定位。
            const qint64 ctrlType = SqlDialect::longOf(row.value(x + 8));
            const bool isArpSet = (ctrlType >= 200 && ctrlType < 210);
            if (ctrlType == 101) {
                event->pointKind = PointKind::Analog;
            } else if (ctrlType == 102) {
                event->pointKind = PointKind::Digital;
            } else if (ctrlType == 103 || isArpSet) {
                event->pointKind = PointKind::None;
            } else {
                event->pointKind = PointKind::Control;
            }
            event->pointId = SqlDialect::longOf(row.value(x));
            d << Detail(isArpSet ? HistoryText::tr("遥设点") : HistoryText::tr("控制点"),
                        text(row, x + 1))
              << Detail(HistoryText::tr("操作类型"), text(row, x + 2))
              << Detail(HistoryText::tr("操作值"), text(row, x + 3))
              << Detail(HistoryText::tr("操作结果"), text(row, x + 5))
              << Detail(HistoryText::tr("操作人"), text(row, x + 6))
              << Detail(HistoryText::tr("监护人"), text(row, x + 7));
            break;
        }
        case EventCategory::System:
            event->content = spaced(QStringList() << text(row, x) << text(row, x + 1));
            d << Detail(HistoryText::tr("来源"), text(row, x))
              << Detail(HistoryText::tr("错误类型"), text(row, x + 2))
              << Detail(HistoryText::tr("状态"), text(row, x + 3));
            break;
        case EventCategory::UserOperation:
            event->content = spaced(QStringList() << text(row, x) << text(row, x + 1));
            d << Detail(HistoryText::tr("用户"), text(row, x))
              << Detail(HistoryText::tr("类型"), text(row, x + 2));
            break;
        case EventCategory::UserLogin:
            event->content =
                HistoryText::tr("%1（登录状态 %2）").arg(text(row, x), text(row, x + 1));
            d << Detail(HistoryText::tr("用户"), text(row, x))
              << Detail(HistoryText::tr("登录状态"), text(row, x + 1));
            break;
        case EventCategory::Ticket: {
            event->content = HistoryText::tr("%1（票号 %2）").arg(text(row, x), text(row, x + 1));
            const QDateTime end = SqlDialect::timeOf(row.value(x + 3));
            d << Detail(HistoryText::tr("执行结果"), text(row, x + 2))
              << Detail(HistoryText::tr("结束时间"),
                        end.isValid() ? end.toString(QStringLiteral("yyyy-MM-dd hh:mm:ss"))
                                      : QString())
              << Detail(HistoryText::tr("操作人"), text(row, x + 4))
              << Detail(HistoryText::tr("监护人"), text(row, x + 5))
              << Detail(HistoryText::tr("值班负责人"), text(row, x + 6));
            break;
        }
        case EventCategory::Vqc:
            event->content =
                spaced(QStringList() << text(row, x) << text(row, x + 1) << text(row, x + 2));
            d << Detail(HistoryText::tr("设备"), text(row, x))
              << Detail(HistoryText::tr("策略"), text(row, x + 1))
              << Detail(HistoryText::tr("结果"), text(row, x + 2))
              << Detail(HistoryText::tr("动作前后"), arrow(text(row, x + 3), text(row, x + 4)))
              << Detail(HistoryText::tr("操作人"), text(row, x + 5));
            break;
        case EventCategory::ServerExit:
            event->content = HistoryText::tr("服务程序退出");
            break;
        case EventCategory::Sign: {
            const QDateTime over = SqlDialect::timeOf(row.value(x + 2));
            event->content =
                HistoryText::tr("挂牌（牌型 %1） %2").arg(text(row, x), text(row, x + 1));
            d << Detail(HistoryText::tr("牌型"), text(row, x))
              << Detail(HistoryText::tr("挂牌人"), text(row, x + 1))
              << Detail(HistoryText::tr("摘牌时间"),
                        over.isValid() ? over.toString(QStringLiteral("yyyy-MM-dd hh:mm:ss"))
                                       : HistoryText::tr("未摘牌"))
              << Detail(HistoryText::tr("摘牌人"), text(row, x + 3));
            break;
        }
        case EventCategory::ConfigChange:
            event->content = HistoryText::tr("%1（表 %2 记录 %3）")
                                 .arg(text(row, x), text(row, x + 1), text(row, x + 2));
            d << Detail(HistoryText::tr("修改前"), text(row, x + 3))
              << Detail(HistoryText::tr("修改后"), text(row, x + 4))
              << Detail(HistoryText::tr("修改人"), text(row, x + 5))
              << Detail(HistoryText::tr("保存人"), text(row, x + 6));
            break;
    }
    if (names != nullptr) {
        const qint64 siteId = SqlDialect::longOf(row.value(7), -1);
        const qint64 bayId = SqlDialect::longOf(row.value(8), -1);
        const qint64 equipId = SqlDialect::longOf(row.value(9), -1);
        if (event->siteName.isEmpty()) {
            event->siteName = names->sites.value(siteId);
        }
        if (event->bayName.isEmpty()) {
            event->bayName = names->bays.value(bayId);
        }
        if (event->equipName.isEmpty()) {
            event->equipName = names->equips.value(equipId);
        }
    }
}

EventRow rowOf(EventCategory category, const DbRow &row, const NameLookup *names) {
    EventRow event;
    event.category = category;
    event.time = SqlDialect::timeOf(row.value(0), SqlDialect::longOf(row.value(1)));
    event.siteName = text(row, 2);
    event.bayName = text(row, 3);
    event.equipName = text(row, 4);
    event.hasAck = specOf(category).ack != nullptr;
    event.acked = SqlDialect::longOf(row.value(5)) == 1;
    event.ackPerson = text(row, 6);
    fillContent(category, row, names, &event);
    if (!event.equipName.isEmpty()) {
        event.details.prepend(Detail(HistoryText::tr("设备"), event.equipName));
    }
    return event;
}

bool earlier(const EventRow &a, const EventRow &b) { return a.time < b.time; }

}  // namespace

QString eventCategoryTitle(EventCategory category) {
    switch (category) {
        case EventCategory::Cos:
            return HistoryText::tr("遥信变位");
        case EventCategory::Soe:
            return HistoryText::tr("SOE");
        case EventCategory::Limit:
            return HistoryText::tr("越限");
        case EventCategory::Protection:
            return HistoryText::tr("保护事件");
        case EventCategory::SelfCheck:
            return HistoryText::tr("装置自检");
        case EventCategory::Operation:
            return HistoryText::tr("操作记录");
        case EventCategory::System:
            return HistoryText::tr("系统事件");
        case EventCategory::UserOperation:
            return HistoryText::tr("用户操作");
        case EventCategory::UserLogin:
            return HistoryText::tr("用户登录");
        case EventCategory::Ticket:
            return HistoryText::tr("五防操作票");
        case EventCategory::Vqc:
            return HistoryText::tr("VQC");
        case EventCategory::ServerExit:
            return HistoryText::tr("服务退出");
        case EventCategory::Sign:
            return HistoryText::tr("挂牌记录");
        case EventCategory::ConfigChange:
            return HistoryText::tr("组态修改");
    }
    return QString();
}

QList<EventCategory> allEventCategories() {
    QList<EventCategory> all;
    for (int i = 0; i < kEventCategoryCount; ++i) {
        all << static_cast<EventCategory>(i);
    }
    return all;
}

int alarmSignalTypeOf(EventLevel level) {
    switch (level) {
        case EventLevel::Accident:
            return 0;
        case EventLevel::Forecast:
            return 1;
        case EventLevel::Notice:
            return 2;
        case EventLevel::Any:
            break;
    }
    return -1;
}

bool loadNameLookup(db::Database *db, NameLookup *out, QString *error) {
    *out = NameLookup();
    QList<DbRow> rows;
    if (!db->queryRows(QStringLiteral("SELECT SITEID, SITENAME FROM CFGSITE ORDER BY SITEID"),
                       QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        out->sites.insert(SqlDialect::longOf(rows.at(i).value(0)), text(rows.at(i), 1));
    }
    if (!db->queryRows(QStringLiteral("SELECT BAYID, BAYNAME, SITEID FROM CFGBAY ORDER BY BAYID"),
                       QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const qint64 bay = SqlDialect::longOf(rows.at(i).value(0));
        out->bays.insert(bay, text(rows.at(i), 1));
        out->siteOfBay.insert(bay, SqlDialect::longOf(rows.at(i).value(2), -1));
    }
    if (!db->queryRows(
            QStringLiteral("SELECT EQUIPID, EQUIPNAME, BAYID FROM CFGEQUIP ORDER BY EQUIPID"),
            QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const qint64 equip = SqlDialect::longOf(rows.at(i).value(0));
        out->equips.insert(equip, text(rows.at(i), 1));
        out->bayOfEquip.insert(equip, SqlDialect::longOf(rows.at(i).value(2), -1));
    }
    return true;
}

EventQuery::EventQuery(db::Database *db, const NameLookup *names) : m_db(db), m_names(names) {}

bool EventQuery::participates(EventCategory category, const EventFilter &filter) {
    const CategorySpec &spec = specOf(category);
    if (!filter.categories.contains(category)) {
        return false;
    }
    if (filter.level != EventLevel::Any && spec.level == nullptr) {
        return false;
    }
    if (filter.ack != AckFilter::Any && spec.ack == nullptr) {
        return false;
    }
    if (filter.siteId >= 0 && spec.siteId == nullptr && spec.siteName == nullptr
        && spec.equipId == nullptr) {
        return false;
    }
    if (filter.bayId >= 0 && spec.bayId == nullptr && spec.bayName == nullptr
        && spec.equipId == nullptr) {
        return false;
    }
    if (filter.equipId >= 0 && spec.equipId == nullptr && spec.equipName == nullptr) {
        return false;
    }
    return true;
}

bool EventQuery::count(const EventFilter &filter, qint64 *total, QString *error) const {
    const SqlDialect dialect(m_db->driver());
    *total = 0;
    for (int i = 0; i < kEventCategoryCount; ++i) {
        const EventCategory category = static_cast<EventCategory>(i);
        if (!participates(category, filter)) {
            continue;
        }
        QList<DbParam> params;
        const CategorySpec &spec = specOf(category);
        const QString sql =
            QStringLiteral("SELECT COUNT(*) FROM %1 WHERE %2")
                .arg(QString::fromLatin1(spec.from),
                     whereOf(spec, filter, dialect, m_names, &params));
        QList<DbRow> rows;
        if (!m_db->queryRows(sql, params, &rows, error)) {
            return false;
        }
        *total += rows.isEmpty() ? 0 : SqlDialect::longOf(rows.first().value(0));
    }
    return true;
}

bool EventQuery::page(const EventFilter &filter, int offset, int count, QList<EventRow> *out,
                      QString *error) const {
    const SqlDialect dialect(m_db->driver());
    QList<EventCategory> taking;
    for (int i = 0; i < kEventCategoryCount; ++i) {
        if (participates(static_cast<EventCategory>(i), filter)) {
            taking << static_cast<EventCategory>(i);
        }
    }
    out->clear();
    const bool single = taking.size() == 1;
    QList<EventRow> merged;
    for (int i = 0; i < taking.size(); ++i) {
        QList<DbParam> params;
        const QString sql = selectOf(specOf(taking.at(i)), filter, dialect, m_names, &params);
        QList<DbRow> rows;
        const QString paged =
            single ? dialect.paged(sql, offset, count) : dialect.paged(sql, 0, offset + count);
        if (!m_db->queryRows(paged, params, &rows, error)) {
            return false;
        }
        for (int r = 0; r < rows.size(); ++r) {
            merged << rowOf(taking.at(i), rows.at(r), m_names);
        }
    }
    if (single) {
        *out = merged;
        return true;
    }
    // 各类已按时间排好；稳定排序后时间相同的仍按类别次序。
    if (filter.ascending) {
        std::stable_sort(merged.begin(), merged.end(), earlier);
    } else {
        std::stable_sort(merged.begin(), merged.end(),
                         [](const EventRow &a, const EventRow &b) { return b.time < a.time; });
    }
    *out = merged.mid(offset, count);
    return true;
}

}  // namespace history
}  // namespace arp
