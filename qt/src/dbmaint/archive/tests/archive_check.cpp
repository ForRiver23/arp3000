/*
 * arp_dbmaint_archive_check：导入、导出、备份、恢复的自检（SQLite 实跑）。
 *
 * 用法：arp_dbmaint_archive_check <arp_db_sqlite 驱动> <01_schema.sql>
 *
 * 在临时目录建库，写合成数据（含中文表名的装置模板表、没有主键的表、含 0 字节和 1 MB 以上的
 * 二进制、NULL 与空串、日期、历史表），核对：
 *   备份 → 改库 → 恢复后各表逐行逐列一致，再备份一次每表校验和与第一次相同；恢复后版本记录改成恢复时刻；
 *   仅配置不动历史表，配置和历史一起恢复；
 *   恢复中途失败、取消都整体回滚；文件改坏、截断、结构版本不符时拒绝；
 *   数据包导出 → 清表 → 导入逐行一致；四种冲突策略；按厂站导出与整表替换只动该厂站；
 *   单表 CSV（BOM、base64 二进制、NULL 与空串、非 UTF-8 拒绝、校验不过拒绝）。
 * 数据全是合成的。返回 0 表示通过。
 */

#include "arp/db/database.h"
#include "arp/dbmaint/archive_writer.h"
#include "arp/dbmaint/backup_service.h"
#include "arp/dbmaint/package_service.h"
#include "arp/dbmaint/table_catalog.h"
#include "arp/dbmaint/table_titles.h"

#include "arp/core/cli.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QMap>
#include <QStringList>
#include <QTemporaryDir>

#include <cstdio>

namespace {

using arp::DbParam;
using arp::DbRow;
using arp::DbValue;
using namespace arp::dbmaint;

const char kProgram[] = "arp_dbmaint_archive_check";

int g_checks = 0;
int g_failures = 0;

void expect(bool ok, const QString &label) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "%s: 不通过: %s\n", kProgram, label.toUtf8().constData());
    }
}

/* 进度：cancelAfter 次报告后要求取消（0 表示不取消）。 */
class TestProgress : public ArchiveProgress {
public:
    explicit TestProgress(int cancelAfter = 0) : m_cancelAfter(cancelAfter) {}
    void report(qint64, qint64, const QString &) override { ++m_reports; }
    bool cancelled() const override { return m_cancelAfter > 0 && m_reports >= m_cancelAfter; }

private:
    int m_cancelAfter;
    int m_reports = 0;
};

arp::db::Database *g_db = nullptr;
QString g_dir;

bool exec(const QString &sql) {
    QString error;
    const bool ok = g_db->exec(sql, &error);
    if (!ok) {
        std::fprintf(stderr, "%s: 执行失败 %s: %s\n", kProgram, sql.toUtf8().constData(), error.toUtf8().constData());
    }
    return ok;
}

/* 按列名写一行；表里其余不能为空的列补 0（数值）、「合成」（文本）或固定日期。 */
bool insert(const QString &table, const QHash<QString, DbParam> &values) {
    const CatalogTable *spec = findCatalogTable(table);
    if (spec == nullptr) {
        return false;
    }
    QStringList names;
    QStringList marks;
    QList<DbParam> params;
    for (int i = 0; i < spec->columnCount; ++i) {
        const CatalogColumn &column = spec->columns[i];
        const QString name = QString::fromUtf8(column.name);
        DbParam param;
        if (values.contains(name)) {
            param = values.value(name);
        } else if (column.notNull) {
            if (column.type == ColumnTypeText || column.type == ColumnTypeNText) {
                param = DbParam::text(QStringLiteral("合成"));
            } else if (column.type == ColumnTypeDate) {
                param = DbParam::text(QStringLiteral("2026-01-01 00:00:00"));
            } else {
                param = DbParam::integerParam(0);
            }
        } else {
            continue;
        }
        names.append(QLatin1Char('"') + name + QLatin1Char('"'));
        marks.append(QStringLiteral("?"));
        params.append(param);
    }
    QString error;
    const bool ok = g_db->execParams(QStringLiteral("INSERT INTO \"%1\" (%2) VALUES (%3)")
                                         .arg(table, names.join(QLatin1Char(',')), marks.join(QLatin1Char(','))),
                                     params, &error);
    if (!ok) {
        std::fprintf(stderr, "%s: 写 %s 失败: %s\n", kProgram, table.toUtf8().constData(), error.toUtf8().constData());
    }
    return ok;
}

QHash<QString, DbParam> row(std::initializer_list<std::pair<const char *, DbParam>> cells) {
    QHash<QString, DbParam> out;
    for (const std::pair<const char *, DbParam> &cell : cells) {
        out.insert(QString::fromUtf8(cell.first), cell.second);
    }
    return out;
}

DbParam n(qint64 value) {
    return DbParam::integerParam(value);
}

DbParam t(const char *text) {
    return DbParam::text(QString::fromUtf8(text));
}

QByteArray pattern(int size, int seed) {
    QByteArray bytes(size, '\0');
    quint32 x = static_cast<quint32>(seed) * 2654435761u + 1u;
    for (int i = 0; i < size; ++i) {
        x = x * 1103515245u + 12345u;
        bytes[i] = static_cast<char>((x >> 16) & 0xff);
    }
    return bytes;
}

bool fillData() {
    QByteArray zeros = pattern(1024, 1);
    zeros[0] = '\0';
    zeros[500] = '\0';
    const QByteArray big = pattern(1536 * 1024, 2);
    return insert(QStringLiteral("CFGSITE"), row({{"SITEID", n(1)}, {"SITENAME", t("合成站甲")}, {"SITETYPE", n(1)}})) &&
           insert(QStringLiteral("CFGSITE"), row({{"SITEID", n(2)}, {"SITENAME", t("合成站乙")}, {"SITETYPE", n(1)}})) &&
           insert(QStringLiteral("CFGBAY"), row({{"BAYID", n(1)}, {"BAYNAME", t("间隔,带逗号")}, {"SITEID", n(1)}})) &&
           insert(QStringLiteral("CFGBAY"),
                  row({{"BAYID", n(2)}, {"BAYNAME", t("引号\"与\n换行")}, {"SITEID", n(1)}, {"PT", DbParam::realParam(12.5)}})) &&
           insert(QStringLiteral("CFGBAY"), row({{"BAYID", n(3)}, {"BAYNAME", t("")}, {"SITEID", n(2)}})) &&
           insert(QStringLiteral("CFGEQUIP"), row({{"EQUIPID", n(1)}, {"EQUIPNAME", t("合成断路器")}, {"BAYID", n(1)},
                                                   {"USINGSTARTTIME", t("2026-03-04 05:06:07")}})) &&
           insert(QStringLiteral("CFGEQUIP"), row({{"EQUIPID", n(2)}, {"EQUIPNAME", t("合成刀闸")}, {"BAYID", n(3)}})) &&
           insert(QStringLiteral("RTUNITINFO"), row({{"UNITID", n(1)}, {"UNITNAME", t("合成装置")}, {"SITEID", n(1)},
                                                     {"YCYXCHANNELLINKEDINFO", DbParam::bytes(zeros)}})) &&
           insert(QStringLiteral("CFGCVT"), row({{"UNITID", n(1)}, {"UAID", t("ua")}})) &&
           insert(QStringLiteral("AGVCADJUSTOBJ"), row({{"AGVCADJUSTOBJID", n(10)},
                                                        {"AGVCADJUSTOBJNAME", t("站甲AGVC对象")},
                                                        {"AGVCSITEID", n(1)},
                                                        {"AGCISON", n(1)},
                                                        {"AVCISON", n(1)}})) &&
           insert(QStringLiteral("AGVCADJUSTOBJ"), row({{"AGVCADJUSTOBJID", n(20)},
                                                        {"AGVCADJUSTOBJNAME", t("站乙AGVC对象")},
                                                        {"AGVCSITEID", n(2)},
                                                        {"AGCISON", n(0)},
                                                        {"AVCISON", n(1)}})) &&
           insert(QStringLiteral("CFGAGVCPARAM"), row({{"AGVCADJUSTOBJID", n(10)},
                                                       {"SITENAME", t("合成站甲")},
                                                       {"REMOTEMODE", n(1)},
                                                       {"AGCSCHEDULETARGETMW", DbParam::realParam(50.0)}})) &&
           insert(QStringLiteral("CFGAGVCPARAM"), row({{"AGVCADJUSTOBJID", n(20)},
                                                       {"SITENAME", t("合成站乙")},
                                                       {"REMOTEMODE", n(0)},
                                                       {"AGCSCHEDULETARGETMW", DbParam::realParam(80.0)}})) &&
           insert(QStringLiteral("CFGAGVCUNIT"), row({{"ID", n(101)},
                                                      {"AGVCADJUSTOBJID", n(10)},
                                                      {"SEQNO", n(1)},
                                                      {"UNITID", n(1)},
                                                      {"UNITNAME", t("站甲1号逆变器")},
                                                      {"PRATED", DbParam::realParam(25.0)}})) &&
           insert(QStringLiteral("CFGAGVCUNIT"), row({{"ID", n(102)},
                                                      {"AGVCADJUSTOBJID", n(10)},
                                                      {"SEQNO", n(2)},
                                                      {"UNITID", n(2)},
                                                      {"SITEID", n(1)},
                                                      {"UNITNAME", t("站甲SVG")},
                                                      {"UNITKIND", n(2)}})) &&
           insert(QStringLiteral("CFGAGVCUNIT"), row({{"ID", n(201)},
                                                      {"AGVCADJUSTOBJID", n(20)},
                                                      {"SEQNO", n(1)},
                                                      {"UNITID", n(3)},
                                                      {"UNITNAME", t("站乙1号风机")},
                                                      {"PRATED", DbParam::realParam(40.0)}})) &&
           insert(QStringLiteral("CFGAGVCVIRTUAL"), row({{"AGVCADJUSTOBJID", n(10)},
                                                         {"VIRTUALUNITID", n(901)},
                                                         {"AGCTARGETCMDID", n(1001)}})) &&
           insert(QStringLiteral("CFGAGVCVIRTUAL"), row({{"AGVCADJUSTOBJID", n(20)},
                                                         {"VIRTUALUNITID", n(902)},
                                                         {"AGCTARGETCMDID", n(2001)}})) &&
           insert(QStringLiteral("FILECONF"), row({{"FILEID", n(1)}, {"FILENAME", t("零字节.bin")},
                                                   {"FILECONTENT", DbParam::bytes(zeros)}})) &&
           insert(QStringLiteral("FILECONF"), row({{"FILEID", n(2)}, {"FILENAME", t("大文件.bin")},
                                                   {"FILECONTENT", DbParam::bytes(big)}})) &&
           insert(QStringLiteral("FILECONF"), row({{"FILEID", n(3)}, {"FILENAME", t("")},
                                                   {"FILECONTENT", DbParam::bytes(QByteArray())}})) &&
           insert(QStringLiteral("FILECONF"), row({{"FILEID", n(4)}})) &&
           insert(QStringLiteral("CFGSIGNMODEL"), row({{"BMPIMAGE", DbParam::bytes(pattern(300, 3))}})) &&
           insert(QStringLiteral("CFGSIGNMODEL"), row({{"BMPIMAGE", DbParam::bytes(pattern(300, 3))}})) &&
           insert(QString::fromUtf8("后台AGVC_1"), row({{"ID", n(1)}, {"CPUADR", n(3)}})) &&
           insert(QStringLiteral("DBMODIFYVERSION"), row({{"ID", n(1)}, {"MODIFYFLAG", n(0)},
                                                          {"DBVERSION", t("2026-01-01 00:00:00")}, {"MODIFYRESULT", n(1)}})) &&
           insert(QStringLiteral("TABLEMODIFYTIME"), row({{"TABLEID", n(1)}, {"TABLENAME", t("CFGSITE")}})) &&
           insert(QStringLiteral("HTCOSLOG"), row({{"LOCALID", n(1)}, {"REMOTEID", n(0)}}));
}

/* 一张表的内容（按主键或自然顺序），每个值带类型，用来逐行逐列比较。 */
QByteArray tableContent(const QString &table) {
    const CatalogTable *spec = findCatalogTable(table);
    QStringList names;
    for (int i = 0; i < spec->columnCount; ++i) {
        names.append(QLatin1Char('"') + QString::fromUtf8(spec->columns[i].name) + QLatin1Char('"'));
    }
    QString sql = QStringLiteral("SELECT %1 FROM \"%2\"").arg(names.join(QLatin1Char(',')), table);
    const QString key = QString::fromUtf8(spec->primaryKey);
    if (!key.isEmpty()) {
        sql += QStringLiteral(" ORDER BY ") + QLatin1Char('"') + key.split(QLatin1Char(',')).join(QStringLiteral("\",\"")) +
               QLatin1Char('"');
    }
    QList<DbRow> rows;
    QString error;
    if (!g_db->queryRows(sql, QList<DbParam>(), &rows, &error)) {
        return QByteArray("<查询失败>") + error.toUtf8();
    }
    QByteArray out;
    for (const DbRow &r : rows) {
        for (const DbValue &v : r) {
            if (v.isInteger() || v.isReal()) {
                const QByteArray bytes = v.text().toUtf8();
                out += QByteArray::number(static_cast<int>(v.kind)) + ':'
                       + QByteArray::number(bytes.size()) + ':' + bytes + '|';
            } else {
                out += QByteArray::number(static_cast<int>(v.kind)) + ':'
                       + QByteArray::number(v.data.size()) + ':' + v.data + '|';
            }
        }
        out += '\n';
    }
    return out;
}

typedef QMap<QString, QByteArray> Snapshot;

Snapshot snapshot() {
    Snapshot out;
    int count = 0;
    const CatalogTable *tables = catalogTables(&count);
    for (int i = 0; i < count; ++i) {
        out.insert(tableName(tables[i]), tableContent(tableName(tables[i])));
    }
    return out;
}

/* 两份快照里第一张不同的表；except 里的表不比。 */
QString firstDifference(const Snapshot &a, const Snapshot &b, const QStringList &except = QStringList()) {
    for (Snapshot::const_iterator it = a.begin(); it != a.end(); ++it) {
        if (!except.contains(it.key()) && b.value(it.key()) != it.value()) {
            return it.key();
        }
    }
    return QString();
}

qint64 count(const QString &table) {
    QList<DbRow> rows;
    QString error;
    g_db->queryRows(QStringLiteral("SELECT COUNT(*) FROM \"%1\"").arg(table), QList<DbParam>(), &rows, &error);
    return rows.isEmpty() ? -1 : rows.first().first().text().toLongLong();
}

QString path(const QString &name) {
    return QDir(g_dir).filePath(name);
}

void modifyDatabase() {
    exec(QStringLiteral("UPDATE \"CFGSITE\" SET \"SITENAME\" = '改过的站' WHERE \"SITEID\" = 1"));
    exec(QStringLiteral("DELETE FROM \"CFGEQUIP\" WHERE \"EQUIPID\" = 2"));
    insert(QStringLiteral("CFGBAY"), row({{"BAYID", n(9)}, {"BAYNAME", t("新增间隔")}, {"SITEID", n(1)}}));
    QList<DbParam> blob;
    blob << DbParam::bytes(QByteArray("changed"));
    QString error;
    g_db->execParams(QStringLiteral("UPDATE \"FILECONF\" SET \"FILECONTENT\" = ? WHERE \"FILEID\" = 1"), blob, &error);
    exec(QStringLiteral("DELETE FROM \"CFGSIGNMODEL\""));
}

/* 备份 → 改库 → 恢复：配置表逐行一致；历史表不动；版本记录改成恢复时刻；再备份一次校验和相同。 */
void checkBackupRestore() {
    const Snapshot before = snapshot();
    QString error;
    ArchiveSummary summary;
    BackupOptions options;
    options.note = QStringLiteral("自检");
    expect(backupDatabase(g_db, path(QStringLiteral("a.arpbak")), options, nullptr, &summary, &error),
           QStringLiteral("仅配置备份：") + error);
    expect(!QFile::exists(path(QStringLiteral("a.arpbak.part"))), QStringLiteral("备份完成后没有 .part"));
    ArchiveManifest manifest;
    expect(inspectArchive(path(QStringLiteral("a.arpbak")), &manifest, &error) &&
               manifest.purpose == ArchivePurpose::Backup && manifest.findTable(QStringLiteral("HTCOSLOG")) == nullptr &&
               manifest.findTable(QString::fromUtf8("后台AGVC_1")) != nullptr &&
               manifest.findTable(QStringLiteral("CFGMODIFYINDEXLOG")) != nullptr &&
               manifest.findTable(QStringLiteral("RTMODIFYONLINE")) != nullptr &&
               manifest.tables.size() == 117 &&
               manifest.schemaVersion == catalogSchemaVersion() && manifest.note == QStringLiteral("自检"),
           QStringLiteral("清单：用途、117 张配置表（含 5 张版本链）、不含历史表、结构版本、备注"));
    expect(verifyArchive(path(QStringLiteral("a.arpbak")), nullptr, &error), QStringLiteral("完整校验：") + error);

    modifyDatabase();
    insert(QStringLiteral("HTCOSLOG"), row({{"LOCALID", n(2)}, {"REMOTEID", n(0)}}));
    RestoreOptions restore;
    restore.safetyBackupPath = path(QStringLiteral("safety.arpbak"));
    expect(restoreDatabase(g_db, path(QStringLiteral("a.arpbak")), restore, nullptr, &summary, &error),
           QStringLiteral("覆盖恢复：") + error);
    const Snapshot after = snapshot();
    const QString diff = firstDifference(before, after, QStringList() << QStringLiteral("DBMODIFYVERSION")
                                                                      << QStringLiteral("HTCOSLOG"));
    expect(diff.isEmpty(), QStringLiteral("恢复后配置表逐行一致，第一张不同的表：") + diff);
    expect(count(QStringLiteral("HTCOSLOG")) == 2, QStringLiteral("仅配置的恢复不动历史表"));
    QList<DbRow> version;
    g_db->queryRows(QStringLiteral("SELECT \"MODIFYFLAG\", \"MODIFYRESULT\", \"DBVERSION\" FROM \"DBMODIFYVERSION\""),
                    QList<DbParam>(), &version, &error);
    expect(version.size() == 1 && version.first().at(0).text() == QLatin1String("1") &&
               version.first().at(1).text() == QLatin1String("1") &&
               version.first().at(2).text() != QLatin1String("2026-01-01 00:00:00"),
           QStringLiteral("恢复后版本记录是已发布、成功、恢复时刻"));
    expect(summary.safetyBackupPath == restore.safetyBackupPath &&
               verifyArchive(restore.safetyBackupPath, nullptr, &error),
           QStringLiteral("恢复前自动备份存在且校验通过：") + error);

    /* 恢复后再备份一次：除版本记录外每表校验和与第一次相同（逐字节一致）。 */
    ArchiveManifest again;
    expect(backupDatabase(g_db, path(QStringLiteral("b.arpbak")), BackupOptions(), nullptr, nullptr, &error) &&
               inspectArchive(path(QStringLiteral("b.arpbak")), &again, &error),
           QStringLiteral("恢复后再备份：") + error);
    bool sameSha = again.tables.size() == manifest.tables.size();
    for (int i = 0; i < manifest.tables.size() && sameSha; ++i) {
        const ArchiveTableInfo &first = manifest.tables.at(i);
        sameSha = first.name == QLatin1String("DBMODIFYVERSION") ||
                  (again.tables.at(i).name == first.name && again.tables.at(i).sha256 == first.sha256);
    }
    expect(sameSha, QStringLiteral("两次备份每表校验和相同"));

    /* 恢复前自动备份里是改过的库：恢复它，改动回来。 */
    restore.safetyBackupPath = path(QStringLiteral("safety2.arpbak"));
    expect(restoreDatabase(g_db, path(QStringLiteral("safety.arpbak")), restore, nullptr, nullptr, &error) &&
               tableContent(QStringLiteral("CFGSITE")).contains("改过的站"),
           QStringLiteral("用恢复前自动备份恢复，改动回来：") + error);
    expect(restoreDatabase(g_db, path(QStringLiteral("a.arpbak")), restore, nullptr, nullptr, &error),
           QStringLiteral("再恢复到第一次备份：") + error);
}

/* 配置和历史：历史表一起备份、一起恢复。 */
void checkHistoryScope() {
    QString error;
    BackupOptions options;
    options.scope = BackupScope::ConfigAndHistory;
    ArchiveManifest manifest;
    expect(backupDatabase(g_db, path(QStringLiteral("all.arpbak")), options, nullptr, nullptr, &error) &&
               inspectArchive(path(QStringLiteral("all.arpbak")), &manifest, &error) && manifest.tables.size() == 142 &&
               manifest.findTable(QStringLiteral("HTCOSLOG"))->rows == 2,
           QStringLiteral("配置和历史备份 142 张表：") + error);
    exec(QStringLiteral("DELETE FROM \"HTCOSLOG\""));
    RestoreOptions restore;
    restore.safetyBackupPath = path(QStringLiteral("safety3.arpbak"));
    expect(restoreDatabase(g_db, path(QStringLiteral("all.arpbak")), restore, nullptr, nullptr, &error) &&
               count(QStringLiteral("HTCOSLOG")) == 2,
           QStringLiteral("配置和历史恢复后历史表回来：") + error);
}

/* 中途失败、取消：整体回滚，库与操作前完全一样（含版本记录）。 */
void checkRollback() {
    QString error;
    modifyDatabase();
    const Snapshot before = snapshot();
    RestoreOptions restore;
    restore.safetyBackupPath = path(QStringLiteral("safety4.arpbak"));
    exec(QStringLiteral("CREATE TRIGGER ARCHIVE_CHECK_FAIL BEFORE INSERT ON \"CFGEQUIP\" WHEN NEW.\"EQUIPID\" = 2 "
                        "BEGIN SELECT RAISE(ABORT, 'archive check'); END"));
    expect(!restoreDatabase(g_db, path(QStringLiteral("a.arpbak")), restore, nullptr, nullptr, &error) &&
               error.contains(QStringLiteral("一次设备")),
           QStringLiteral("写 CFGEQUIP 时失败，恢复报错并指出表：") + error);
    expect(firstDifference(before, snapshot()).isEmpty() && !g_db->inTransaction(),
           QStringLiteral("中途失败后整体回滚"));
    exec(QStringLiteral("DROP TRIGGER ARCHIVE_CHECK_FAIL"));

    TestProgress cancel(1);
    expect(!restoreDatabase(g_db, path(QStringLiteral("a.arpbak")), restore, &cancel, nullptr, &error) &&
               error.contains(QStringLiteral("取消")),
           QStringLiteral("恢复中取消：") + error);
    expect(firstDifference(before, snapshot()).isEmpty(), QStringLiteral("取消后整体回滚"));

    TestProgress cancelBackup(1);
    expect(!backupDatabase(g_db, path(QStringLiteral("cancel.arpbak")), BackupOptions(), &cancelBackup, nullptr, &error) &&
               error.contains(QStringLiteral("取消")),
           QStringLiteral("备份中取消：") + error);
    expect(!QFile::exists(path(QStringLiteral("cancel.arpbak.part"))) && !QFile::exists(path(QStringLiteral("cancel.arpbak"))),
           QStringLiteral("取消的备份不留文件"));

    RestoreOptions noSafety;
    expect(!restoreDatabase(g_db, path(QStringLiteral("a.arpbak")), noSafety, nullptr, nullptr, &error),
           QStringLiteral("覆盖恢复不给自动备份位置时拒绝"));
    RestoreOptions empty;
    empty.target = RestoreTarget::EmptyDatabase;
    expect(!restoreDatabase(g_db, path(QStringLiteral("a.arpbak")), empty, nullptr, nullptr, &error) &&
               error.contains(QStringLiteral("不是空的")),
           QStringLiteral("库不空时按空库恢复被拒绝：") + error);
    expect(restoreDatabase(g_db, path(QStringLiteral("a.arpbak")), restore, nullptr, nullptr, &error),
           QStringLiteral("回到第一次备份：") + error);

    /* MNT-03 回归：当 DBMODIFYVERSION 处于未生效/故障态（MODIFYFLAG=1, MODIFYRESULT=0）时，
     * 普通备份仍拒绝，但覆盖恢复（含恢复前自动安全备份）必须能够执行以自救恢复。 */
    exec(QStringLiteral("UPDATE \"DBMODIFYVERSION\" SET \"MODIFYFLAG\" = 1, \"MODIFYRESULT\" = 0"));
    expect(!backupDatabase(g_db, path(QStringLiteral("pending_blocked.arpbak")), BackupOptions(), nullptr, nullptr, &error),
           QStringLiteral("MNT-03：改库未完成态拒绝普通备份"));
    RestoreOptions rescueRestore;
    rescueRestore.safetyBackupPath = path(QStringLiteral("safety_rescue.arpbak"));
    expect(restoreDatabase(g_db, path(QStringLiteral("a.arpbak")), rescueRestore, nullptr, nullptr, &error),
           QStringLiteral("MNT-03：改库未完成/故障态允许覆盖恢复自救：") + error);
}

QByteArray readAll(const QString &file) {
    QFile f(file);
    f.open(QIODevice::ReadOnly);
    return f.readAll();
}

void writeAll(const QString &file, const QByteArray &bytes) {
    QFile f(file);
    f.open(QIODevice::WriteOnly | QIODevice::Truncate);
    f.write(bytes);
}

/* 改坏、截断、结构版本不符、用途不对：都拒绝，库不动。 */
void checkDamagedFiles() {
    QString error;
    const Snapshot before = snapshot();
    QByteArray bytes = readAll(path(QStringLiteral("a.arpbak")));
    const int middle = bytes.size() / 2;
    bytes[middle] = static_cast<char>(bytes.at(middle) ^ 0x5a);
    writeAll(path(QStringLiteral("bad.arpbak")), bytes);
    /* 文件中部是 1.5 MB 的文件内容二进制，改坏的字节落在这张表里。 */
    const bool badRejected = !verifyArchive(path(QStringLiteral("bad.arpbak")), nullptr, &error);
    expect(badRejected && error.contains(QStringLiteral("损坏")) && error.contains(tableTitle(QStringLiteral("FILECONF"))),
           QStringLiteral("改坏一个字节：校验失败并指出是哪张表：") + error);
    RestoreOptions restore;
    restore.safetyBackupPath = path(QStringLiteral("safety5.arpbak"));
    expect(!restoreDatabase(g_db, path(QStringLiteral("bad.arpbak")), restore, nullptr, nullptr, &error),
           QStringLiteral("改坏的文件不能恢复"));
    writeAll(path(QStringLiteral("short.arpbak")), readAll(path(QStringLiteral("a.arpbak"))).left(bytes.size() - 100));
    ArchiveManifest manifest;
    expect(!inspectArchive(path(QStringLiteral("short.arpbak")), &manifest, &error), QStringLiteral("截断的文件被拒绝"));

    ArchiveWriter writer;
    ArchiveManifest header;
    header.formatVersion = 1;
    header.purpose = ArchivePurpose::Backup;
    header.created = QDateTime::currentDateTimeUtc();
    header.schemaVersion = QStringLiteral("other");
    expect(writer.open(path(QStringLiteral("other.arpbak")), header, &error) && writer.finish(&error),
           QStringLiteral("写结构版本不同的文件：") + error);
    expect(!restoreDatabase(g_db, path(QStringLiteral("other.arpbak")), restore, nullptr, nullptr, &error) &&
               error.contains(QStringLiteral("结构")),
           QStringLiteral("结构版本不符时拒绝恢复：") + error);
    {
        ArchiveWriter aborted;
        aborted.open(path(QStringLiteral("aborted.arpbak")), header, &error);
    }
    expect(!QFile::exists(path(QStringLiteral("aborted.arpbak.part"))) && !QFile::exists(path(QStringLiteral("aborted.arpbak"))),
           QStringLiteral("没写完的文件不留下"));
    /* 解压炸弹防护：块载荷前 4 字节（qUncompress 声称解压长度）与块头 rawSize 不一致时在解压前立即拒绝。 */
    {
        QByteArray bomb = readAll(path(QStringLiteral("a.arpbak")));
        const int manifestOffset = 16 + 12;  // 紧跟文件头和第一个块头之后即载荷前 4 字节
        if (bomb.size() > manifestOffset + 4) {
            bomb[manifestOffset] = static_cast<char>(0x7F);
            bomb[manifestOffset + 1] = static_cast<char>(0xFF);
            bomb[manifestOffset + 2] = static_cast<char>(0xFF);
            bomb[manifestOffset + 3] = static_cast<char>(0xFF);
            writeAll(path(QStringLiteral("bomb.arpbak")), bomb);
            expect(!verifyArchive(path(QStringLiteral("bomb.arpbak")), nullptr, &error) &&
                       error.contains(QStringLiteral("损坏")),
                   QStringLiteral("载荷解压长度与块头不符时被拒绝：") + error);
        }
    }
    expect(firstDifference(before, snapshot()).isEmpty(), QStringLiteral("被拒绝的恢复不动库"));
}

const TablePreview &previewOf(const ImportPreview &preview, const char *table) {
    static const TablePreview kNone;
    for (const TablePreview &item : preview.tables) {
        if (item.table == QLatin1String(table)) {
            return item;
        }
    }
    return kNone;
}

QStringList packageTables() {
    return QStringList() << QStringLiteral("CFGSITE") << QStringLiteral("CFGBAY") << QStringLiteral("CFGEQUIP")
                         << QStringLiteral("FILECONF") << QStringLiteral("CFGSIGNMODEL") << QString::fromUtf8("后台AGVC_1");
}

/* 数据包：导出 → 清表 → 导入逐行一致；冲突策略。 */
void checkPackage() {
    QString error;
    const Snapshot before = snapshot();
    PackageScope scope;
    scope.tables = packageTables();
    ArchiveSummary summary;
    expect(exportPackage(g_db, path(QStringLiteral("p.arpdat")), scope, QString(), nullptr, &summary, &error) &&
               summary.tables == 6,
           QStringLiteral("按表导出 6 张：") + error);
    for (const QString &table : packageTables()) {
        exec(QStringLiteral("DELETE FROM \"%1\"").arg(table));
    }
    ImportPreview preview;
    expect(previewPackage(g_db, path(QStringLiteral("p.arpdat")), &preview, nullptr, &error) && preview.valid() &&
               preview.conflicts() == 0 && preview.tables.size() == 6 && previewOf(preview, "CFGSITE").newRows == 2 &&
               previewOf(preview, "CFGBAY").newRows == 3,
           QStringLiteral("清表后预览：全是新行，没有问题：") + error);
    const QStringList modifyTables = QStringList()
                                     << QStringLiteral("CFGMODIFYINDEXLOG")
                                     << QStringLiteral("CFGMODIFYLOG")
                                     << QStringLiteral("RTMODIFYONLINE")
                                     << QStringLiteral("TABLEMODIFYTIME")
                                     << QStringLiteral("DBMODIFYVERSION");
    expect(importPackage(g_db, path(QStringLiteral("p.arpdat")), ConflictPolicy::Stop, nullptr, &summary, &error),
           QStringLiteral("导入：") + error);
    expect(firstDifference(before, snapshot(), modifyTables).isEmpty() &&
               count(QStringLiteral("CFGMODIFYINDEXLOG")) > 0,
           QStringLiteral("导出 → 清表 → 导入后业务表逐行一致且登记了在线改库版本"));
    expect(!restoreDatabase(g_db, path(QStringLiteral("p.arpdat")), RestoreOptions(), nullptr, nullptr, &error),
           QStringLiteral("数据包不能当备份恢复"));

    /* 冲突：改一个站名再导入。 */
    exec(QStringLiteral("UPDATE \"CFGSITE\" SET \"SITENAME\" = '冲突' WHERE \"SITEID\" = 1"));
    insert(QStringLiteral("CFGSITE"), row({{"SITEID", n(9)}, {"SITENAME", t("包外的站")}, {"SITETYPE", n(1)}}));
    const Snapshot modified = snapshot();
    expect(previewPackage(g_db, path(QStringLiteral("p.arpdat")), &preview, nullptr, &error) &&
               previewOf(preview, "CFGSITE").differentRows == 1 && previewOf(preview, "CFGSITE").sameRows == 1 &&
               preview.conflicts() == 1,
           QStringLiteral("预览出 1 行冲突、1 行相同"));
    expect(!importPackage(g_db, path(QStringLiteral("p.arpdat")), ConflictPolicy::Stop, nullptr, nullptr, &error) &&
               firstDifference(modified, snapshot()).isEmpty(),
           QStringLiteral("遇冲突停止：报错且库不动：") + error);
    expect(importPackage(g_db, path(QStringLiteral("p.arpdat")), ConflictPolicy::Skip, nullptr, &summary, &error) &&
               tableContent(QStringLiteral("CFGSITE")).contains("冲突") && summary.inserted == 3,
           QStringLiteral("跳过已有：冲突行不改，没有主键的表追加：") + error);
    expect(count(QStringLiteral("CFGSIGNMODEL")) == 4, QStringLiteral("没有主键的表按追加"));
    expect(importPackage(g_db, path(QStringLiteral("p.arpdat")), ConflictPolicy::Overwrite, nullptr, &summary, &error) &&
               !tableContent(QStringLiteral("CFGSITE")).contains("冲突") && summary.updated == 1,
           QStringLiteral("覆盖已有：冲突行改回：") + error);
    expect(importPackage(g_db, path(QStringLiteral("p.arpdat")), ConflictPolicy::Replace, nullptr, &summary, &error) &&
               firstDifference(before, snapshot(), modifyTables).isEmpty(),
           QStringLiteral("整表替换：包外的行删掉、追加的重复行去掉，与导出时一致：") + error);
}

/* 按厂站：只带该厂站的行；整表替换只删该厂站的行。 */
void checkSiteScope() {
    QString error;
    PackageScope scope;
    scope.kind = PackageScopeKind::Site;
    scope.siteId = 1;
    ArchiveManifest manifest;
    expect(exportPackage(g_db, path(QStringLiteral("site.arpdat")), scope, QString(), nullptr, nullptr, &error) &&
               inspectArchive(path(QStringLiteral("site.arpdat")), &manifest, &error),
           QStringLiteral("按厂站导出：") + error);
    const ArchiveTableInfo *sites = manifest.findTable(QStringLiteral("CFGSITE"));
    const ArchiveTableInfo *bays = manifest.findTable(QStringLiteral("CFGBAY"));
    const ArchiveTableInfo *equips = manifest.findTable(QStringLiteral("CFGEQUIP"));
    const ArchiveTableInfo *cvt = manifest.findTable(QStringLiteral("CFGCVT"));
    const ArchiveTableInfo *agvcObj = manifest.findTable(QStringLiteral("AGVCADJUSTOBJ"));
    const ArchiveTableInfo *agvcParam = manifest.findTable(QStringLiteral("CFGAGVCPARAM"));
    const ArchiveTableInfo *agvcUnit = manifest.findTable(QStringLiteral("CFGAGVCUNIT"));
    const ArchiveTableInfo *agvcVirt = manifest.findTable(QStringLiteral("CFGAGVCVIRTUAL"));
    expect(sites != nullptr && sites->rows == 1 && bays != nullptr && bays->rows == 2 && equips != nullptr &&
               equips->rows == 1 && cvt != nullptr && cvt->rows == 1 &&
               agvcObj != nullptr && agvcObj->rows == 1 && agvcParam != nullptr && agvcParam->rows == 1 &&
               agvcUnit != nullptr && agvcUnit->rows == 2 && agvcVirt != nullptr && agvcVirt->rows == 1 &&
               manifest.findTable(QStringLiteral("FILECONF")) == nullptr,
           QStringLiteral("厂站 1：站 1 行、间隔 2 行、设备 1 行、CVT 1 行、AGVC 4 表（对象1/参数1/机组2/虚点1），不带公共表"));
    expect(siteScopeTables().contains(QStringLiteral("AGVCADJUSTOBJ")) &&
               siteScopeTables().contains(QStringLiteral("CFGAGVCPARAM")) &&
               siteScopeTables().contains(QStringLiteral("CFGAGVCUNIT")) &&
               siteScopeTables().contains(QStringLiteral("CFGAGVCVIRTUAL")),
           QStringLiteral("siteScopeTables 包含全部 4 张 AGVC 配置表"));

    // SEAM-04 回归：修改厂站 2 的 AGVC 4 张表，同时篡改厂站 1 的 AGVC 配置并给厂站 1 新增待清理孤儿调节对象 19（含 3 张子表）；
    // 按厂站 1 执行 Replace 导入后，厂站 1 的 4 张 AGVC 表必须精确还原且对象 19 的子表无残留，厂站 2 的 4 张 AGVC 表纹丝不动。
    exec(QStringLiteral("UPDATE \"CFGBAY\" SET \"BAYNAME\" = '站乙改名' WHERE \"BAYID\" = 3"));
    exec(QStringLiteral("DELETE FROM \"CFGBAY\" WHERE \"BAYID\" = 1"));
    exec(QStringLiteral("UPDATE \"AGVCADJUSTOBJ\" SET \"AGVCADJUSTOBJNAME\" = '站乙AGVC改名' WHERE \"AGVCADJUSTOBJID\" = 20"));
    exec(QStringLiteral("UPDATE \"CFGAGVCPARAM\" SET \"SITENAME\" = '站乙参数改' WHERE \"AGVCADJUSTOBJID\" = 20"));
    exec(QStringLiteral("UPDATE \"CFGAGVCUNIT\" SET \"UNITNAME\" = '站乙机组改' WHERE \"ID\" = 201"));
    exec(QStringLiteral("UPDATE \"CFGAGVCVIRTUAL\" SET \"VIRTUALUNITID\" = 999 WHERE \"AGVCADJUSTOBJID\" = 20"));
    const QByteArray site2ObjExpected = tableContent(QStringLiteral("AGVCADJUSTOBJ"));
    Q_UNUSED(site2ObjExpected);

    exec(QStringLiteral("UPDATE \"AGVCADJUSTOBJ\" SET \"AGVCADJUSTOBJNAME\" = '站甲被篡改' WHERE \"AGVCADJUSTOBJID\" = 10"));
    exec(QStringLiteral("DELETE FROM \"CFGAGVCUNIT\" WHERE \"ID\" = 101"));
    expect(insert(QStringLiteral("AGVCADJUSTOBJ"), row({{"AGVCADJUSTOBJID", n(19)},
                                                        {"AGVCADJUSTOBJNAME", t("站甲多余对象")},
                                                        {"AGVCSITEID", n(1)}})) &&
               insert(QStringLiteral("CFGAGVCPARAM"), row({{"AGVCADJUSTOBJID", n(19)}, {"SITENAME", t("多余参数")}})) &&
               insert(QStringLiteral("CFGAGVCUNIT"), row({{"ID", n(191)},
                                                          {"AGVCADJUSTOBJID", n(19)},
                                                          {"SEQNO", n(1)},
                                                          {"UNITID", n(9)},
                                                          {"UNITNAME", t("多余机组")}})) &&
               insert(QStringLiteral("CFGAGVCVIRTUAL"), row({{"AGVCADJUSTOBJID", n(19)}, {"VIRTUALUNITID", n(919)}})),
           QStringLiteral("写入厂站 1 待清理的多余 AGVC 对象及 3 张子表"));

    expect(importPackage(g_db, path(QStringLiteral("site.arpdat")), ConflictPolicy::Replace, nullptr, nullptr, &error),
           QStringLiteral("按厂站整表替换：") + error);
    const QByteArray bayContent = tableContent(QStringLiteral("CFGBAY"));
    expect(count(QStringLiteral("CFGBAY")) == 3 && bayContent.contains("站乙改名") && count(QStringLiteral("CFGSITE")) == 2,
           QStringLiteral("只替换厂站 1 的行，厂站 2 的改动还在"));

    const QByteArray objAfter = tableContent(QStringLiteral("AGVCADJUSTOBJ"));
    const QByteArray paramAfter = tableContent(QStringLiteral("CFGAGVCPARAM"));
    const QByteArray unitAfter = tableContent(QStringLiteral("CFGAGVCUNIT"));
    const QByteArray virtAfter = tableContent(QStringLiteral("CFGAGVCVIRTUAL"));
    expect(count(QStringLiteral("AGVCADJUSTOBJ")) == 2 && objAfter.contains("站甲AGVC对象") &&
               objAfter.contains("站乙AGVC改名") && !objAfter.contains("站甲多余对象") &&
               !objAfter.contains("站甲被篡改"),
           QStringLiteral("Replace 后 AGVCADJUSTOBJ 站甲还原、多余对象删除、站乙保留"));
    expect(count(QStringLiteral("CFGAGVCPARAM")) == 2 && paramAfter.contains("合成站甲") &&
               paramAfter.contains("站乙参数改") && !paramAfter.contains("多余参数"),
           QStringLiteral("Replace 后 CFGAGVCPARAM 站甲还原、孤儿参数级联清理、站乙保留"));
    expect(count(QStringLiteral("CFGAGVCUNIT")) == 3 && unitAfter.contains("站甲1号逆变器") &&
               unitAfter.contains("站甲SVG") && unitAfter.contains("站乙机组改") &&
               !unitAfter.contains("多余机组"),
           QStringLiteral("Replace 后 CFGAGVCUNIT 站甲 2 机组（含空 SITEID）完整还原、孤儿机组清理、站乙保留"));
    expect(count(QStringLiteral("CFGAGVCVIRTUAL")) == 2 && virtAfter.contains("901") &&
               virtAfter.contains("999") && !virtAfter.contains("919"),
           QStringLiteral("Replace 后 CFGAGVCVIRTUAL 站甲还原、孤儿虚点清理、站乙保留"));

    // 再验证单站清空后按 Stop 合并导入厂站 1 的 4 张 AGVC 表，另一站 20 号对象完全不受影响。
    exec(QStringLiteral("DELETE FROM \"CFGAGVCVIRTUAL\" WHERE \"AGVCADJUSTOBJID\" = 10"));
    exec(QStringLiteral("DELETE FROM \"CFGAGVCUNIT\" WHERE \"AGVCADJUSTOBJID\" = 10"));
    exec(QStringLiteral("DELETE FROM \"CFGAGVCPARAM\" WHERE \"AGVCADJUSTOBJID\" = 10"));
    exec(QStringLiteral("DELETE FROM \"AGVCADJUSTOBJ\" WHERE \"AGVCADJUSTOBJID\" = 10"));
    expect(importPackage(g_db, path(QStringLiteral("site.arpdat")), ConflictPolicy::Skip, nullptr, nullptr, &error) &&
               count(QStringLiteral("AGVCADJUSTOBJ")) == 2 && count(QStringLiteral("CFGAGVCPARAM")) == 2 &&
               count(QStringLiteral("CFGAGVCUNIT")) == 3 && count(QStringLiteral("CFGAGVCVIRTUAL")) == 2 &&
               tableContent(QStringLiteral("AGVCADJUSTOBJ")).contains("站乙AGVC改名"),
           QStringLiteral("单站缺失后按厂站包合并导入，目标站 4 张 AGVC 表恢复且另一站不受影响：") + error);

    expect(siteScopeTables().contains(QStringLiteral("CFGEQUIP")) && templateScopeTables().size() == 17 &&
               commonScopeTables().size() == 12,
           QStringLiteral("按厂站、模板、公共表的清单"));

    /* MNT-05 回归：按厂站打包且勾选 includeCommon=true 时，按 Replace 导入不得清空公共表（FILECONF）里包外的行。 */
    PackageScope siteWithCommon;
    siteWithCommon.kind = PackageScopeKind::Site;
    siteWithCommon.siteId = 1;
    siteWithCommon.includeCommon = true;
    expect(exportPackage(g_db, path(QStringLiteral("site_common.arpdat")), siteWithCommon, QString(), nullptr, nullptr, &error),
           QStringLiteral("导出厂站 1 + 公共表数据包：") + error);
    expect(insert(QStringLiteral("FILECONF"), row({{"FILEID", n(999)}, {"FILEVERSION", n(1)}, {"FILENAME", t("包外公共文件")}})),
           QStringLiteral("写入包外公共文件 FILEID=999"));
    expect(importPackage(g_db, path(QStringLiteral("site_common.arpdat")), ConflictPolicy::Replace, nullptr, nullptr, &error),
           QStringLiteral("MNT-05：厂站+公共表包按 Replace 导入：") + error);
    expect(tableContent(QStringLiteral("FILECONF")).contains("包外公共文件"),
           QStringLiteral("MNT-05：厂站包附带公共表在 Replace 下降级为覆盖，不误清空包外 FILECONF 行"));
    exec(QStringLiteral("DELETE FROM \"FILECONF\" WHERE \"FILEID\" = 999"));
    exec(QStringLiteral("UPDATE \"CFGBAY\" SET \"BAYNAME\" = '' WHERE \"BAYID\" = 3"));
    exec(QStringLiteral("UPDATE \"AGVCADJUSTOBJ\" SET \"AGVCADJUSTOBJNAME\" = '站乙AGVC对象' WHERE \"AGVCADJUSTOBJID\" = 20"));
    exec(QStringLiteral("UPDATE \"CFGAGVCPARAM\" SET \"SITENAME\" = '合成站乙' WHERE \"AGVCADJUSTOBJID\" = 20"));
    exec(QStringLiteral("UPDATE \"CFGAGVCUNIT\" SET \"UNITNAME\" = '站乙1号风机' WHERE \"ID\" = 201"));
    exec(QStringLiteral("UPDATE \"CFGAGVCVIRTUAL\" SET \"VIRTUALUNITID\" = 902 WHERE \"AGVCADJUSTOBJID\" = 20"));
}

/* 单表 CSV。 */
/* 业务名称：类别合起来正好是全部表，各表只属于一个类别，历史与日志的类别与表目录分组一致。 */
void checkTitles() {
    QStringList seen;
    bool groupsAgree = true;
    for (const TableCategory &category : tableCategories()) {
        for (const QString &table : category.tables) {
            seen.append(table);
            const CatalogTable *spec = findCatalogTable(table);
            groupsAgree = groupsAgree && spec != nullptr && (spec->group == TableGroupHistory) == category.history;
        }
    }
    int count = 0;
    catalogTables(&count);
    QStringList unique = seen;
    unique.removeDuplicates();
    expect(seen.size() == count && unique.size() == count && groupsAgree,
           QStringLiteral("类别覆盖全部 %1 张表、不重复、分组一致（实际 %2）").arg(count).arg(seen.size()));
    expect(tableTitle(QStringLiteral("CFGEQUIP")) == QStringLiteral("一次设备") &&
               tableTitle(QStringLiteral("CFGWFRULE")) == QStringLiteral("五防与操作票") &&
               titledConfigTables().contains(QStringLiteral("RTANALOG")) &&
               !titledConfigTables().contains(QStringLiteral("HTCOSLOG")),
           QStringLiteral("表的业务名称"));
}

void checkCsv() {
    QString error;
    const QByteArray before = tableContent(QStringLiteral("FILECONF"));
    const QByteArray bays = tableContent(QStringLiteral("CFGBAY"));
    ArchiveSummary summary;
    expect(exportTableCsv(g_db, QStringLiteral("FILECONF"), path(QStringLiteral("f.csv")), &summary, &error) &&
               summary.rows == 4,
           QStringLiteral("导出 CSV：") + error);
    expect(exportTableCsv(g_db, QStringLiteral("CFGBAY"), path(QStringLiteral("b.csv")), &summary, &error),
           QStringLiteral("导出间隔 CSV：") + error);
    const QByteArray csv = readAll(path(QStringLiteral("f.csv")));
    expect(csv.startsWith("\xEF\xBB\xBF") && csv.contains("base64:") && csv.contains("FILEID,FILEVERSION"),
           QStringLiteral("CSV 带 BOM、原列名、base64 二进制"));
    exec(QStringLiteral("DELETE FROM \"FILECONF\""));
    exec(QStringLiteral("DELETE FROM \"CFGBAY\""));
    ImportPreview preview;
    expect(previewTableCsv(g_db, QStringLiteral("FILECONF"), path(QStringLiteral("f.csv")), &preview, &error) &&
               preview.valid() && preview.tables.first().newRows == 4,
           QStringLiteral("CSV 预览：") + error);
    expect(importTableCsv(g_db, QStringLiteral("FILECONF"), path(QStringLiteral("f.csv")), ConflictPolicy::Stop, nullptr,
                          nullptr, &error) &&
               importTableCsv(g_db, QStringLiteral("CFGBAY"), path(QStringLiteral("b.csv")), ConflictPolicy::Stop, nullptr,
                              nullptr, &error),
           QStringLiteral("CSV 导入：") + error);
    expect(tableContent(QStringLiteral("FILECONF")) == before && tableContent(QStringLiteral("CFGBAY")) == bays,
           QStringLiteral("CSV 往返逐行一致（二进制、NULL 与空串、逗号引号换行）"));

    writeAll(path(QStringLiteral("gbk.csv")), QByteArray("SITEID,SITENAME,SITETYPE\r\n5,\xB2\xE2\xCA\xD4,1\r\n"));
    expect(!previewTableCsv(g_db, QStringLiteral("CFGSITE"), path(QStringLiteral("gbk.csv")), &preview, &error) &&
               error.contains(QStringLiteral("UTF-8")),
           QStringLiteral("不是 UTF-8 的文件被拒绝：") + error);
    writeAll(path(QStringLiteral("bad.csv")), QByteArray("SITEID,SITENAME,SITETYPE\n5,站,abc\n6,,1\n"));
    expect(previewTableCsv(g_db, QStringLiteral("CFGSITE"), path(QStringLiteral("bad.csv")), &preview, &error) &&
               !preview.valid() && preview.tables.first().problemCount == 2,
           QStringLiteral("预览列出不是数值、不能为空两处问题"));
    const QByteArray sites = tableContent(QStringLiteral("CFGSITE"));
    expect(!importTableCsv(g_db, QStringLiteral("CFGSITE"), path(QStringLiteral("bad.csv")), ConflictPolicy::Skip, nullptr,
                           nullptr, &error) &&
               tableContent(QStringLiteral("CFGSITE")) == sites,
           QStringLiteral("校验不过时不导入，库不动：") + error);
    writeAll(path(QStringLiteral("col.csv")), QByteArray("SITEID,NO_SUCH_COLUMN\n5,x\n"));
    expect(!previewTableCsv(g_db, QStringLiteral("CFGSITE"), path(QStringLiteral("col.csv")), &preview, &error),
           QStringLiteral("表里没有的列被拒绝"));

    /* MNT-05 / MNT-06 回归：CSV 内同主键重复行在导入时必须被拒绝，非法 base64:!!! 二进制字段必须报错拒绝。 */
    writeAll(path(QStringLiteral("dup_pk.csv")),
             QByteArray("SITEID,SITENAME,SITETYPE\n77,重复站甲,1\n77,重复站乙,1\n"));
    expect(!importTableCsv(g_db, QStringLiteral("CFGSITE"), path(QStringLiteral("dup_pk.csv")),
                           ConflictPolicy::Overwrite, nullptr, nullptr, &error) &&
               tableContent(QStringLiteral("CFGSITE")) == sites,
           QStringLiteral("MNT-05：拒绝导入包含重复主键的 CSV：") + error);
    writeAll(path(QStringLiteral("bad_b64.csv")),
             QByteArray("FILEID,FILEVERSION,FILENAME,FILECONTENT\n888,1,坏二进制,base64:!!!\n"));
    expect(previewTableCsv(g_db, QStringLiteral("FILECONF"), path(QStringLiteral("bad_b64.csv")), &preview, &error) &&
               !preview.valid() && preview.tables.first().problemCount == 1 &&
               !importTableCsv(g_db, QStringLiteral("FILECONF"), path(QStringLiteral("bad_b64.csv")),
                               ConflictPolicy::Overwrite, nullptr, nullptr, &error),
           QStringLiteral("MNT-06：非法 base64 二进制在预览标记问题且导入时报错拒绝：") + error);
}

int run(const QString &driver, const QString &schema) {
    QTemporaryDir dir;
    if (!dir.isValid()) {
        std::fprintf(stderr, "%s: 无法创建临时目录\n", kProgram);
        return 1;
    }
    g_dir = dir.path();
    const QString ini = path(QStringLiteral("archive.ini"));
    writeAll(ini, QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                      .arg(driver, path(QStringLiteral("archive.sqlite")))
                      .toUtf8());
    arp::db::Database db;
    g_db = &db;
    QString error;
    if (!db.loadFromIni(ini, &error) || !db.open(&error) || !db.execScript(schema, nullptr, &error)) {
        std::fprintf(stderr, "%s: 建库失败: %s\n", kProgram, error.toUtf8().constData());
        return 1;
    }
    int tableCount = 0;
    catalogTables(&tableCount);
    expect(tableCount == 142 && catalogSchemaVersion().size() == 64, QStringLiteral("表目录 142 张表，结构版本 64 位"));
    expect(fillData(), QStringLiteral("写合成数据"));
    checkBackupRestore();
    checkHistoryScope();
    checkRollback();
    checkDamagedFiles();
    checkPackage();
    checkSiteScope();
    checkCsv();
    checkTitles();
    db.close();
    g_db = nullptr;
    if (g_failures > 0) {
        std::fprintf(stderr, "%s: %d 项失败，共 %d 项\n", kProgram, g_failures, g_checks);
        return 1;
    }
    std::printf("%s: %d 项核对通过\n", kProgram, g_checks);
    return 0;
}

}  // namespace

int main(int argc, char **argv) {
    arp::core::Cli cli(kProgram,
                       "用法：arp_dbmaint_archive_check <SQLite 驱动> <01_schema.sql>\n"
                       "在临时 SQLite 库上核对导入、导出、备份、恢复。");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (cli.positional().size() != 2) {
        std::fprintf(stderr, "%s: 需要 2 个参数，用 --help 查看用法\n", kProgram);
        return arp::core::kExitUsage;
    }
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    return run(args.at(args.size() - 2), args.at(args.size() - 1));
}
