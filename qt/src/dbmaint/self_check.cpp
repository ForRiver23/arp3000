#include "self_check.h"

#include "demo_data.h"
#include "dbmaint_hooks.h"
#include "dbmaint_schema.h"
#include "dbmaint_service.h"
#include "dbmaint_sql.h"
#include "dbmaint_text.h"
#include "dbmaint_style.h"
#include "dbmaint_window.h"
#include "dbmaint_worker.h"

#include <QAtomicInt>
#include <QApplication>
#include <QCoreApplication>
#include <QDate>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QMetaObject>
#include <QMetaType>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QTreeWidget>
#include <QVector>

#include <cstdio>

namespace arp {
namespace dbmaint {

namespace {

int g_failed = 0;

void expect(bool ok, const char *name)
{
    if (!ok) {
        std::fprintf(stderr, "失败: %s\n", name);
        ++g_failed;
    }
}

bool findCleanupItem(const CleanupPlan &plan, const char *table, CleanupItem *item)
{
    for (int i = 0; i < plan.items.size(); ++i) {
        if (plan.items.at(i).table == QLatin1String(table)) {
            if (item != 0) {
                *item = plan.items.at(i);
            }
            return true;
        }
    }
    return false;
}

QString writeTemp(const QString &contents, QString *errorMessage)
{
    QTemporaryFile file(QDir::tempPath() + QString::fromLatin1("/arp-dbmaint-XXXXXX.ini"));
    file.setAutoRemove(false);
    if (!file.open()) {
        if (errorMessage != 0) {
            *errorMessage = trLine("无法写入临时文件");
        }
        return QString();
    }
    const QString path = file.fileName();
    QTextStream out(&file);
    out.setCodec("UTF-8");
    out << contents;
    out.flush();
    file.close();
    return path;
}

/* 单值查询，失败返回 -1。 */
int scalarInt(Session *session, const QString &sql)
{
    SqlResult result;
    QString error;
    if (!collectQuery(session, sql, &result, 1, &error) || result.rows.isEmpty()
        || result.rows.at(0).isEmpty()) {
        return -1;
    }
    return result.rows.at(0).at(0).text.toInt();
}

int rowCountOf(Session *session, const char *table)
{
    return scalarInt(session, countStatement(QString::fromLatin1(table), QString()));
}

/* 步骤失败时把错误文本打到 stderr，再记一项失败。 */
bool step(bool ok, const char *name, const QString &error)
{
    if (!ok && !error.isEmpty()) {
        std::fprintf(stderr, "%s\n", error.toUtf8().constData());
    }
    expect(ok, name);
    return ok;
}

} // namespace

int runSelfCheck()
{
    qRegisterMetaType<QVector<QStringList> >("QVector<QStringList>");
    int tableCount = 0;
    const TableSpec *tables = allTables(&tableCount);
    expect(tableCount > 0, "目录里有表");
    for (int i = 0; i < tableCount; ++i) {
        const QString title = tableTitle(tables[i]);
        expect(!title.isEmpty() && title != QLatin1String(tables[i].sqlName), "表题不是库表名");
        for (int c = 0; c < tables[i].columnCount; ++c) {
            const QString header = columnHeader(tables[i].columns[c]);
            const QString key = QString::fromLatin1(tables[i].columns[c].sqlName);
            expect(!header.isEmpty() && header.compare(key, Qt::CaseInsensitive) != 0, "表头不是列名");
        }
    }
    int cleanupCount = 0;
    const CleanupSpec *cleanup = cleanupSpecs(&cleanupCount);
    expect(cleanupCount > 0, "清理目录不为空");
    for (int i = 0; i < cleanupCount; ++i) {
        const QString title = cleanupTitle(cleanup[i]);
        expect(!title.isEmpty() && title != QLatin1String(cleanup[i].table), "清理名称不是库表名");
        expect(isKnownTable(QString::fromLatin1(cleanup[i].table)), "清理表在目录中");
    }

    MemorySession session;
    QString error;
    expect(seedDemo(&session, &error), "内存示例数据");
    if (!error.isEmpty() && g_failed > 0) {
        std::fprintf(stderr, "%s\n", error.toUtf8().constData());
    }
    expect(session.exec(QString::fromLatin1("DELETE FROM \"CFGSITE\""), &error) == false, "拒绝无条件删除");
    expect(session.rowCount(QString::fromLatin1("CFGSITE")) == 1, "厂站行还在");
    expect(session.exec(QString::fromLatin1("DELETE FROM \"NO_SUCH_TABLE\" WHERE \"ID\" = 1"), &error) == false,
           "拒绝未知表");

    UpgradeView upgrade;
    expect(loadUpgrade(&session, &upgrade, &error), "读取版本");
    expect(upgrade.hasSys && upgrade.cfgVersion == QLatin1String("3"), "配置版本是 3");
    expect(upgrade.version == QLatin1String("7"), "版本号是 7");
    expect(upgrade.years == QLatin1String("2"), "保存年限是 2");
    expect(writeCfgVersion(&session, upgrade.sysId, QString::fromLatin1("9"),
                           QString::fromLatin1("2026-11-09 09:30:00"), &error),
           "写回配置版本");
    UpgradeView after;
    expect(loadUpgrade(&session, &after, &error), "再次读取版本");
    expect(after.cfgVersion == QLatin1String("9"), "配置版本已更新");
    expect(after.updateTime == QLatin1String("2026-11-09 09:30:00"), "更新时间已写入");
    expect(after.version == QLatin1String("7"), "版本号列没有被改");
    expect(writeCfgVersion(&session, upgrade.sysId, QString::fromLatin1("abc"),
                           QString::fromLatin1("2026-11-09 09:30:00"), &error) == false,
           "拒绝非数字配置版本");

    CleanupPlan plan;
    expect(previewCleanup(&session, QDate(2026, 11, 9), &plan, &error), "清理预览");
    expect(plan.canDelete, "允许按年限清理");
    expect(plan.cutoff == QLatin1String("2024-11-09 00:00:00"), "截止日期");
    CleanupItem dayData;
    CleanupItem signs;
    CleanupItem indexLog;
    CleanupItem cosLog;
    CleanupItem catalog;
    expect(findCleanupItem(plan, "HTDAYSTORE_DATA", &dayData) && dayData.deleteCount == 1, "日存储数据待清理 1 行");
    expect(findCleanupItem(plan, "HISSIGNDATA", &signs) && signs.deleteCount == 1, "已结束挂牌待清理 1 行");
    expect(findCleanupItem(plan, "CFGMODIFYINDEXLOG", &indexLog) && indexLog.deleteCount == 1, "不保存的修改索引待清理");
    expect(findCleanupItem(plan, "HTCOSLOG", &cosLog) && cosLog.deleteCount == 1, "旧变位待清理");
    expect(findCleanupItem(plan, "HTDAYSTORE", &catalog) && !catalog.selectable && catalog.totalCount == 1,
           "日存储定义只预览");
    QStringList toDelete;
    toDelete << QString::fromLatin1("HTDAYSTORE_DATA") << QString::fromLatin1("HISSIGNDATA")
             << QString::fromLatin1("CFGMODIFYINDEXLOG") << QString::fromLatin1("HTCOSLOG");
    QString summary;
    expect(runCleanup(&session, plan, toDelete, 0, &summary, &error), "执行清理");
    expect(session.rowCount(QString::fromLatin1("HTDAYSTORE_DATA")) == 1, "新日存储数据保留");
    expect(session.rowCount(QString::fromLatin1("HISSIGNDATA")) == 1, "未结束挂牌保留");
    expect(session.rowCount(QString::fromLatin1("CFGMODIFYINDEXLOG")) == 1, "保存历史的索引保留");
    expect(session.rowCount(QString::fromLatin1("HTCOSLOG")) == 1, "新变位保留");
    expect(session.rowCount(QString::fromLatin1("HTDAYSTORE")) == 1, "日存储定义保留");
    SqlResult kept;
    expect(collectQuery(&session,
                        QString::fromLatin1("SELECT \"ID\", \"SAVEHISTORY\" FROM \"CFGMODIFYINDEXLOG\""),
                        &kept, 5, &error),
           "读取保留的修改索引");
    expect(kept.rows.size() == 1 && !kept.rows.at(0).at(1).isNull && kept.rows.at(0).at(1).text == QLatin1String("1"),
           "保留行的保存历史为 1");

    SqlResult history;
    int historyTotal = 0;
    expect(loadHistory(&session, QString::fromLatin1("HTUSERLOG"), &history, &historyTotal, &error), "读取用户日志");
    expect(historyTotal == 1 && history.columns.contains(QString::fromLatin1("USERNAME")), "用户日志列仍是原列名");
    const TableSpec *userLog = findTable(QString::fromLatin1("HTUSERLOG"));
    expect(userLog != 0 && columnHeader(*findColumn(*userLog, QString::fromLatin1("USERNAME"))) == trLine("用户名"),
           "用户名表头是中文");
    expect(loadHistory(&session, QString::fromLatin1("HTCOSLOG"), &history, &historyTotal, &error), "读取遥信变位记录");
    expect(historyTotal == 1 && history.columns.contains(QString::fromLatin1("YXNAME")), "变位记录仍绑原列名");
    const TableSpec *cosTable = findTable(QString::fromLatin1("HTCOSLOG"));
    expect(cosTable != 0 && (cosTable->role & TableRoleHistory) != 0, "变位记录出现在历史页");
    expect(cosTable != 0 && findColumn(*cosTable, QString::fromLatin1("YXNAME")) != 0
               && columnHeader(*findColumn(*cosTable, QString::fromLatin1("YXNAME"))) == trLine("遥信名称"),
           "遥信名称表头是中文");
    expect(loadHistory(&session, QString::fromLatin1("RTMODIFYONLINE"), &history, &historyTotal, &error),
           "读取在线改库记录");
    expect(historyTotal == 1 && history.columns.contains(QString::fromLatin1("MODIFYTIME")), "在线改库记录可查看");
    int cleanCount = 0;
    const CleanupSpec *clean = cleanupSpecs(&cleanCount);
    bool onlineCleaned = false;
    for (int i = 0; i < cleanCount; ++i) {
        if (QLatin1String(clean[i].table) == QLatin1String("RTMODIFYONLINE")) {
            onlineCleaned = true;
        }
    }
    expect(!onlineCleaned, "在线改库记录不按年限删除");

    MemorySession gapSession;
    expect(seedDemo(&gapSession, &error), "回调桩示例数据");
    const int sitesBefore = gapSession.rowCount(QString::fromLatin1("CFGSITE"));
    const int jobsBefore = gapSession.rowCount(QString::fromLatin1("ISA300BAK"));
    SchemaGapHooks gap;
    QStringList columns;
    columns << QString::fromLatin1("SITEID") << QString::fromLatin1("SITENAME") << QString::fromLatin1("SITETYPE");
    QVector<SqlValue> oneRow;
    oneRow << SqlValue::fromText(QString::fromLatin1("8")) << SqlValue::fromText(trLine("另一示例"))
           << SqlValue::fromText(QString::fromLatin1("0"));
    QVector<QVector<SqlValue> > rows;
    rows.append(oneRow);
    expect(gap.importRows(&gapSession, QString::fromLatin1("CFGSITE"), columns, rows, 0, &summary, &error),
           "导入回调桩返回");
    expect(summary.contains(trLine("暂不可用")), "导入说明是回调桩");
    expect(gapSession.rowCount(QString::fromLatin1("CFGSITE")) == sitesBefore, "导入回调桩不写库");
    expect(gap.backup(&gapSession, QString(), 0, &summary, &error), "备份回调桩返回");
    expect(summary.contains(trLine("暂不可用")), "备份说明是回调桩");
    expect(gap.restore(&gapSession, QString(), 0, &summary, &error), "恢复回调桩返回");
    expect(gapSession.rowCount(QString::fromLatin1("ISA300BAK")) == jobsBefore, "备份回调桩不写作业表");

    ConfigTableHooks configHooks;
    expect(configHooks.backupModeLabel().contains(trLine("暂不可用")),
           "写入配置表时备份仍是回调桩");
    const int jobsAtExport = session.rowCount(QString::fromLatin1("ISA300BAK"));
    expect(configHooks.backup(&session, QString(), 0, &summary, &error), "配置表钩子的备份回调");
    expect(summary.contains(trLine("暂不可用")) &&
               session.rowCount(QString::fromLatin1("ISA300BAK")) == jobsAtExport,
           "配置表钩子不写备份表");
    /* 导出文件放在本次运行独有的临时目录里，多个工作树同时跑自检不会互相覆盖。 */
    QTemporaryDir csvDir;
    expect(csvDir.isValid(), "建导出用的临时目录");
    const QString csvPath = csvDir.filePath(QString::fromLatin1("site.csv"));
    expect(configHooks.exportTable(&session, QString::fromLatin1("CFGSITE"), csvPath, 0, &summary, &error),
           "导出已有厂站表");
    QString csvText;
    expect(readTextFile(csvPath, &csvText, &error), "读回导出文件");
    expect(csvText.contains(QString::fromLatin1("SITEID")) && csvText.contains(trLine("示例厂站")),
           "导出文件含原列名和示例厂站");
    QFile extra(csvPath);
    expect(extra.open(QIODevice::WriteOnly | QIODevice::Truncate), "重写导入文件");
    extra.write("SITEID,SITENAME,SITETYPE\n9,示例厂站二,0\n");
    extra.close();
    QStringList importColumns;
    QVector<QVector<SqlValue> > importRows;
    expect(loadTableRows(QString::fromUtf8("SITEID,SITENAME,SITETYPE\n9,示例厂站二,0\n"),
                         QString::fromLatin1("CFGSITE"), &importColumns, &importRows, &error),
           "解析导入文件");
    expect(configHooks.importRows(&session, QString::fromLatin1("CFGSITE"), importColumns, importRows, 0, &summary,
                                  &error),
           "导入已有厂站表");
    expect(session.rowCount(QString::fromLatin1("CFGSITE")) == 2, "厂站增加一行");
    expect(configHooks.importRows(&session, QString::fromLatin1("CFGSITE"), importColumns, importRows, 0, &summary,
                                  &error) == false,
           "主键重复被拒绝");

    const QByteArray savedPassword = qgetenv("ARP_DB_PASSWORD");
    qunsetenv("ARP_DB_PASSWORD");
    LibrarySession library;
    const QString badPassword = writeTemp(QString::fromLatin1(
                                              "driver=mysql\nlibrary=arp_db_mysql\nhost=\nport=0\ndatabase=\nuser=\npassword=secret-value\n"),
                                          &error);
    expect(library.loadIni(badPassword, &error) == false, "拒绝把口令写进配置");
    expect(!error.contains(QString::fromLatin1("secret-value")), "错误信息不带回口令");
    const QString badEnv = writeTemp(QString::fromLatin1(
                                         "driver=mysql\nlibrary=arp_db_mysql\nhost=\nport=0\ndatabase=\nuser=\npassword_env=OTHER_PASSWORD\n"),
                                     &error);
    expect(library.loadIni(badEnv, &error) == false, "拒绝其他口令环境变量");
    const QString goodIni = writeTemp(
        QString::fromLatin1(
            "driver=mysql\nlibrary=arp_db_mysql\nhost=\nport=0\ndatabase=\nuser=\npassword_env=ARP_DB_PASSWORD\n"),
        &error);
    expect(library.loadIni(goodIni, &error), "读取空主机配置");
    expect(library.host().isEmpty(), "主机保持为空");
    expect(library.open(&error) == false, "没有口令环境变量时拒绝打开");
    expect(error.contains(QString::fromLatin1("ARP_DB_PASSWORD")), "提示指定的环境变量");
    qputenv("ARP_DB_PASSWORD", QByteArray("should-not-leak"));
    LibrarySession missing;
    const QString missingIni = writeTemp(QString::fromLatin1(
                                             "driver=mysql\nlibrary=/tmp/arp-dbmaint-missing-driver\nhost=\nport=0\ndatabase=\nuser=\npassword_env=ARP_DB_PASSWORD\n"),
                                         &error);
    expect(missing.loadIni(missingIni, &error), "读取缺失驱动配置");
    expect(missing.open(&error) == false, "缺失驱动时打开失败");
    expect(!error.contains(QString::fromLatin1("should-not-leak")), "打开失败不带回口令");
    if (savedPassword.isEmpty()) {
        qunsetenv("ARP_DB_PASSWORD");
    } else {
        qputenv("ARP_DB_PASSWORD", savedPassword);
    }
    QFile::remove(badPassword);
    QFile::remove(badEnv);
    QFile::remove(goodIni);
    QFile::remove(missingIni);

    QAtomicInt cancel;
    ConfigTableHooks workerHooks;
    MemorySession workerSession;
    expect(seedDemo(&workerSession, &error), "工作线程示例数据");
    TaskWorker worker(&cancel);
    worker.setSession(&workerSession);
    worker.setHooks(&workerHooks);
    bool workerOk = false;
    QEventLoop loop;
    QObject holder;
    QObject::connect(&worker, &TaskWorker::upgradeReady, &holder, [&workerOk, &loop](const QStringList &fields) {
        workerOk = fields.value(2) == QLatin1String("3") && fields.value(4) == QLatin1String("7");
        loop.quit();
    });
    QObject::connect(&worker, &TaskWorker::taskFailed, &holder,
                     [&loop](const QString &, const QString &message) {
                         std::fprintf(stderr, "工作线程失败: %s\n", message.toUtf8().constData());
                         loop.quit();
                     });
    QThread thread;
    worker.moveToThread(&thread);
    thread.start();
    QTimer::singleShot(3000, &loop, &QEventLoop::quit);
    QMetaObject::invokeMethod(&worker, "reloadUpgrade", Qt::QueuedConnection);
    loop.exec();
    thread.quit();
    thread.wait();
    expect(workerOk, "工作线程读到配置版本");

    DbMaintWindow window;
    window.resize(1280, 800);
    window.show();
    QApplication::processEvents();
    QSplitter *split = window.findChild<QSplitter *>();
    QTreeWidget *tree = window.findChild<QTreeWidget *>();
    QScrollArea *shell = window.findChild<QScrollArea *>();
    expect(split != 0 && tree != 0 && shell != 0, "维护窗有侧栏和滚动区");
    const QList<int> wide = split == 0 ? QList<int>() : split->sizes();
    const int labelWidth = DbMaintStyle::textWidth(QString::fromUtf8("配置库导入"));
    expect(wide.size() == 2 && wide.at(0) >= labelWidth && wide.at(0) < wide.at(1), "侧栏窄于主区且中文放得下");
    expect(shell != 0 && shell->horizontalScrollBar()->maximum() == shell->horizontalScrollBar()->minimum()
               && shell->verticalScrollBar()->maximum() == shell->verticalScrollBar()->minimum(),
           "默认大小不用外壳滚动");
    QStackedWidget *stack = window.findChild<QStackedWidget *>();
    QScrollArea *pageScroll = stack == 0 ? 0 : qobject_cast<QScrollArea *>(stack->currentWidget());
    expect(pageScroll != 0 && pageScroll->verticalScrollBar()->maximum() == pageScroll->verticalScrollBar()->minimum(),
           "默认高度表格主区不用整页滚动");
    window.resize(640, 260);
    QApplication::processEvents();
    expect(window.height() <= 260, "窗口可以缩到内容以下");
    /* 缩小后内容不能被截掉：外壳或当前页自己的滚动区总有一个能纵向滚动。去掉样式表后控件的最小高度
     * 按字体量，外壳的内容能缩得更矮，多出来的由页内滚动区接住。 */
    const bool shellScrolls =
        shell != 0 && shell->verticalScrollBar()->maximum() > shell->verticalScrollBar()->minimum();
    const bool pageScrolls =
        pageScroll != 0 && pageScroll->verticalScrollBar()->maximum() > pageScroll->verticalScrollBar()->minimum();
    expect(shellScrolls || pageScrolls, "缩小窗口后可以纵向滚动");
    QPushButton *toggle = 0;
    const QList<QPushButton *> buttons = window.findChildren<QPushButton *>();
    for (int i = 0; i < buttons.size(); ++i) {
        if (buttons.at(i)->text() == QString::fromUtf8("折叠导航")) {
            toggle = buttons.at(i);
        }
    }
    expect(toggle != 0, "有折叠导航");
    if (toggle != 0 && split != 0) {
        toggle->click();
        QApplication::processEvents();
        expect(split->sizes().value(0) == 0, "侧栏可以折叠");
        expect(toggle->text() == QString::fromUtf8("展开导航"), "折叠后按钮改成展开");
        toggle->click();
        QApplication::processEvents();
        expect(split->sizes().value(0) >= labelWidth, "展开后中文导航还在");
    }

    if (g_failed == 0) {
        std::printf("自检通过\n");
        return 0;
    }
    std::fprintf(stderr, "自检失败 %d 项\n", g_failed);
    return 1;
}

int runSqliteSelfCheck(const QString &driverPath, const QString &schemaPath)
{
    /* 临时库放在本次运行独有的临时目录里，目录随对象删掉。 */
    QTemporaryDir dbDir;
    if (!step(dbDir.isValid(), "建临时库目录", QString())) {
        return 1;
    }
    const QString dbPath = dbDir.filePath(QString::fromLatin1("dbmaint.sqlite"));
    QString error;
    const QString ini = writeTemp(QString::fromLatin1(
                                      "driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                                      .arg(driverPath, dbPath),
                                  &error);
    LibrarySession library;
    const bool opened = !ini.isEmpty() && library.loadIni(ini, &error) && library.open(&error);
    if (!step(opened, "SQLite 打开连接", error)) {
        QFile::remove(ini);
        return 1;
    }
    expect(library.dialect() == SqlDialectSqlite, "SQLite 连接使用 SQLite 方言");
    step(library.execScript(schemaPath, &error), "执行 SQLite 建库脚本", error);
    expect(scalarInt(&library, QString::fromLatin1("SELECT COUNT(*) FROM sqlite_master WHERE type = 'table'"))
               == 139,
           "建库后有 139 张表");
    expect(scalarInt(&library, QString::fromLatin1("SELECT COUNT(*) FROM sqlite_master WHERE type = 'view'"))
               == 2,
           "建库后有 2 个视图");
    step(seedDemo(&library, &error), "SQLite 示例数据", error);
    expect(rowCountOf(&library, "CFGSITE") == 1, "SQLite 厂站行");
    expect(rowCountOf(&library, "HTDAYSTORE_DATA") == 2, "SQLite 日存储数据两行");

    UpgradeView upgrade;
    step(loadUpgrade(&library, &upgrade, &error), "SQLite 读取版本", error);
    expect(upgrade.hasSys && upgrade.cfgVersion == QLatin1String("3") && upgrade.version == QLatin1String("7")
               && upgrade.years == QLatin1String("2"),
           "SQLite 配置版本、版本号和年限正确");
    step(writeCfgVersion(&library, upgrade.sysId, QString::fromLatin1("9"),
                         QString::fromLatin1("2026-11-09 09:30:00"), &error),
         "SQLite 写回配置版本", error);
    UpgradeView after;
    step(loadUpgrade(&library, &after, &error), "SQLite 再次读取版本", error);
    expect(after.cfgVersion == QLatin1String("9") && after.updateTime == QLatin1String("2026-11-09 09:30:00")
               && after.version == QLatin1String("7"),
           "SQLite 配置版本和更新时间已写入");

    CleanupPlan plan;
    step(previewCleanup(&library, QDate(2026, 11, 9), &plan, &error), "SQLite 清理预览", error);
    expect(plan.canDelete && plan.cutoff == QLatin1String("2024-11-09 00:00:00"),
           "SQLite 允许按年限清理，截止日期正确");
    CleanupItem dayData;
    CleanupItem signs;
    CleanupItem indexLog;
    CleanupItem cosLog;
    CleanupItem catalog;
    expect(findCleanupItem(plan, "HTDAYSTORE_DATA", &dayData) && dayData.deleteCount == 1,
           "SQLite 日存储数据待清理 1 行");
    expect(findCleanupItem(plan, "HISSIGNDATA", &signs) && signs.deleteCount == 1,
           "SQLite 已结束挂牌待清理 1 行");
    expect(findCleanupItem(plan, "CFGMODIFYINDEXLOG", &indexLog) && indexLog.deleteCount == 1,
           "SQLite 不保存的修改索引待清理");
    expect(findCleanupItem(plan, "HTCOSLOG", &cosLog) && cosLog.deleteCount == 1, "SQLite 旧变位待清理");
    expect(findCleanupItem(plan, "HTDAYSTORE", &catalog) && !catalog.selectable,
           "SQLite 日存储定义只预览");
    QStringList toDelete;
    toDelete << QString::fromLatin1("HTDAYSTORE_DATA") << QString::fromLatin1("HISSIGNDATA")
             << QString::fromLatin1("CFGMODIFYINDEXLOG") << QString::fromLatin1("HTCOSLOG");
    QString summary;
    step(runCleanup(&library, plan, toDelete, 0, &summary, &error), "SQLite 执行清理", error);
    expect(rowCountOf(&library, "HTDAYSTORE_DATA") == 1, "SQLite 新日存储数据保留");
    expect(rowCountOf(&library, "HISSIGNDATA") == 1, "SQLite 未结束挂牌保留");
    expect(rowCountOf(&library, "CFGMODIFYINDEXLOG") == 1, "SQLite 保存历史的索引保留");
    expect(rowCountOf(&library, "HTCOSLOG") == 1, "SQLite 新变位保留");
    expect(rowCountOf(&library, "HTDAYSTORE") == 1, "SQLite 日存储定义保留");

    SqlResult history;
    int historyTotal = 0;
    step(loadHistory(&library, QString::fromLatin1("HTCOSLOG"), &history, &historyTotal, &error),
         "SQLite 读取变位记录", error);
    expect(historyTotal == 1 && history.columns.contains(QString::fromLatin1("YXNAME")),
           "SQLite 变位记录仍绑原列名");

    library.close();
    QFile::remove(ini);
    if (g_failed == 0) {
        std::printf("SQLite 自检通过\n");
        return 0;
    }
    std::fprintf(stderr, "SQLite 自检失败 %d 项\n", g_failed);
    return 1;
}

} // namespace dbmaint
} // namespace arp
