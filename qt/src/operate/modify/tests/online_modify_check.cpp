/*
 * arp_operate_modify_check：在线修改统一提交入口的自检。
 *
 * 用法：arp_operate_modify_check <arp_db_sqlite 驱动> <sqlite 01_schema.sql> <oracle_structure.sql>
 *       arp_operate_modify_check --help | --version
 *
 * 在临时目录建 SQLite 库，经入口提交三个版本（带数据改动、只记版本、一次多条改动），核对五张表
 * 各列的填法；数据改动失败时数据和记录一起回滚；请求不对时什么也不写。最后把库里的日志按主备节点的
 * 读法读出来，交给 ModifyServer::applySync 从版本 0 起装，核对节点装得进。表号表对照结构文件核对。
 * 返回 0 表示通过。
 */

#include "arp/db/database.h"
#include "arp/db/transaction.h"
#include "arp/dbmodify/modify_server.h"
#include "arp/operate/config_watch.h"
#include "arp/operate/online_modify.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QTemporaryDir>
#include <QTextStream>

#include <cstdio>

namespace {

using arp::DbParam;
using arp::DbRow;
using arp::DbValue;

const char kProgramName[] = "arp_operate_modify_check";
const char kVersionText[] = "arp_operate_modify_check 1.0";

QStringList failures;

void expect(bool condition, const QString &what)
{
    if (!condition) {
        failures.append(what);
    }
}

qint64 integerOf(const DbValue &cell)
{
    bool ok = false;
    const qint64 value = cell.text().toLongLong(&ok);
    return ok ? value : static_cast<qint64>(cell.text().toDouble());
}

QList<DbRow> rowsOf(arp::db::Database &db, const QString &sql)
{
    QList<DbRow> rows;
    QString error;
    if (!db.queryRows(sql, QList<DbParam>(), &rows, &error)) {
        failures.append(QStringLiteral("查询失败：%1：%2").arg(sql, error));
    }
    return rows;
}

qint64 countOf(arp::db::Database &db, const QString &sql)
{
    const QList<DbRow> rows = rowsOf(db, sql);
    return rows.isEmpty() ? -1 : integerOf(rows.first().first());
}

bool exec(arp::db::Database &db, const QString &sql, QString *error)
{
    return db.exec(sql, error);
}

// 从 SQL 结构文件中按顺序提取全部 CREATE TABLE 表名（含中文模板表）。
QVector<QString> extractCreateTableNames(const QString &sqlPath, bool excludeDataPump)
{
    QVector<QString> names;
    QFile file(sqlPath);
    if (!file.open(QIODevice::ReadOnly)) {
        failures.append(QStringLiteral("读不到结构文件：%1").arg(sqlPath));
        return names;
    }
    const QString text = QString::fromUtf8(file.readAll());
    QRegularExpressionMatchIterator it =
        QRegularExpression(QStringLiteral("^CREATE TABLE \"([^\"]+)\""),
                           QRegularExpression::MultilineOption)
            .globalMatch(text);
    while (it.hasNext()) {
        const QString name = it.next().captured(1);
        if (excludeDataPump && name == QStringLiteral("ISA300BAK")) {
            continue;
        }
        names.append(name);
    }
    return names;
}

// 表号表与建库脚本、导出结构文件的 142 张业务表建表顺序一致，且无重号冲突。
void checkTableTypes(const QString &sqliteSchemaPath, const QString &structurePath)
{
    const QVector<QString> schemaNames = extractCreateTableNames(sqliteSchemaPath, false);
    const QVector<QString> oracleNames = extractCreateTableNames(structurePath, true);
    const QVector<QString> known = arp::operate::knownTableNames();
    expect(known.size() == 142 && known == schemaNames,
           QStringLiteral("表号表与 sqlite/01_schema.sql 的建表顺序不一致（%1 / %2 张）")
               .arg(known.size())
               .arg(schemaNames.size()));
    expect(!oracleNames.isEmpty() && known == oracleNames,
           QStringLiteral("表号表与 oracle_structure.sql（除 ISA300BAK）的建表顺序不一致（%1 / %2 张）")
               .arg(known.size())
               .arg(oracleNames.size()));
    expect(arp::operate::tableTypeOf(QStringLiteral("AGVCADJUSTOBJ")) == 1
               && arp::operate::tableTypeOf(QStringLiteral("ISA300BAK")) == 0
               && arp::operate::tableTypeOf(QStringLiteral("NOSUCHTABLE")) == 0,
           QStringLiteral("表号从 1 起，已剔除的 ISA300BAK 与未知表应返回 0"));

    QSet<QString> seenNames;
    QSet<qint64> seenTypes;
    for (int i = 0; i < known.size(); ++i) {
        const qint64 type = arp::operate::tableTypeOf(known.at(i));
        expect(type == i + 1 && !seenNames.contains(known.at(i)) && !seenTypes.contains(type),
               QStringLiteral("表号映射存在重号或序号错位：%1 -> %2").arg(known.at(i)).arg(type));
        seenNames.insert(known.at(i));
        seenTypes.insert(type);
    }
    const QStringList chineseTemplates = QStringList()
        << QStringLiteral("后台AGVC_1") << QStringLiteral("升压站数据")
        << QStringLiteral("通讯机虚装置模板") << QStringLiteral("虚装置模版")
        << QStringLiteral("远景风机scada数据");
    for (int i = 0; i < chineseTemplates.size(); ++i) {
        expect(arp::operate::tableTypeOf(chineseTemplates.at(i)) > 0,
               QStringLiteral("中文模板表未纳入表号映射：%1").arg(chineseTemplates.at(i)));
    }
}

arp::operate::OnlineModifyRequest request(const QString &summary)
{
    arp::operate::OnlineModifyRequest out;
    out.summary = summary;
    out.modifyUser = QStringLiteral("测试维护");
    out.saveUser = QStringLiteral("测试维护");
    out.source = arp::operate::OnlineModifySourceDbConfig;
    return out;
}

// 三个版本：新增一个厂站（数据与记录同一事务）；改厂站、新增间隔（两条改动）；改画面（只记版本）。
void checkCommits(arp::db::Database &db)
{
    arp::operate::OnlineModifyLog log(&db);
    qint64 version = 0;
    QString error;
    arp::operate::OnlineModifyRequest first = request(QStringLiteral("新增厂站"));
    first.changes.append(arp::operate::OnlineModifyChange::insert(QStringLiteral("CFGSITE"), 1));
    expect(log.commit(first,
                      [&db](QString *why) {
                          return exec(db, QStringLiteral("INSERT INTO CFGSITE (SITEID, SITENAME, "
                                                         "SITETYPE) VALUES (1, '测试站', 1)"),
                                      why);
                      },
                      &version, &error)
               && version == 1,
           QStringLiteral("第一次提交：") + error);

    arp::operate::OnlineModifyRequest second = request(QStringLiteral("改厂站、加间隔"));
    second.changes.append(arp::operate::OnlineModifyChange::update(QStringLiteral("CFGSITE"), 1));
    second.changes.append(arp::operate::OnlineModifyChange::insert(QStringLiteral("CFGBAY"), 5));
    expect(log.commit(second,
                      [&db](QString *why) {
                          return exec(db, QStringLiteral("UPDATE CFGSITE SET SITENAME = '改名站' "
                                                         "WHERE SITEID = 1"),
                                      why)
                                 && exec(db, QStringLiteral("INSERT INTO CFGBAY (BAYID, BAYNAME, "
                                                            "SITEID, ABNORMALFLASHFLAG) VALUES "
                                                            "(5, '测试间隔', 1, 0)"),
                                         why);
                      },
                      &version, &error)
               && version == 2,
           QStringLiteral("第二次提交：") + error);

    arp::operate::OnlineModifyRequest third = request(QString());
    third.source = arp::operate::OnlineModifySourcePicture;
    third.changes.append(arp::operate::OnlineModifyChange::update(QStringLiteral("PICFILEINFO"), 9));
    expect(log.commit(third, &version, &error) && version == 3,
           QStringLiteral("只记版本的提交：") + error);

    // 数据改动失败：新增的厂站和这一版的记录一起回滚。
    arp::operate::OnlineModifyRequest broken = request(QStringLiteral("会失败"));
    broken.changes.append(arp::operate::OnlineModifyChange::insert(QStringLiteral("CFGSITE"), 2));
    expect(!log.commit(broken,
                       [&db](QString *why) {
                           return exec(db, QStringLiteral("INSERT INTO CFGSITE (SITEID, SITENAME, "
                                                          "SITETYPE) VALUES (2, '回滚站', 1)"),
                                       why)
                                  && exec(db, QStringLiteral("INSERT INTO NOSUCHTABLE VALUES (1)"),
                                          why);
                       },
                       &version, &error),
           QStringLiteral("数据改动失败时提交应失败"));
    expect(countOf(db, QStringLiteral("SELECT COUNT(*) FROM CFGSITE WHERE SITEID = 2")) == 0
               && countOf(db, QStringLiteral("SELECT COUNT(*) FROM RTMODIFYONLINE")) == 4,
           QStringLiteral("失败的提交没有整体回滚"));

    // 调用方自己开的事务：入口不另开，调用方回滚时记录一起没了。
    {
        arp::db::Transaction outer(&db);
        arp::operate::OnlineModifyRequest inner = request(QStringLiteral("调用方的事务"));
        inner.changes.append(arp::operate::OnlineModifyChange::update(QStringLiteral("CFGSITE"), 1));
        expect(outer.begin(&error) && log.commit(inner, &version, &error) && version == 4
                   && db.inTransaction(),
               QStringLiteral("调用方的事务里提交：") + error);
        expect(outer.rollback(&error)
                   && countOf(db, QStringLiteral("SELECT COUNT(*) FROM CFGMODIFYINDEXLOG")) == 3,
               QStringLiteral("调用方回滚后记录没有一起回滚"));
    }

    // 请求不对：什么也不写。
    arp::operate::OnlineModifyRequest noUser = request(QStringLiteral("没有修改人"));
    noUser.modifyUser.clear();
    noUser.changes.append(arp::operate::OnlineModifyChange::update(QStringLiteral("CFGSITE"), 1));
    arp::operate::OnlineModifyRequest unknown = request(QStringLiteral("不认识的表"));
    unknown.changes.append(arp::operate::OnlineModifyChange::update(QStringLiteral("NOSUCH"), 1));
    expect(!log.commit(noUser, &version, &error) && !log.commit(unknown, &version, &error)
               && !log.commit(request(QStringLiteral("没有改动")), &version, &error)
               && countOf(db, QStringLiteral("SELECT COUNT(*) FROM CFGMODIFYINDEXLOG")) == 3,
           QStringLiteral("不对的请求也写了记录"));
}

// 运行中的进程怎样知道配置改了：库里的版本、两个版本之间改过的表、ConfigWatch 的判断。
// checkCommits 之后库里有版本 1（CFGSITE）、2（CFGSITE、CFGBAY）、3（PICFILEINFO）。
void checkConfigWatch(arp::db::Database &db)
{
    qint64 version = -1;
    QString error;
    expect(arp::operate::readConfigVersion(&db, &version, &error) && version == 3,
           QStringLiteral("库里的配置版本应为 3：") + QString::number(version) + error);
    QSet<QString> tables;
    expect(arp::operate::readChangedTables(&db, 0, 3, &tables, &error)
               && tables == (QSet<QString>() << QStringLiteral("CFGSITE") << QStringLiteral("CFGBAY")
                                             << QStringLiteral("PICFILEINFO")),
           QStringLiteral("版本 0 到 3 改过的表：") + QStringList(tables.values()).join(QLatin1Char(',')));
    expect(arp::operate::readChangedTables(&db, 2, 3, &tables, &error)
               && tables == (QSet<QString>() << QStringLiteral("PICFILEINFO")),
           QStringLiteral("版本 2 到 3 只改了画面"));

    QString why;
    arp::operate::ConfigWatch uses(QStringList() << QStringLiteral("CFGBAY")
                                                 << QStringLiteral("RTANALOG"));
    uses.markLoaded(1, 1);
    expect(!uses.changed(1) && uses.changed(2), QStringLiteral("段头计数变了才算变"));
    expect(uses.needsReload(2, 3, &db, &why, &error) && why.contains(QStringLiteral("CFGBAY")),
           QStringLiteral("用到的表改了要重装：") + why + error);

    arp::operate::ConfigWatch unrelated(QStringList() << QStringLiteral("RTANALOG"));
    unrelated.markLoaded(1, 1);
    expect(!unrelated.needsReload(2, 3, &db, &why, &error) && unrelated.loadedVersion() == 3
               && !unrelated.changed(2),
           QStringLiteral("改的表与本进程无关：不重装，记为已看过"));
    expect(!unrelated.needsReload(3, 3, &db, &why, &error),
           QStringLiteral("版本没变（宿主补发）不重装"));

    arp::operate::ConfigWatch restored(QStringList() << QStringLiteral("RTANALOG"));
    restored.markLoaded(1, 3);
    expect(restored.needsReload(2, 2, &db, &why, &error) && why.contains(QStringLiteral("退回")),
           QStringLiteral("版本后退要全部重装：") + why);
    arp::operate::ConfigWatch unknown(QStringList() << QStringLiteral("RTANALOG"));
    unknown.markLoaded(0, -1);
    expect(unknown.needsReload(1, 3, &db, &why, &error) && unknown.lastChangedTables().isEmpty(),
           QStringLiteral("装载时不知道版本要全部重装"));
    // 版本 0 是「库里还没有改库记录」，是知道的版本：只按 1 到 3 之间改过的表判断。
    arp::operate::ConfigWatch empty(QStringList() << QStringLiteral("RTANALOG"));
    empty.markLoaded(1, 0);
    expect(!empty.needsReload(2, 3, &db, &why, &error),
           QStringLiteral("从版本 0 起改的表与本进程无关，不该重装"));
    arp::operate::ConfigWatch site(QStringList() << QStringLiteral("CFGSITE"));
    site.markLoaded(1, 0);
    expect(site.needsReload(2, 3, &db, &why, &error)
               && site.lastChangedTables() == QStringList() << QStringLiteral("CFGSITE")
               && site.canIncrementalReload() && site.lastChangedRecords().size() == 2
               && site.lastChangedRecords().at(0).recordId == 1
               && site.lastChangedRecords().at(0).modifyType == arp::operate::OnlineModifyInsert
               && site.lastChangedRecords().at(1).modifyType == arp::operate::OnlineModifyUpdate,
           QStringLiteral("从版本 0 起改了用到的表应给出记录级增量明细"));

    // 溢出截断：maxRecords 设为 1 时 readChangedRecords 应置 overflowed=true 且只返回 1 条。
    QVector<arp::operate::ConfigChangeRecord> partial;
    bool overflowed = false;
    expect(arp::operate::readChangedRecords(&db, 0, 3, 1, &partial, &overflowed, &error)
               && overflowed && partial.size() == 1,
           QStringLiteral("readChangedRecords 超过上限应标记 overflowed 并截断"));

    // 含 RECORDID=0 的整表级记录：canIncrementalReload 必须回退为 false，lastChangedTables 仍准确。
    expect(db.exec(QStringLiteral("INSERT INTO \"CFGMODIFYINDEXLOG\" (\"ID\", \"INDEXID\", "
                                  "\"MODIFYTIME\", \"SAVEHISTORY\", \"MODIFYUSER\", \"SAVEUSER\", "
                                  "\"INDEXTYPE\") VALUES (99, 99, '2026-12-01 10:00:00', 1, "
                                  "'测试维护', '测试维护', 2)"),
                   &error)
               && db.exec(QStringLiteral("INSERT INTO \"RTMODIFYONLINE\" (\"ID\", \"TABLETYPE\", "
                                         "\"TABLENAME\", \"RECORDID\", \"MODIFYTIME\", "
                                         "\"UPDATEDBVERSION\", \"MODIFYTYPE\", \"DBTYPE\") VALUES "
                                         "(99, 1, 'CFGSITE', 0, '2026-12-01 10:00:00', 99, 2, 0)"),
                          &error),
           QStringLiteral("写入无主键记录失败：") + error);
    arp::operate::ConfigWatch wholeTable(QStringList() << QStringLiteral("CFGSITE"));
    wholeTable.markLoaded(1, 3);
    expect(wholeTable.needsReload(2, 99, &db, &why, &error)
               && wholeTable.lastChangedTables() == QStringList() << QStringLiteral("CFGSITE")
               && !wholeTable.canIncrementalReload() && wholeTable.lastChangedRecords().isEmpty(),
           QStringLiteral("RECORDID=0 时应回退全量重装"));
    expect(db.exec(QStringLiteral("DELETE FROM \"RTMODIFYONLINE\" WHERE \"ID\" = 99"), &error)
               && db.exec(QStringLiteral("DELETE FROM \"CFGMODIFYINDEXLOG\" WHERE \"ID\" = 99"),
                          &error),
           QStringLiteral("清理测试记录失败：") + error);
}

// 五张表各列的填法。
void checkColumns(arp::db::Database &db)
{
    const QList<DbRow> index = rowsOf(db, QStringLiteral("SELECT ID, INDEXID, MODIFYCONTENT, "
                                                         "SAVEHISTORY, MODIFYUSER, SAVEUSER, "
                                                         "INDEXTYPE, MODIFYTIME FROM "
                                                         "CFGMODIFYINDEXLOG ORDER BY ID"));
    expect(index.size() == 3 && integerOf(index.at(1).at(1)) == 2
               && index.at(1).at(2).text() == QStringLiteral("改厂站、加间隔")
               && integerOf(index.at(1).at(3)) == 1
               && index.at(1).at(4).text() == QStringLiteral("测试维护")
               && integerOf(index.at(1).at(6)) == 1 && index.at(2).at(2).isNull()
               && integerOf(index.at(2).at(6)) == 2 && !index.at(0).at(7).isNull(),
           QStringLiteral("CFGMODIFYINDEXLOG 填法不对"));
    const QList<DbRow> logs = rowsOf(db, QStringLiteral("SELECT INDEXID, TABLETYPE, RECORDID, "
                                                        "CONTENTBEFORE, CONTENTAFTER, RES FROM "
                                                        "CFGMODIFYLOG ORDER BY ID"));
    expect(logs.size() == 4 && integerOf(logs.at(2).at(0)) == 2
               && integerOf(logs.at(2).at(1)) == arp::operate::tableTypeOf(QStringLiteral("CFGBAY"))
               && integerOf(logs.at(2).at(2)) == 5 && logs.at(2).at(3).isNull()
               && logs.at(2).at(4).isNull() && logs.at(2).at(5).isNull(),
           QStringLiteral("CFGMODIFYLOG 填法不对"));
    const QList<DbRow> online = rowsOf(db, QStringLiteral("SELECT ID, TABLENAME, UPDATEDBVERSION, "
                                                          "MODIFYTYPE, DBTYPE, TABLETYPE FROM "
                                                          "RTMODIFYONLINE ORDER BY ID"));
    expect(online.size() == 4 && online.at(1).at(1).text() == QStringLiteral("CFGSITE")
               && integerOf(online.at(1).at(2)) == 2 && integerOf(online.at(1).at(3)) == 2
               && integerOf(online.at(2).at(3)) == 1 && integerOf(online.at(3).at(4)) == 0
               && integerOf(online.at(3).at(5))
                      == arp::operate::tableTypeOf(QStringLiteral("PICFILEINFO")),
           QStringLiteral("RTMODIFYONLINE 填法不对"));
    expect(countOf(db, QStringLiteral("SELECT COUNT(*) FROM TABLEMODIFYTIME")) == 3
               && countOf(db, QStringLiteral("SELECT COUNT(*) FROM TABLEMODIFYTIME WHERE TABLEID = %1 "
                                             "AND TABLENAME = 'CFGSITE'")
                                  .arg(arp::operate::tableTypeOf(QStringLiteral("CFGSITE"))))
                      == 1,
           QStringLiteral("TABLEMODIFYTIME 不是每张表一行"));
    const QList<DbRow> version =
        rowsOf(db, QStringLiteral("SELECT ID, MODIFYFLAG, MODIFYRESULT, DBVERSION FROM DBMODIFYVERSION"));
    expect(version.size() == 1 && integerOf(version.at(0).at(0)) == 1
               && integerOf(version.at(0).at(1)) == 1 && integerOf(version.at(0).at(2)) == 1
               && !version.at(0).at(3).isNull(),
           QStringLiteral("DBMODIFYVERSION 不是一行已发布、成功"));
}

arp::dbmodify::Nullable<QString> nullableText(const DbValue &cell)
{
    return cell.isNull() || cell.text().isEmpty()
               ? arp::dbmodify::Nullable<QString>::null()
               : arp::dbmodify::Nullable<QString>::from(cell.text());
}

arp::dbmodify::Nullable<QDateTime> nullableDate(const DbValue &cell)
{
    const QDateTime when = QDateTime::fromString(cell.text(), QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    return when.isValid() ? arp::dbmodify::Nullable<QDateTime>::from(when)
                          : arp::dbmodify::Nullable<QDateTime>::null();
}

// 按主备节点装库的读法（standby 的 ModifyLogStore::readLog）读出日志快照。
arp::dbmodify::VersionSyncSnapshot readModifySnapshot(arp::db::Database &db)
{
    arp::dbmodify::VersionSyncSnapshot snapshot;
    const QList<DbRow> index = rowsOf(db, QStringLiteral("SELECT ID, INDEXID, MODIFYTIME, MODIFYCONTENT, "
                                                         "SAVEHISTORY, MODIFYUSER, SAVEUSER, INDEXTYPE "
                                                         "FROM CFGMODIFYINDEXLOG ORDER BY INDEXID, ID"));
    for (int i = 0; i < index.size(); ++i) {
        arp::dbmodify::CfgModifyIndexLogRow row;
        row.id = integerOf(index.at(i).at(0));
        row.indexId = integerOf(index.at(i).at(1));
        row.modifyTime = nullableDate(index.at(i).at(2)).value;
        row.modifyContent = nullableText(index.at(i).at(3));
        row.saveHistory = integerOf(index.at(i).at(4));
        row.modifyUser = index.at(i).at(5).text();
        row.saveUser = index.at(i).at(6).text();
        row.indexType = integerOf(index.at(i).at(7));
        snapshot.indexLogs.append(row);
    }
    const QList<DbRow> logs = rowsOf(db, QStringLiteral("SELECT ID, INDEXID, TABLETYPE, RECORDID, "
                                                        "CONTENTBEFORE, CONTENTAFTER, RES FROM "
                                                        "CFGMODIFYLOG ORDER BY INDEXID, ID"));
    for (int i = 0; i < logs.size(); ++i) {
        arp::dbmodify::CfgModifyLogRow row;
        row.id = integerOf(logs.at(i).at(0));
        row.indexId = integerOf(logs.at(i).at(1));
        row.tableType = integerOf(logs.at(i).at(2));
        row.recordId = integerOf(logs.at(i).at(3));
        row.contentBefore = nullableText(logs.at(i).at(4));
        row.contentAfter = nullableText(logs.at(i).at(5));
        row.res = nullableText(logs.at(i).at(6));
        snapshot.modifyLogs.append(row);
    }
    const QList<DbRow> online = rowsOf(db, QStringLiteral("SELECT ID, TABLETYPE, TABLENAME, RECORDID, "
                                                          "MODIFYTIME, UPDATEDBVERSION, MODIFYTYPE, "
                                                          "DBTYPE FROM RTMODIFYONLINE ORDER BY "
                                                          "UPDATEDBVERSION, ID"));
    for (int i = 0; i < online.size(); ++i) {
        arp::dbmodify::RtModifyOnlineRow row;
        row.id = integerOf(online.at(i).at(0));
        row.tableType = integerOf(online.at(i).at(1));
        row.tableName = nullableText(online.at(i).at(2));
        row.recordId = integerOf(online.at(i).at(3));
        row.modifyTime = nullableDate(online.at(i).at(4));
        row.updateDbVersion = integerOf(online.at(i).at(5));
        row.modifyType = integerOf(online.at(i).at(6));
        row.dbType = integerOf(online.at(i).at(7));
        snapshot.currentVersion = qMax(snapshot.currentVersion, row.updateDbVersion);
        snapshot.onlineRows.append(row);
    }
    const QList<DbRow> tables =
        rowsOf(db, QStringLiteral("SELECT TABLEID, TABLENAME, MODIFYTIME FROM TABLEMODIFYTIME ORDER BY TABLEID"));
    for (int i = 0; i < tables.size(); ++i) {
        arp::dbmodify::TableModifyTimeRow row;
        row.tableId = integerOf(tables.at(i).at(0));
        row.tableName = nullableText(tables.at(i).at(1));
        row.modifyTime = nullableDate(tables.at(i).at(2));
        snapshot.tableModifyTimes.append(row);
    }
    const QList<DbRow> versions =
        rowsOf(db, QStringLiteral("SELECT ID, MODIFYFLAG, DBVERSION, MODIFYRESULT FROM DBMODIFYVERSION ORDER BY ID"));
    if (!versions.isEmpty()) {
        arp::dbmodify::DbModifyVersionRow row;
        row.id = integerOf(versions.first().at(0));
        row.modifyFlag = arp::dbmodify::Nullable<qint64>::from(integerOf(versions.first().at(1)));
        row.dbVersion = nullableDate(versions.first().at(2));
        row.modifyResult = arp::dbmodify::Nullable<qint64>::from(integerOf(versions.first().at(3)));
        snapshot.dbModifyVersion = arp::dbmodify::Nullable<arp::dbmodify::DbModifyVersionRow>::from(row);
    }
    return snapshot;
}

// 按主备节点装库的读法（standby 的 ModifyLogStore::readLog）读出日志，从版本 0 起装进内存日志。
void checkNodeLoads(arp::db::Database &db)
{
    const arp::dbmodify::VersionSyncSnapshot snapshot = readModifySnapshot(db);
    arp::dbmodify::ModifyServer server;
    const arp::dbmodify::ApplyResult result = server.applySync(snapshot);
    expect(result.ok && result.version == 3 && server.currentVersion() == 3,
           QStringLiteral("主备节点装不进入口写的日志：") + result.message);
    // 装进去以后节点接着提交，版本号接在库里的后面。
    arp::dbmodify::OnlineModifyBatch batch;
    batch.modifyUser = QStringLiteral("节点");
    batch.saveUser = QStringLiteral("节点");
    arp::dbmodify::OnlineModifyItem item;
    item.tableType = arp::operate::tableTypeOf(QStringLiteral("CFGSITE"));
    item.tableId = item.tableType;
    item.recordId = 1;
    batch.items.append(item);
    expect(server.commit(batch).version == 4, QStringLiteral("装入后节点的下一个版本不是 4"));
}

// 5 张中文模板表的在线修改提交、ConfigWatch 感知与 ModifyServer::applySync 同步回归。
void checkChineseTemplateTables(arp::db::Database &db)
{
    const QStringList chineseTemplates = QStringList()
        << QStringLiteral("后台AGVC_1") << QStringLiteral("升压站数据")
        << QStringLiteral("通讯机虚装置模板") << QStringLiteral("虚装置模版")
        << QStringLiteral("远景风机scada数据");
    arp::operate::OnlineModifyRequest tplReq = request(QStringLiteral("更新装置中文模板表"));
    for (int i = 0; i < chineseTemplates.size(); ++i) {
        tplReq.changes.append(
            arp::operate::OnlineModifyChange::update(chineseTemplates.at(i), i + 1));
    }
    arp::operate::OnlineModifyLog log(&db);
    qint64 version = 0;
    QString error;
    expect(log.commit(tplReq, &version, &error) && version == 4,
           QStringLiteral("5 张中文模板表在线修改提交失败：") + error);

    QString why;
    arp::operate::ConfigWatch tplWatch(chineseTemplates);
    tplWatch.markLoaded(1, 3);
    expect(tplWatch.needsReload(2, 4, &db, &why, &error)
               && tplWatch.lastChangedTables().size() == 5
               && tplWatch.canIncrementalReload()
               && tplWatch.lastChangedRecords().size() == 5,
           QStringLiteral("ConfigWatch 未识别 5 张中文模板表改动：") + why + error);

    arp::dbmodify::ModifyServer tplServer;
    const arp::dbmodify::ApplyResult synced = tplServer.applySync(readModifySnapshot(db));
    expect(synced.ok && synced.version == 4 && tplServer.currentVersion() == 4,
           QStringLiteral("主备节点装不进含中文模板表的版本记录：") + synced.message);

    // 5 张中文模板表之后：回归 UTF-8 字节截断/校验（CFG-02）与 RTMODIFYONLINE 表名回退/缺失保守重装（CFG-03）。
    {
        arp::operate::OnlineModifyRequest utf8Req = request(QString(30, QChar(0x6D4B))); // 90 字节 > 80
        utf8Req.changes.append(arp::operate::OnlineModifyChange::update(QStringLiteral("CFGSITE"), 1));
        expect(log.commit(utf8Req, &version, &error) && version == 5,
               QStringLiteral("超 80 UTF-8 字节的中文摘要应按码点边界截断提交：") + error);
        const QList<DbRow> sumRow = rowsOf(
            db, QStringLiteral("SELECT MODIFYCONTENT FROM CFGMODIFYINDEXLOG WHERE INDEXID = 5"));
        expect(!sumRow.isEmpty() && sumRow.first().first().text().toUtf8().size() <= 80
                   && !sumRow.first().first().text().contains(QChar::ReplacementCharacter),
               QStringLiteral("截断后的中文摘要超过 80 字节或破坏了 UTF-8 码点"));

        arp::operate::OnlineModifyRequest overUser = request(QStringLiteral("用户名字节超长"));
        overUser.modifyUser = QString(30, QChar(0x7EF4)); // 30 字但 90 UTF-8 字节 > VARCHAR2(80 BYTE)
        overUser.changes.append(arp::operate::OnlineModifyChange::update(QStringLiteral("CFGSITE"), 1));
        expect(!log.commit(overUser, &version, &error),
               QStringLiteral("超过 80 UTF-8 字节的修改人应被拒绝以避免 Oracle ORA-12899"));

        // CFG-03：TABLENAME 为 NULL 时按 TABLETYPE 反查；RTMODIFYONLINE 缺明细行时保守全量重装。
        expect(db.exec(QStringLiteral("INSERT INTO \"CFGMODIFYINDEXLOG\" (\"ID\", \"INDEXID\", "
                                      "\"MODIFYTIME\", \"SAVEHISTORY\", \"MODIFYUSER\", \"SAVEUSER\", "
                                      "\"INDEXTYPE\") VALUES (101, 6, '2026-12-01 10:05:00', 1, "
                                      "'测试维护', '测试维护', 1)"),
                       &error)
                   && db.exec(QStringLiteral("INSERT INTO \"RTMODIFYONLINE\" (\"ID\", \"TABLETYPE\", "
                                             "\"TABLENAME\", \"RECORDID\", \"MODIFYTIME\", "
                                             "\"UPDATEDBVERSION\", \"MODIFYTYPE\", \"DBTYPE\") VALUES "
                                             "(101, 1, NULL, 7, '2026-12-01 10:05:00', 6, 2, 0)"),
                              &error),
               QStringLiteral("写入 TABLENAME=NULL 测试记录失败：") + error);
        arp::operate::ConfigWatch nullNameWatch(QStringList() << QStringLiteral("AGVCADJUSTOBJ"));
        nullNameWatch.markLoaded(1, 5);
        expect(nullNameWatch.needsReload(2, 6, &db, &why, &error)
                   && nullNameWatch.lastChangedTables() == (QStringList() << QStringLiteral("AGVCADJUSTOBJ"))
                   && nullNameWatch.canIncrementalReload(),
               QStringLiteral("TABLENAME 为 NULL 时应由 TABLETYPE 反查表名：") + why + error);

        expect(db.exec(QStringLiteral("INSERT INTO \"CFGMODIFYINDEXLOG\" (\"ID\", \"INDEXID\", "
                                      "\"MODIFYTIME\", \"SAVEHISTORY\", \"MODIFYUSER\", \"SAVEUSER\", "
                                      "\"INDEXTYPE\") VALUES (102, 7, '2026-12-01 10:06:00', 1, "
                                      "'测试维护', '测试维护', 1)"),
                       &error),
               QStringLiteral("写入无 RTMODIFYONLINE 明细版本失败：") + error);
        arp::operate::ConfigWatch missingRowsWatch(QStringList() << QStringLiteral("RTANALOG"));
        missingRowsWatch.markLoaded(2, 6);
        expect(missingRowsWatch.needsReload(3, 7, &db, &why, &error)
                   && !missingRowsWatch.canIncrementalReload()
                   && missingRowsWatch.lastChangedTables().isEmpty(),
               QStringLiteral("RTMODIFYONLINE 缺少对应版本明细时应保守全量重装"));
    }
}

int run(const QStringList &args)
{
    checkTableTypes(args.at(2), args.at(3));
    QTemporaryDir dir;
    if (!dir.isValid()) {
        failures.append(QStringLiteral("无法建立临时目录"));
        return 1;
    }
    const QString ini = QDir(dir.path()).filePath(QStringLiteral("modify.ini"));
    QFile file(ini);
    if (!file.open(QIODevice::WriteOnly)) {
        failures.append(QStringLiteral("写不了临时配置"));
        return 1;
    }
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(args.at(1), QDir(dir.path()).filePath(QStringLiteral("modify.sqlite")))
                   .toUtf8());
    file.close();
    arp::db::Database db;
    QString error;
    if (!db.loadFromIni(ini, &error) || !db.open(&error) || !db.execScript(args.at(2), nullptr, &error)) {
        failures.append(QStringLiteral("建库失败：%1").arg(error));
        return 1;
    }
    expect(db.supportsTransactions(), QStringLiteral("SQLite 驱动应支持事务"));
    checkCommits(db);
    checkConfigWatch(db);
    checkColumns(db);
    checkNodeLoads(db);
    checkChineseTemplateTables(db);
    db.close();
    return failures.isEmpty() ? 0 : 1;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.contains(QStringLiteral("--help"))) {
        std::printf("用法: %s <arp_db_sqlite 驱动> <sqlite 01_schema.sql> <oracle_structure.sql>\n"
                    "      %s --help | --version\n"
                    "经在线修改统一入口提交几个版本，核对五张表的填法、回滚，以及主备节点装得进。\n",
                    kProgramName, kProgramName);
        return 0;
    }
    if (args.contains(QStringLiteral("--version"))) {
        std::printf("%s\n", kVersionText);
        return 0;
    }
    if (args.size() != 4) {
        std::fprintf(stderr, "%s: 需要 3 个参数，用 --help 查看用法\n", kProgramName);
        return 2;
    }
    const int code = run(args);
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    for (int i = 0; i < failures.size(); ++i) {
        err << kProgramName << ": " << failures.at(i) << '\n';
    }
    err.flush();
    if (code == 0) {
        QTextStream out(stdout);
        out.setCodec("UTF-8");
        out << kProgramName << QStringLiteral(": 通过\n");
    }
    return code;
}
