#include "self_check.h"

#include "demo_data.h"
#include "dbmaint_schema.h"
#include "dbmaint_service.h"
#include "dbmaint_sql.h"
#include "dbmaint_text.h"
#include "dbmaint_style.h"
#include "dbmaint_window.h"
#include "dbmaint_worker.h"
#include "arp/db/database.h"

#include <QAtomicInt>
#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QDate>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QMetaObject>
#include <QMetaType>
#include <QCheckBox>
#include <QLineEdit>
#include <QProgressBar>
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
                           QString::fromLatin1("2026-11-09 09:30:00"), QString(), &error),
           "写回配置版本");
    UpgradeView after;
    expect(loadUpgrade(&session, &after, &error), "再次读取版本");
    expect(after.cfgVersion == QLatin1String("9"), "配置版本已更新");
    expect(after.updateTime == QLatin1String("2026-11-09 09:30:00"), "更新时间已写入");
    expect(after.version == QLatin1String("7"), "版本号列没有被改");
    expect(writeCfgVersion(&session, upgrade.sysId, QString::fromLatin1("abc"),
                           QString::fromLatin1("2026-11-09 09:30:00"), QString(), &error) == false,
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
    MemorySession workerSession;
    expect(seedDemo(&workerSession, &error), "工作线程示例数据");
    TaskWorker worker(&cancel);
    worker.setSession(&workerSession);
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
    /* 导航和连接都归宿主（系统维护的配置导航、连接配置页）：窗口里没有自己的导航树、分隔条和连接栏，
     * 也不在各页外面再套一层滚动。 */
    QStackedWidget *stack = window.findChild<QStackedWidget *>(QStringLiteral("dbmaint.pages"));
    expect(stack != 0 && window.centralWidget() == stack, "六项直接是窗口的中心页栈");
    expect(window.findChild<QTreeWidget *>() == 0 && window.findChild<QSplitter *>() == 0,
           "窗口里没有另一列导航");
    bool connectionBar = false;
    const QList<QPushButton *> buttons = window.findChildren<QPushButton *>();
    for (int i = 0; i < buttons.size(); ++i) {
        const QString text = buttons.at(i)->text();
        if (text == QString::fromUtf8("打开驱动") || text == QString::fromUtf8("示例数据") ||
            text == QString::fromUtf8("折叠导航")) {
            connectionBar = true;
        }
    }
    expect(!connectionBar, "没有连接栏和折叠导航");
    expect(DbMaintWindow::pageKeys().size() == 6 && DbMaintWindow::pageTitles().size() == 6 &&
               stack != 0 && stack->count() == 6,
           "六项的键、名称和页对得上");
    expect(window.selectPage(QStringLiteral("export")) && window.currentPage() == 1 &&
               !window.selectPage(QStringLiteral("nosuch")) && window.currentPage() == 1,
           "按键切到配置库导出，不认识的键不动");
    window.selectPage(0);
    QApplication::processEvents();
    QScrollArea *pageScroll = stack == 0 ? 0 : qobject_cast<QScrollArea *>(stack->currentWidget());
    expect(pageScroll != 0 && pageScroll->verticalScrollBar()->maximum() == pageScroll->verticalScrollBar()->minimum(),
           "默认高度表格主区不用整页滚动");
    /* 说明和表单在限宽的一栏里：大窗口下文件输入框不拉满整页。 */
    QLineEdit *widest = 0;
    const QList<QLineEdit *> edits = window.findChildren<QLineEdit *>();
    for (int i = 0; i < edits.size(); ++i) {
        if (edits.at(i)->isVisible() && (widest == 0 || edits.at(i)->width() > widest->width())) {
            widest = edits.at(i);
        }
    }
    expect(widest != 0 && widest->width() < DbMaintStyle::columnWidth(),
           "表单限在一栏里，不拉满整页");
    /* 进度条只在后台任务进行时显示。 */
    bool idleProgress = false;
    const QList<QProgressBar *> bars = window.findChildren<QProgressBar *>();
    for (int i = 0; i < bars.size(); ++i) {
        idleProgress = idleProgress || !bars.at(i)->parentWidget()->isHidden();
    }
    expect(!bars.isEmpty() && !idleProgress, "空闲时不显示进度条");
    /* 导出页只显示当前方式要填的行：单表时不显示类别，按类别打包时类别勾选框都看得见。 */
    window.selectPage(QStringLiteral("export"));
    QApplication::processEvents();
    const QList<QCheckBox *> boxes = window.findChildren<QCheckBox *>();
    QComboBox *exportMode = 0;
    const QList<QComboBox *> combos = window.findChildren<QComboBox *>();
    for (int i = 0; i < combos.size(); ++i) {
        if (combos.at(i)->findText(QString::fromUtf8("按类别打包")) >= 0) {
            exportMode = combos.at(i);
        }
    }
    int shownBoxes = 0;
    for (int i = 0; i < boxes.size(); ++i) {
        shownBoxes += boxes.at(i)->isVisible() ? 1 : 0;
    }
    expect(exportMode != 0 && shownBoxes == 0, "单表导出时不显示类别和厂站");
    if (exportMode != 0) {
        exportMode->setCurrentIndex(exportMode->findText(QString::fromUtf8("按类别打包")));
        QApplication::processEvents();
        shownBoxes = 0;
        for (int i = 0; i < boxes.size(); ++i) {
            shownBoxes += boxes.at(i)->isVisible() ? 1 : 0;
        }
        expect(shownBoxes >= 6, "按类别打包时类别勾选框都看得见");
        exportMode->setCurrentIndex(0);
    }
    window.selectPage(0);
    window.resize(640, 260);
    QApplication::processEvents();
    expect(window.height() <= 260, "窗口可以缩到内容以下");
    /* 缩小后内容不能被截掉：当前页自己的滚动区能纵向滚动。 */
    expect(pageScroll != 0 && pageScroll->verticalScrollBar()->maximum() > pageScroll->verticalScrollBar()->minimum(),
           "缩小窗口后可以纵向滚动");
    QPushButton *exportRun = window.findChild<QPushButton *>(QStringLiteral("export.run"));
    QPushButton *backupRun = window.findChild<QPushButton *>(QStringLiteral("backup.run"));
    QPushButton *importPreview = window.findChild<QPushButton *>(QStringLiteral("import.preview"));
    expect(exportRun != 0 && backupRun != 0 && importPreview != 0 && !exportRun->isEnabled() &&
               !backupRun->isEnabled() && !importPreview->isEnabled(),
           "没接配置库时导出、导入、备份不可用");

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
    const int versionsBefore =
        scalarInt(&library, QString::fromLatin1("SELECT COUNT(*) FROM RTMODIFYONLINE"));
    step(writeCfgVersion(&library, upgrade.sysId, QString::fromLatin1("9"),
                         QString::fromLatin1("2026-11-09 09:30:00"), QString::fromLatin1("自检维护"),
                         &error),
         "SQLite 写回配置版本", error);
    UpgradeView after;
    step(loadUpgrade(&library, &after, &error), "SQLite 再次读取版本", error);
    expect(after.cfgVersion == QLatin1String("9") && after.updateTime == QLatin1String("2026-11-09 09:30:00")
               && after.version == QLatin1String("7"),
           "SQLite 配置版本和更新时间已写入");
    /* 接库时写回系统参数经在线修改统一入口：多一个版本，明细指向系统参数这一行，改库版本标成已发布。 */
    expect(scalarInt(&library, QString::fromLatin1("SELECT COUNT(*) FROM RTMODIFYONLINE")) == versionsBefore + 1
               && scalarInt(&library, QString::fromLatin1("SELECT COUNT(*) FROM RTMODIFYONLINE WHERE "
                                                          "TABLENAME = 'SYSINFOTABLE' AND RECORDID = %1")
                                          .arg(upgrade.sysId))
                      == 1
               && scalarInt(&library, QString::fromLatin1("SELECT COUNT(*) FROM CFGMODIFYINDEXLOG WHERE "
                                                          "MODIFYUSER = '自检维护' AND INDEXTYPE = 3"))
                      == 1
               && scalarInt(&library, QString::fromLatin1("SELECT MODIFYFLAG FROM DBMODIFYVERSION WHERE ID = 1"))
                      == 1,
           "SQLite 写回配置版本记了版本");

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
    expect(rowCountOf(&library, "CFGMODIFYINDEXLOG") == 2,
           "SQLite 保存历史的索引保留（示例一行，写回配置版本记的一行）");
    expect(rowCountOf(&library, "HTCOSLOG") == 1, "SQLite 新变位保留");
    expect(rowCountOf(&library, "HTDAYSTORE") == 1, "SQLite 日存储定义保留");

    SqlResult history;
    int historyTotal = 0;
    step(loadHistory(&library, QString::fromLatin1("HTCOSLOG"), &history, &historyTotal, &error),
         "SQLite 读取变位记录", error);
    expect(historyTotal == 1 && history.columns.contains(QString::fromLatin1("YXNAME")),
           "SQLite 变位记录仍绑原列名");

    /* 导入导出、备份恢复页接到配置库：厂站列表从库里读，操作按钮可用。 */
    {
        arp::db::Database database;
        step(database.loadFromIni(ini, &error) && database.open(&error), "SQLite 另开一个连接给导出页", error);
        DbMaintWindow window;
        window.setDatabase(&database);
        QComboBox *sites = window.findChild<QComboBox *>(QStringLiteral("export.site"));
        QPushButton *exportRun = window.findChild<QPushButton *>(QStringLiteral("export.run"));
        QPushButton *backupRun = window.findChild<QPushButton *>(QStringLiteral("backup.run"));
        expect(sites != 0 && sites->count() == 1 && exportRun != 0 && exportRun->isEnabled() && backupRun != 0 &&
                   backupRun->isEnabled(),
               "接库后导出页列出厂站，导出和备份可用");
        window.setDatabase(0);
        database.close();
    }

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
