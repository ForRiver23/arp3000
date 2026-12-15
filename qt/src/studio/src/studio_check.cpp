#include "studio_check.h"

#include "arp/studio/config_page.h"
#include "arp/studio/message_log.h"
#include "arp/studio/param_form.h"
#include "arp/studio/record_buffer.h"
#include "arp/studio/record_grid.h"
#include "arp/studio/record_page.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_app.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "arp/studio/studio_window.h"
#include "arp/ui/session_publisher.h"
#include "fep_deploy_dialog.h"
#include "studio_check_harness.h"
#include "studio_modules.h"

#include <QAbstractItemDelegate>
#include <QAbstractItemModel>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QHeaderView>
#include <QImage>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QStyleOptionViewItem>
#include <QTabWidget>
#include <QTableView>
#include <QTextStream>
#include <QToolBar>
#include <QToolButton>
#include <QUndoStack>

namespace arp {
namespace studio {

namespace {

int g_failures = 0;
int g_passes = 0;
int g_titleWarnings = 0;
QtMessageHandler g_previousHandler = nullptr;

/* 数一数 Qt 的「标题里没有 [*]」警告：外框用 setWindowModified 标记修改，标题必须带占位。 */
void countTitleWarnings(QtMsgType type, const QMessageLogContext &context, const QString &text) {
    if (type == QtWarningMsg && text.contains(QLatin1String("[*]"))) {
        ++g_titleWarnings;
    }
    if (g_previousHandler != nullptr) {
        g_previousHandler(type, context, text);
    }
}


}  // namespace

namespace check_detail {

void expect(bool condition, const QString &what) {
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    if (condition) {
        ++g_passes;
    } else {
        ++g_failures;
        err << QStringLiteral("arp_studio: 自检失败：") << what << QStringLiteral("\n");
    }
}

void settle() {
    for (int i = 0; i < 3; ++i) {
        QCoreApplication::processEvents();
    }
}

bool waitFor(const std::function<bool()> &done, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}


/* 工具条按钮只显示图标，悬停有文字（不带助记符 &）。 */
void checkIconBar(QToolBar *bar, const QString &name) {
    expect(bar != nullptr, QStringLiteral("有工具条：") + name);
    if (bar == nullptr) {
        return;
    }
    const QList<QAction *> actions = bar->actions();
    int buttons = 0;
    for (int i = 0; i < actions.size(); ++i) {
        QAction *action = actions.at(i);
        QToolButton *button = qobject_cast<QToolButton *>(bar->widgetForAction(action));
        if (action->isSeparator() || button == nullptr) {
            continue;
        }
        ++buttons;
        const QString what = name + QStringLiteral("「") + action->text() + QStringLiteral("」");
        expect(!action->icon().isNull(), QStringLiteral("有图标：") + what);
        expect(button->toolButtonStyle() == Qt::ToolButtonIconOnly,
               QStringLiteral("只显示图标：") + what);
        expect(!action->toolTip().isEmpty() && !action->toolTip().contains(QLatin1Char('&')),
               QStringLiteral("悬停有文字：") + what + QStringLiteral(" → ") + action->toolTip());
    }
    expect(buttons > 0, QStringLiteral("工具条有按钮：") + name);
}


/* 空格分开的一串词。 */
QStringList words(const char *text) {
    return QString::fromUtf8(text).split(QLatin1Char(' '));
}


QStringList headerNames(QAbstractItemModel *model, int role) {
    QStringList names;
    for (int c = 0; c < model->columnCount(); ++c) {
        names.append(model->headerData(c, Qt::Horizontal, role).toString());
    }
    return names;
}

QStringList tabTexts(const QTabWidget *tabs) {
    QStringList texts;
    for (int i = 0; tabs != nullptr && i < tabs->count(); ++i) {
        texts.append(tabs->tabText(i));
    }
    return texts;
}


/* 自检数据：照 fromRow 那一行（为负时用空行）抄一行，换上新的主键和 values
 * 里的列，写进缓存。返回新主键。 */
QString insertCopy(StudioStore *store, const QString &table, int fromRow,
                   const QHash<QString, QString> &values) {
    const TableDef *def = findTable(table);
    RecordRow row = fromRow >= 0 ? store->row(table, fromRow) : store->blankRow(table);
    const QString id = store->suggestId(table);
    row[def->indexOf(def->primaryKey)] = id;
    for (QHash<QString, QString>::const_iterator it = values.constBegin(); it != values.constEnd();
         ++it) {
        const int column = def->indexOf(it.key());
        if (column >= 0) {
            row[column] = it.value();
        }
    }
    QString error;
    expect(store->insertRow(table, row, &error),
           QStringLiteral("自检数据：写入 %1：%2").arg(table, error));
    return id;
}

int rowsWhere(const StudioStore *store, const QString &table, const QString &column,
              const QString &value) {
    int count = 0;
    for (int r = 0; r < store->rowCount(table); ++r) {
        count += sameKey(store->cell(table, r, column), value) ? 1 : 0;
    }
    return count;
}

int firstRowWhere(const StudioStore *store, const QString &table, const QString &column,
                  const QString &value) {
    for (int r = 0; r < store->rowCount(table); ++r) {
        if (sameKey(store->cell(table, r, column), value)) {
            return r;
        }
    }
    return -1;
}


/* 按主键取一行的一列（去掉首尾空白）；没有这一行时为空。 */
QString cellByKey(const StudioStore *store, const QString &table, const QString &key,
                  const char *column) {
    const TableDef *def = findTable(table);
    const int row = def == nullptr ? -1 : store->findRow(table, def->primaryKey, key);
    return row < 0 ? QString() : store->cell(table, row, QLatin1String(column)).trimmed();
}


}  // namespace check_detail

namespace {

using namespace check_detail;

/* 每个页面前缀取一个合成数据里一定有的键。 */
QString sampleKey(const QString &prefix) {
    if (prefix == QLatin1String("db.sys")) {
        return QStringLiteral("db.sys:client");
    }
    // 通讯节点页按逻辑通讯节点（NODEALIAID）开：示例前置主备共用逻辑号 10。
    if (prefix == QLatin1String("comm.node")) {
        return QStringLiteral("comm.node:10");
    }
    // 报表组态：报表和库里的模板都在配置库里，合成数据下只有内置模板能打开。
    if (prefix == QLatin1String("report")) {
        return QStringLiteral("report:builtin:17");
    }
    if (prefix.startsWith(QLatin1String("seq.tickets")) || prefix == QLatin1String("seq.groups") ||
        prefix == QLatin1String("agvc.objects") ||
        prefix == QLatin1String("db.models") || prefix == QLatin1String("db.network") ||
        prefix == QLatin1String("db.sites") || prefix.startsWith(QLatin1String("maint."))) {
        return prefix;
    }
    return prefix + QStringLiteral(":1");
}


void checkFrame(StudioWindow *window) {
    expect(window->windowTitle().startsWith(QStringLiteral("组态工具")), QStringLiteral("窗口标题是「组态工具」"));
    const QStringList wanted = QStringList()
                               << QStringLiteral("文件(&F)") << QStringLiteral("编辑(&E)") << QStringLiteral("视图(&V)")
                               << QStringLiteral("插入(&I)") << QStringLiteral("排列(&A)") << QStringLiteral("工具(&T)")
                               << QStringLiteral("检查(&K)") << QStringLiteral("窗口(&W)") << QStringLiteral("帮助(&H)");
    QStringList menus;
    const QList<QAction *> actions = window->menuBar()->actions();
    for (int i = 0; i < actions.size(); ++i) {
        menus.append(actions.at(i)->text());
    }
    expect(menus == wanted, QStringLiteral("菜单顺序：") + menus.join(QLatin1Char(' ')));
    expect(qApp->styleSheet().isEmpty(), QStringLiteral("全程没有样式表"));
    QStringList titles;
    for (int i = 0; i < window->sectionCount(); ++i) {
        titles.append(window->sectionTitle(i));
    }
    // 系统维护拆成了单独的程序 arp_maint，组态工具的导航里没有这个分区。
    expect(titles == QStringList()
                         << QStringLiteral("数据库组态") << QStringLiteral("图形组态")
                         << QStringLiteral("报表组态") << QStringLiteral("通讯组态")
                         << QStringLiteral("程序化操作组态") << QStringLiteral("AGVC 控制组态"),
           QStringLiteral("分区标题：") + titles.join(QLatin1Char(' ')));
    expect(!window->windowTitle().contains(QStringLiteral("系统维护")),
           QStringLiteral("组态工具不带系统维护"));
    expect(titles.indexOf(QStringLiteral("数据库组态")) == 0, QStringLiteral("数据库组态排在第一个"));
    expect(window->messageView()->model()->columnCount() == 5, QStringLiteral("信息输出五列"));
    expect(!window->pageMenuSlot(PageMenu::Insert)->menuAction()->isVisible(),
           QStringLiteral("没有页时「插入」菜单隐藏"));
    checkIconBar(window->commonToolBar(), QStringLiteral("常用工具条"));
    expect(window->saveAction()->toolTip().startsWith(QStringLiteral("保存 (")),
           QStringLiteral("「保存」悬停显示文字和快捷键：") + window->saveAction()->toolTip());
}

void checkOpenAll(StudioApp *app, StudioWindow *window) {
    const QStringList prefixes = app->registry()->keyPrefixes();
    for (int i = 0; i < prefixes.size(); ++i) {
        const QString key = sampleKey(prefixes.at(i));
        const int before = window->documentTabs()->count();
        ConfigPage *page = window->openPage(key);
        expect(page != nullptr, QStringLiteral("打开 ") + key);
        if (page == nullptr) {
            continue;
        }
        expect(window->documentTabs()->count() == before + 1, QStringLiteral("新开一页：") + key);
        expect(window->openPage(key) == page && window->documentTabs()->count() == before + 1,
               QStringLiteral("再次打开切到已有页签：") + key);
        expect(!page->pageTitle().isEmpty(), QStringLiteral("页有标题：") + key);
        expect(!page->isEditable(), QStringLiteral("未登录时只读：") + key);
        settle();
    }
    expect(window->documentTabs()->count() == prefixes.size(), QStringLiteral("每类页各一个页签"));
}

void checkLoginAndUndo(StudioApp *app, StudioWindow *window) {
    QString error;
    expect(!app->login(QStringLiteral("不存在的用户"), QString(), &error), QStringLiteral("未知用户不能登录"));
    expect(app->login(QStringLiteral("维护"), QString(), &error), QStringLiteral("合成维护用户登录：") + error);
    expect(app->context()->canEdit(), QStringLiteral("维护角色可编辑"));
    RecordPage *unit = qobject_cast<RecordPage *>(window->openPage(QStringLiteral("db.unit:1")));
    expect(unit != nullptr && unit->isEditable(), QStringLiteral("登录后装置页可编辑"));
    if (unit == nullptr) {
        return;
    }
    expect(window->activePageToolBars().size() == 1, QStringLiteral("装置页激活时显示记录工具条"));
    checkIconBar(window->activePageToolBars().value(0), QStringLiteral("记录工具条"));
    RecordGrid *analog = unit->grids().value(0);
    expect(analog != nullptr && analog->buffer()->table() == QLatin1String("RTANALOG"),
           QStringLiteral("装置页第一张点表是遥测"));
    if (analog == nullptr) {
        return;
    }
    unit->tabs()->setCurrentWidget(analog);
    const int rows = analog->buffer()->count();
    const int storedAnalogs = app->store()->rowCount(QStringLiteral("RTANALOG"));
    expect(unit->supportsEdit(EditAction::New), QStringLiteral("点表页支持新建行"));
    window->editAction(EditAction::New)->trigger();
    expect(analog->buffer()->count() == rows + 1 && unit->isModified(), QStringLiteral("新建行后页面已修改"));
    expect(window->isWindowModified(), QStringLiteral("有页修改时外框标记已修改"));
    expect(window->undoAction()->isEnabled(), QStringLiteral("修改后「撤销」可用"));
    window->undoAction()->trigger();
    expect(analog->buffer()->count() == rows && !unit->isModified(), QStringLiteral("撤销后回到原样"));
    expect(!window->isWindowModified(), QStringLiteral("撤销后外框不再标记已修改"));
    window->redoAction()->trigger();
    expect(analog->buffer()->count() == rows + 1, QStringLiteral("重做恢复新建的行"));

    const int prompts = window->closePromptCount();
    window->setCloseAnswer(CloseAnswer::Cancel);
    expect(!window->closePage(unit) && window->findPage(QStringLiteral("db.unit:1")) == unit,
           QStringLiteral("关闭有修改的页时询问，取消后页还在"));
    expect(window->closePromptCount() == prompts + 1, QStringLiteral("关闭时问过一次"));
    window->setCloseAnswer(CloseAnswer::Discard);
    QPointer<RecordPage> closing(unit);
    expect(closing->undoStack()->count() > 0, QStringLiteral("关闭前撤销栈里有命令"));
    expect(window->closePage(unit), QStringLiteral("选「不保存」后关闭"));
    settle();
    expect(window->findPage(QStringLiteral("db.unit:1")) == nullptr, QStringLiteral("页已关闭"));
    // 程序里关掉的页由事件循环 deleteLater 删掉；自检没有事件循环，这里照样送一次。
    // 撤销栈析构时清空命令还会发信号，页要先断开，否则落在拆了一半的页上。
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    expect(closing.isNull(), QStringLiteral("关闭的页已删掉（撤销栈里有命令也不出错）"));
    expect(app->store()->rowCount(QStringLiteral("RTANALOG")) == storedAnalogs, QStringLiteral("不保存时缓存不变"));
    window->setCloseAnswer(CloseAnswer::Ask);
}

void checkSaveAndLocate(StudioApp *app, StudioWindow *window) {
    RecordPage *system = qobject_cast<RecordPage *>(window->openPage(QStringLiteral("db.sys:system")));
    expect(system != nullptr && !system->forms().isEmpty(), QStringLiteral("系统参数页有表单"));
    if (system == nullptr || system->forms().isEmpty()) {
        return;
    }
    ParamForm *form = system->forms().first();
    QAbstractItemModel *model = form->view()->model();
    expect(model->columnCount() == 2 &&
               model->headerData(0, Qt::Horizontal, Qt::DisplayRole).toString() == QStringLiteral("名称") &&
               model->headerData(1, Qt::Horizontal, Qt::DisplayRole).toString() == QStringLiteral("取值"),
           QStringLiteral("参数表单只留「名称」「取值」两列，不列单位和取值范围"));
    int row = -1;
    for (int r = 0; r < model->rowCount(); ++r) {
        if (model->index(r, 0).data(Qt::ToolTipRole).toString() == QLatin1String("PROJECTNAME")) {
            row = r;
        }
    }
    expect(row >= 0, QStringLiteral("系统参数表单有工程名称"));
    if (row < 0) {
        return;
    }
    expect(model->setData(model->index(row, 1), QStringLiteral("合成工程二"), Qt::EditRole),
           QStringLiteral("表单可以改值"));
    expect(system->isModified() && window->saveAction()->isEnabled(), QStringLiteral("改值后可以保存"));
    expect(window->saveCurrent(), QStringLiteral("保存系统参数"));
    const int sys = app->store()->findRow(QStringLiteral("SYSINFOTABLE"), QStringLiteral("ID"), QStringLiteral("1"));
    expect(app->store()->cell(QStringLiteral("SYSINFOTABLE"), sys, QStringLiteral("PROJECTNAME")) ==
               QStringLiteral("合成工程二"),
           QStringLiteral("保存后缓存里是新值"));
    expect(!system->isModified(), QStringLiteral("保存后不再是已修改"));

    /* 不合规的值：保存被拒，问题写到信息输出，双击定位到这一项。 */
    int range = -1;
    for (int r = 0; r < model->rowCount(); ++r) {
        if (model->index(r, 0).data(Qt::ToolTipRole).toString() == QLatin1String("NORMALDAYS")) {
            range = r;
        }
    }
    expect(range >= 0, QStringLiteral("系统参数表单有安全运行天数"));
    if (range >= 0) {
        model->setData(model->index(range, 1), QStringLiteral("不是数字"), Qt::EditRole);
        const int before = app->messages()->rowCount();
        expect(!window->saveCurrent(), QStringLiteral("不合规时保存被拒"));
        expect(app->messages()->rowCount() > before, QStringLiteral("保存被拒的原因写到信息输出"));
        const int last = app->messages()->rowCount() - 1;
        expect(app->messages()->entry(last).objectKey == QStringLiteral("SYSINFOTABLE#NORMALDAYS") ||
                   app->messages()->entry(last - 1).objectKey == QStringLiteral("SYSINFOTABLE#NORMALDAYS"),
               QStringLiteral("信息带出处 SYSINFOTABLE#NORMALDAYS"));
        expect(app->messages()->entry(last).text.contains(QStringLiteral("天")) ||
                   app->messages()->entry(last - 1).text.contains(QStringLiteral("天")),
               QStringLiteral("保存提示包含单位信息"));
        system->undoStack()->undo();
    }

    /* 选项类参数默认按原生下拉框绘制，尺寸留出下拉箭头宽度且可打开 QComboBox 编辑。 */
    int choiceRow = -1;
    for (int r = 0; r < model->rowCount(); ++r) {
        if (model->index(r, 0).data(Qt::ToolTipRole).toString() == QLatin1String("ISCVTEXIST")) {
            choiceRow = r;
        }
    }
    expect(choiceRow >= 0, QStringLiteral("系统参数表单有选项类参数 ISCVTEXIST"));
    if (choiceRow >= 0) {
        const QModelIndex choiceIndex = model->index(choiceRow, 1);
        QAbstractItemDelegate *delegate = form->view()->itemDelegateForColumn(1);
        expect(delegate != nullptr, QStringLiteral("取值列挂有参数代理"));
        if (delegate != nullptr) {
            QStyleOptionViewItem opt;
            opt.widget = form->view();
            opt.font = form->view()->font();
            opt.fontMetrics = form->view()->fontMetrics();
            opt.palette = form->view()->palette();
            opt.rect = QRect(0, 0, form->view()->columnWidth(1),
                             form->view()->verticalHeader()->defaultSectionSize());
            opt.state = QStyle::State_Enabled | QStyle::State_Active;
            const QSize hint = delegate->sizeHint(opt, choiceIndex);
            const QString shown = choiceIndex.data(Qt::DisplayRole).toString();
            expect(hint.width() > opt.fontMetrics.horizontalAdvance(shown) + 12,
                   QStringLiteral("选项类参数建议宽度含下拉箭头"));
            QImage canvas(opt.rect.size(), QImage::Format_ARGB32_Premultiplied);
            canvas.fill(opt.palette.color(QPalette::Base));
            QPainter painter(&canvas);
            delegate->paint(&painter, opt, choiceIndex);
            painter.end();
            const QRgb bg = opt.palette.color(QPalette::Base).rgb();
            int arrowInk = 0;
            for (int y = 2; y < canvas.height() - 2; ++y) {
                for (int x = canvas.width() - 18; x < canvas.width() - 2; ++x) {
                    if (x >= 0 && canvas.pixel(x, y) != bg) {
                        ++arrowInk;
                    }
                }
            }
            expect(arrowInk > 0, QStringLiteral("选项类参数默认画出下拉框边框与箭头"));
            QWidget *editor = delegate->createEditor(form->view()->viewport(), opt, choiceIndex);
            QComboBox *combo = qobject_cast<QComboBox *>(editor);
            expect(combo != nullptr && combo->count() == 2,
                   QStringLiteral("选项类参数可创建 QComboBox 编辑器"));
            delete editor;
        }
    }

    /* 定位目标取装置 1 下的第一个遥测（示例数据里的编号跟着主接线图样例走，不写死）。 */
    QString analogKey;
    const QString analogTable = QStringLiteral("RTANALOG");
    for (int r = 0; r < app->store()->rowCount(analogTable) && analogKey.isEmpty(); ++r) {
        if (app->store()->cell(analogTable, r, QStringLiteral("UNITID")) == QLatin1String("1")) {
            analogKey = app->store()->cell(analogTable, r, QStringLiteral("YCSIGNALID"));
        }
    }
    expect(!analogKey.isEmpty(), QStringLiteral("装置 1 下有遥测"));
    window->openPage(QStringLiteral("db.sites"));
    app->context()->report(MessageLevel::Warning, QStringLiteral("自检"), QStringLiteral("定位到装置 1 的遥测"),
                           QStringLiteral("db.unit:1"), QStringLiteral("RTANALOG:") + analogKey);
    expect(window->activateMessage(app->messages()->rowCount() - 1), QStringLiteral("信息输出双击打开出处"));
    RecordPage *unit = qobject_cast<RecordPage *>(window->currentPage());
    expect(unit != nullptr && unit->pageKey() == QLatin1String("db.unit:1"), QStringLiteral("切到装置页"));
    if (unit != nullptr) {
        RecordGrid *grid = unit->currentGrid();
        expect(grid != nullptr && grid->buffer()->table() == QLatin1String("RTANALOG") &&
                   grid->currentKey() == analogKey,
               QStringLiteral("定位到这个遥测的那一行"));
    }

    const int before = app->messages()->rowCount();
    window->checkAll();
    expect(app->messages()->rowCount() > before, QStringLiteral("检查(K) 的结果写到信息输出"));
}


void checkFepDeployPermission(StudioApp *app, StudioWindow *window) {
    QAction *deployAct = window->findChild<QAction *>(QStringLiteral("action.deployFep"));
    expect(deployAct != nullptr, QStringLiteral("工具菜单包含前置下发动作 action.deployFep"));
    if (deployAct == nullptr) {
        return;
    }

    // 1. 未登录态：菜单动作禁用、入口拒绝、直接实例化对话框也无法下发/回滚。
    app->logout();
    expect(!deployAct->isEnabled(), QStringLiteral("未登录时下发前置配置菜单项禁用"));
    const int beforeLogoutLog = app->messages()->rowCount();
    expect(!window->openFepDeploy() && app->messages()->rowCount() > beforeLogoutLog,
           QStringLiteral("未登录时调用 openFepDeploy 被拒绝并记告警日志"));

    FepDeployDialog dlg(app->context(), window);
    dlg.setAttribute(Qt::WA_DontShowOnScreen, true);
    QPushButton *exportBtn = dlg.findChild<QPushButton *>(QStringLiteral("fepDeploy.export"));
    QPushButton *pushBtn = dlg.findChild<QPushButton *>(QStringLiteral("fepDeploy.push"));
    QPushButton *rollbackBtn = dlg.findChild<QPushButton *>(QStringLiteral("fepDeploy.rollback"));
    expect(exportBtn != nullptr && pushBtn != nullptr && rollbackBtn != nullptr,
           QStringLiteral("前置下发对话框包含导出/下发/回滚按钮"));
    QString err;
    expect(!dlg.canDeploy(&err) && !exportBtn->isEnabled() && !pushBtn->isEnabled() &&
               !rollbackBtn->isEnabled(),
           QStringLiteral("未登录时前置下发对话框按钮全部禁用"));
    expect(!dlg.pushSelected(&err) && err.contains(QStringLiteral("未登录")),
           QStringLiteral("未登录时 pushSelected 明确拒绝：") + err);
    err.clear();
    expect(!dlg.rollbackSelected(&err) && err.contains(QStringLiteral("未登录")),
           QStringLiteral("未登录时 rollbackSelected 明确拒绝：") + err);

    // 2. 监视只读角色与运行值班角色：均无维护权限，禁止下发/回滚。
    QString loginErr;
    expect(app->login(QStringLiteral("监视"), QString(), &loginErr) && !app->context()->canEdit(),
           QStringLiteral("合成监视用户登录为只读：") + loginErr);
    expect(!deployAct->isEnabled() && !window->openFepDeploy(),
           QStringLiteral("监视用户无法打开前置下发对话框"));
    expect(!dlg.canDeploy(&err) && !exportBtn->isEnabled() && !pushBtn->isEnabled() &&
               !rollbackBtn->isEnabled(),
           QStringLiteral("监视用户下前置下发按钮禁用"));
    expect(!dlg.pushSelected(&err) && err.contains(QStringLiteral("维护权限")),
           QStringLiteral("监视用户 pushSelected 被拒：") + err);
    err.clear();
    expect(!dlg.rollbackSelected(&err) && err.contains(QStringLiteral("维护权限")),
           QStringLiteral("监视用户 rollbackSelected 被拒：") + err);

    expect(app->login(QStringLiteral("值班甲"), QString(), &loginErr) && !app->context()->canEdit(),
           QStringLiteral("合成值班用户登录无维护权限：") + loginErr);
    expect(!deployAct->isEnabled() && !window->openFepDeploy() && !dlg.pushSelected(&err) &&
               !dlg.rollbackSelected(&err),
           QStringLiteral("值班用户禁止下发/回滚前置配置"));

    // 3. 维护角色登录：菜单与对话框按钮联动启用；降权后立即恢复禁用并拒绝执行。
    expect(app->login(QStringLiteral("维护"), QString(), &loginErr) && app->context()->canEdit(),
           QStringLiteral("合成维护用户登录可编辑：") + loginErr);
    expect(deployAct->isEnabled() && dlg.canDeploy(&err) && exportBtn->isEnabled() &&
               pushBtn->isEnabled() && rollbackBtn->isEnabled(),
           QStringLiteral("维护角色登录后前置下发菜单与按钮联动启用"));

    expect(app->login(QStringLiteral("监视"), QString(), &loginErr),
           QStringLiteral("对话窗打开期间切换降权为监视用户：") + loginErr);
    expect(!deployAct->isEnabled() && !pushBtn->isEnabled() && !rollbackBtn->isEnabled() &&
               !dlg.pushSelected(&err) && !dlg.rollbackSelected(&err),
           QStringLiteral("降权后前置下发按钮立刻禁用并拒绝下发/回滚"));
}

void checkTaskbarSession(StudioApp *app) {
    app->logout();
    const QString channel = QStringLiteral("arp_studio_check_%1_%2")
                                .arg(QCoreApplication::applicationPid())
                                .arg(QDateTime::currentMSecsSinceEpoch() % 100000);
    arp::ui::SessionPublisher publisher;
    QString error;
    expect(publisher.listen(channel, &error), QStringLiteral("会话发布方监听：") + error);
    app->startSessionChannel(channel);
    arp::ui::Session session;
    session.begin(QStringLiteral("维护"), arp::ui::Role::Maintenance);
    publisher.publish(session);
    expect(waitFor([app]() { return app->context()->sessionOrigin() == SessionOrigin::Taskbar; }, 3000),
           QStringLiteral("任务栏登录带进组态工具"));
    publisher.publish(arp::ui::Session());
    expect(waitFor([app]() { return !app->context()->session().isLoggedIn(); }, 3000),
           QStringLiteral("任务栏注销后组态工具只读"));
    publisher.close();
}


}  // namespace

int runStudioCheck() {
    using namespace check_detail;
    g_previousHandler = qInstallMessageHandler(countTitleWarnings);
    StudioApp app(studioProduct());
    QString error;
    expect(app.loadFixture(&error), QStringLiteral("合成数据：") + error);
    app.registerModules();
    StudioWindow *window = app.createWindow();
    window->setPersistLayout(false);
    window->setAttribute(Qt::WA_DontShowOnScreen, true);
    window->resize(1600, 900);
    window->show();
    settle();

    checkFrame(window);
    checkOpenAll(&app, window);
    checkLoginAndUndo(&app, window);
    checkSaveAndLocate(&app, window);
    checkGraphics(&app, window);
    checkElementDialog(&app, window);
    checkPicturePopups(window);
    checkPointerEditing(window);
    checkNameLabels(window);
    checkPaintBounds(window);
    checkSymbolPalette(&app, window);
    checkPictureFiles(&app);
    checkTemplates(&app);
    checkIcdParsingRules();
    checkTemplatePages(&app, window);
    checkNetworkConfig(&app, window);
    checkBaysOverview(&app, window);
    checkSitesOverview(&app, window);
    checkNetworkOverviewEdit(&app, window);
    checkGridBatchEdit(window);
    checkUnitListBatchEdit(&app, window);
    checkUnitAndBayRules(&app, window);
    checkNetworkAndCommNodes(&app, window);
    checkCommUndoAndLegacyMount(&app, window);
    checkBulkDelete(window);
    checkEngineeringFlow(&app, window);
    checkSeqInNodeAndValidators(&app, window);
    checkFepDeployPermission(&app, window);
    checkTaskbarSession(&app);

    window->setCloseAnswer(CloseAnswer::Discard);
    window->close();
    expect(g_titleWarnings == 0,
           QStringLiteral("标题带修改标记占位，没有「[*]」警告（%1 条）").arg(g_titleWarnings));
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("arp_studio --check: %1 项通过，%2 项失败\n").arg(g_passes).arg(g_failures);
    return g_failures == 0 ? 0 : 1;
}


}  // namespace studio
}  // namespace arp
