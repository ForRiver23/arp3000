#include "db_self_check.h"

#include "arp/db/database.h"
#include "sample_data.h"
#include "schema.h"
#include "store.h"
#include "studio_window.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QIODevice>
#include <QString>

#include <cstdio>

namespace arp {
namespace studio {

namespace {

/* 合成测试数据：站名、主机值都是虚构的，只写进临时 SQLite 库。 */

int failWith(const QString& text) {
    std::fprintf(stderr, "DB_SELF_CHECK_FAIL %s\n", text.toUtf8().constData());
    return 1;
}

int rowIndexOf(const StudioStore& store, const QString& table, const QString& column, const QString& id) {
    const int count = store.rowCount(table);
    for (int row = 0; row < count; ++row) {
        if (store.cell(table, row, column) == id) {
            return row;
        }
    }
    return -1;
}

/* 逐表逐格比较两份缓存，返回第一处不同的位置；相同返回空串。 */
QString firstDifference(const StudioStore& left, const StudioStore& right) {
    const QVector<TableDef>& tables = studioTables();
    for (int t = 0; t < tables.size(); ++t) {
        const TableDef& def = tables.at(t);
        if (left.rowCount(def.name) != right.rowCount(def.name)) {
            return QString::fromLatin1("%1 行数").arg(def.name);
        }
        const int rows = left.rowCount(def.name);
        for (int row = 0; row < rows; ++row) {
            for (int c = 0; c < def.columns.size(); ++c) {
                if (left.cell(def.name, row, c) != right.cell(def.name, row, c)) {
                    return QString::fromLatin1("%1 第 %2 行 %3")
                        .arg(def.name)
                        .arg(row)
                        .arg(def.columns.at(c).name);
                }
            }
        }
    }
    return QString();
}

/* 建库、写示例、读回、增删改、重复主键、外部写入、互换主备，每一步都从库里重新读一遍核对。 */
int runChecks(const QString& iniPath, const QString& schemaPath, QString* failure) {
    QString error;
    {
        arp::db::Database builder;
        int statements = 0;
        if (!builder.loadFromIni(iniPath, &error) || !builder.open(&error)
            || !builder.execScript(schemaPath, &statements, &error)) {
            *failure = QString::fromUtf8("建库失败: ") + error;
            return 1;
        }
        builder.close();
    }

    StudioStore store;
    if (!store.connectDb(iniPath, &error)) {
        *failure = QString::fromUtf8("接库失败: ") + error;
        return 1;
    }
    if (!store.dbBacked() || store.rowCount(QLatin1String("CFGSITE")) != 0) {
        *failure = QString::fromUtf8("新库应为空且处于接库状态");
        return 1;
    }
    if (!fillSampleData(&store, &error)) {
        *failure = QString::fromUtf8("示例数据写库失败: ") + error;
        return 1;
    }
    if (store.rowCount(QLatin1String("CFGSITE")) < 1) {
        *failure = QString::fromUtf8("示例数据没有写入厂站");
        return 1;
    }

    StudioStore reopened;
    if (!reopened.connectDb(iniPath, &error)) {
        *failure = QString::fromUtf8("重新接库失败: ") + error;
        return 1;
    }
    const QString diff = firstDifference(store, reopened);
    if (!diff.isEmpty()) {
        *failure = QString::fromUtf8("读回的数据与写入时不一致: ") + diff;
        return 1;
    }

    const QString site = QLatin1String("CFGSITE");
    const QString pk = QLatin1String("SITEID");
    const QString nameColumn = QLatin1String("SITENAME");
    /* 带库配置启动的窗口：接库后界面的数据源就是这个库，行数应与直接接库一致。 */
    StudioWindow window(iniPath);
    if (!window.dbConnectError().isEmpty() || window.store() == nullptr || !window.store()->dbBacked()
        || window.store()->rowCount(site) != reopened.rowCount(site)) {
        *failure = QString::fromUtf8("带库配置启动的窗口没有用到库里的数据");
        return 1;
    }

    const int before = reopened.rowCount(site);
    QVector<QString> row = reopened.blankRow(site);
    const QString newId = reopened.suggestId(site);
    row[reopened.columnIndex(site, pk)] = newId;
    row[reopened.columnIndex(site, nameColumn)] = QString::fromUtf8("合成测试站二");
    row[reopened.columnIndex(site, QLatin1String("SITETYPE"))] = QLatin1String("0");
    if (!reopened.insertRow(site, row, &error)) {
        *failure = QString::fromUtf8("新增厂站失败: ") + error;
        return 1;
    }
    if (reopened.insertRow(site, row, &error)) {
        *failure = QString::fromUtf8("重复主键没有被拒绝");
        return 1;
    }

    StudioStore afterInsert;
    if (!afterInsert.connectDb(iniPath, &error) || afterInsert.rowCount(site) != before + 1) {
        *failure = QString::fromUtf8("新增没有写进库");
        return 1;
    }
    int index = rowIndexOf(afterInsert, site, pk, newId);
    if (index < 0) {
        *failure = QString::fromUtf8("库里找不到新增的厂站");
        return 1;
    }
    QVector<QString> changed = afterInsert.row(site, index);
    changed[afterInsert.columnIndex(site, nameColumn)] = QString::fromUtf8("合成测试站三");
    if (!afterInsert.updateRow(site, index, changed, &error)) {
        *failure = QString::fromUtf8("修改厂站失败: ") + error;
        return 1;
    }

    StudioStore afterUpdate;
    if (!afterUpdate.connectDb(iniPath, &error)) {
        *failure = QString::fromUtf8("修改后重新接库失败: ") + error;
        return 1;
    }
    index = rowIndexOf(afterUpdate, site, pk, newId);
    if (index < 0 || afterUpdate.cell(site, index, nameColumn) != QString::fromUtf8("合成测试站三")) {
        *failure = QString::fromUtf8("修改没有写进库");
        return 1;
    }
    if (afterUpdate.externalAddRow(site) != -1 || afterUpdate.externalSetCell(site, 0, nameColumn, QLatin1String("x")) != -1) {
        *failure = QString::fromUtf8("接库后外部模块的写入应被拒绝");
        return 1;
    }
    if (!afterUpdate.removeRow(site, index, &error)) {
        *failure = QString::fromUtf8("删除厂站失败: ") + error;
        return 1;
    }

    StudioStore afterRemove;
    if (!afterRemove.connectDb(iniPath, &error) || afterRemove.rowCount(site) != before
        || rowIndexOf(afterRemove, site, pk, newId) >= 0) {
        *failure = QString::fromUtf8("删除没有写进库");
        return 1;
    }

    if (afterRemove.rowCount(QLatin1String("RTNODEINFO")) >= 2) {
        const QString node = QLatin1String("RTNODEINFO");
        const QString role = QLatin1String("HOSTSLAVEPROP");
        const QString hostBefore = afterRemove.cell(node, 0, role);
        const QString peerBefore = afterRemove.cell(node, 1, role);
        if (!afterRemove.swapHostSlave(0, &error)) {
            *failure = QString::fromUtf8("互换主备失败: ") + error;
            return 1;
        }
        StudioStore afterSwap;
        if (!afterSwap.connectDb(iniPath, &error)
            || afterSwap.cell(node, 0, role) != peerBefore
            || afterSwap.cell(node, 1, role) != hostBefore) {
            *failure = QString::fromUtf8("互换主备没有写进库");
            return 1;
        }
    }
    return 0;
}

}  // namespace

int runStudioDbSelfCheck(const QString& driverPath, const QString& schemaPath) {
    const QString base = QDir::tempPath() + QLatin1String("/arp-studio-db-")
        + QString::number(QCoreApplication::applicationPid());
    const QString dbPath = base + QLatin1String(".db");
    const QString iniPath = base + QLatin1String(".ini");
    QFile::remove(dbPath);
    QFile::remove(iniPath);

    QFile ini(iniPath);
    if (!ini.open(QIODevice::WriteOnly)) {
        return failWith(QString::fromUtf8("无法写入临时配置"));
    }
    ini.write(QString::fromLatin1("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                  .arg(driverPath, dbPath)
                  .toUtf8());
    ini.close();

    QString failure;
    const int code = runChecks(iniPath, schemaPath, &failure);
    QFile::remove(dbPath);
    QFile::remove(iniPath);
    if (code != 0) {
        return failWith(failure);
    }
    std::printf("DB_SELF_CHECK_OK\n");
    return 0;
}

}  // namespace studio
}  // namespace arp

