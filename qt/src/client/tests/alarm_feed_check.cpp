#include "alarm_feed.h"
#include "alarm_model.h"

#include "arp/realtime/live_data_source.h"
#include "arp/db/database.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QStringList>
#include <QTemporaryDir>
#include <QTextStream>

namespace {

QTextStream &errorStream()
{
    static QTextStream stream(stderr);
    stream.setCodec("UTF-8");
    return stream;
}

int failures = 0;

void expect(bool condition, const QString &what)
{
    if (!condition) {
        errorStream() << QStringLiteral("arp_client_alarm_check: 失败 ") << what << QStringLiteral("\n");
        errorStream().flush();
        ++failures;
    }
}

/* 用 arp_db_sqlite 建临时库：先建库脚本，再执行告警合成夹具。 */
bool buildDatabase(const QString &driver, const QString &schema, const QString &fixture,
                   const QString &dir, arp::db::Database *db, QString *error)
{
    const QString ini = dir + QStringLiteral("/alarm.ini");
    const QString dbPath = dir + QStringLiteral("/alarm.sqlite");
    QFile file(ini);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("无法写入临时配置");
        return false;
    }
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(driver, dbPath).toUtf8());
    file.close();
    int statements = 0;
    return db->loadFromIni(ini, error) && db->open(error)
        && db->execScript(schema, &statements, error)
        && db->execScript(fixture, &statements, error);
}

const arp::client::AlarmEvent *findEvent(const QList<arp::client::AlarmEvent> &events, qint64 id)
{
    for (int i = 0; i < events.size(); ++i) {
        if (events.at(i).id == id) {
            return &events.at(i);
        }
    }
    return nullptr;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() < 4) {
        expect(false, QStringLiteral("参数：驱动路径 建库脚本 告警夹具"));
        return 1;
    }
    QTemporaryDir dir;
    arp::db::Database db;
    QString error;
    expect(dir.isValid(), QStringLiteral("临时目录"));
    expect(buildDatabase(args.at(1), args.at(2), args.at(3), dir.path(), &db, &error),
           QStringLiteral("建库与告警夹具：") + error);

    /* 遥信 4 的告警信号类型为事故，归「事故」页签；遥信 27 没有类型，只进 COS。 */
    QHash<qint64, int> signalTypes;
    signalTypes.insert(4, arp::client::kSignalTypeAccident);
    arp::realtime::MemoryLiveDataSource ackSource;
    arp::realtime::LivePoint point;
    point.value = 0.0;
    point.timeTag = 1700000000000LL;
    ackSource.setDigital(27, point);
    arp::client::DbAlarmFeed feed(&db, signalTypes, &ackSource);

    const QList<arp::client::AlarmEvent> first = feed.poll();
    expect(first.size() == 10, QStringLiteral("第一次读到 10 条，实际 %1").arg(first.size()));
    const arp::client::AlarmEvent *cosAccident = findEvent(first, 11);
    const arp::client::AlarmEvent *cosPlain = findEvent(first, 21);
    expect(cosAccident != nullptr && cosAccident->category == arp::client::AlarmCategory::Accident,
           "COS 行的信号类型为事故时进「事故」页签");
    expect(cosPlain != nullptr && cosPlain->category == arp::client::AlarmCategory::Cos,
           "COS 行没有信号类型时只进 COS");
    expect(findEvent(first, 12) != nullptr
               && findEvent(first, 12)->category == arp::client::AlarmCategory::Soe, "SOE 进 SOE");
    expect(findEvent(first, 13) != nullptr
               && findEvent(first, 13)->category == arp::client::AlarmCategory::OverLimit, "越限进越限告警");
    expect(findEvent(first, 14) != nullptr
               && findEvent(first, 14)->category == arp::client::AlarmCategory::Operation, "操作记录进操作记录");
    expect(findEvent(first, 15) != nullptr
               && findEvent(first, 15)->category == arp::client::AlarmCategory::Protection, "保护事件进保护");
    expect(findEvent(first, 16) != nullptr
               && findEvent(first, 16)->category == arp::client::AlarmCategory::Vqc, "VQC 进 VQC");
    expect(findEvent(first, 17) != nullptr
               && findEvent(first, 17)->category == arp::client::AlarmCategory::SystemComm, "系统错误进系统通讯");
    expect(findEvent(first, 18) != nullptr
               && findEvent(first, 18)->category == arp::client::AlarmCategory::Wufang, "执行中的操作票进五防");
    expect(findEvent(first, 19) != nullptr
               && findEvent(first, 19)->category == arp::client::AlarmCategory::Wufang, "完成的操作票进五防");
    /* 历史票的执行结果（WFHISTORYTICKET.EXECUTERESULT，1 完成）写在运行方式（RUNMODE）后面。 */
    expect(findEvent(first, 19) != nullptr
               && findEvent(first, 19)->text == QStringLiteral("合成历史票1 合成运行方式 完成"),
           QStringLiteral("历史票正文带执行结果：%1")
               .arg(findEvent(first, 19) != nullptr ? findEvent(first, 19)->text : QString()));

    /* 增量：第二次没有新行；插入一条下午时间的 COS 后第三次只拿到它，且 24 小时制时间解析正确。 */
    expect(feed.poll().isEmpty(), "没有新行时第二次为空");
    expect(db.exec(QStringLiteral("INSERT INTO \"HTCOSLOG\" (\"LOCALID\", \"REMOTEID\", \"MSEC\", \"SITEID\", "
                                  "\"FLAGACK\", \"YXID\", \"YXNAME\", \"STARTTIME\") VALUES (3, 0, 0, 1, 0, 27, "
                                  "'5150 位置', '2026-11-10 15:30:45')"),
                   &error),
           QStringLiteral("插入新的 COS 行：") + error);
    const QList<arp::client::AlarmEvent> third = feed.poll();
    expect(third.size() == 1 && third.at(0).id == 31, "第三次只拿到新插入的那一行");
    expect(third.size() == 1 && third.at(0).time.isValid() && third.at(0).time.time().hour() == 15
               && third.at(0).time.time().minute() == 30,
           "24 小时制下午时间解析正确");

    /* 确认：COS 写确认队列（这里是内存数据源记录的确认）；非 COS 不写回。 */
    expect(feed.acknowledgeCos(31, QStringLiteral("值班员")), "COS 确认写入确认队列");
    expect(!feed.acknowledgeCos(31, QStringLiteral("值班员")), "同一条 COS 不会重复确认");
    expect(!feed.acknowledgeCos(12, QStringLiteral("值班员")), "SOE 不写确认队列");

    /* 被挤出缓存的 COS（这里用一个还没读过事件的新告警流代替）：按事件 id 的表标记认 COS，按 LOCALID
     * 回查 HTCOSLOG 还原遥信号再写确认队列；查不到、写不进队列返回 false；库里已确认的不再写队列。 */
    arp::client::DbAlarmFeed cold(&db, signalTypes, &ackSource);
    expect(cold.isCos(21) && cold.isCos(11) && !cold.isCos(12) && !cold.isCos(19) && !cold.isCos(0),
           "按事件 id 的表标记认 COS，不看缓存");
    expect(cold.acknowledgeCos(21, QStringLiteral("值班员")), "缓存里没有的 COS 回查 HTCOSLOG 后写确认队列");
    expect(!cold.acknowledgeCos(991, QStringLiteral("值班员")), "HTCOSLOG 里查不到的 COS 返回 false");
    expect(!cold.acknowledgeCos(11, QStringLiteral("值班员")),
           "回查到的遥信不在实时库里（写不进确认队列）返回 false");
    expect(db.exec(QStringLiteral("INSERT INTO \"HTCOSLOG\" (\"LOCALID\", \"REMOTEID\", \"MSEC\", \"SITEID\", "
                                  "\"FLAGACK\", \"YXID\", \"YXNAME\", \"STARTTIME\") VALUES (4, 0, 0, 1, 1, 99, "
                                  "'合成已确认', '2026-11-10 16:00:00')"),
                   &error),
           QStringLiteral("插入已确认的 COS 行：") + error);
    expect(cold.acknowledgeCos(41, QStringLiteral("值班员")),
           "库里已确认的 COS 不再写队列（遥信 99 不在实时库，也算确认过）");

    /* 历史票执行结果：2 中止，空值不写。 */
    expect(db.exec(QStringLiteral("INSERT INTO \"WFHISTORYTICKET\" (\"ID\", \"WFHISTORYTICKETNAME\", \"SITEID\", "
                                  "\"BAYID\", \"RUNMODE\", \"STARTTIME\", \"EXECUTERESULT\") VALUES (2, '合成历史票2', "
                                  "1, 1, '', '2026-11-10 16:00:01', 2), (3, '合成历史票3', 1, 1, '合成运行方式', "
                                  "'2026-11-10 16:00:02', NULL)"),
                   &error),
           QStringLiteral("插入历史票：") + error);
    const QList<arp::client::AlarmEvent> tickets = feed.poll();
    expect(findEvent(tickets, 29) != nullptr
               && findEvent(tickets, 29)->text == QStringLiteral("合成历史票2 中止"),
           "历史票执行结果 2 写「中止」，运行方式空时不留空格");
    expect(findEvent(tickets, 39) != nullptr
               && findEvent(tickets, 39)->text == QStringLiteral("合成历史票3 合成运行方式"),
           "历史票执行结果为空时不写");

    /* 增量轮询每轮每表最多 2000 行：一次来 2100 条 SOE，第一轮拿 2000 条，下一轮接着拿剩下的 100 条。 */
    expect(db.exec(QStringLiteral("WITH RECURSIVE n(i) AS (SELECT 2 UNION ALL SELECT i + 1 FROM n WHERE i < 2101) "
                                  "INSERT INTO \"HTSOELOG\" (\"LOCALID\", \"REMOTEID\", \"YXID\", \"YXNAME\", "
                                  "\"EVENTNAME\", \"STARTTIME\", \"STARTMS\", \"FLAGACK\", \"SITEID\") "
                                  "SELECT i, 0, 4, '844 位置', '风暴', '2026-11-10 17:00:00', 0, 0, 1 FROM n"),
                   &error),
           QStringLiteral("插入 2100 条 SOE：") + error);
    const QList<arp::client::AlarmEvent> storm = feed.poll();
    const QList<arp::client::AlarmEvent> rest = feed.poll();
    expect(storm.size() == 2000 && rest.size() == 100 && findEvent(rest, 21012) != nullptr,
           QStringLiteral("事件风暴分轮拉取：第一轮 %1 条，第二轮 %2 条").arg(storm.size()).arg(rest.size()));

    /* 告警模型：事件 id 原样保留，用它能找回同一行；批量插入只触发一次重置且按上限优先淘汰旧已确认行。 */
    arp::client::AlarmModel model;
    model.addEvent(third.at(0));
    expect(model.rowOfId(31) >= 0 && model.idAtRow(model.rowOfId(31)) == 31,
           "告警模型按事件 id 找回同一行");
    model.clear();
    model.setMaxEvents(3);
    int resetCount = 0;
    QObject::connect(&model, &QAbstractItemModel::modelReset,
                     [&resetCount]() { ++resetCount; });
    QList<arp::client::AlarmEvent> batch;
    for (int i = 1; i <= 4; ++i) {
        arp::client::AlarmEvent ev;
        ev.id = 100 + i;
        ev.time = QDateTime(QDate(2026, 11, 10), QTime(12, 0, i));
        ev.text = QStringLiteral("批量 %1").arg(i);
        ev.category = arp::client::AlarmCategory::Cos;
        ev.acked = (i == 1 || i == 3);
        batch.append(ev);
    }
    model.addEvents(batch);
    expect(resetCount == 1, QStringLiteral("批量插入只重置一次模型，实际 %1").arg(resetCount));
    expect(model.rowCount() == 3, QStringLiteral("告警模型上限裁剪到 3 条，实际 %1").arg(model.rowCount()));
    expect(model.rowOfId(101) < 0 && model.rowOfId(102) >= 0 && model.rowOfId(103) >= 0
               && model.rowOfId(104) >= 0,
           "超出上限时优先淘汰最旧的已确认事件，保留未确认事件");

    /* UI-15：首次轮询遇到库中已确认（FLAGACK=1）的历史 COS 记录，必须映射 acked=true，不复活告警。 */
    {
        expect(db.exec(QStringLiteral("INSERT INTO \"HTCOSLOG\" (\"LOCALID\", \"REMOTEID\", "
                                      "\"YXID\", \"YXNAME\", \"OLDVALUE\", \"NEWVALUE\", "
                                      "\"STARTTIME\", \"MSEC\", \"FLAGACK\", \"SITEID\") "
                                      "VALUES (9901, 0, 4, '844 位置', 0, 1, "
                                      "'2026-11-10 18:00:00', 0, 1, 1)"),
                       &error),
               QStringLiteral("插入已确认 COS：") + error);
        arp::client::DbAlarmFeed restartedFeed(&db, signalTypes, &ackSource);
        const QList<arp::client::AlarmEvent> initEvents = restartedFeed.poll();
        const arp::client::AlarmEvent *ackedCos = findEvent(initEvents, 99011);
        expect(ackedCos != nullptr && ackedCos->acked,
               "UI-15 重启首次轮询保留 HTCOSLOG.FLAGACK=1 已确认状态");
    }

    db.close();
    if (failures != 0) {
        return 1;
    }
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("arp_client_alarm_check: 通过\n");
    out.flush();
    return 0;
}
