/*
 * arp_report_studio_check：组态工具「报表组态」分区的自检（docs/ui/rpt-window.md 第 2.2、3 节）。
 *   arp_report_studio_check <arp_db_sqlite> <01_schema.sql>
 * 在临时 SQLite 库上：注册分区和页（键 report:<编号>、report:model:<编号>、
 * report:builtin:<周期>）；导航列出内置模板；打开内置日报模板改一处后保存，存成库里的模板、
 * 页的键跟着变、导航里出现它；导航是「报表 | 数据」两个页签；按模板建一张报表，导航刷新后列在
 * 日报下，打开它的编辑页（格式与统计在页里，没有右侧属性栏，保存撤销按钮交给外框）；身份不是维护时页只读；打不开的键不建页、写信息输出；
 * 没有接库时导航只有内置模板和「没有连接配置库」，内置模板能打开、报表打不开。全程不弹对话框，
 * 跑完自己退出。
 */

#include "arp/core/cli.h"
#include "arp/db/database.h"
#include "arp/report/register_studio.h"
#include "arp/report/report_constants.h"
#include "arp/report/report_page.h"
#include "arp/report/report_repository.h"
#include "arp/report/report_source_panel.h"
#include "arp/report/report_template.h"
#include "arp/studio/config_page.h"
#include "arp/studio/message_log.h"
#include "arp/studio/navigator_section.h"
#include "arp/studio/navigator_tree.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/session.h"

#include <QApplication>
#include <QFile>
#include <QPushButton>
#include <QSplitter>
#include <QString>
#include <QStringList>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextStream>
#include <QToolButton>
#include <QTreeWidget>

#include <cstdio>
#include <memory>

namespace {

using arp::report::ReportPage;
using arp::studio::ConfigPage;
using arp::studio::NavigatorTree;
using arp::studio::StudioContext;
using arp::studio::StudioRegistry;

const char kProgram[] = "arp_report_studio_check";

int g_failures = 0;
int g_checks = 0;

QTextStream &errorStream()
{
    static QTextStream stream(stderr);
    stream.setCodec("UTF-8");
    return stream;
}

void expect(bool condition, const QString &what)
{
    ++g_checks;
    if (!condition) {
        errorStream() << kProgram << QStringLiteral(": 失败：") << what << "\n";
        errorStream().flush();
        ++g_failures;
    }
}

bool buildDatabase(const QString &driver, const QString &schema, const QString &dir,
                   arp::db::Database *db, QString *error)
{
    const QString ini = dir + QStringLiteral("/studio.ini");
    QFile file(ini);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("无法写入临时配置");
        return false;
    }
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(driver, dir + QStringLiteral("/studio.sqlite"))
                   .toUtf8());
    file.close();
    int statements = 0;
    return db->loadFromIni(ini, error) && db->open(error)
           && db->execScript(schema, &statements, error);
}

arp::studio::NavigatorSection *reportSection(const StudioRegistry &registry)
{
    const QList<arp::studio::NavigatorSection *> sections = registry.sections();
    for (int i = 0; i < sections.size(); ++i) {
        if (sections.at(i)->title() == QStringLiteral("报表组态")) {
            return sections.at(i);
        }
    }
    return nullptr;
}

bool hasNode(NavigatorTree *tree, const QString &pageKey, QString *text = nullptr)
{
    QTreeWidgetItem *item = tree->findNode(pageKey);
    if (item != nullptr && text != nullptr) {
        *text = item->text(0) + QLatin1Char('@')
                + (item->parent() != nullptr ? item->parent()->text(0) : QString());
    }
    return item != nullptr;
}

ConfigPage *openPage(const StudioRegistry &registry, const QString &key, StudioContext *context)
{
    QString error;
    return registry.createPage(key, context, nullptr, &error);
}

/* 截一张导航和编辑页并排的样子（没有右侧属性栏，格式与统计在编辑页里）。 */
void snapStudio(const StudioRegistry &registry, arp::studio::NavigatorSection *section,
                StudioContext *context, const QString &file)
{
    QSplitter window;
    window.addWidget(section->createWidget(context, &window));
    QString error;
    ConfigPage *page = registry.createPage(QStringLiteral("report:1"), context, &window, &error);
    if (page == nullptr) {
        expect(false, QStringLiteral("截图时打不开报表页：") + error);
        return;
    }
    page->setEditable(context->canEdit());
    window.addWidget(page);
    window.resize(1600, 900);
    window.setSizes(QList<int>() << 300 << 1300);
    expect(window.grab().save(file), QStringLiteral("存截图：") + file);
}

void runChecks(arp::db::Database *db, const QString &snapFile)
{
    using namespace arp::report;
    StudioRegistry registry;
    registerStudio(&registry);
    arp::studio::NavigatorSection *section = reportSection(registry);
    expect(section != nullptr && registry.keyPrefixes().contains(QStringLiteral("report"))
               && registry.canCreate(QStringLiteral("report:model:1"))
               && registry.canCreate(QStringLiteral("report:builtin:17")),
           QStringLiteral("注册了报表组态分区和页"));
    if (section == nullptr) {
        return;
    }

    arp::studio::StudioStore store;
    arp::studio::MessageLog log;
    StudioContext context(&store, &log);
    QString error;
    expect(store.attach(db, &error), QStringLiteral("组态工具的缓存接上临时库：") + error);
    arp::ui::Session maintainer;
    maintainer.begin(QStringLiteral("维护"), arp::ui::Role::Maintenance);
    context.setSession(maintainer, arp::studio::SessionOrigin::Local);

    std::unique_ptr<QWidget> navigator(section->createWidget(&context, nullptr));
    NavigatorTree *tree = navigator->findChild<NavigatorTree *>();
    QTabWidget *tabs = qobject_cast<QTabWidget *>(navigator.get());
    arp::report::ReportSourcePanel *source =
        navigator->findChild<arp::report::ReportSourcePanel *>();
    expect(tabs != nullptr && tabs->count() == 2 && tabs->tabText(0) == QStringLiteral("报表")
               && tabs->tabText(1) == QStringLiteral("数据") && source != nullptr,
           QStringLiteral("报表组态导航是「报表 | 数据」两个页签"));
    expect(tree != nullptr && hasNode(tree, QStringLiteral("report:builtin:17"))
               && hasNode(tree, QStringLiteral("report:builtin:18"))
               && hasNode(tree, QStringLiteral("report:builtin:19")),
           QStringLiteral("导航的模板下有内置的日报、月报、年报"));

    // 内置模板改一处再存，成了库里的模板，页的键跟着变，导航里出现它。
    std::unique_ptr<ConfigPage> builtin(
        openPage(registry, QStringLiteral("report:builtin:17"), &context));
    ReportPage *builtinPage = builtin ? builtin->findChild<ReportPage *>() : nullptr;
    expect(builtin && builtinPage != nullptr
               && builtin->pageTitle() == QStringLiteral("日报（模板）")
               && builtinPage->cellBar() != nullptr && builtin->undoStack() != nullptr,
           QStringLiteral("打开内置日报模板页：格式条在页里，撤销栈交给外框"));
    if (builtinPage == nullptr) {
        return;
    }
    builtin->setEditable(context.canEdit());
    expect(builtinPage->toggleQueryRangeCell(1, 0) && builtin->isModified() && builtin->save(&error)
               && builtin->pageKey() == QStringLiteral("report:model:1") && !builtin->isModified(),
           QStringLiteral("内置模板改了存成库里的模板 1，页的键变成 report:model:1：")
               + builtin->pageKey() + error);
    QString where;
    expect(hasNode(tree, QStringLiteral("report:model:1"), &where)
               && where == QStringLiteral("日报@模板"),
           QStringLiteral("存了以后导航的模板下有它：") + where);

    // 按模板建报表（同右键「新建报表…」确定以后做的），导航刷新后列在日报下。
    ReportDocument layout;
    expect(ReportTemplateStore(db).load(1, 0, &layout, &error),
           QStringLiteral("读模板 1：") + error);
    ReportDocument report =
        ReportTemplateStore::createReport(layout, QStringLiteral("测试站日报"), 0);
    expect(ReportRepository(db).saveReport(&report, &error) && report.meta().REPORTID == 1,
           QStringLiteral("按模板建报表 1：") + error);
    context.notifyPagesChanged(QStringLiteral("report"));
    expect(hasNode(tree, QStringLiteral("report:1"), &where)
               && where == QStringLiteral("测试站日报@日报"),
           QStringLiteral("导航刷新后报表列在日报下：") + where);

    std::unique_ptr<ConfigPage> page(openPage(registry, QStringLiteral("report:1"), &context));
    ReportPage *reportPage = page ? page->findChild<ReportPage *>() : nullptr;
    expect(page && reportPage != nullptr && page->pageKey() == QStringLiteral("report:1")
               && page->pageTitle() == QStringLiteral("测试站日报")
               && reportPage->role() == ReportPage::Role::Designer
               && reportPage->document()->cellAt(0, 0).text == QStringLiteral("测试站日报"),
           QStringLiteral("打开报表的编辑页：标题格是报表名"));
    if (reportPage == nullptr) {
        return;
    }
    QPushButton *save = reportPage->findChild<QPushButton *>(QStringLiteral("report.save"));
    QToolButton *undo = reportPage->findChild<QToolButton *>(QStringLiteral("report.undo"));
    expect(save != nullptr && !save->isVisibleTo(reportPage) && undo != nullptr
               && !undo->isVisibleTo(reportPage)
               && reportPage->findChild<QPushButton *>(QStringLiteral("report.run")) == nullptr,
           QStringLiteral("编辑页里的保存、撤销交给外框，没有运行"));
    page->setEditable(false);
    expect(!reportPage->isEditable() && !page->isEditable(),
           QStringLiteral("身份不是维护时页只读"));
    page->setEditable(true);
    expect(reportPage->isEditable(), QStringLiteral("维护身份能改"));
    if (!snapFile.isEmpty()) {
        snapStudio(registry, section, &context, snapFile);
    }

    const int before = log.rowCount();
    expect(openPage(registry, QStringLiteral("report:99"), &context) == nullptr
               && log.rowCount() > before,
           QStringLiteral("打不开的报表不建页，原因写进信息输出"));

    arp::studio::StudioStore offlineStore;
    StudioContext offline(&offlineStore, &log);
    std::unique_ptr<QWidget> offlineNavigator(section->createWidget(&offline, nullptr));
    NavigatorTree *offlineTree = offlineNavigator->findChild<NavigatorTree *>();
    std::unique_ptr<ConfigPage> offlineBuiltin(
        openPage(registry, QStringLiteral("report:builtin:18"), &offline));
    expect(offlineTree != nullptr && offlineTree->tree()->topLevelItemCount() == 2
               && hasNode(offlineTree, QStringLiteral("report:builtin:18"))
               && offlineTree->tree()->topLevelItem(1)->text(0) == QStringLiteral("没有连接配置库")
               && offlineBuiltin && offlineBuiltin->pageTitle() == QStringLiteral("月报（模板）")
               && openPage(registry, QStringLiteral("report:1"), &offline) == nullptr,
           QStringLiteral("没有接库时导航只有内置模板和没有连接，内置模板能看、报表打不开"));
}

} // namespace

int main(int argc, char **argv)
{
    /* 先解析选项再建 QApplication：--help、--version 在没有显示的机器上也能用。 */
    arp::core::Cli cli(kProgram,
                       "用法：arp_report_studio_check [--snap <文件>] <arp_db_sqlite 驱动> "
                       "<01_schema.sql>\n"
                       "在临时库上核对组态工具的报表组态分区后退出。");
    cli.addOption("snap", true, "另存一张导航和编辑页并排的截图");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (cli.positional().size() != 2) {
        std::fprintf(stderr, "%s: 需要两个参数：驱动路径和建库脚本，用 --help 查看用法\n",
                     kProgram);
        return arp::core::kExitUsage;
    }
    QApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    QTemporaryDir dir;
    arp::db::Database db;
    QString error;
    if (!dir.isValid()
        || !buildDatabase(args.at(args.size() - 2), args.at(args.size() - 1), dir.path(), &db,
                          &error)) {
        errorStream() << kProgram << QStringLiteral(": 建临时库失败：") << error << "\n";
        return 1;
    }
    runChecks(&db, QString::fromStdString(cli.value("snap")));
    db.close();
    if (g_failures > 0) {
        errorStream() << kProgram << ": " << g_failures << QStringLiteral(" 项失败，共 ")
                      << g_checks << QStringLiteral(" 项\n");
        return 1;
    }
    std::printf("%s: %d 项核对通过\n", kProgram, g_checks);
    return 0;
}
