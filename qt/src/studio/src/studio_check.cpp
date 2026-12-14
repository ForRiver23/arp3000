#include "studio_check.h"

#include "arp/canvas/analog_text.h"
#include "arp/commcfg/register_studio.h"
#include "arp/ui/symbol_colors.h"
#include "arp/canvas/document.h"
#include "arp/canvas/scene_data.h"
#include "arp/canvas/element_geometry.h"
#include "arp/canvas/line_attach.h"
#include "arp/canvas/measure_color.h"
#include "arp/canvas/unit_text.h"
#include "arp/canvas/chart_style.h"
#include "arp/canvas/control_action.h"
#include "arp/canvas/name_label_item.h"
#include "arp/canvas/picture_page.h"
#include "arp/canvas/picture_repository.h"
#include "arp/canvas/scene_editor.h"
#include "arp/canvas/table_style.h"
#include "arp/canvas/template_repository.h"
#include "arp/canvas/wiring_scene.h"
#include "arp/studio/config_page.h"
#include "arp/studio/drag_mime.h"
#include "arp/studio/modbus_rule_editor.h"
#include "arp/studio/navigator_tree.h"
#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_renderer.h"
#include "arp/studio/param_form.h"
#include "arp/studio/record_buffer.h"
#include "arp/studio/record_grid.h"
#include "record_model.h"
#include "arp/studio/record_page.h"
#include "arp/studio/schema.h"
#include "arp/studio/seq_in_node.h"
#include "arp/studio/studio_validator.h"
#include "arp/ui/session_publisher.h"
#include "bay_actions.h"
#include "database_pages.h"
#include "field_rules.h"
#include "arp/studio/studio_app.h"
#include "studio_modules.h"
#include "arp/studio/studio_window.h"
#include "synthetic_fixture.h"
#include "overview_model.h"
#include "overview_page.h"
#include "unit_model.h"
#include "unit_page.h"

#include <QAbstractItemDelegate>
#include <QAbstractItemModel>
#include <QItemSelection>
#include <QMetaProperty>
#include <QStyleOptionViewItem>
#include <QAction>
#include <QAbstractButton>
#include <QRegularExpression>
#include <QTableWidget>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QComboBox>
#include <QCheckBox>
#include <QColorDialog>
#include <QGroupBox>
#include <QTreeWidgetItemIterator>
#include <QTreeWidget>
#include <QPlainTextEdit>
#include <QApplication>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialog>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QFile>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsView>
#include <QFontComboBox>
#include <QHeaderView>
#include <QImage>
#include <QPainter>
#include <QStyleOptionGraphicsItem>
#include <QLabel>
#include <QKeySequence>
#include <QScrollBar>
#include <QKeyEvent>
#include <QLineEdit>
#include <QGraphicsEllipseItem>
#include <QLineF>
#include <QListWidget>
#include <QMimeData>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QUndoStack>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTextStream>
#include <QMenu>
#include <QToolBar>
#include <QGraphicsSceneContextMenuEvent>
#include <QTimer>
#include <QToolBox>
#include <QToolButton>
#include <QUndoStack>

#include <functional>
#include <memory>
#include <typeinfo>

// QtWidgets 导出的快捷键分派（QTest 按键就是先调它）：自检用它模拟真按键。
Q_WIDGETS_EXPORT bool qt_sendShortcutOverrideEvent(QObject *o, ulong timestamp, int k,
                                                   Qt::KeyboardModifiers mods, const QString &text,
                                                   bool autorep, ushort count);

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

void checkTemplates(StudioApp *app) {
    QTemporaryDir dir;
    expect(dir.isValid(), QStringLiteral("临时目录"));
    const QString path = dir.filePath(QStringLiteral("model.txt"));
    QString error;
    expect(exportUnitModel(app->context(), QStringLiteral("1"), path, &error), QStringLiteral("导出模板：") + error);
    UnitModelFile file;
    expect(readUnitModelFile(path, &file, &error) && file.points.size() == 4,
           QStringLiteral("读回模板文件有 4 个点：") + error);
    expect(!importUnitModel(app->context(), path, nullptr, &error), QStringLiteral("同名模板导入被拒"));
    QHash<QString, QString> unit;
    unit.insert(QStringLiteral("UNITID"), QStringLiteral("9"));
    unit.insert(QStringLiteral("UNITNAME"), QStringLiteral("合成新装置"));
    const QList<GeneratedPoints> generated = generateUnitPoints(app->store(), file.points, unit);
    int analog = 0;
    int digital = 0;
    int control = 0;
    for (int i = 0; i < generated.size(); ++i) {
        const int count = generated.at(i).rows.size();
        if (generated.at(i).table == QLatin1String("RTANALOG")) {
            analog = count;
        } else if (generated.at(i).table == QLatin1String("RTDIGITAL")) {
            digital = count;
        } else if (generated.at(i).table == QLatin1String("RTCONTROL")) {
            control = count;
        }
    }
    expect(analog == 2 && digital == 1 && control == 1, QStringLiteral("按模板生成 2 遥测 1 遥信 1 遥控"));

    /* IEC 61850 .icd 文件导入：覆盖 DataTypeTemplates、TEMPLATE→type 命名、WYE 分相展开、
     * 非数据集遥控(SPC)/定值(ASG)/装置信息(DPL)、保护测量值、录波、GOOSE、多 AP 与四遥点生成。 */
    const QString icdPath = dir.filePath(QStringLiteral("sample_relay.icd"));
    QFile icdFile(icdPath);
    expect(icdFile.open(QIODevice::WriteOnly | QIODevice::Truncate), QStringLiteral("写入临时 ICD 文件"));
    const QByteArray icdXml = QByteArray(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<SCL xmlns=\"http://www.iec.ch/61850/2003/SCL\">\n"
        "  <IED name=\"TEMPLATE\" type=\"ARP_SYN_ICD\" desc=\"合成保护模板\" manufacturer=\"合成厂家\">\n"
        "    <AccessPoint name=\"G1\">\n"
        "      <Server>\n"
        "        <LDevice inst=\"GOOSE\">\n"
        "          <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T_LLN0\">\n"
        "            <DataSet name=\"dsGOOSE\">\n"
        "              <FCDA ldInst=\"MEAS\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"Ind1\" daName=\"stVal\" fc=\"ST\"/>\n"
        "            </DataSet>\n"
        "            <GSEControl name=\"gocb1\" datSet=\"dsGOOSE\"/>\n"
        "          </LN0>\n"
        "        </LDevice>\n"
        "      </Server>\n"
        "    </AccessPoint>\n"
        "    <AccessPoint name=\"S1\">\n"
        "      <Server>\n"
        "        <LDevice inst=\"MEAS\">\n"
        "          <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T_LLN0\">\n"
        "            <DataSet name=\"dsAin\">\n"
        "              <FCDA ldInst=\"MEAS\" lnClass=\"MMXU\" lnInst=\"1\" doName=\"PhV\" fc=\"MX\"/>\n"
        "            </DataSet>\n"
        "            <DataSet name=\"dsDin\">\n"
        "              <FCDA ldInst=\"MEAS\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"Ind1\" fc=\"ST\"/>\n"
        "            </DataSet>\n"
        "            <DataSet name=\"dsLog\">\n"
        "              <FCDA ldInst=\"MEAS\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"Ind1\" fc=\"ST\"/>\n"
        "            </DataSet>\n"
        "            <ReportControl name=\"brcbDin\" datSet=\"dsDin\" buffered=\"true\"/>\n"
        "            <LogControl name=\"lcb1\" datSet=\"dsLog\"/>\n"
        "            <DOI name=\"LEDRs\" desc=\"信号复归\"><DAI name=\"dU\"><Val>复归</Val></DAI></DOI>\n"
        "            <DOI name=\"DeviceName\" desc=\"装置名称\"><DAI name=\"dU\"><Val>装置名称</Val></DAI></DOI>\n"
        "            <DOI name=\"LimitVal\" desc=\"越限定值\"><SDI name=\"setMag\"><DAI name=\"f\" sAddr=\"SG02\"/></SDI><DAI name=\"dU\"><Val>越限定值</Val></DAI></DOI>\n"
        "          </LN0>\n"
        "          <LN lnClass=\"LPHD\" inst=\"1\" lnType=\"T_LPHD\">\n"
        "            <DOI name=\"PhyNam\" desc=\"Device Info\"><DAI name=\"dU\"><Val>装置铭牌</Val></DAI></DOI>\n"
        "          </LN>\n"
        "          <LN lnClass=\"MMXU\" inst=\"1\" lnType=\"T_MMXU\">\n"
        "            <DOI name=\"PhV\" desc=\"相电压\">\n"
        "              <SDI name=\"phsA\"><SDI name=\"cVal\"><SDI name=\"mag\"><DAI name=\"f\" sAddr=\"YC_A\"/></SDI></SDI><SDI name=\"units\"><DAI name=\"multiplier\"><Val>k</Val></DAI><DAI name=\"SIUnit\"><Val>V</Val></DAI></SDI><SDI name=\"magSVC\"><DAI name=\"scaleFactor\"><Val>0.01</Val></DAI><DAI name=\"offset\"><Val>0.5</Val></DAI></SDI><DAI name=\"db\"><Val>500</Val></DAI><DAI name=\"zeroDb\"><Val>20</Val></DAI><SDI name=\"rangeC\"><SDI name=\"max\"><DAI name=\"f\"><Val>120</Val></DAI></SDI><SDI name=\"hLim\"><DAI name=\"f\"><Val>115</Val></DAI></SDI><SDI name=\"lLim\"><DAI name=\"f\"><Val>95</Val></DAI></SDI></SDI><DAI name=\"dU\"><Val>A相电压</Val></DAI></SDI>\n"
        "              <SDI name=\"phsB\"><SDI name=\"cVal\"><SDI name=\"mag\"><DAI name=\"f\" sAddr=\"YC_B\"/></SDI></SDI><DAI name=\"dU\"><Val>B相电压</Val></DAI></SDI>\n"
        "              <SDI name=\"phsC\"><SDI name=\"cVal\"><SDI name=\"mag\"><DAI name=\"f\" sAddr=\"YC_C\"/></SDI></SDI><DAI name=\"dU\"><Val>C相电压</Val></DAI></SDI>\n"
        "            </DOI>\n"
        "          </LN>\n"
        "          <LN lnClass=\"GGIO\" inst=\"1\" lnType=\"T_GGIO\">\n"
        "            <DOI name=\"Ind1\"><DAI name=\"stVal\" sAddr=\"YX01\"/><DAI name=\"dU\"><Val>断路器合位</Val></DAI></DOI>\n"
        "          </LN>\n"
        "          <LN lnClass=\"MMTR\" inst=\"1\" lnType=\"T_MMTR\">\n"
        "            <DOI name=\"TotWh\"><DAI name=\"dU\" sAddr=\"YM01\"><Val>正向有功电度</Val></DAI></DOI>\n"
        "          </LN>\n"
        "        </LDevice>\n"
        "        <LDevice inst=\"PROT\">\n"
        "          <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T_LLN0\">\n"
        "            <DataSet name=\"dsRelayAin\">\n"
        "              <FCDA ldInst=\"PROT\" lnClass=\"MMXU\" lnInst=\"2\" doName=\"Hz\" fc=\"MX\"/>\n"
        "            </DataSet>\n"
        "            <DataSet name=\"dsTripInfo\">\n"
        "              <FCDA ldInst=\"PROT\" lnClass=\"PTRC\" lnInst=\"1\" doName=\"Tr\" fc=\"ST\"/>\n"
        "            </DataSet>\n"
        "            <DataSet name=\"dsRelayEna\">\n"
        "              <FCDA ldInst=\"PROT\" lnClass=\"GGIO\" lnInst=\"2\" doName=\"Ena1\" fc=\"ST\"/>\n"
        "            </DataSet>\n"
        "            <DataSet name=\"dsSetting\">\n"
        "              <FCDA ldInst=\"PROT\" lnClass=\"PTOC\" lnInst=\"1\" doName=\"StrVal\" fc=\"SG\"/>\n"
        "            </DataSet>\n"
        "            <DataSet name=\"dsRelayRec\">\n"
        "              <FCDA ldInst=\"PROT\" lnClass=\"RDRE\" lnInst=\"1\" doName=\"RcdMade\" fc=\"ST\"/>\n"
        "            </DataSet>\n"
        "          </LN0>\n"
        "          <LN lnClass=\"MMXU\" inst=\"2\" lnType=\"T_MMXU2\">\n"
        "            <DOI name=\"Hz\"><DAI name=\"dU\"><Val>保护频率</Val></DAI></DOI>\n"
        "          </LN>\n"
        "          <LN lnClass=\"PTRC\" inst=\"1\" lnType=\"T_PTRC\">\n"
        "            <DOI name=\"Tr\"><DAI name=\"dU\"><Val>过流一段动作</Val></DAI></DOI>\n"
        "          </LN>\n"
        "          <LN lnClass=\"GGIO\" inst=\"2\" lnType=\"T_GGIO\">\n"
        "            <DOI name=\"Ena1\"><DAI name=\"dU\"><Val>过流保护软压板</Val></DAI></DOI>\n"
        "          </LN>\n"
        "          <LN lnClass=\"PTOC\" inst=\"1\" lnType=\"T_PTOC\">\n"
        "            <DOI name=\"StrVal\"><DAI name=\"dU\"><Val>过流一段定值</Val></DAI></DOI>\n"
        "          </LN>\n"
        "          <LN lnClass=\"RDRE\" inst=\"1\" lnType=\"T_RDRE\">\n"
        "            <DOI name=\"RcdMade\"><DAI name=\"dU\"><Val>录波完成</Val></DAI></DOI>\n"
        "          </LN>\n"
        "        </LDevice>\n"
        "      </Server>\n"
        "    </AccessPoint>\n"
        "  </IED>\n"
        "  <DataTypeTemplates>\n"
        "    <LNodeType id=\"T_LLN0\" lnClass=\"LLN0\">\n"
        "      <DO name=\"LEDRs\" type=\"DO_SPC\"/>\n"
        "      <DO name=\"DeviceName\" type=\"DO_DPL\"/>\n"
        "      <DO name=\"LimitVal\" type=\"DO_ASG\"/>\n"
        "    </LNodeType>\n"
        "    <LNodeType id=\"T_LPHD\" lnClass=\"LPHD\"><DO name=\"PhyNam\" type=\"DO_DPL\"/></LNodeType>\n"
        "    <LNodeType id=\"T_MMXU\" lnClass=\"MMXU\"><DO name=\"PhV\" type=\"DO_WYE\"/></LNodeType>\n"
        "    <LNodeType id=\"T_MMXU2\" lnClass=\"MMXU\"><DO name=\"Hz\" type=\"DO_MV\"/></LNodeType>\n"
        "    <LNodeType id=\"T_GGIO\" lnClass=\"GGIO\"><DO name=\"Ind1\" type=\"DO_SPS\"/><DO name=\"Ena1\" type=\"DO_SPG\"/></LNodeType>\n"
        "    <LNodeType id=\"T_MMTR\" lnClass=\"MMTR\"><DO name=\"TotWh\" type=\"DO_BCR\"/></LNodeType>\n"
        "    <LNodeType id=\"T_PTRC\" lnClass=\"PTRC\"><DO name=\"Tr\" type=\"DO_ACT\"/></LNodeType>\n"
        "    <LNodeType id=\"T_PTOC\" lnClass=\"PTOC\"><DO name=\"StrVal\" type=\"DO_ASG\"/></LNodeType>\n"
        "    <LNodeType id=\"T_RDRE\" lnClass=\"RDRE\"><DO name=\"RcdMade\" type=\"DO_SPS\"/></LNodeType>\n"
        "    <DOType id=\"DO_SPC\" cdc=\"SPC\"><DA name=\"Oper\" fc=\"CO\" bType=\"Struct\"/><DA name=\"stVal\" fc=\"ST\" bType=\"BOOLEAN\"/></DOType>\n"
        "    <DOType id=\"DO_DPL\" cdc=\"DPL\"><DA name=\"dU\" fc=\"DC\" bType=\"Unicode255\"/></DOType>\n"
        "    <DOType id=\"DO_ASG\" cdc=\"ASG\"><DA name=\"setMag\" fc=\"SE\" bType=\"Struct\"/></DOType>\n"
        "    <DOType id=\"DO_WYE\" cdc=\"WYE\"><SDO name=\"phsA\" type=\"DO_CMV\"/><SDO name=\"phsB\" type=\"DO_CMV\"/><SDO name=\"phsC\" type=\"DO_CMV\"/></DOType>\n"
        "    <DOType id=\"DO_CMV\" cdc=\"CMV\"><DA name=\"cVal\" fc=\"MX\" bType=\"Struct\"/><DA name=\"q\" fc=\"MX\" bType=\"Quality\"/></DOType>\n"
        "    <DOType id=\"DO_MV\" cdc=\"MV\"><DA name=\"mag\" fc=\"MX\" bType=\"Struct\"/></DOType>\n"
        "    <DOType id=\"DO_SPS\" cdc=\"SPS\"><DA name=\"stVal\" fc=\"ST\" bType=\"BOOLEAN\"/><DA name=\"q\" fc=\"ST\" bType=\"Quality\"/><DA name=\"t\" fc=\"ST\" bType=\"Timestamp\"/></DOType>\n"
        "    <DOType id=\"DO_SPG\" cdc=\"SPG\"><DA name=\"setVal\" fc=\"SP\" bType=\"BOOLEAN\"/></DOType>\n"
        "    <DOType id=\"DO_BCR\" cdc=\"BCR\"><DA name=\"actVal\" fc=\"ST\" bType=\"INT32\"/></DOType>\n"
        "    <DOType id=\"DO_ACT\" cdc=\"ACT\"><DA name=\"general\" fc=\"ST\" bType=\"BOOLEAN\"/><DA name=\"phsA\" fc=\"ST\" bType=\"BOOLEAN\"/><DA name=\"q\" fc=\"ST\" bType=\"Quality\"/><DA name=\"t\" fc=\"ST\" bType=\"Timestamp\"/></DOType>\n"
        "  </DataTypeTemplates>\n"
        "</SCL>\n");
    icdFile.write(icdXml);
    icdFile.close();
    expect(isIcdFilePath(icdPath), QStringLiteral("识别 .icd 扩展名"));
    QString icdModelId;
    expect(importUnitModel(app->context(), icdPath, &icdModelId, &error) && !icdModelId.isEmpty(),
           QStringLiteral("导入 ICD 模板成功：") + error);
    const int icdRow = app->store()->findRow(QStringLiteral("CFGUNITMODEL"),
                                             QStringLiteral("UNITMODELID"), icdModelId);
    expect(
        icdRow >= 0 &&
            app->store()->cell(QStringLiteral("CFGUNITMODEL"), icdRow,
                               QStringLiteral("UNITMODELNAME")) == QLatin1String("ARP_SYN_ICD") &&
            app->store()->cell(QStringLiteral("CFGUNITMODEL"), icdRow,
                               QStringLiteral("UNITTYPE")) == QLatin1String("6") &&
            app->store()->cell(QStringLiteral("CFGUNITMODEL"), icdRow,
                               QStringLiteral("SERVERNAME61850")) == QLatin1String("TEMPLATE"),
        QStringLiteral("TEMPLATE 名称回退到 IED type，UNITTYPE=6，SERVERNAME61850 为 IED 名"));
    expect(!importUnitModel(app->context(), icdPath, nullptr, &error),
           QStringLiteral("同名 ICD 模板重复导入被拒"));
    error.clear();
    QVector<RecordRow> icdPoints;
    expect(app->store()->loadModelPoints(QStringLiteral("ARP_SYN_ICD"), &icdPoints, &error) &&
               icdPoints.size() == 17,
           QStringLiteral("ICD 模板点表读回 17 个点（WYE 展开 3 相 + LPHD.PhyNam 4 项 + "
                          "非数据集遥控/定值/铭牌）：") +
               error);
    const QVector<ModelPointKind> kinds = modelPointKinds();
    int classifiedKinds = 0;
    for (int k = 0; k < kinds.size(); ++k) {
        if (!modelPointRows(kinds.at(k), icdPoints).isEmpty()) {
            ++classifiedKinds;
        }
    }
    expect(classifiedKinds == 7,
           QStringLiteral(
               "ICD 点表分到 7 个对应页签（五遥配置/事件/保护测量值/软压板/定值/录波/装置信息）"));
    const TableDef &ptDef = unitModelPointTable();
    bool foundPhaseA = false;
    bool foundPhaseC = false;
    bool foundGooseYx = false;
    bool foundSettingNoDs = false;
    bool foundCtrlNoDs = false;
    bool foundSoftSwitchYx = false;
    for (int i = 0; i < icdPoints.size(); ++i) {
        const RecordRow &r = icdPoints.at(i);
        if (r.value(ptDef.indexOf(QStringLiteral("YCPROPERTYNAME"))) == QStringLiteral("A相电压") &&
            r.value(ptDef.indexOf(QStringLiteral("YCSADDR61850"))) == QLatin1String("YC_A") &&
            r.value(ptDef.indexOf(QStringLiteral("YCLEVEL61850"))) ==
                QLatin1String("1,0,1,1,1,1") &&
            r.value(ptDef.indexOf(QStringLiteral("YCMMSDATATYPE61850"))) == QLatin1String("3") &&
            r.value(ptDef.indexOf(QStringLiteral("YCDATASETNAME61850"))) ==
                QLatin1String("TEMPLATEMEAS/LLN0$dsAin") &&
            r.value(ptDef.indexOf(QStringLiteral("YCSCALE"))) == QLatin1String("0.01") &&
            r.value(ptDef.indexOf(QStringLiteral("YCMAXVALUE"))) == QLatin1String("120") &&
            r.value(ptDef.indexOf(QStringLiteral("YCEXTINFO")))
                .contains(QStringLiteral("死区=500")) &&
            r.value(ptDef.indexOf(QStringLiteral("YCEXTINFO")))
                .contains(QStringLiteral("偏移=0.5"))) {
            foundPhaseA = true;
        }
        if (r.value(ptDef.indexOf(QStringLiteral("YCPROPERTYNAME"))) == QStringLiteral("C相电压") &&
            r.value(ptDef.indexOf(QStringLiteral("YCSADDR61850"))) == QLatin1String("YC_C")) {
            foundPhaseC = true;
        }
        if (r.value(ptDef.indexOf(QStringLiteral("YXTYPE"))) == QStringLiteral("断路器合位") &&
            r.value(ptDef.indexOf(QStringLiteral("YXDATASETNAME61850"))) ==
                QLatin1String("TEMPLATEMEAS/LLN0$dsDin") &&
            r.value(ptDef.indexOf(QStringLiteral("YXGOOSEDATASETNAME"))) ==
                QLatin1String("TEMPLATEGOOSE/LLN0$dsGOOSE") &&
            r.value(ptDef.indexOf(QStringLiteral("YXLEVEL61850"))) == QLatin1String("1,0,1") &&
            r.value(ptDef.indexOf(QStringLiteral("YXSOEQLEVEL61850"))) == QLatin1String("1,0,2") &&
            r.value(ptDef.indexOf(QStringLiteral("YXSOETLEVEL61850"))) == QLatin1String("1,0,3")) {
            foundGooseYx = true;
        }
        if (r.value(ptDef.indexOf(QStringLiteral("YXTYPE"))) == QStringLiteral("过流保护软压板") &&
            r.value(ptDef.indexOf(QStringLiteral("SOFTSWITCHNAME"))) ==
                QStringLiteral("过流保护软压板")) {
            foundSoftSwitchYx = true;
        }
        if (r.value(ptDef.indexOf(QStringLiteral("DEFTYPENAME"))) == QStringLiteral("越限定值") &&
            r.value(ptDef.indexOf(QStringLiteral("DEFSADDR61850"))) == QLatin1String("SG02") &&
            r.value(ptDef.indexOf(QStringLiteral("DEFDATASETNAME61850"))).isEmpty()) {
            foundSettingNoDs = true;
        }
        if (r.value(ptDef.indexOf(QStringLiteral("YKTYPE"))) == QStringLiteral("复归") &&
            r.value(ptDef.indexOf(QStringLiteral("YKMMSVARNAME61850"))) ==
                QLatin1String("TEMPLATEMEAS/LLN0$CO$LEDRs$Oper$ctlVal")) {
            foundCtrlNoDs = true;
        }
    }
    expect(
        foundPhaseA && foundPhaseC && foundGooseYx && foundSettingNoDs && foundCtrlNoDs &&
            foundSoftSwitchYx,
        QStringLiteral(
            "WYE 分相数值层级、GOOSE/Report 分离、软压板进遥信、非数据集定值与叶子遥控均准确解析"));
    int replacedCount = 0;
    expect(replaceUnitModelPointsFromFile(app->context(), icdModelId, icdPath, &replacedCount,
                                          &error) &&
               replacedCount == 17,
           QStringLiteral("用 ICD 文件替换已有模板点表：") + error);
    const QList<GeneratedPoints> icdGen = generateUnitPoints(app->store(), icdPoints, unit);
    int icdYc = 0;
    int icdYx = 0;
    int icdYk = 0;
    int icdYm = 0;
    QString firstYxName;
    QString firstYkName;
    QString firstYmMms;
    bool analogScaleDbMapped = false;
    for (int i = 0; i < icdGen.size(); ++i) {
        if (icdGen.at(i).table == QLatin1String("RTANALOG")) {
            icdYc = icdGen.at(i).rows.size();
            const TableDef *ycDef = findTable(QStringLiteral("RTANALOG"));
            const RecordRow &yc0 = icdGen.at(i).rows.first();
            analogScaleDbMapped =
                yc0.value(ycDef->indexOf(QStringLiteral("SCALE"))) == QLatin1String("0.01") &&
                yc0.value(ycDef->indexOf(QStringLiteral("TIMESPARA"))) == QLatin1String("0.01") &&
                yc0.value(ycDef->indexOf(QStringLiteral("ADDPARA"))) == QLatin1String("0.5") &&
                yc0.value(ycDef->indexOf(QStringLiteral("SENSITY"))) == QLatin1String("500") &&
                yc0.value(ycDef->indexOf(QStringLiteral("ALARMTOP"))) == QLatin1String("115") &&
                yc0.value(ycDef->indexOf(QStringLiteral("ALARMBOTTOM"))) == QLatin1String("95") &&
                yc0.value(ycDef->indexOf(QStringLiteral("SIGUNITNAMEID"))) == QLatin1String("1");
        } else if (icdGen.at(i).table == QLatin1String("RTDIGITAL")) {
            icdYx = icdGen.at(i).rows.size();
            firstYxName = icdGen.at(i).rows.first().value(
                findTable(QStringLiteral("RTDIGITAL"))->indexOf(QStringLiteral("YXSIGNALNAME")));
        } else if (icdGen.at(i).table == QLatin1String("RTCONTROL")) {
            icdYk = icdGen.at(i).rows.size();
            firstYkName = icdGen.at(i).rows.first().value(
                findTable(QStringLiteral("RTCONTROL"))->indexOf(QStringLiteral("CTRLSIGNALNAME")));
        } else if (icdGen.at(i).table == QLatin1String("RTPOWER")) {
            icdYm = icdGen.at(i).rows.size();
            firstYmMms = icdGen.at(i).rows.first().value(
                findTable(QStringLiteral("RTPOWER"))->indexOf(QStringLiteral("MMSVARNAME")));
        }
    }
    expect(icdYc == 4 && icdYx == 3 && icdYk == 1 && icdYm == 1 && analogScaleDbMapped &&
               firstYxName.contains(QStringLiteral("断路器合位")) &&
               firstYkName.contains(QStringLiteral("复归")) &&
               firstYmMms == QLatin1String("TEMPLATEMEAS/MMTR1$ST$TotWh$actVal"),
           QStringLiteral(
               "ICD 模板生成 4 遥测(3 分相+1 保护测量) 3 遥信(合位+跳闸事件+软压板) 1 遥控 1 遥脉"));
    if (icdRow >= 0) {
        app->store()->removeRow(QStringLiteral("CFGUNITMODEL"), icdRow, &error);
    }
}

/* 合成 CID：每条解析规则一个对象（规则来自真实厂家 CID/ICD 的实测，名称都是合成的）。
 * S1 是 MMS 服务端；G1（GOOSE）、M1（采样值）的 Server 下各有一个 LD，不应进点表。 */
QByteArray icdRulesXml() {
    return QByteArray(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<SCL xmlns=\"http://www.iec.ch/61850/2003/SCL\">\n"
        " <IED name=\"ARPCHK\" type=\"ARP_RULES\">\n"
        "  <AccessPoint name=\"S1\"><Server><LDevice inst=\"MEAS\">\n"
        "   <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T_LLN0\">\n"
        "    <DataSet name=\"dsDin\">\n"
        "     <FCDA ldInst=\"MEAS\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"Ind2\" fc=\"ST\"/>\n"
        "     <FCDA ldInst=\"MEAS\" lnClass=\"SIML\" lnInst=\"1\" doName=\"GasAlm\" fc=\"ST\"/>\n"
        "     <FCDA ldInst=\"MEAS\" lnClass=\"CSWI\" lnInst=\"1\" doName=\"Pos\" fc=\"ST\"/>\n"
        "    </DataSet>\n"
        "    <DataSet name=\"dsAlarm\"><FCDA ldInst=\"MEAS\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"Ind3\" fc=\"ST\"/></DataSet>\n"
        "    <DataSet name=\"dsSetting\"><FCDA ldInst=\"MEAS\" lnClass=\"PTOC\" lnInst=\"1\" doName=\"Enable\" fc=\"SG\"/></DataSet>\n"
        "    <ReportControl name=\"brcbDin\" datSet=\"dsDin\"/><ReportControl name=\"brcbAlm\" datSet=\"dsAlarm\"/>\n"
        "    <DOI name=\"Mod\" desc=\"Mod\"/>\n"
        "    <DOI name=\"FuncEna1\"><DAI name=\"ctlModel\"><Val>status-only</Val></DAI><DAI name=\"dU\"><Val>undefine</Val></DAI></DOI>\n"
        "   </LN0>\n"
        "   <LN lnClass=\"GGIO\" inst=\"1\" lnType=\"T_GGIO\">\n"
        "    <DOI name=\"Ind1\"><DAI name=\"dU\"><Val>TWJ</Val></DAI></DOI>\n"
        "    <DOI name=\"Ind2\"><DAI name=\"dU\"><Val>检修硬压板</Val></DAI></DOI>\n"
        "    <DOI name=\"Ind3\"><DAI name=\"dU\"><Val>软压板错</Val></DAI></DOI>\n"
        "   </LN>\n"
        "   <LN lnClass=\"SIML\" inst=\"1\" lnType=\"T_SIML\">\n"
        "    <DOI name=\"TotHyd\" desc=\"总烃\"><DAI name=\"dU\"><Val>TotHyd</Val></DAI></DOI>\n"
        "    <DOI name=\"GasAlm\"><DAI name=\"dU\"><Val>气体告警</Val></DAI></DOI>\n"
        "   </LN>\n"
        "   <LN lnClass=\"ZBAT\" inst=\"1\" lnType=\"T_ZBAT\"><DOI name=\"CellAlm\"><DAI name=\"dU\"><Val>单体电池故障</Val></DAI></DOI></LN>\n"
        "   <LN lnClass=\"MMXU\" inst=\"1\" lnType=\"T_MMXU\"><DOI name=\"PhV\" desc=\"保护相电压\">\n"
        "    <SDI name=\"phsA\"><DAI name=\"dU\"><Val>Ua1</Val></DAI></SDI><SDI name=\"phsB\"><DAI name=\"dU\"><Val>Ub1</Val></DAI></SDI>\n"
        "   </DOI></LN>\n"
        "   <LN lnClass=\"MMXU\" inst=\"2\" lnType=\"T_MMXU\"><DOI name=\"PhV\" desc=\"PhV\">\n"
        "    <SDI name=\"phsA\"><SDI name=\"cVal\"><SDI name=\"mag\" desc=\"Ua幅值\"/></SDI><DAI name=\"dU\"><Val>Ua</Val></DAI></SDI>\n"
        "   </DOI></LN>\n"
        "   <LN lnClass=\"PTRC\" inst=\"1\" lnType=\"T_PTRC\"><DOI name=\"TrStrp\"><DAI name=\"ctlModel\"><Val>status-only</Val></DAI><DAI name=\"dU\"><Val>Trip strap</Val></DAI></DOI></LN>\n"
        "   <LN lnClass=\"PTOC\" inst=\"1\" lnType=\"T_PTOC\"><DOI name=\"Enable\"><DAI name=\"dU\"><Val>过流投入</Val></DAI></DOI></LN>\n"
        "   <LN lnClass=\"CSWI\" inst=\"1\" lnType=\"T_CSWI\"><DOI name=\"Pos\"><DAI name=\"dU\"><Val>断路器位置</Val></DAI></DOI></LN>\n"
        "  </LDevice></Server></AccessPoint>\n"
        "  <AccessPoint name=\"G1\"><Server><LDevice inst=\"PIGO\">\n"
        "   <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T_LLN0\">\n"
        "    <DataSet name=\"dsGOOSE\"><FCDA ldInst=\"PIGO\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"Ind1\" fc=\"ST\"/></DataSet>\n"
        "    <GSEControl name=\"gocb1\" datSet=\"dsGOOSE\"/>\n"
        "   </LN0>\n"
        "   <LN lnClass=\"GGIO\" inst=\"1\" lnType=\"T_GGIO\"><DOI name=\"Ind1\"><DAI name=\"dU\"><Val>出口</Val></DAI></DOI></LN>\n"
        "  </LDevice></Server></AccessPoint>\n"
        "  <AccessPoint name=\"M1\"><Server><LDevice inst=\"MU\">\n"
        "   <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T_LLN0\"><SampledValueControl name=\"smv1\" datSet=\"dsSV\"/></LN0>\n"
        "   <LN lnClass=\"GGIO\" inst=\"2\" lnType=\"T_GGIO\"><DOI name=\"Ind1\"><DAI name=\"dU\"><Val>采样</Val></DAI></DOI></LN>\n"
        "  </LDevice></Server></AccessPoint>\n"
        " </IED>\n"
        " <DataTypeTemplates>\n"
        "  <LNodeType id=\"T_LLN0\" lnClass=\"LLN0\"><DO name=\"Mod\" type=\"DO_INC\" desc=\"模式\"/><DO name=\"FuncEna1\" type=\"DO_SPC\" desc=\"功能压板1\"/></LNodeType>\n"
        "  <LNodeType id=\"T_GGIO\" lnClass=\"GGIO\"><DO name=\"Ind1\" type=\"DO_SPS\" desc=\"开入1\"/><DO name=\"Ind2\" type=\"DO_SPS\"/><DO name=\"Ind3\" type=\"DO_SPS\"/></LNodeType>\n"
        "  <LNodeType id=\"T_SIML\" lnClass=\"SIML\"><DO name=\"TotHyd\" type=\"DO_MV\"/><DO name=\"GasAlm\" type=\"DO_SPS\"/></LNodeType>\n"
        "  <LNodeType id=\"T_ZBAT\" lnClass=\"ZBAT\"><DO name=\"CellAlm\" type=\"DO_SPS\"/></LNodeType>\n"
        "  <LNodeType id=\"T_MMXU\" lnClass=\"MMXU\"><DO name=\"PhV\" type=\"DO_WYE\"/></LNodeType>\n"
        "  <LNodeType id=\"T_PTRC\" lnClass=\"PTRC\"><DO name=\"TrStrp\" type=\"DO_SPC\"/></LNodeType>\n"
        "  <LNodeType id=\"T_PTOC\" lnClass=\"PTOC\"><DO name=\"Enable\" type=\"DO_SPG\"/></LNodeType>\n"
        "  <LNodeType id=\"T_CSWI\" lnClass=\"CSWI\"><DO name=\"Pos\" type=\"DO_DPC\"/></LNodeType>\n"
        "  <DOType id=\"DO_INC\" cdc=\"INC\"><DA name=\"stVal\" fc=\"ST\" bType=\"INT32\"/></DOType>\n"
        "  <DOType id=\"DO_SPC\" cdc=\"SPC\"><DA name=\"Oper\" fc=\"CO\" bType=\"Struct\"/><DA name=\"stVal\" fc=\"ST\" bType=\"BOOLEAN\"/></DOType>\n"
        "  <DOType id=\"DO_DPC\" cdc=\"DPC\"><DA name=\"Oper\" fc=\"CO\" bType=\"Struct\"/><DA name=\"stVal\" fc=\"ST\" bType=\"Dbpos\"/></DOType>\n"
        "  <DOType id=\"DO_SPS\" cdc=\"SPS\"><DA name=\"stVal\" fc=\"ST\" bType=\"BOOLEAN\"/></DOType>\n"
        "  <DOType id=\"DO_MV\" cdc=\"MV\"><DA name=\"mag\" fc=\"MX\" bType=\"Struct\"/></DOType>\n"
        "  <DOType id=\"DO_WYE\" cdc=\"WYE\"><SDO name=\"phsA\" type=\"DO_CMV\"/><SDO name=\"phsB\" type=\"DO_CMV\"/></DOType>\n"
        "  <DOType id=\"DO_CMV\" cdc=\"CMV\"><DA name=\"cVal\" fc=\"MX\" bType=\"Struct\"/></DOType>\n"
        "  <DOType id=\"DO_SPG\" cdc=\"SPG\"><DA name=\"setVal\" fc=\"SG\" bType=\"BOOLEAN\"/></DOType>\n"
        " </DataTypeTemplates>\n"
        "</SCL>\n");
}

/* 模板点表里任意 MMS 变量名列等于 mmsVar 的那一行的 column 列；没有这一行时为空。 */
QString icdCell(const IcdUnitModel &model, const QString &mmsVar, const char *column) {
    const TableDef &def = unitModelPointTable();
    static const char *const kVarCols[] = {"YCMMSVARNAME61850",
                                           "YXMMSVARNAME61850",
                                           "YKMMSVARNAME61850",
                                           "YSMMSVARNAME61850",
                                           "YMEXTINFO",
                                           "EVENTMMSVARNAME61850",
                                           "MEASUREMMSVARNAME61850",
                                           "DEFMMSVARNAME61850",
                                           "UNITINFOREF61850",
                                           nullptr};
    for (int i = 0; i < model.points.size(); ++i) {
        const RecordRow &r = model.points.at(i);
        for (int c = 0; kVarCols[c] != nullptr; ++c) {
            const QString val = r.value(def.indexOf(QLatin1String(kVarCols[c])));
            if (val == mmsVar ||
                (QLatin1String(kVarCols[c]) == QLatin1String("YMEXTINFO") &&
                 val.section(QLatin1Char(';'), 0, 0).trimmed() == mmsVar)) {
                return r.value(def.indexOf(QLatin1String(column)));
            }
        }
    }
    return QString();
}

/* ICD/CID 解析规则与 4 组综合自检夹具：接入点、描述、四遥分类、叶子路径、数值层级、
 * 61850 控制块、无 DOI 模板、GB18030/UTF-8 BOM、命名空间属性与多 IED SCD。 */
void checkIcdParsingRules() {
    IcdUnitModel m;
    QString error;
    expect(readIcdUnitModelBytes(icdRulesXml(), QStringLiteral("rules"), &m, &error),
           QStringLiteral("解析规则用的合成 CID：") + error);
    const TableDef &ptDef = unitModelPointTable();
    bool otherAp = false;
    static const char *const kRefCols[] = {"YCMMSVARNAME61850",
                                           "YXMMSVARNAME61850",
                                           "YKMMSVARNAME61850",
                                           "YSMMSVARNAME61850",
                                           "DEFMMSVARNAME61850",
                                           "UNITINFOREF61850",
                                           nullptr};
    for (int i = 0; i < m.points.size(); ++i) {
        for (int c = 0; kRefCols[c] != nullptr; ++c) {
            const QString ref = m.points.at(i).value(ptDef.indexOf(QLatin1String(kRefCols[c])));
            if (!ref.isEmpty() && !ref.startsWith(QLatin1String("ARPCHKMEAS/"))) {
                otherAp = true;
            }
        }
    }
    expect(m.logicalDevices == QStringList(QStringLiteral("ARPCHKMEAS")) && !otherAp,
           QStringLiteral("只取 MMS 服务端（S1）的逻辑设备，GOOSE、采样值接入点下的 LD 不进点表"));
    expect(m.rcbs.size() == 2 && m.gocbs.size() == 1 &&
               m.gocbs.first().gocbName == QLatin1String("ARPCHKPIGO/LLN0$GO$gocb1"),
           QStringLiteral("提取 RCB 与跨 AP 的 GOCB 控制块"));
    const QString ld = QStringLiteral("ARPCHKMEAS/");
    expect(icdCell(m, ld + QStringLiteral("LLN0$DC$Mod$dU"), "UNITINFONAME61850") ==
                   QStringLiteral("模式") &&
               icdCell(m, ld + QStringLiteral("SIML1$MX$TotHyd$mag$f"), "YCPROPERTYNAME") ==
                   QStringLiteral("总烃") &&
               icdCell(m, ld + QStringLiteral("LLN0$ST$FuncEna1$stVal"), "SOFTSWITCHNAME") ==
                   QStringLiteral("功能压板1") &&
               icdCell(m, ld + QStringLiteral("LLN0$ST$FuncEna1$stVal"), "YXTYPE") ==
                   QStringLiteral("功能压板1") &&
               icdCell(m, ld + QStringLiteral("GGIO1$ST$Ind1$stVal"), "YXTYPE") ==
                   QLatin1String("TWJ"),
           QStringLiteral("描述：跳过占位词，软压板状态同时写入遥信与软压板列"));
    expect(icdCell(m, ld + QStringLiteral("MMXU1$MX$PhV$phsA$cVal$mag$f"), "YCPROPERTYNAME") ==
                   QStringLiteral("保护相电压 Ua1") &&
               icdCell(m, ld + QStringLiteral("MMXU2$MX$PhV$phsA$cVal$mag$f"), "YCPROPERTYNAME") ==
                   QStringLiteral("Ua幅值"),
           QStringLiteral("分相描述：对象的中文描述接相别标签，没有时取幅值上的中文描述"));
    expect(icdCell(m, ld + QStringLiteral("SIML1$ST$GasAlm$stVal"), "YXLEVEL61850") ==
                   QLatin1String("2,0,1") &&
               !icdCell(m, ld + QStringLiteral("ZBAT1$ST$CellAlm$stVal"), "YXTYPE").isEmpty() &&
               icdCell(m, ld + QStringLiteral("GGIO1$ST$Ind2$stVal"), "YXTYPE") ==
                   QStringLiteral("检修硬压板") &&
               icdCell(m, ld + QStringLiteral("GGIO1$ST$Ind3$stVal"), "YXTYPE") ==
                   QStringLiteral("软压板错"),
           QStringLiteral(
               "测量类 LN 里的告警、开入和告警数据集里的压板状态归遥信并按 FCDA 序号编层级"));
    expect(!icdCell(m, ld + QStringLiteral("PTRC1$ST$TrStrp$stVal"), "SOFTSWITCHNAME").isEmpty() &&
               !icdCell(m, ld + QStringLiteral("PTRC1$ST$TrStrp$stVal"), "YXTYPE").isEmpty() &&
               icdCell(m, ld + QStringLiteral("PTOC1$SG$Enable$setVal"), "DEFTYPENAME") ==
                   QStringLiteral("过流投入"),
           QStringLiteral("status-only 的出口压板同时写遥信与软压板，定值组里的投退归定值"));
    expect(icdCell(m, ld + QStringLiteral("CSWI1$ST$Pos$stVal"), "YXDATASETNAME61850") ==
                   QLatin1String("ARPCHKMEAS/LLN0$dsDin") &&
               icdCell(m, ld + QStringLiteral("CSWI1$ST$Pos$stVal"), "YXLEVEL61850") ==
                   QLatin1String("3,0,1") &&
               icdCell(m, ld + QStringLiteral("CSWI1$ST$Pos$stVal"), "YXPROPERTY") ==
                   QLatin1String("1") &&
               icdCell(m, ld + QStringLiteral("CSWI1$ST$Pos$stVal"), "YXMMSDATATYPE61850") ==
                   QLatin1String("16") &&
               icdCell(m, ld + QStringLiteral("CSWI1$CO$Pos$Oper$ctlVal"), "YKTYPE") ==
                   QStringLiteral("断路器位置"),
           QStringLiteral("报告里的 DPC 可控对象：遥信为双点(YXPROPERTY=1, Dbpos=16)，遥控为 CO "
                          "叶子 Oper$ctlVal"));

    /* 夹具 1：标准六统一保护 CID（双网 Communication、BRCB max=4/SGCB/GOCB、mag+ang 双叶子、
     * 软压板 ST+CO、ACD 方向事件 9 级层级、SBOw、ATCC/BSC 虚拟急停、Ed.1 APC、INC
     * 遥设、LPHD.PhyNam）。 */
    const QByteArray fullCid(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<SCL xmlns=\"http://www.iec.ch/61850/2003/SCL\">\n"
        " <Communication>\n"
        "  <SubNetwork name=\"NetA\" type=\"8-MMS\">\n"
        "   <ConnectedAP iedName=\"PROT_SYN\" apName=\"S1\"><Address>"
        "    <P type=\"IP\">192.0.2.11</P><P type=\"IP-SUBNET\">255.255.255.0</P><P "
        "type=\"MMS-Port\">102</P>"
        "   </Address></ConnectedAP>\n"
        "  </SubNetwork>\n"
        "  <SubNetwork name=\"NetB\" type=\"8-MMS\">\n"
        "   <ConnectedAP iedName=\"PROT_SYN\" apName=\"S1\"><Address>"
        "    <P type=\"IP\">198.51.100.11</P><P type=\"IP-SUBNET\">255.255.255.0</P><P "
        "type=\"MMS-Port\">102</P>"
        "   </Address></ConnectedAP>\n"
        "  </SubNetwork>\n"
        " </Communication>\n"
        " <IED name=\"PROT_SYN\" manufacturer=\"合成保护厂家\">\n"
        "  <AccessPoint name=\"S1\"><Server>\n"
        "   <LDevice inst=\"PROT\">\n"
        "    <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T_LLN0\">\n"
        "     <DataSet name=\"dsAin\">\n"
        "      <FCDA ldInst=\"PROT\" lnClass=\"MMXU\" lnInst=\"1\" doName=\"PhV\" fc=\"MX\"/>\n"
        "     </DataSet>\n"
        "     <DataSet name=\"dsDin\">\n"
        "      <FCDA ldInst=\"PROT\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"IndDps\" fc=\"ST\"/>\n"
        "      <FCDA ldInst=\"PROT\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"IndIns\" fc=\"ST\"/>\n"
        "     </DataSet>\n"
        "     <DataSet name=\"dsRelayEna\">\n"
        "      <FCDA ldInst=\"PROT\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"EnaDiff\" fc=\"ST\"/>\n"
        "     </DataSet>\n"
        "     <DataSet name=\"dsTripInfo\">\n"
        "      <FCDA ldInst=\"PROT\" lnClass=\"PTOC\" lnInst=\"1\" doName=\"Str\" fc=\"ST\"/>\n"
        "     </DataSet>\n"
        "     <DataSet name=\"dsYM\">\n"
        "      <FCDA ldInst=\"PROT\" lnClass=\"MMTR\" lnInst=\"1\" doName=\"TotWh\" fc=\"ST\"/>\n"
        "     </DataSet>\n"
        "     <DataSet name=\"dsSetting\">\n"
        "      <FCDA ldInst=\"PROT\" lnClass=\"PTOC\" lnInst=\"1\" doName=\"StrVal\" fc=\"SG\"/>\n"
        "      <FCDA ldInst=\"PROT\" lnClass=\"PTOC\" lnInst=\"1\" doName=\"EnaCtl\" fc=\"SG\"/>\n"
        "     </DataSet>\n"
        "     <ReportControl name=\"brcbDin\" datSet=\"dsDin\" buffered=\"true\"><RptEnabled "
        "max=\"4\"/></ReportControl>\n"
        "     <ReportControl name=\"urcbAin\" datSet=\"dsAin\" buffered=\"false\"/>\n"
        "     <SettingControl numOfSGs=\"8\" actSG=\"1\"/>\n"
        "     <GSEControl name=\"gocb1\" datSet=\"dsDin\" appID=\"0001\"/>\n"
        "    </LN0>\n"
        "    <LN lnClass=\"LPHD\" inst=\"1\" lnType=\"T_LPHD\"/>\n"
        "    <LN lnClass=\"MMXU\" inst=\"1\" lnType=\"T_MMXU\"><DOI name=\"PhV\" "
        "desc=\"相电压\"><SDI name=\"phsA\"><DAI name=\"dU\"><Val>Ua</Val></DAI></SDI></DOI></LN>\n"
        "    <LN lnClass=\"GGIO\" inst=\"1\" lnType=\"T_GGIO\">\n"
        "     <DOI name=\"IndDps\"><DAI name=\"dU\"><Val>开关双点</Val></DAI></DOI>\n"
        "     <DOI name=\"IndIns\"><DAI name=\"dU\"><Val>整型状态</Val></DAI></DOI>\n"
        "     <DOI name=\"EnaDiff\"><DAI name=\"dU\"><Val>差动软压板</Val></DAI></DOI>\n"
        "    </LN>\n"
        "    <LN lnClass=\"PTOC\" inst=\"1\" lnType=\"T_PTOC\">\n"
        "     <DOI name=\"Str\"><DAI name=\"dU\"><Val>过流方向启动</Val></DAI></DOI>\n"
        "     <DOI name=\"StrVal\"><DAI name=\"dU\"><Val>过流定值</Val></DAI></DOI>\n"
        "     <DOI name=\"EnaCtl\"><DAI name=\"dU\"><Val>过流控制字</Val></DAI></DOI>\n"
        "    </LN>\n"
        "    <LN lnClass=\"MMTR\" inst=\"1\" lnType=\"T_MMTR\"><DOI name=\"TotWh\"><DAI "
        "name=\"dU\"><Val>有功电度</Val></DAI></DOI></LN>\n"
        "    <LN lnClass=\"CSWI\" inst=\"1\" lnType=\"T_CSWI\"><DOI name=\"Pos\"><DAI "
        "name=\"dU\"><Val>断路器控制</Val></DAI></DOI></LN>\n"
        "    <LN lnClass=\"ATCC\" inst=\"1\" lnType=\"T_ATCC\"><DOI name=\"TapChg\"><DAI "
        "name=\"dU\"><Val>主变调压</Val></DAI></DOI></LN>\n"
        "    <LN lnClass=\"GAPC\" inst=\"1\" lnType=\"T_GAPC\">\n"
        "     <DOI name=\"Apc1\"><DAI name=\"dU\"><Val>有功设点</Val></DAI></DOI>\n"
        "     <DOI name=\"Inc1\"><DAI name=\"dU\"><Val>整型设点</Val></DAI></DOI>\n"
        "    </LN>\n"
        "   </LDevice>\n"
        "  </Server></AccessPoint>\n"
        " </IED>\n"
        " <DataTypeTemplates>\n"
        "  <LNodeType id=\"T_LLN0\" lnClass=\"LLN0\"/>\n"
        "  <LNodeType id=\"T_LPHD\" lnClass=\"LPHD\"><DO name=\"PhyNam\" "
        "type=\"DO_DPL\"/></LNodeType>\n"
        "  <LNodeType id=\"T_MMXU\" lnClass=\"MMXU\"><DO name=\"PhV\" "
        "type=\"DO_WYE\"/></LNodeType>\n"
        "  <LNodeType id=\"T_GGIO\" lnClass=\"GGIO\"><DO name=\"IndDps\" type=\"DO_DPS\"/><DO "
        "name=\"IndIns\" type=\"DO_INS\"/><DO name=\"EnaDiff\" type=\"DO_SPC_SBO\"/></LNodeType>\n"
        "  <LNodeType id=\"T_PTOC\" lnClass=\"PTOC\"><DO name=\"Str\" type=\"DO_ACD\"/><DO "
        "name=\"StrVal\" type=\"DO_ASG\"/><DO name=\"EnaCtl\" type=\"DO_SPG\"/></LNodeType>\n"
        "  <LNodeType id=\"T_MMTR\" lnClass=\"MMTR\"><DO name=\"TotWh\" "
        "type=\"DO_BCR\"/></LNodeType>\n"
        "  <LNodeType id=\"T_CSWI\" lnClass=\"CSWI\"><DO name=\"Pos\" "
        "type=\"DO_DPC_SBO\"/></LNodeType>\n"
        "  <LNodeType id=\"T_ATCC\" lnClass=\"ATCC\"><DO name=\"TapChg\" "
        "type=\"DO_BSC\"/></LNodeType>\n"
        "  <LNodeType id=\"T_GAPC\" lnClass=\"GAPC\"><DO name=\"Apc1\" type=\"DO_APC_ED1\"/><DO "
        "name=\"Inc1\" type=\"DO_INC\"/></LNodeType>\n"
        "  <DOType id=\"DO_DPL\" cdc=\"DPL\"><DA name=\"vendor\" fc=\"DC\" "
        "bType=\"VisString255\"/><DA name=\"hwRev\" fc=\"DC\" bType=\"VisString255\"/><DA "
        "name=\"swRev\" fc=\"DC\" bType=\"VisString255\"/><DA name=\"serNum\" fc=\"DC\" "
        "bType=\"VisString255\"/></DOType>\n"
        "  <DOType id=\"DO_WYE\" cdc=\"WYE\"><SDO name=\"phsA\" type=\"DO_CMV_MA\"/></DOType>\n"
        "  <DOType id=\"DO_CMV_MA\" cdc=\"CMV\"><DA name=\"cVal\" fc=\"MX\" bType=\"Struct\" "
        "type=\"DA_VEC\"/><DA name=\"q\" fc=\"MX\" bType=\"Quality\"/></DOType>\n"
        "  <DOType id=\"DO_DPS\" cdc=\"DPS\"><DA name=\"stVal\" fc=\"ST\" bType=\"Dbpos\"/><DA "
        "name=\"q\" fc=\"ST\" bType=\"Quality\"/><DA name=\"t\" fc=\"ST\" "
        "bType=\"Timestamp\"/></DOType>\n"
        "  <DOType id=\"DO_INS\" cdc=\"INS\"><DA name=\"stVal\" fc=\"ST\" bType=\"INT32\"/><DA "
        "name=\"q\" fc=\"ST\" bType=\"Quality\"/></DOType>\n"
        "  <DOType id=\"DO_SPC_SBO\" cdc=\"SPC\"><DA name=\"stVal\" fc=\"ST\" "
        "bType=\"BOOLEAN\"/><DA name=\"q\" fc=\"ST\" bType=\"Quality\"/><DA name=\"t\" fc=\"ST\" "
        "bType=\"Timestamp\"/><DA name=\"SBOw\" fc=\"CO\" bType=\"Struct\" "
        "type=\"DA_CTL_B\"/></DOType>\n"
        "  <DOType id=\"DO_DPC_SBO\" cdc=\"DPC\"><DA name=\"stVal\" fc=\"ST\" bType=\"Dbpos\"/><DA "
        "name=\"SBOw\" fc=\"CO\" bType=\"Struct\" type=\"DA_CTL_B\"/></DOType>\n"
        "  <DOType id=\"DO_BSC\" cdc=\"BSC\"><DA name=\"valWTr\" fc=\"ST\" bType=\"Struct\"/><DA "
        "name=\"Oper\" fc=\"CO\" bType=\"Struct\" type=\"DA_CTL_T\"/></DOType>\n"
        "  <DOType id=\"DO_APC_ED1\" cdc=\"APC\"><DA name=\"SBOw\" fc=\"CO\" bType=\"Struct\" "
        "type=\"DA_APC_SBO\"/></DOType>\n"
        "  <DOType id=\"DO_INC\" cdc=\"INC\"><DA name=\"Oper\" fc=\"CO\" bType=\"Struct\" "
        "type=\"DA_CTL_I\"/></DOType>\n"
        "  <DOType id=\"DO_ACD\" cdc=\"ACD\"><DA name=\"general\" fc=\"ST\" bType=\"BOOLEAN\"/><DA "
        "name=\"phsA\" fc=\"ST\" bType=\"BOOLEAN\"/><DA name=\"dirPhsA\" fc=\"ST\" "
        "bType=\"Enum\"/><DA name=\"q\" fc=\"ST\" bType=\"Quality\"/><DA name=\"t\" fc=\"ST\" "
        "bType=\"Timestamp\"/></DOType>\n"
        "  <DOType id=\"DO_BCR\" cdc=\"BCR\"><DA name=\"actVal\" fc=\"ST\" "
        "bType=\"INT64\"/></DOType>\n"
        "  <DOType id=\"DO_ASG\" cdc=\"ASG\"><DA name=\"setMag\" fc=\"SG\" bType=\"Struct\" "
        "type=\"DA_AV\"/></DOType>\n"
        "  <DOType id=\"DO_SPG\" cdc=\"SPG\"><DA name=\"setVal\" fc=\"SG\" "
        "bType=\"BOOLEAN\"/></DOType>\n"
        "  <DAType id=\"DA_AV\"><BDA name=\"f\" bType=\"FLOAT32\"/></DAType>\n"
        "  <DAType id=\"DA_VEC\"><BDA name=\"mag\" bType=\"Struct\" type=\"DA_AV\"/><BDA "
        "name=\"ang\" bType=\"Struct\" type=\"DA_AV\"/></DAType>\n"
        "  <DAType id=\"DA_CTL_B\"><BDA name=\"ctlVal\" bType=\"BOOLEAN\"/></DAType>\n"
        "  <DAType id=\"DA_CTL_T\"><BDA name=\"ctlVal\" bType=\"Tcmd\"/></DAType>\n"
        "  <DAType id=\"DA_CTL_I\"><BDA name=\"ctlVal\" bType=\"INT32\"/></DAType>\n"
        "  <DAType id=\"DA_APC_SBO\"><BDA name=\"setMag\" bType=\"Struct\" "
        "type=\"DA_AV\"/></DAType>\n"
        " </DataTypeTemplates>\n"
        "</SCL>\n");
    IcdUnitModel m1;
    expect(readIcdUnitModelBytes(fullCid, QStringLiteral("full"), &m1, &error),
           QStringLiteral("解析标准六统一保护 CID：") + error);
    const QString p1 = QStringLiteral("PROT_SYNPROT/");
    expect(m1.network.doubleNet && m1.network.ipA == QLatin1String("192.0.2.11") &&
               m1.network.ipB == QLatin1String("198.51.100.11") && m1.network.portA == 102,
           QStringLiteral("解析双网 Communication 参数"));
    expect(m1.rcbs.size() == 5 &&
               m1.rcbs.first().rcbName == QLatin1String("PROT_SYNPROT/LLN0$BR$brcbDin01") &&
               m1.rcbs.at(3).rcbName == QLatin1String("PROT_SYNPROT/LLN0$BR$brcbDin04") &&
               m1.rcbs.at(4).rcbName == QLatin1String("PROT_SYNPROT/LLN0$RP$urcbAin01") &&
               m1.sgcbs.size() == 1 &&
               m1.sgcbs.first().sgcbName == QLatin1String("PROT_SYNPROT/LLN0$SP$SGCB") &&
               m1.gocbs.size() == 1 && m1.gocbs.first().appId == QLatin1String("0001"),
           QStringLiteral("解析 RCB(BR 01..04 + RP 01) / SGCB / GOCB 控制块"));
    expect(icdCell(m1, p1 + QStringLiteral("MMXU1$MX$PhV$phsA$cVal$mag$f"), "YCLEVEL61850") ==
                   QLatin1String("1,0,1,1,1,1") &&
               icdCell(m1, p1 + QStringLiteral("MMXU1$MX$PhV$phsA$cVal$ang$f"), "YCLEVEL61850") ==
                   QLatin1String("1,0,1,1,2,1"),
           QStringLiteral("同相幅值与相角双叶子不冲突且层级精确"));
    expect(icdCell(m1, p1 + QStringLiteral("GGIO1$ST$IndDps$stVal"), "YXPROPERTY") ==
                   QLatin1String("1") &&
               icdCell(m1, p1 + QStringLiteral("GGIO1$ST$IndIns$stVal"), "YXPROPERTY") ==
                   QLatin1String("2") &&
               icdCell(m1, p1 + QStringLiteral("GGIO1$ST$IndIns$stVal"), "YXSOETLEVEL61850") ==
                   QLatin1String("-1") &&
               icdCell(m1, p1 + QStringLiteral("GGIO1$ST$EnaDiff$stVal"), "YXTYPE") ==
                   QStringLiteral("差动软压板") &&
               icdCell(m1, p1 + QStringLiteral("GGIO1$CO$EnaDiff$SBOw$ctlVal"), "YKTYPE") ==
                   QStringLiteral("差动软压板"),
           QStringLiteral("DPS/INS 属性与缺失时标填 -1，软压板同时产出遥信与 SBOw 遥控"));
    expect(icdCell(m1, p1 + QStringLiteral("PTOC1$ST$Str$general"), "EVENTISDIRECTION61850") ==
                   QLatin1String("1") &&
               icdCell(m1, p1 + QStringLiteral("PTOC1$ST$Str$general"), "EVENTGENERALLEVEL61850") ==
                   QLatin1String("1,0,1") &&
               icdCell(m1, p1 + QStringLiteral("PTOC1$ST$Str$general"), "EVENTPHSALEVEL61850") ==
                   QLatin1String("1,0,2") &&
               icdCell(m1, p1 + QStringLiteral("PTOC1$ST$Str$general"), "EVENTPHSBLEVEL61850") ==
                   QLatin1String("-1") &&
               icdCell(m1, p1 + QStringLiteral("PTOC1$ST$Str$general"), "EVENTDIRPHSALEVEL61850") ==
                   QLatin1String("1,0,3") &&
               icdCell(m1, p1 + QStringLiteral("PTOC1$ST$Str$general"), "EVENTQLEVEL61850") ==
                   QLatin1String("1,0,4") &&
               icdCell(m1, p1 + QStringLiteral("PTOC1$ST$Str$general"), "EVENTTLEVEL61850") ==
                   QLatin1String("1,0,5"),
           QStringLiteral("ACD 保护事件 9 级数值层级与缺失项 -1 精确"));
    expect(
        icdCell(m1, p1 + QStringLiteral("CSWI1$CO$Pos$SBOw$ctlVal"), "YKTYPE") ==
                QStringLiteral("断路器控制") &&
            icdCell(m1, p1 + QStringLiteral("ATCC1$CO$TapChg$Oper$ctlVal"), "YKPROPERTY") ==
                QLatin1String("3") &&
            icdCell(m1, p1 + QStringLiteral("ATCC1$CO$TapChg$Oper$cStopVal_Ex"), "YKPROPERTY") ==
                QLatin1String("4") &&
            icdCell(m1, p1 + QStringLiteral("GAPC1$CO$Apc1$SBOw$setMag$f"), "YSNAME") ==
                QStringLiteral("有功设点") &&
            icdCell(m1, p1 + QStringLiteral("GAPC1$CO$Inc1$Oper$ctlVal"), "YSNAME") ==
                QStringLiteral("整型设点") &&
            icdCell(m1, p1 + QStringLiteral("PTOC1$SG$StrVal$setMag$f"), "DEFTYPE") ==
                QLatin1String("1") &&
            icdCell(m1, p1 + QStringLiteral("PTOC1$SG$EnaCtl$setVal"), "DEFTYPE") ==
                QLatin1String("2") &&
            icdCell(m1, p1 + QStringLiteral("MMTR1$ST$TotWh$actVal"), "YMTYPE") ==
                QStringLiteral("有功电度") &&
            icdCell(m1, p1 + QStringLiteral("LPHD1$DC$PhyNam$vendor"), "UNITINFONAME61850") ==
                QStringLiteral("厂家") &&
            icdCell(m1, p1 + QStringLiteral("LPHD1$DC$PhyNam$serNum"), "UNITINFONAME61850") ==
                QStringLiteral("版本序列号"),
        QStringLiteral("SBOw/ATCC虚拟急停/Ed.1 APC/INC遥设/DEFTYPE/BCR actVal/PhyNam 4项全部准确"));

    /* 夹具 2：零 <DOI> 的通用 .icd 模板：依赖 DataTypeTemplates 展开 WYE 三相、CO 遥控与 PhyNam。
     */
    const QByteArray bareIcd(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<SCL xmlns=\"http://www.iec.ch/61850/2003/SCL\">\n"
        " <IED name=\"TEMPLATE\" type=\"BARE_ICD\">\n"
        "  <AccessPoint name=\"S1\"><Server><LDevice inst=\"MEAS\">\n"
        "   <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"TL\">\n"
        "    <DataSet name=\"dsAin\"><FCDA ldInst=\"MEAS\" lnClass=\"MMXU\" lnInst=\"1\" "
        "doName=\"PhV\" fc=\"MX\"/></DataSet>\n"
        "    <ReportControl name=\"brcb1\" datSet=\"dsAin\" buffered=\"true\"/>\n"
        "   </LN0>\n"
        "   <LN lnClass=\"LPHD\" inst=\"1\" lnType=\"TP\"/>\n"
        "   <LN lnClass=\"MMXU\" inst=\"1\" lnType=\"TM\"/>\n"
        "   <LN lnClass=\"CSWI\" inst=\"1\" lnType=\"TC\"/>\n"
        "  </LDevice></Server></AccessPoint>\n"
        " </IED>\n"
        " <DataTypeTemplates>\n"
        "  <LNodeType id=\"TL\" lnClass=\"LLN0\"/>\n"
        "  <LNodeType id=\"TP\" lnClass=\"LPHD\"><DO name=\"PhyNam\" type=\"D_DPL\"/></LNodeType>\n"
        "  <LNodeType id=\"TM\" lnClass=\"MMXU\"><DO name=\"PhV\" type=\"D_WYE\" "
        "desc=\"母线电压\"/></LNodeType>\n"
        "  <LNodeType id=\"TC\" lnClass=\"CSWI\"><DO name=\"Pos\" type=\"D_DPC\" "
        "desc=\"开关位置\"/></LNodeType>\n"
        "  <DOType id=\"D_DPL\" cdc=\"DPL\"><DA name=\"vendor\" fc=\"DC\" "
        "bType=\"VisString255\"/></DOType>\n"
        "  <DOType id=\"D_WYE\" cdc=\"WYE\"><SDO name=\"phsA\" type=\"D_CMV\"/><SDO name=\"phsB\" "
        "type=\"D_CMV\"/><SDO name=\"phsC\" type=\"D_CMV\"/></DOType>\n"
        "  <DOType id=\"D_CMV\" cdc=\"CMV\"><DA name=\"cVal\" fc=\"MX\" "
        "bType=\"Struct\"/></DOType>\n"
        "  <DOType id=\"D_DPC\" cdc=\"DPC\"><DA name=\"SBOw\" fc=\"CO\" "
        "bType=\"Struct\"/></DOType>\n"
        " </DataTypeTemplates>\n"
        "</SCL>\n");
    IcdUnitModel m2;
    expect(readIcdUnitModelBytes(bareIcd, QStringLiteral("bare"), &m2, &error),
           QStringLiteral("解析零 DOI 通用 ICD：") + error);
    expect(
        !icdCell(m2, QStringLiteral("TEMPLATEMEAS/MMXU1$MX$PhV$phsA$cVal$mag$f"), "YCPROPERTYNAME")
                .isEmpty() &&
            !icdCell(m2, QStringLiteral("TEMPLATEMEAS/MMXU1$MX$PhV$phsC$cVal$mag$f"),
                     "YCPROPERTYNAME")
                 .isEmpty() &&
            !icdCell(m2, QStringLiteral("TEMPLATEMEAS/CSWI1$CO$Pos$SBOw$ctlVal"), "YKTYPE")
                 .isEmpty() &&
            icdCell(m2, QStringLiteral("TEMPLATEMEAS/LPHD1$DC$PhyNam$vendor"),
                    "UNITINFONAME61850") == QStringLiteral("厂家"),
        QStringLiteral("零 DOI 通用 ICD 自动展开 WYE 三相、非数据集 CO 遥控和 LPHD.PhyNam"));

    /* 夹具 3：GB18030 原生字节(Ⅰ段过流～保护) + UTF-8 BOM 伪 GB2312 头 + >255 FCDA 16 位层级拆分。
     */
    // GB18030 字节："Ⅰ段过流～保护" = A2 F1 B6 CE B9 FD C1 F7 A1 AB B1 A3 BB A4
    QByteArray gbXml;
    gbXml.append(
        "<?xml version=\"1.0\" encoding=\"GB2312\"?>\n"
        "<SCL xmlns=\"http://www.iec.ch/61850/2003/SCL\"><IED name=\"GB_IED\">"
        "<AccessPoint name=\"S1\"><Server><LDevice inst=\"LD0\"><LN0 lnClass=\"LLN0\" inst=\"\">"
        "<DataSet name=\"dsDin\">");
    for (int f = 1; f <= 260; ++f) {
        gbXml.append("<FCDA ldInst=\"LD0\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"Ind");
        gbXml.append(QByteArray::number(f));
        gbXml.append("\" daName=\"stVal\" fc=\"ST\"/>");
    }
    gbXml.append(
        "</DataSet><ReportControl name=\"b1\" datSet=\"dsDin\" buffered=\"true\"/></LN0>"
        "<LN lnClass=\"GGIO\" inst=\"1\"><DOI name=\"Ind260\"><DAI name=\"dU\"><Val>");
    gbXml.append("\xA2\xF1\xB6\xCE\xB9\xFD\xC1\xF7\xA1\xAB\xB1\xA3\xBB\xA4", 14);
    gbXml.append("</Val></DAI></DOI></LN></LDevice></Server></AccessPoint></IED></SCL>");
    IcdUnitModel m3;
    expect(readIcdUnitModelBytes(gbXml, QStringLiteral("gb"), &m3, &error),
           QStringLiteral("解析 GB18030 + 260 条 FCDA：") + error);
    expect(icdCell(m3, QStringLiteral("GB_IEDLD0/GGIO1$ST$Ind260$stVal"), "YXTYPE") ==
                   QStringLiteral("Ⅰ段过流～保护") &&
               icdCell(m3, QStringLiteral("GB_IEDLD0/GGIO1$ST$Ind260$stVal"), "YXLEVEL61850") ==
                   QLatin1String("4,1"),
           QStringLiteral("GB18030 扩展字符无乱码，第 260 条 FCDA 层级精确拆分为 4,1"));

    QByteArray bomFakeGb("\xEF\xBB\xBF", 3);
    bomFakeGb.append(
        "<?xml version=\"1.0\" encoding=\"GB2312\"?>\n"
        "<SCL xmlns=\"http://www.iec.ch/61850/2003/SCL\"><IED name=\"BOM_IED\">"
        "<AccessPoint name=\"S1\"><Server><LDevice inst=\"LD0\"><LN0 lnClass=\"LLN0\" inst=\"\">"
        "<DataSet name=\"dsDin\"><FCDA ldInst=\"LD0\" lnClass=\"GGIO\" lnInst=\"1\" "
        "doName=\"Ind1\" daName=\"stVal\" fc=\"ST\"/></DataSet>"
        "<ReportControl name=\"b1\" datSet=\"dsDin\"/></LN0>"
        "<LN lnClass=\"GGIO\" inst=\"1\"><DOI name=\"Ind1\"><DAI "
        "name=\"dU\"><Val>UTF8伪声明中文</Val></DAI></DOI></LN>"
        "</LDevice></Server></AccessPoint></IED></SCL>");
    IcdUnitModel m3b;
    expect(readIcdUnitModelBytes(bomFakeGb, QStringLiteral("bom"), &m3b, &error) &&
               icdCell(m3b, QStringLiteral("BOM_IEDLD0/GGIO1$ST$Ind1$stVal"), "YXTYPE") ==
                   QStringLiteral("UTF8伪声明中文"),
           QStringLiteral("UTF-8 BOM 配 GB2312 伪声明无乱码"));

    /* 夹具 4：命名空间前缀 esg:sAddr、2 层嵌套 SDO、50 汉字截断与多 IED SCD（G1 在 S1 前且同名
     * PROT）。 */
    const QString long50Cjk = QString(50, QChar(0x7535));  // 50 个「电」字（150 字节）
    const QByteArray scdXml =
        QStringLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<scl:SCL xmlns:scl=\"http://www.iec.ch/61850/2003/SCL\" "
            "xmlns:esg=\"http://example.invalid/esg\">\n"
            " <scl:IED name=\"IED_ONE\"><scl:AccessPoint name=\"S1\"><scl:Server><scl:LDevice "
            "inst=\"LD1\"/></scl:Server></scl:AccessPoint></scl:IED>\n"
            " <scl:IED name=\"IED_TWO\">\n"
            "  <scl:AccessPoint name=\"G1\"><scl:Server><scl:LDevice inst=\"PROT\"><scl:LN0 "
            "lnClass=\"LLN0\" inst=\"\"><scl:GSEControl name=\"g1\" "
            "datSet=\"dsG\"/></scl:LN0></scl:LDevice></scl:Server></scl:AccessPoint>\n"
            "  <scl:AccessPoint name=\"S1\"><scl:Server><scl:LDevice inst=\"PROT\">\n"
            "   <scl:LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T0\">\n"
            "    <scl:DataSet name=\"dsAin\"><scl:FCDA ldInst=\"PROT\" lnClass=\"MHAI\" "
            "lnInst=\"1\" doName=\"HA\" fc=\"MX\"/></scl:DataSet>\n"
            "    <scl:ReportControl name=\"brcb1\" datSet=\"dsAin\" buffered=\"true\"/>\n"
            "   </scl:LN0>\n"
            "   <scl:LN lnClass=\"MHAI\" inst=\"1\" lnType=\"TMH\">\n"
            "    <scl:DOI name=\"HA\"><scl:SDI name=\"phsAHar\"><scl:SDI name=\"h3\"><scl:DAI "
            "name=\"dU\" "
            "esg:sAddr=\"101\"><scl:Val>%1</scl:Val></scl:DAI></scl:SDI></scl:SDI></scl:DOI>\n"
            "   </scl:LN>\n"
            "  </scl:LDevice></scl:Server></scl:AccessPoint>\n"
            " </scl:IED>\n"
            " <scl:IED name=\"IED_THREE\"><scl:AccessPoint name=\"S1\"><scl:Server><scl:LDevice "
            "inst=\"LD3\"/></scl:Server></scl:AccessPoint></scl:IED>\n"
            " <scl:DataTypeTemplates>\n"
            "  <scl:LNodeType id=\"T0\" lnClass=\"LLN0\"/>\n"
            "  <scl:LNodeType id=\"TMH\" lnClass=\"MHAI\"><scl:DO name=\"HA\" "
            "type=\"D_HWYE\"/></scl:LNodeType>\n"
            "  <scl:DOType id=\"D_HWYE\" cdc=\"HWYE\"><scl:SDO name=\"phsAHar\" "
            "type=\"D_HSEQ\"/></scl:DOType>\n"
            "  <scl:DOType id=\"D_HSEQ\" cdc=\"HMV\"><scl:SDO name=\"h3\" "
            "type=\"D_CMV\"/></scl:DOType>\n"
            "  <scl:DOType id=\"D_CMV\" cdc=\"CMV\"><scl:DA name=\"cVal\" fc=\"MX\" "
            "bType=\"Struct\"/></scl:DOType>\n"
            " </scl:DataTypeTemplates>\n"
            "</scl:SCL>\n")
            .arg(long50Cjk)
            .toUtf8();
    QStringList scdIeds;
    expect(listSclIeds(scdXml, &scdIeds, &error) && scdIeds.size() == 3 &&
               scdIeds.at(1) == QLatin1String("IED_TWO"),
           QStringLiteral("多 IED SCD 列出 3 台装置"));
    IcdUnitModel m4;
    expect(readIcdUnitModelBytes(scdXml, QStringLiteral("scd"), &m4, &error,
                                 QStringLiteral("IED_TWO")),
           QStringLiteral("按指定 targetIedName 解析 SCD 目标装置：") + error);
    const QString harRef = QStringLiteral("IED_TWOPROT/MHAI1$MX$HA$phsAHar$h3$cVal$mag$f");
    const QString clippedName = icdCell(m4, harRef, "YCPROPERTYNAME");
    expect(m4.logicalDevices == QStringList(QStringLiteral("IED_TWOPROT")) &&
               icdCell(m4, harRef, "YCSADDR61850") == QLatin1String("101") &&
               icdCell(m4, harRef, "YCLEVEL61850") == QLatin1String("1,0,1,1,1,1,1") &&
               !clippedName.isEmpty() && clippedName.toUtf8().size() <= 80,
           QStringLiteral(
               "G1 在前不吞 S1 同名 PROT，esg:sAddr、2 层嵌套 SDO 与 UTF-8 字节安全截断全部准确"));
}

/* 空格分开的一串词。 */
QStringList words(const char *text) {
    return QString::fromUtf8(text).split(QLatin1Char(' '));
}

/* 表格里原列名为 column 的那一列（表头提示是原列名）的全部取值。 */
QStringList columnTexts(QTableView *view, const QString &column) {
    QStringList texts;
    QAbstractItemModel *model = view == nullptr ? nullptr : view->model();
    for (int c = 0; model != nullptr && c < model->columnCount(); ++c) {
        if (model->headerData(c, Qt::Horizontal, Qt::ToolTipRole).toString() != column) {
            continue;
        }
        for (int r = 0; r < model->rowCount(); ++r) {
            texts.append(model->index(r, c).data(Qt::DisplayRole).toString());
        }
    }
    return texts;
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

/* 模板页里一类点的表格（kindId 见 modelPointKinds）。 */
QTableView *modelPointView(StudioWindow *window, const QString &modelId, const QString &kindId) {
    ConfigPage *page = window->findPage(QStringLiteral("db.model:") + modelId);
    const QString name = QStringLiteral("grid.modelPoints.") + kindId;
    return page == nullptr ? nullptr : page->findChild<QTableView *>(name);
}

/* 第二个合成模板：每类点都有，行数各不相同，用来核对模板页按种类、按模板分开列点。 */
QString addSecondModel(StudioApp *app) {
    StudioStore *store = app->store();
    const TableDef *modelDef = findTable(QStringLiteral("CFGUNITMODEL"));
    RecordRow model = store->blankRow(QStringLiteral("CFGUNITMODEL"));
    const QString id = store->suggestId(QStringLiteral("CFGUNITMODEL"));
    const QString name = QStringLiteral("合成模板二");
    model[modelDef->indexOf(QStringLiteral("UNITMODELID"))] = id;
    model[modelDef->indexOf(QStringLiteral("UNITMODELNAME"))] = name;
    model[modelDef->indexOf(QStringLiteral("COMPANYNAME"))] = QStringLiteral("合成厂家");
    QString error;
    expect(store->insertRow(QStringLiteral("CFGUNITMODEL"), model, &error),
           QStringLiteral("加第二个模板：") + error);
    /* 每行是「列名 取值」成对的一串，第一对是点号。 */
    const char *const lines[] = {
        "ID 1 YCTYPE 1 YCPROPERTYNAME Ua YXTYPE 合位 YKTYPE 合闸 YSTYPE 1 YSNAME 目标电压 "
        "YMTYPE 正向有功 EVENTTYPENAME 过流动作 MEASURETYPENAME 故障电流 SOFTSWITCHNAME 过流投入 "
        "DEFTYPENAME 过流定值 ACCNAME Ia CPUADR 1 CPUNAME CPU1 UNITINFONAME61850 型号",
        "ID 2 YCTYPE 1 YCPROPERTYNAME Ub YCMMSVARNAME61850 LD0/MMXU1.PhV.phsB EVENTTYPENAME 速断动作 "
        "ACCNAME Ib",
        "ID 3 YCTYPE 1 YCPROPERTYNAME Uc ACCNAME Ic",
    };
    const TableDef &def = unitModelPointTable();
    QVector<RecordRow> rows;
    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i) {
        const QStringList cells = words(lines[i]);
        RecordRow row(def.columns.size());
        for (int c = 0; c + 1 < cells.size(); c += 2) {
            row[def.indexOf(cells.at(c))] = cells.at(c + 1);
        }
        rows.append(row);
    }
    store->setFixtureModelPoints(name, rows);
    return id;
}

/* 一个模板页：页签就是能对上表的那几类点，每页只列这个模板里该类点的点号。 */
void checkModelPage(StudioWindow *window, const QString &modelId,
                    const QHash<QString, QStringList> &ids) {
    const QString key = QStringLiteral("db.model:") + modelId;
    RecordPage *page = qobject_cast<RecordPage *>(window->openPage(key));
    expect(page != nullptr, QStringLiteral("打开模板页 ") + key);
    if (page == nullptr) {
        return;
    }
    QStringList tabs;
    for (int i = 0; i < page->tabs()->count(); ++i) {
        tabs.append(page->tabs()->tabText(i));
    }
    // 按 NS3000 模板页的次序（用户 2026-11-25 截图）；谐波系数、保留参数列模板记录上的值。
    expect(
        tabs ==
            words(
                "模板参数 五遥配置 事件 保护测量值 软压板 定值 录波通道 CPU地址 谐波系数 保留参数 "
                "装置信息"),
        key + QStringLiteral(" 的页签：") + tabs.join(QLatin1Char(' ')));
    QTableView *reserve = page->findChild<QTableView *>(QStringLiteral("grid.modelParams.reserve"));
    expect(reserve != nullptr && reserve->model()->rowCount() == 5 &&
               reserve->model()->index(0, 2).data().toString().startsWith(QStringLiteral("0x")),
           key + QStringLiteral(" 的保留参数页列 RES1～RES5，十六进制"));
    expect(page->findChild<ModbusRulesWidget *>(
               QStringLiteral("widget.modelParams.modbusRules")) == nullptr,
           key + QStringLiteral(" 数据库组态模板保留参数页不混入规约解析配置"));
    {
        ModbusRuleEditDialog ruleDlg(QStringLiteral("YC=03,0000,80,1,2,3,0,00020028"));
        expect(ruleDlg.ruleExpression() == QStringLiteral("YC=03,0000,80,1,2,3,0,00020028"),
               QStringLiteral("ModbusRuleEditDialog 正确载入并回显 YC 规则表达式"));
        ruleDlg.setRuleExpression(QStringLiteral("YKB=06,3104,4|3,1,00050002"));
        expect(ruleDlg.ruleExpression() == QStringLiteral("YKB=06,3104,4|3,1,00050002"),
               QStringLiteral("ModbusRuleEditDialog 正确切换并回显 YKB 位控规则"));
    }
    const QVector<ModelPointKind> kinds = modelPointKinds();
    for (int k = 0; k < kinds.size(); ++k) {
        const ModelPointKind &kind = kinds.at(k);
        QTableView *view = modelPointView(window, modelId, kind.id);
        expect(view != nullptr && page->tabs()->indexOf(view->parentWidget()) >= 0,
               key + QStringLiteral(" 有页签 ") + kind.title);
        if (view == nullptr) {
            continue;
        }
        const QStringList listed = columnTexts(view, QStringLiteral("ID"));
        expect(listed == ids.value(kind.id),
               QStringLiteral("%1 的%2只列本模板该类的点：%3")
                   .arg(key, kind.title, listed.join(QLatin1Char(','))));
        const QStringList names = headerNames(view->model(), Qt::ToolTipRole);
        bool own = !names.isEmpty() && names.first() == QLatin1String("ID");
        for (int c = 0; c < names.size(); ++c) {
            own = own && (kind.columns.contains(names.at(c)) ||
                          kind.optionalColumns.contains(names.at(c)));
        }
        expect(own, QStringLiteral("%1 的%2只列该类的列：%3")
                        .arg(key, kind.title, names.join(QLatin1Char(' '))));
        expect(!view->horizontalHeader()->stretchLastSection(),
               QStringLiteral("%1 的%2列宽按内容、右边留空").arg(key, kind.title));
        page->tabs()->setCurrentWidget(view->parentWidget());
        expect(page->statusHint().contains(QString::number(listed.size())),
               QStringLiteral("状态栏写%1的点数：").arg(kind.title) + page->statusHint());
    }
    page->tabs()->setCurrentIndex(0);
}

/* 数据库组态菜单结构与网络配置总览表（12 列展示与实时刷新）。 */
void checkUnitDoubleNetParams(RecordPage *unit);

void checkNetworkConfig(StudioApp *app, StudioWindow *window) {
    NavigatorTree *nav = window->findChild<NavigatorTree *>(QStringLiteral("nav.database"));
    expect(nav != nullptr && nav->tree()->topLevelItemCount() == 3,
           QStringLiteral("数据库组态导航有三支根节点"));
    if (nav == nullptr || nav->tree()->topLevelItemCount() < 3) {
        return;
    }
    QTreeWidgetItem *system = nav->tree()->topLevelItem(1);
    expect(system != nullptr && system->childCount() == 2,
           QStringLiteral("「系统组态」下只有「系统参数」和「网络配置」两支"));
    if (system != nullptr && system->childCount() == 2) {
        QTreeWidgetItem *params = system->child(0);
        QTreeWidgetItem *network = system->child(1);
        expect(NavigatorTree::pageKeyOf(params) == QLatin1String("db.sys:system") &&
                   params->childCount() == 4,
               QStringLiteral("「系统参数」节点可打开且下挂四项运行参数"));
        QStringList sysTitles;
        for (int i = 0; i < params->childCount(); ++i) {
            sysTitles.append(params->child(i)->text(0));
        }
        expect(sysTitles == words("后台服务器运行参数 后台客户端运行参数 保护工程师站运行参数 五防系统参数"),
               QStringLiteral("系统参数四项顺序正确：") + sysTitles.join(QLatin1Char(' ')));
        expect(NavigatorTree::pageKeyOf(network) == QLatin1String("db.network") &&
                   network->childCount() == app->store()->rowCount(QStringLiteral("RTNODEINFO")) &&
                   (network->childCount() == 0 ||
                    (NavigatorTree::pageKeyOf(network->child(0)) == QLatin1String("db.network") &&
                     NavigatorTree::objectKeyOf(network->child(0)).startsWith(
                         QLatin1String("RTNODEINFO:")))),
               QStringLiteral("「网络配置」照 NS3000 列出各台设备，双击打开总览并选中它（不各建页）"));
    }

    RecordPage *wf = qobject_cast<RecordPage *>(window->openPage(QStringLiteral("db.sys:wf")));
    expect(wf != nullptr && wf->tabs()->count() == 3,
           QStringLiteral("五防系统参数页合并了五防系统参数、五防通讯配置与五防运行参数三页签"));

    ConfigPage *netPage = window->openPage(QStringLiteral("db.network"));
    expect(netPage != nullptr && netPage->pageTitle() == QStringLiteral("网络配置"),
           QStringLiteral("打开网络配置总览页"));
    if (netPage == nullptr) {
        return;
    }
    expect(netPage->pageToolBars().size() == 1, QStringLiteral("网络配置页有工具条"));
    checkIconBar(netPage->pageToolBars().value(0), QStringLiteral("网络配置工具条"));
    QTableView *view = netPage->findChild<QTableView *>(QStringLiteral("grid.RTNODEINFO"));
    expect(view != nullptr && view->model() != nullptr, QStringLiteral("网络配置页有设备表"));
    if (view == nullptr || view->model() == nullptr) {
        return;
    }
    const QStringList headers = headerNames(view->model(), Qt::DisplayRole);
    expect(headers == words("名称 节点ID 别名 逻辑ID 厂站 类型 A网IP B网IP C网IP A网状态 B网状态 C网状态"),
           QStringLiteral("网络配置 12 列标题正确：") + headers.join(QLatin1Char(' ')));
    expect(headerNames(view->model(), Qt::ToolTipRole) == networkListColumns(),
           QStringLiteral("网络配置 12 列映射列正确"));
    expect(view->verticalHeader()->isVisible() && !view->horizontalHeader()->stretchLastSection(),
           QStringLiteral("网络配置表显示行号且列宽按内容展开"));
    expect(view->model()->rowCount() >= 2 &&
               view->model()->index(0, 4).data(Qt::DisplayRole).toString() == QStringLiteral("测试站") &&
               view->model()->index(0, 5).data(Qt::DisplayRole).toString() == QStringLiteral("服务器") &&
               view->model()->index(0, 9).data(Qt::DisplayRole).toString() == QStringLiteral("未配置"),
           QStringLiteral("网络配置表翻译厂站名、类型与未配置状态"));

    /* 厂站配置下：先「间隔配置」（工程上先建间隔、再在间隔里定义装置和
     * IO），后「二次设备配置」总览；
     * 间隔下不再重复挂载二次装置，装置清单在间隔页的「二次设备」页签。 */
    QTreeWidgetItem *sites = nav->tree()->topLevelItem(2);
    expect(sites != nullptr && sites->childCount() >= 1, QStringLiteral("「厂站配置」下有厂站"));
    if (sites != nullptr && sites->childCount() >= 1) {
        QTreeWidgetItem *site = sites->child(0);
        expect(site->childCount() == 2 && site->child(0)->text(0) == QStringLiteral("二次设备配置") &&
                   site->child(1)->text(0) == QStringLiteral("间隔配置"),
               QStringLiteral("厂站下照 NS3000 先「二次设备配置」、后「间隔配置」两支"));
        if (site->childCount() == 2) {
            QTreeWidgetItem *unitsBranch = site->child(0);
            QTreeWidgetItem *baysBranch = site->child(1);
            expect(NavigatorTree::pageKeyOf(unitsBranch) == QLatin1String("db.units:1") &&
                       unitsBranch->childCount() == app->store()->rowCount(QStringLiteral("RTUNITINFO")),
                   QStringLiteral("「二次设备配置」节点打开总览页并列出本站全部装置"));
            int siteBays = 0;
            for (int r = 0; r < app->store()->rowCount(QStringLiteral("CFGBAY")); ++r) {
                siteBays += sameKey(app->store()->cell(QStringLiteral("CFGBAY"), r,
                                                       QStringLiteral("SITEID")),
                                    QStringLiteral("1"))
                                ? 1
                                : 0;
            }
            expect(baysBranch->childCount() == siteBays && siteBays > 0 &&
                       baysBranch->child(0)->childCount() == 0,
                   QStringLiteral("「间隔配置」下只列间隔名称，不列一次设备和装置"));
        }
    }

    RecordPage *unitTabs =
        qobject_cast<RecordPage *>(window->openPage(QStringLiteral("db.unit:1")));
    expect(unitTabs != nullptr &&
               tabTexts(unitTabs->tabs()) == words("装置参数 遥测 遥信 遥控 遥脉 遥设 一次设备"),
           QStringLiteral("装置页配齐装置参数、五遥点表与一次设备（间隔只建间隔）"));
    QToolBar *unitBar = unitTabs != nullptr ? unitTabs->pageToolBars().value(0) : nullptr;
    expect(unitBar != nullptr &&
               unitBar->findChild<QAction *>(QStringLiteral("action.unit.modbusRules")) == nullptr,
           QStringLiteral("数据库组态装置页不混入规约解析配置按钮"));
    checkUnitDoubleNetParams(unitTabs);

    ConfigPage *unitsPage = window->openPage(QStringLiteral("db.units:1"));
    expect(unitsPage != nullptr && unitsPage->pageTitle() == QStringLiteral("二次设备配置"),
           QStringLiteral("打开二次设备配置总览页"));
    if (unitsPage != nullptr) {
        expect(unitsPage->pageToolBars().size() == 1, QStringLiteral("二次设备总览页有工具条"));
        checkIconBar(unitsPage->pageToolBars().value(0), QStringLiteral("二次设备工具条"));
        QTableView *unitsView = unitsPage->findChild<QTableView *>(QStringLiteral("grid.RTUNITINFO"));
        expect(unitsView != nullptr && unitsView->model() != nullptr, QStringLiteral("二次设备总览页有装置表"));
        if (unitsView != nullptr && unitsView->model() != nullptr) {
            const QStringList unitHeaders = headerNames(unitsView->model(), Qt::DisplayRole);
            expect(unitHeaders == words("单元名称 单元ID 单元逻辑名称 单元逻辑ID IEDName 逻辑节点 "
                                        "单元模板 所属间隔 主从状态遥信 AB网互为备用 "
                                        "A网IP A网端口 B网IP B网端口 C网IP C网端口 "
                                        "通讯规约 通讯地址 A网通道状态 B网通道状态 C网通道状态 "
                                        "A网使用遥信 B网使用遥信 C网使用遥信 录波文件调取方式"),
                   QStringLiteral("二次设备总览表 25 列标题正确：") +
                       unitHeaders.join(QLatin1Char(' ')));
            expect(headerNames(unitsView->model(), Qt::ToolTipRole) == unitListColumns(),
                   QStringLiteral("二次设备总览表 25 列映射列正确"));
            expect(unitsView->verticalHeader()->isVisible() &&
                       !unitsView->horizontalHeader()->stretchLastSection(),
                   QStringLiteral("二次设备总览表显示行号且列宽按内容展开"));
            expect(unitsView->model()->rowCount() ==
                           app->store()->rowCount(QStringLiteral("RTUNITINFO")) &&
                       unitsView->model()->index(0, 5).data(Qt::DisplayRole).toString() ==
                           QStringLiteral("示例前置") &&
                       unitsView->model()->index(0, 6).data(Qt::DisplayRole).toString() ==
                           syntheticModelName() &&
                       unitsView->model()->index(0, 7).data(Qt::DisplayRole).toString() ==
                           QStringLiteral("110kV 出线") &&
                       unitsView->model()->index(0, 9).data(Qt::DisplayRole).toString() ==
                           QStringLiteral("否") &&
                       unitsView->model()->index(0, 16).data(Qt::DisplayRole).toString() ==
                           QStringLiteral("IEC 103") &&
                       unitsView->model()->index(0, 18).data(Qt::DisplayRole).toString() ==
                           QStringLiteral("未配置"),
                   QStringLiteral("二次设备总览表翻译逻辑节点、模板、间隔、双网、规约与通道遥信"));
            emit unitsView->doubleClicked(unitsView->model()->index(0, 0));
            settle();
            expect(window->currentPage() != nullptr &&
                       window->currentPage()->pageKey() == QLatin1String("db.unit:1"),
                   QStringLiteral("双击二次设备总览表一行打开对应装置页"));
        }
    }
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

/*
 * 网络配置与通讯节点的分工（用户
 * 2026-11-25）：网络配置列全部站控层设备；通讯组态只列通讯类节点，主备前置按
 * 逻辑号合成一项；通讯节点页不含 RTNODEINFO
 * 的参数表单、没有含糊的「主机」页签；主机转发页叫「主机转发」；通讯树上的端口写
 * COM、ETH，不重复名字；最后一台、还挂着通讯配置的通讯节点不能删，同逻辑号下的备机能删。
 */
void checkNetworkAndCommNodes(StudioApp *app, StudioWindow *window) {
    StudioStore *store = app->store();
    ConfigPage *netPage = window->openPage(QStringLiteral("db.network"));
    QTableView *netView = netPage != nullptr
                              ? netPage->findChild<QTableView *>(QStringLiteral("grid.RTNODEINFO"))
                              : nullptr;
    expect(netView != nullptr &&
               netView->model()->rowCount() == store->rowCount(QStringLiteral("RTNODEINFO")) &&
               store->rowCount(QStringLiteral("RTNODEINFO")) == 5,
           QStringLiteral("网络配置列出全部站控层设备（两台服务器、操作员站、两台前置）"));

    NavigatorTree *nav = window->findChild<NavigatorTree *>(QStringLiteral("nav.comm"));
    QTreeWidgetItem *root = nav != nullptr ? nav->tree()->topLevelItem(0) : nullptr;
    expect(root != nullptr && root->childCount() == 1 &&
               NavigatorTree::pageKeyOf(root->child(0)) == QLatin1String("comm.node:10") &&
               root->child(0)->text(0) == QStringLiteral("示例前置"),
           QStringLiteral("通讯组态只列通讯类节点，主备前置按逻辑号 10 合成「示例前置」一项"));
    QStringList portTexts;
    if (root != nullptr && root->childCount() > 0) {
        QTreeWidgetItemIterator it(root->child(0));
        for (; *it != nullptr; ++it) {
            if (NavigatorTree::pageKeyOf(*it).startsWith(QLatin1String("comm.port:"))) {
                portTexts.append((*it)->text(0));
            }
        }
    }
    expect(portTexts.size() == 3 && portTexts.at(0) == QStringLiteral("COM1 · IEC 103 · 采集") &&
               portTexts.at(1) == QStringLiteral("ETH2 · IEC 104 · 采集") &&
               portTexts.at(2) == QStringLiteral("ETH3 · IEC 104 · 监控"),
           QStringLiteral("通讯树上的端口写 COM1、ETH2、ETH3，不重复名字：") +
               portTexts.join(QStringLiteral(" | ")));

    ConfigPage *nodePage = window->openPage(QStringLiteral("comm.node:10"));
    QTabWidget *tabs = nodePage != nullptr
                           ? nodePage->findChild<QTabWidget *>(QStringLiteral("comm.node.tabs"))
                           : nullptr;
    QStringList tabTitles;
    for (int i = 0; tabs != nullptr && i < tabs->count(); ++i) {
        tabTitles.append(tabs->tabText(i));
    }
    expect(
        nodePage != nullptr && qobject_cast<RecordPage *>(nodePage) == nullptr &&
            nodePage->findChildren<ParamForm *>().isEmpty() &&
            tabTitles == words("关联主机 通讯板卡 对下采集口 对上监控口 对上调度转发 对上主机转发"),
        QStringLiteral("通讯节点页不改站控层设备，只列对上对下的规约配置：") +
            tabTitles.join(QLatin1Char(' ')));
    QTableView *machines =
        nodePage != nullptr
            ? nodePage->findChild<QTableView *>(QStringLiteral("comm.node.machines"))
            : nullptr;
    QTableView *acquisition =
        nodePage != nullptr
            ? nodePage->findChild<QTableView *>(QStringLiteral("comm.node.acquisition"))
            : nullptr;
    expect(machines != nullptr && machines->model()->rowCount() == 2 && acquisition != nullptr &&
               acquisition->model()->rowCount() == 2 &&
               acquisition->model()->index(0, 1).data().toString() == QStringLiteral("COM"),
           QStringLiteral("通讯节点页列出两台关联主机和两个对下采集口（类型写 COM）"));
    expect(window->openPage(QStringLiteral("comm.node:1")) == nullptr,
           QStringLiteral("服务器的逻辑号打不开通讯节点页（不做兼容兜底）"));

    ConfigPage *hostPage = window->openPage(QStringLiteral("comm.host:1"));
    expect(hostPage != nullptr && hostPage->pageTitle().startsWith(QStringLiteral("主机转发 ")),
           QStringLiteral("CFGHOST 的页叫「主机转发」"));

    expect(stationDeviceRemovalBlocker(store, QStringLiteral("5")).isEmpty(),
           QStringLiteral("同一逻辑号下还有主机时，可以删备用前置"));
    RecordRow lone = store->row(QStringLiteral("RTNODEINFO"),
                                store->findRow(QStringLiteral("RTNODEINFO"),
                                               QStringLiteral("NODEID"), QStringLiteral("4")));
    expect(stationDeviceRemovalBlocker(store, QStringLiteral("1")).isEmpty(),
           QStringLiteral("没有通讯配置的服务器可以删"));
    QString error;
    store->removeRow(
        QStringLiteral("RTNODEINFO"),
        store->findRow(QStringLiteral("RTNODEINFO"), QStringLiteral("NODEID"), QStringLiteral("5")),
        &error);
    const QString blocker = stationDeviceRemovalBlocker(store, QStringLiteral("4"));
    expect(blocker.contains(QStringLiteral("最后一台")) &&
               blocker.contains(QStringLiteral("通讯板卡")),
           QStringLiteral("最后一台、还挂着通讯配置的通讯节点不能删：") + blocker);
    RecordRow backup = lone;
    const TableDef *nodeDef = findTable(QStringLiteral("RTNODEINFO"));
    backup[nodeDef->indexOf(QStringLiteral("NODEID"))] = QStringLiteral("5");
    backup[nodeDef->indexOf(QStringLiteral("NODENAME"))] = QStringLiteral("示例前置 2");
    backup[nodeDef->indexOf(QStringLiteral("HOSTSLAVEPROP"))] = QStringLiteral("0");
    expect(store->insertRow(QStringLiteral("RTNODEINFO"), backup, &error),
           QStringLiteral("放回备用前置：") + error);

    // 采集口页面带「挂入装置…」「从本口卸下」按钮；监控口不带装置挂载按钮。
    ConfigPage *acqPortPage = window->openPage(QStringLiteral("comm.port:1"));
    ConfigPage *monPortPage = window->openPage(QStringLiteral("comm.port:3"));
    expect(acqPortPage != nullptr &&
               acqPortPage->findChild<QAction *>(QStringLiteral("comm.port.mountUnits")) != nullptr &&
               acqPortPage->findChild<QAction *>(QStringLiteral("comm.port.unmountUnits")) != nullptr,
           QStringLiteral("采集口页提供挂入与卸下装置操作"));
    expect(monPortPage != nullptr &&
               monPortPage->findChild<QAction *>(QStringLiteral("comm.port.mountUnits")) == nullptr,
           QStringLiteral("监控口页不提供装置挂载操作"));

    // 装置参数页改选挂载采集端口保存时，自动联动板内端口序号并写库。
    ConfigPage *unit1Page = window->openPage(QStringLiteral("db.unit:1"));
    ParamForm *unitForm =
        unit1Page != nullptr ? unit1Page->findChild<ParamForm *>() : nullptr;
    expect(unitForm != nullptr && unitForm->focusColumn(QStringLiteral("PORTLOGICID")),
           QStringLiteral("装置参数页提供挂载采集端口字段"));
    if (unitForm != nullptr && unitForm->focusColumn(QStringLiteral("PORTLOGICID"))) {
        const QModelIndex valIdx = unitForm->view()->model()->index(
            unitForm->view()->currentIndex().row(), 1);
        unitForm->view()->model()->setData(valIdx, QStringLiteral("2"), Qt::EditRole);
        QString saveErr;
        expect(unit1Page->save(&saveErr), QStringLiteral("装置改挂采集口保存成功：") + saveErr);
        const int uRow = firstRowWhere(store, QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"),
                                       QStringLiteral("1"));
        expect(uRow >= 0 &&
                   store->cell(QStringLiteral("RTUNITINFO"), uRow, QStringLiteral("PORTLOGICID")) ==
                       QLatin1String("2") &&
                   store->cell(QStringLiteral("RTUNITINFO"), uRow, QStringLiteral("MAINPORTINSECTID")) ==
                       QLatin1String("2"),
               QStringLiteral("装置参数页改选采集端口后同步更新 PORTLOGICID 与 MAINPORTINSECTID"));
        unitForm->view()->model()->setData(valIdx, QStringLiteral("1"), Qt::EditRole);
        expect(unit1Page->save(&saveErr), QStringLiteral("恢复装置 1 挂载到 COM1：") + saveErr);
    }

    window->setCloseAnswer(CloseAnswer::Discard);
    window->closePages(QStringList()
                           << QStringLiteral("db.network") << QStringLiteral("comm.node:10")
                           << QStringLiteral("comm.host:1") << QStringLiteral("comm.port:1")
                           << QStringLiteral("comm.port:3") << QStringLiteral("db.unit:1"),
                       QString());
    settle();
}

QString unitCell(const StudioStore *store, const QString &unitId, const char *column) {
    const int row =
        firstRowWhere(store, QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), unitId);
    return row < 0 ? QString()
                   : store->cell(QStringLiteral("RTUNITINFO"), row, QLatin1String(column));
}

/* 像用户那样在 index 上改值提交：委托建编辑器、填值、写回（Ctrl/Shift 多选了同一列时一起改）。 */
void commitCell(QAbstractItemView *view, const QModelIndex &index, const QString &value) {
    QAbstractItemDelegate *delegate = view->itemDelegate(index);
    std::unique_ptr<QWidget> editor(
        delegate->createEditor(view->viewport(), QStyleOptionViewItem(), index));
    delegate->setEditorData(editor.get(), index);
    QComboBox *box = qobject_cast<QComboBox *>(editor.get());
    if (box != nullptr) {
        box->setCurrentIndex(box->findData(value));
    } else {
        editor->metaObject()->userProperty().write(editor.get(), value);
    }
    delegate->setModelData(editor.get(), view->model(), index);
}

/* Ctrl/Shift 多选：选中 column 列的 rows 这几格，当前格是第一格。 */
void selectCells(QAbstractItemView *view, int column, const QList<int> &rows) {
    QAbstractItemModel *model = view->model();
    QItemSelection selection;
    for (int i = 0; i < rows.size(); ++i) {
        selection.select(model->index(rows.at(i), column), model->index(rows.at(i), column));
    }
    view->selectionModel()->setCurrentIndex(model->index(rows.first(), column),
                                            QItemSelectionModel::NoUpdate);
    view->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);
}

QStringList columnTexts(QAbstractItemView *view, int column, const QList<int> &rows) {
    QStringList texts;
    for (int i = 0; i < rows.size(); ++i) {
        texts.append(view->model()->index(rows.at(i), column).data(Qt::EditRole).toString());
    }
    return texts;
}

/* 按主键取一行的一列（去掉首尾空白）；没有这一行时为空。 */
QString cellByKey(const StudioStore *store, const QString &table, const QString &key,
                  const char *column) {
    const TableDef *def = findTable(table);
    const int row = def == nullptr ? -1 : store->findRow(table, def->primaryKey, key);
    return row < 0 ? QString() : store->cell(table, row, QLatin1String(column)).trimmed();
}

/* 总览页里一列的序号（按表头的原列名）。 */
int overviewSection(QTableView *view, const QString &column) {
    return headerNames(view->model(), Qt::ToolTipRole).indexOf(column);
}

/* 装置页的双网参数：双网是「单网 / 双网」下拉；A/B 网通道状态、使用遥信是本装置遥信的下拉
 * （-1 未配置），不用记点号。 */
void checkUnitDoubleNetParams(RecordPage *unit) {
    QAbstractItemModel *model = nullptr;
    const QList<QTableView *> views =
        unit == nullptr ? QList<QTableView *>() : unit->findChildren<QTableView *>();
    for (int i = 0; i < views.size() && model == nullptr; ++i) {
        QAbstractItemModel *candidate = views.at(i)->model();
        for (int r = 0; candidate != nullptr && r < candidate->rowCount(); ++r) {
            if (candidate->index(r, 0).data(Qt::ToolTipRole).toString() == QLatin1String("DOUBLENET")) {
                model = candidate;
                break;
            }
        }
    }
    expect(model != nullptr, QStringLiteral("装置参数表单里有双网一项"));
    if (model == nullptr) {
        return;
    }
    QStringList found;
    for (int r = 0; r < model->rowCount(); ++r) {
        const QString column = model->index(r, 0).data(Qt::ToolTipRole).toString();
        const QString rule = model->index(r, 1).data(Qt::ToolTipRole).toString();
        if (column == QLatin1String("DOUBLENET") && rule.contains(QStringLiteral("单网 / 双网"))) {
            found << column;
        }
        if ((column == QLatin1String("AYXID") || column == QLatin1String("BYXID") ||
             column == QLatin1String("ACHANNELUSINGYXID") ||
             column == QLatin1String("BCHANNELUSINGYXID")) &&
            rule.contains(QStringLiteral("遥信点"))) {
            found << column;
        }
    }
    expect(found.size() == 5,
           QStringLiteral("装置页双网是单网/双网下拉、A/B 网通道遥信是遥信下拉：%1")
               .arg(found.join(QLatin1Char(' '))));
}

/* 「间隔配置」只有一个总览表：只列间隔自己的参数，名称、变比这些在表里就地改、Ctrl/Shift
 * 成批改，保存时一个事务写库；树上不列单个间隔（用户
 * 2026-11-25「全部的参数应该在间隔配置在总览界面改」）。 */
void checkBaysOverview(StudioApp *app, StudioWindow *window) {
    NavigatorTree *nav = window->findChild<NavigatorTree *>(QStringLiteral("nav.database"));
    QTreeWidgetItem *sites = nav != nullptr ? nav->tree()->topLevelItem(2) : nullptr;
    QTreeWidgetItem *site = sites != nullptr ? sites->child(0) : nullptr;
    QTreeWidgetItem *branch = site != nullptr ? site->child(1) : nullptr;
    expect(branch != nullptr && branch->text(0) == QStringLiteral("间隔配置") &&
               NavigatorTree::pageKeyOf(branch) == QLatin1String("db.bays:1") &&
               branch->childCount() > 1,
           QStringLiteral("「间隔配置」节点打开本站间隔总览页，下面列间隔名称"));
    if (branch != nullptr && branch->childCount() > 1) {
        emit nav->tree()->itemActivated(branch->child(1), 0);
        settle();
        OverviewPage *opened = dynamic_cast<OverviewPage *>(window->currentPage());
        expect(opened != nullptr && opened->pageKey() == QLatin1String("db.bays:1") &&
                   QStringLiteral("CFGBAY:") +
                           opened->model()->keyAt(opened->view()->currentIndex().row()) ==
                       NavigatorTree::objectKeyOf(branch->child(1)),
               QStringLiteral("双击树上的间隔：打开间隔总览并选中这个间隔，不另建页"));
    }
    OverviewPage *page =
        dynamic_cast<OverviewPage *>(window->openPage(QStringLiteral("db.bays:1")));
    QTableView *view = page != nullptr ? page->view() : nullptr;
    expect(page != nullptr && page->pageTitle() == QStringLiteral("间隔配置") &&
               page->pageToolBars().size() == 1 && view != nullptr &&
               view->objectName() == QLatin1String("grid.CFGBAY"),
           QStringLiteral("间隔配置总览页有标题、工具条和间隔表"));
    if (view == nullptr) {
        return;
    }
    checkIconBar(page->pageToolBars().value(0), QStringLiteral("间隔工具条"));
    const QStringList headers = headerNames(view->model(), Qt::DisplayRole);
    expect(headers == (QStringList()
                       << QStringLiteral("间隔名称") << QStringLiteral("间隔ID")
                       << QStringLiteral("PT 变比") << QStringLiteral("CT 变比")
                       << QStringLiteral("异常闪烁") << QStringLiteral("开关分闸告警报文")
                       << QStringLiteral("五防间隔闭锁状态遥信")),
           QStringLiteral("间隔总览只列间隔自己的参数：") + headers.join(QLatin1Char(' ')));
    StudioStore *store = app->store();
    const int bays =
        rowsWhere(store, QStringLiteral("CFGBAY"), QStringLiteral("SITEID"), QStringLiteral("1"));
    expect(view->model()->rowCount() == bays && bays >= 2 &&
               page->statusHint() == QStringLiteral("共 %1 个间隔").arg(bays),
           QStringLiteral("间隔总览列出本站全部间隔，状态栏写个数：") + page->statusHint());
    const int name = overviewSection(view, QStringLiteral("BAYNAME"));
    const int id = overviewSection(view, QStringLiteral("BAYID"));
    const int pt = overviewSection(view, QStringLiteral("PT"));
    const int lock = overviewSection(view, QStringLiteral("BAYWFLOCKYXID"));
    const QString bay0 = view->model()->index(0, id).data().toString();
    const QString bay1 = view->model()->index(1, id).data().toString();
    expect((view->model()->flags(view->model()->index(0, name)) & Qt::ItemIsEditable) &&
               (view->model()->flags(view->model()->index(0, pt)) & Qt::ItemIsEditable) &&
               !(view->model()->flags(view->model()->index(0, id)) & Qt::ItemIsEditable),
           QStringLiteral("间隔名称、变比在表里能改，间隔ID 只读"));
    bool ownBay = true;
    const QVector<ParamChoice> lockChoices = page->model()->choicesAt(0, lock);
    for (int i = 1; i < lockChoices.size(); ++i) {
        ownBay = ownBay && sameKey(cellByKey(store, QStringLiteral("RTDIGITAL"),
                                             lockChoices.at(i).value, "BAYID"),
                                   bay0);
    }
    expect(lockChoices.size() > 1 && lockChoices.first().value == QLatin1String("-1") && ownBay,
           QStringLiteral("五防闭锁遥信每行只列本间隔的遥信，第一项是未配置"));
    const QString ptBefore0 = cellByKey(store, QStringLiteral("CFGBAY"), bay0, "PT");
    const QString ptBefore1 = cellByKey(store, QStringLiteral("CFGBAY"), bay1, "PT");
    selectCells(view, pt, QList<int>() << 0 << 1);
    commitCell(view, view->model()->index(0, pt), QStringLiteral("220"));
    expect(columnTexts(view, pt, QList<int>() << 0 << 1) == words("220 220") &&
               page->isModified() && page->undoStack()->count() == 1 &&
               cellByKey(store, QStringLiteral("CFGBAY"), bay0, "PT") == ptBefore0,
           QStringLiteral("间隔总览 Ctrl/Shift 选两格改 PT：一起改、一步撤销，保存前库里不变"));
    const QString name0 = view->model()->index(0, name).data().toString();
    view->setCurrentIndex(view->model()->index(0, name));
    page->pasteText(QStringLiteral("\n"));
    selectCells(view, name, QList<int>() << 1);
    page->pasteText(name0 + QStringLiteral("\n"));
    QString error;
    expect(!page->save(&error) && error.contains(QStringLiteral("重名")),
           QStringLiteral("两个间隔改成同名时不保存，并说明：") + error);
    page->undoStack()->undo();
    expect(page->replaceAll(name0, name0 + QStringLiteral("甲")) == 1 &&
               view->model()->index(0, name).data().toString() == name0 + QStringLiteral("甲"),
           QStringLiteral("查找替换改名称列，一步撤销"));
    page->undoStack()->undo();
    expect(page->save(&error) && !page->isModified() &&
               cellByKey(store, QStringLiteral("CFGBAY"), bay0, "PT").toDouble() == 220.0 &&
               cellByKey(store, QStringLiteral("CFGBAY"), bay1, "PT").toDouble() == 220.0 &&
               cellByKey(store, QStringLiteral("CFGBAY"), bay0, "BAYNAME") == name0,
           QStringLiteral("保存间隔总览：两个间隔的 PT 写进库：") + error);
    selectCells(view, pt, QList<int>() << 0);
    commitCell(view, view->model()->index(0, pt), ptBefore0);
    selectCells(view, pt, QList<int>() << 1);
    commitCell(view, view->model()->index(1, pt), ptBefore1);
    expect(page->save(&error), QStringLiteral("变比改回原值：") + error);
    page->focusObject(QStringLiteral("CFGBAY:") + bay1);
    expect(view->currentIndex().row() == 1 && page->supportsEdit(EditAction::Delete) &&
               page->supportsEdit(EditAction::Copy),
           QStringLiteral("间隔总览定位到间隔后可以删除、复制"));
    window->closePages(QStringList() << QStringLiteral("db.bays:1"), QString());
    settle();
}

/* 厂站配置：点「厂站配置」打开厂站总览，名称、类型（电压等级）、供电局名称在表里改（用户
 * 2026-11-25）。 */
void checkSitesOverview(StudioApp *app, StudioWindow *window) {
    NavigatorTree *nav = window->findChild<NavigatorTree *>(QStringLiteral("nav.database"));
    QTreeWidgetItem *sites = nav != nullptr ? nav->tree()->topLevelItem(2) : nullptr;
    expect(sites != nullptr && NavigatorTree::pageKeyOf(sites) == QLatin1String("db.sites") &&
               sites->childCount() > 0 &&
               NavigatorTree::pageKeyOf(sites->child(0)) == QLatin1String("db.sites"),
           QStringLiteral("「厂站配置」和厂站节点都打开厂站总览"));
    OverviewPage *page = dynamic_cast<OverviewPage *>(window->openPage(QStringLiteral("db.sites")));
    QTableView *view = page != nullptr ? page->view() : nullptr;
    expect(view != nullptr && headerNames(view->model(), Qt::DisplayRole) ==
                                  words("厂站名称 厂站ID 厂站类型 供电局名称"),
           QStringLiteral("厂站总览列厂站名称、厂站ID、厂站类型、供电局名称"));
    if (view == nullptr) {
        return;
    }
    const int type = overviewSection(view, QStringLiteral("SITETYPE"));
    const int gdj = overviewSection(view, QStringLiteral("GDJNAME"));
    const QVector<ParamChoice> siteChoices = page->model()->choicesAt(0, type);
    QStringList siteVoltNames;
    for (int i = 0; i < siteChoices.size(); ++i) {
        siteVoltNames.append(siteChoices.at(i).text);
    }
    expect(view->model()->index(0, type).data().toString() == QStringLiteral("110kV") &&
               siteChoices.size() == app->store()->rowCount(QStringLiteral("STDVOLTAGETYPE")) &&
               siteChoices.size() >= 21 && siteVoltNames.contains(QStringLiteral("1000kV")) &&
               siteVoltNames.contains(QStringLiteral("±800kV")) &&
               siteVoltNames.contains(QStringLiteral("750kV")) &&
               siteVoltNames.contains(QStringLiteral("500kV")) &&
               siteVoltNames.contains(QStringLiteral("330kV")) &&
               siteVoltNames.contains(QStringLiteral("220kV")) &&
               siteVoltNames.contains(QStringLiteral("66kV")) &&
               siteVoltNames.contains(QStringLiteral("20kV")) &&
               siteVoltNames.contains(QStringLiteral("6kV")) &&
               siteVoltNames.contains(QStringLiteral("0.69kV")) &&
               siteVoltNames.contains(QStringLiteral("0.22kV")) &&
               siteVoltNames.indexOf(QStringLiteral("1000kV")) <
                   siteVoltNames.indexOf(QStringLiteral("220kV")) &&
               siteVoltNames.indexOf(QStringLiteral("220kV")) <
                   siteVoltNames.indexOf(QStringLiteral("110kV")) &&
               siteVoltNames.indexOf(QStringLiteral("110kV")) <
                   siteVoltNames.indexOf(QStringLiteral("0.4kV")),
           QStringLiteral("厂站类型显示电压等级，下拉完整覆盖并按千伏降序排列"));
    const QString before =
        cellByKey(app->store(), QStringLiteral("CFGSITE"), QStringLiteral("1"), "GDJNAME");
    selectCells(view, gdj, QList<int>() << 0);
    commitCell(view, view->model()->index(0, gdj), QStringLiteral("自检供电局"));
    QString error;
    expect(page->save(&error) &&
               cellByKey(app->store(), QStringLiteral("CFGSITE"), QStringLiteral("1"), "GDJNAME") ==
                   QStringLiteral("自检供电局"),
           QStringLiteral("厂站总览改供电局名称，保存写库：") + error);
    selectCells(view, gdj, QList<int>() << 0);
    commitCell(view, view->model()->index(0, gdj), before);
    expect(page->save(&error), QStringLiteral("供电局名称改回原值：") + error);
    window->closePages(QStringList() << QStringLiteral("db.sites"), QString());
    settle();
}

/* 网络配置：名称、IP 在总览表里就地改，IP 不合法不保存；状态遥信、逻辑号在右键「修改…」的框里改。
 */
void checkNetworkOverviewEdit(StudioApp *app, StudioWindow *window) {
    OverviewPage *page =
        dynamic_cast<OverviewPage *>(window->openPage(QStringLiteral("db.network")));
    QTableView *view = page != nullptr ? page->view() : nullptr;
    expect(view != nullptr, QStringLiteral("网络配置是总览页"));
    if (view == nullptr) {
        return;
    }
    const int ip = overviewSection(view, QStringLiteral("NODEIP1"));
    const int card = overviewSection(view, QStringLiteral("CARD1YXID"));
    const int alias = overviewSection(view, QStringLiteral("NODEALIAID"));
    expect((view->model()->flags(view->model()->index(0, ip)) & Qt::ItemIsEditable) &&
               !(view->model()->flags(view->model()->index(0, card)) & Qt::ItemIsEditable) &&
               !(view->model()->flags(view->model()->index(0, alias)) & Qt::ItemIsEditable),
           QStringLiteral("网络配置表里 IP 能改，网卡状态遥信、逻辑ID 只读（在节点配置框里改）"));
    const QString node = page->model()->keyAt(0);
    const QString before = cellByKey(app->store(), QStringLiteral("RTNODEINFO"), node, "NODEIP1");
    selectCells(view, ip, QList<int>() << 0);
    commitCell(view, view->model()->index(0, ip), QStringLiteral("10.1.2"));
    QString error;
    expect(!page->save(&error) && !error.isEmpty(),
           QStringLiteral("网络配置表里填了不合法的 IP 不保存：") + error);
    page->undoStack()->undo();
    selectCells(view, ip, QList<int>() << 0);
    commitCell(view, view->model()->index(0, ip), QStringLiteral("10.1.2.3"));
    expect(page->save(&error) && cellByKey(app->store(), QStringLiteral("RTNODEINFO"), node,
                                           "NODEIP1") == QStringLiteral("10.1.2.3"),
           QStringLiteral("网络配置表里改 IP，保存写库：") + error);
    selectCells(view, ip, QList<int>() << 0);
    commitCell(view, view->model()->index(0, ip), before);
    expect(page->save(&error), QStringLiteral("IP 改回原值：") + error);
    window->closePages(QStringList() << QStringLiteral("db.network"), QString());
    settle();
}

/* 点表：Ctrl/Shift 选中同一列的几格后改一格，选中的这一列一起改、一步撤销；一个值粘贴到多格都填上。
 */
void checkGridBatchEdit(StudioWindow *window) {
    RecordPage *page = qobject_cast<RecordPage *>(window->openPage(QStringLiteral("db.unit:1")));
    RecordGrid *grid = nullptr;
    for (int i = 0; page != nullptr && i < page->grids().size(); ++i) {
        if (page->grids().at(i)->buffer()->table() == QLatin1String("RTANALOG")) {
            grid = page->grids().at(i);
        }
    }
    expect(grid != nullptr && grid->view()->model()->rowCount() >= 4,
           QStringLiteral("装置页有至少 4 个遥测，用来试成批改"));
    if (grid == nullptr || grid->view()->model()->rowCount() < 4) {
        return;
    }
    QTableView *view = grid->view();
    const int column = grid->model()->sectionOf(QStringLiteral("STOREPERIOD"));
    const QList<int> rows = QList<int>() << 0 << 1 << 2;
    const QStringList before = columnTexts(view, column, rows);
    const QString fourth = view->model()->index(3, column).data(Qt::EditRole).toString();
    const int steps = page->undoStack()->count();
    selectCells(view, column, rows);
    commitCell(view, view->model()->index(0, column), QStringLiteral("17"));
    expect(columnTexts(view, column, rows) == words("17 17 17") &&
               view->model()->index(3, column).data(Qt::EditRole).toString() == fourth &&
               page->undoStack()->count() == steps + 1,
           QStringLiteral("点表多选同一列改一格：选中的三格一起改、没选的不动、算一步撤销"));
    page->undoStack()->undo();
    expect(columnTexts(view, column, rows) == before, QStringLiteral("撤销一步，三格都回到原值"));
    selectCells(view, column, rows);
    grid->pasteText(QStringLiteral("29\n"));
    expect(columnTexts(view, column, rows) == words("29 29 29") &&
               page->undoStack()->count() == steps + 1,
           QStringLiteral("一个值粘贴到选中的多格：都填上，算一步撤销"));
    page->undoStack()->undo();
    selectCells(view, column, QList<int>() << 1);
    commitCell(view, view->model()->index(1, column), QStringLiteral("31"));
    expect(view->model()->index(1, column).data(Qt::EditRole).toString() == QStringLiteral("31") &&
               view->model()->index(0, column).data(Qt::EditRole).toString() == before.at(0),
           QStringLiteral("只选一格时只改这一格"));
    window->setCloseAnswer(CloseAnswer::Discard);
    window->closePages(QStringList() << QStringLiteral("db.unit:1"), QString());
    settle();
}

/* 二次设备配置总览：Ctrl/Shift
 * 多选，通讯参数几列就地成批改，所属间隔这类连带别的表的列不能在这里改；
 * 改动进撤销栈、页标成已修改，保存时一个事务写库（用户 2026-11-25）。 */
void checkUnitListBatchEdit(StudioApp *app, StudioWindow *window) {
    ConfigPage *page = window->openPage(QStringLiteral("db.units:1"));
    QTableView *view = page != nullptr
                           ? page->findChild<QTableView *>(QStringLiteral("grid.RTUNITINFO"))
                           : nullptr;
    expect(view != nullptr && view->model()->rowCount() >= 3 &&
               view->selectionMode() == QAbstractItemView::ExtendedSelection,
           QStringLiteral("二次设备配置总览可以 Ctrl/Shift 多选"));
    if (view == nullptr || view->model()->rowCount() < 3) {
        return;
    }
    const QStringList columns = unitListColumns();
    const int port = columns.indexOf(QStringLiteral("PORTA"));
    const int bay = columns.indexOf(QStringLiteral("BAYID"));
    const int net = columns.indexOf(QStringLiteral("DOUBLENET"));
    expect((view->model()->flags(view->model()->index(0, port)) & Qt::ItemIsEditable) &&
               !(view->model()->flags(view->model()->index(0, bay)) & Qt::ItemIsEditable),
           QStringLiteral("总览里通讯参数能改，所属间隔不能改（在装置页里改，点要跟着移）"));
    const QList<int> rows = QList<int>() << 0 << 1 << 2;
    QStringList ids;
    for (int i = 0; i < rows.size(); ++i) {
        ids.append(view->model()
                       ->index(rows.at(i), columns.indexOf(QStringLiteral("UNITID")))
                       .data(Qt::EditRole)
                       .toString());
    }
    const QStringList before = columnTexts(view, port, rows);
    selectCells(view, port, rows);
    commitCell(view, view->model()->index(0, port), QStringLiteral("2404"));
    selectCells(view, net, rows);
    commitCell(view, view->model()->index(0, net), QStringLiteral("1"));
    expect(
        columnTexts(view, port, rows) == words("2404 2404 2404") &&
            columnTexts(view, net, rows) == words("1 1 1") && page->isModified() &&
            page->undoStack()->count() == 2,
        QStringLiteral("总览多选改 A 网端口、AB 网互为备用：选中的行一起改，两步撤销，页已修改"));
    const StudioStore *store = app->store();
    expect(unitCell(store, ids.at(0), "PORTA") == before.at(0), QStringLiteral("没保存前库里不变"));
    QString error;
    expect(page->save(&error) && !page->isModified() && page->undoStack()->count() == 0,
           QStringLiteral("保存总览的修改：") + error);
    bool written = true;
    for (int i = 0; i < ids.size(); ++i) {
        written = written && unitCell(store, ids.at(i), "PORTA") == QLatin1String("2404") &&
                  unitCell(store, ids.at(i), "DOUBLENET") == QLatin1String("1");
    }
    expect(written, QStringLiteral("保存后三台装置的 A 网端口、AB 网互为备用都写进库"));
    window->setCloseAnswer(CloseAnswer::Discard);
    window->closePages(QStringList() << QStringLiteral("db.units:1"), QString());
    settle();
}

/*
 * 二次设备与间隔：间隔页有本间隔的装置清单；总览能按名称、间隔筛选、按列排序；装置页的厂站、模板只读、
 * 所属间隔只列本厂站的；换间隔保存时名下的点一起移过去，新加的点按装置现在的间隔带缺省值；
 * 装置在别处删掉后，打开的装置页标为已删除、不能保存，也不会写出挂在已删除装置上的点。
 */
void checkUnitAndBayRules(StudioApp *app, StudioWindow *window) {
    StudioStore *store = app->store();
    QString error;
    expect(app->login(QStringLiteral("维护"), QString(), &error),
           QStringLiteral("维护登录：") + error);
    const QString site = store->cell(QStringLiteral("CFGSITE"), 0, QStringLiteral("SITEID"));
    QHash<QString, QString> values;
    values.insert(QStringLiteral("BAYNAME"), QStringLiteral("自检间隔甲"));
    values.insert(QStringLiteral("SITEID"), site);
    const QString bayA = insertCopy(store, QStringLiteral("CFGBAY"), -1, values);
    values.insert(QStringLiteral("BAYNAME"), QStringLiteral("自检间隔乙"));
    const QString bayB = insertCopy(store, QStringLiteral("CFGBAY"), -1, values);
    values.clear();
    values.insert(QStringLiteral("SITENAME"), QStringLiteral("自检别的厂站"));
    const QString otherSite = insertCopy(store, QStringLiteral("CFGSITE"), -1, values);
    values.clear();
    values.insert(QStringLiteral("BAYNAME"), QStringLiteral("别的厂站的间隔"));
    values.insert(QStringLiteral("SITEID"), otherSite);
    const QString otherBay = insertCopy(store, QStringLiteral("CFGBAY"), -1, values);
    values.clear();
    values.insert(QStringLiteral("UNITNAME"), QStringLiteral("自检装置"));
    values.insert(QStringLiteral("SITEID"), site);
    values.insert(QStringLiteral("BAYID"), bayA);
    const QString unit = insertCopy(store, QStringLiteral("RTUNITINFO"),
                                    firstRowWhere(store, QStringLiteral("RTUNITINFO"),
                                                  QStringLiteral("UNITID"), QStringLiteral("1")),
                                    values);
    values.clear();
    values.insert(QStringLiteral("UNITID"), unit);
    values.insert(QStringLiteral("SITEID"), site);
    values.insert(QStringLiteral("BAYID"), bayA);
    values.insert(QStringLiteral("YCSIGNALNAME"), QStringLiteral("自检装置遥测"));
    const int analogTemplate = firstRowWhere(store, QStringLiteral("RTANALOG"),
                                             QStringLiteral("UNITID"), QStringLiteral("1"));
    const QString point = insertCopy(store, QStringLiteral("RTANALOG"), analogTemplate, values);

    ConfigPage *unitsPage = window->openPage(QStringLiteral("db.units:") + site);
    QLineEdit *search =
        unitsPage != nullptr
            ? unitsPage->findChild<QLineEdit *>(QStringLiteral("grid.RTUNITINFO.search"))
            : nullptr;
    QComboBox *bayFilter =
        unitsPage != nullptr
            ? unitsPage->findChild<QComboBox *>(QStringLiteral("grid.RTUNITINFO.bay"))
            : nullptr;
    QTableView *unitsView =
        unitsPage != nullptr ? unitsPage->findChild<QTableView *>(QStringLiteral("grid.RTUNITINFO"))
                             : nullptr;
    expect(search != nullptr && bayFilter != nullptr && unitsView != nullptr,
           QStringLiteral("二次设备总览有搜索框和间隔筛选"));
    if (search != nullptr && bayFilter != nullptr && unitsView != nullptr) {
        const int all = unitsView->model()->rowCount();
        search->setText(QStringLiteral("自检装"));
        expect(unitsView->model()->rowCount() == 1 &&
                   unitsView->model()->index(0, 0).data().toString() == QStringLiteral("自检装置"),
               QStringLiteral("二次设备总览按名称筛选"));
        search->clear();
        bayFilter->setCurrentIndex(bayFilter->findData(bayA));
        expect(unitsView->model()->rowCount() == 1, QStringLiteral("二次设备总览按所属间隔筛选"));
        bayFilter->setCurrentIndex(0);
        expect(unitsView->model()->rowCount() == all, QStringLiteral("筛选清掉后列出全部装置"));
        unitsView->sortByColumn(1, Qt::DescendingOrder);
        qlonglong maxId = 0;
        for (int r = 0; r < store->rowCount(QStringLiteral("RTUNITINFO")); ++r) {
            if (sameKey(store->cell(QStringLiteral("RTUNITINFO"), r, QStringLiteral("SITEID")),
                        site)) {
                maxId = qMax(maxId,
                             store->cell(QStringLiteral("RTUNITINFO"), r, QStringLiteral("UNITID"))
                                 .toLongLong());
            }
        }
        expect(unitsView->model()->index(0, 1).data().toString().toLongLong() == maxId,
               QStringLiteral("二次设备总览点表头按单元ID从大到小排（按数，不按字）"));
        unitsView->sortByColumn(-1, Qt::AscendingOrder);
    }

    RecordPage *unitPage =
        qobject_cast<RecordPage *>(window->openPage(QStringLiteral("db.unit:") + unit));
    ParamForm *form = unitPage != nullptr ? unitPage->forms().value(0) : nullptr;
    RecordGrid *analogGrid = unitPage != nullptr ? unitPage->grids().value(0) : nullptr;
    expect(form != nullptr && analogGrid != nullptr, QStringLiteral("打开自检装置的装置页"));
    if (form == nullptr || analogGrid == nullptr) {
        return;
    }
    const auto editable = [form](const char *column) {
        return form->focusColumn(QLatin1String(column)) &&
               (form->view()->currentIndex().flags() & Qt::ItemIsEditable) != 0;
    };
    expect(!editable("SITEID") && !editable("UNITMODELID") && editable("BAYID"),
           QStringLiteral("装置页的厂站、二次设备模板只读，所属间隔可以改"));
    ParamSpec bayChoice;
    bayChoice.column = QStringLiteral("BAYID");
    bayChoice.kind = ParamKind::Choice;
    bayChoice.source = ParamSource::Bay;
    bayChoice.filterColumn = QStringLiteral("SITEID");
    bayChoice.filterValue = site;
    bool onlySite = true;
    bool hasA = false;
    const QVector<ParamChoice> choices = choicesOf(bayChoice, store);
    for (int i = 0; i < choices.size(); ++i) {
        onlySite = onlySite && !sameKey(choices.at(i).value, otherBay);
        hasA = hasA || sameKey(choices.at(i).value, bayA);
    }
    expect(onlySite && hasA, QStringLiteral("所属间隔的选项只列本厂站的间隔"));

    RecordBuffer *unitBuffer = form->buffer();
    const int bayColumn = unitBuffer->definition()->indexOf(QStringLiteral("BAYID"));
    unitPage->undoStack()->push(RecordBuffer::makeSetCell(unitBuffer, 0, bayColumn, bayB));
    expect(sameKey(analogGrid->rowDefaults().value(QStringLiteral("BAYID")), bayB),
           QStringLiteral("改了间隔还没保存时，新加的点已按新间隔带缺省值"));
    QString saveError;
    expect(unitPage->save(&saveError), QStringLiteral("换间隔后保存：") + saveError);
    const int pointRow =
        store->findRow(QStringLiteral("RTANALOG"), QStringLiteral("YCSIGNALID"), point);
    expect(pointRow >= 0 &&
               sameKey(store->cell(QStringLiteral("RTANALOG"), pointRow, QStringLiteral("BAYID")),
                       bayB) &&
               sameKey(store->cell(QStringLiteral("RTUNITINFO"),
                                   store->findRow(QStringLiteral("RTUNITINFO"),
                                                  QStringLiteral("UNITID"), unit),
                                   QStringLiteral("BAYID")),
                       bayB),
           QStringLiteral("换间隔保存后，装置名下的点一起移到新间隔（同一次保存）"));

    unitPage->tabs()->setCurrentWidget(analogGrid);
    window->editAction(EditAction::New)->trigger();
    expect(unitPage->isModified(), QStringLiteral("装置页新加了一个点、还没保存"));
    store->beginBatch();
    for (int r = store->rowCount(QStringLiteral("RTANALOG")) - 1; r >= 0; --r) {
        if (sameKey(store->cell(QStringLiteral("RTANALOG"), r, QStringLiteral("UNITID")), unit)) {
            store->removeRow(QStringLiteral("RTANALOG"), r, &error);
        }
    }
    store->removeRow(QStringLiteral("RTUNITINFO"),
                     store->findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), unit),
                     &error);
    expect(store->endBatch(&error), QStringLiteral("在别处删掉自检装置：") + error);
    settle();
    QString deletedError;
    expect(unitPage->recordDeleted() && !unitPage->isEditable() && !unitPage->isModified() &&
               !unitPage->save(&deletedError) &&
               deletedError.contains(QStringLiteral("已被删除")) &&
               unitPage->pageTitle().contains(QStringLiteral("已删除")),
           QStringLiteral("装置在别处删掉后，打开的装置页标为已删除、不能保存：") + deletedError);
    expect(rowsWhere(store, QStringLiteral("RTANALOG"), QStringLiteral("UNITID"), unit) == 0,
           QStringLiteral("没有写出挂在已删除装置上的点"));

    RecordBuffer orphan(store, QStringLiteral("RTANALOG"), QStringLiteral("UNITID"), unit);
    RecordRow orphanRow = store->row(QStringLiteral("RTANALOG"), analogTemplate);
    const TableDef *analogDef = findTable(QStringLiteral("RTANALOG"));
    orphanRow[analogDef->indexOf(analogDef->primaryKey)] =
        store->suggestId(QStringLiteral("RTANALOG"));
    orphanRow[analogDef->indexOf(QStringLiteral("UNITID"))] = unit;
    orphanRow[analogDef->indexOf(QStringLiteral("YCSIGNALNAME"))] = QStringLiteral("自检孤儿点");
    QUndoStack orphanUndo;
    orphanUndo.push(RecordBuffer::makeInsert(&orphan, 0, orphanRow));
    QString orphanError;
    expect(!orphan.save(&orphanError) && orphanError.contains(QStringLiteral("已被删除")) &&
               rowsWhere(store, QStringLiteral("RTANALOG"), QStringLiteral("UNITID"), unit) == 0,
           QStringLiteral("所属装置已被删除时新加的点不写进库，并说明原因：") + orphanError);

    window->setCloseAnswer(CloseAnswer::Discard);
    window->closePages(
        QStringList() << QStringLiteral("db.unit:") + unit << QStringLiteral("db.units:") + site,
        QString());
    settle();
}

/* 二次设备模板配置：模板列表只列四列；模板页按种类分页签，每页只列这个模板的点。 */
void checkTemplatePages(StudioApp *app, StudioWindow *window) {
    NavigatorTree *nav = window->findChild<NavigatorTree *>(QStringLiteral("nav.database"));
    expect(nav != nullptr && nav->tree()->topLevelItemCount() > 0 &&
               NavigatorTree::pageKeyOf(nav->tree()->topLevelItem(0)) == QLatin1String("db.models"),
           QStringLiteral("「二次设备模板配置」节点打开模板列表"));
    RecordPage *list = qobject_cast<RecordPage *>(window->openPage(QStringLiteral("db.models")));
    expect(list != nullptr && list->grids().size() == 1, QStringLiteral("模板列表页有一张表"));
    if (list == nullptr || list->grids().size() != 1) {
        return;
    }
    RecordGrid *grid = list->grids().first();
    QAbstractItemModel *model = grid->view()->model();
    const QStringList titles = headerNames(model, Qt::DisplayRole);
    expect(grid->buffer()->table() == QLatin1String("CFGUNITMODEL"),
           QStringLiteral("模板列表列的是模板"));
    expect(titles == words("装置型号 装置型号id 单元类型 装置厂家"),
           QStringLiteral("模板列表只有四列：") + titles.join(QLatin1Char(' ')));
    expect(headerNames(model, Qt::ToolTipRole) == modelListColumns() &&
               modelListColumns() == words("UNITMODELNAME UNITMODELID UNITTYPE COMPANYNAME"),
           QStringLiteral("模板列表四列依次是型号名称、型号编号、单元类型、厂家"));
    expect(!grid->view()->horizontalHeader()->stretchLastSection(),
           QStringLiteral("模板列表列宽按内容、右边留空"));
    const int before = model->rowCount();
    const QString second = addSecondModel(app);
    settle();
    expect(model->rowCount() == before + 1 &&
               model->rowCount() == app->store()->rowCount(QStringLiteral("CFGUNITMODEL")),
           QStringLiteral("模板列表随配置库刷新，一个模板一行"));

    QHash<QString, QStringList> first;
    first.insert(QStringLiteral("five"), words("1 2 3 4"));
    checkModelPage(window, QStringLiteral("1"), first);
    QHash<QString, QStringList> other;
    const QStringList singles = words("measure softswitch setting cpu unitinfo");
    for (int i = 0; i < singles.size(); ++i) {
        other.insert(singles.at(i), words("1"));
    }
    other.insert(QStringLiteral("five"), words("1 2 3"));
    other.insert(QStringLiteral("wave"), words("1 2 3"));
    other.insert(QStringLiteral("event"), words("1 2"));
    checkModelPage(window, second, other);
    QTableView *analog = modelPointView(window, second, QStringLiteral("five"));
    expect(columnTexts(analog, QStringLiteral("YCPROPERTYNAME")) == words("Ua Ub Uc"),
           QStringLiteral("第二个模板的遥测是它自己的三个点"));
    expect(columnTexts(analog, QStringLiteral("YCMMSVARNAME61850")).size() == 3,
           QStringLiteral("有内容的 61850 列才列出"));
    QTableView *firstAnalog = modelPointView(window, QStringLiteral("1"), QStringLiteral("five"));
    expect(firstAnalog != nullptr &&
               columnTexts(firstAnalog, QStringLiteral("YCMMSVARNAME61850")).isEmpty(),
           QStringLiteral("没有内容的 61850 列不列"));

    /* 双击列表里不能编辑的格子打开模板页。 */
    window->documentTabs()->setCurrentWidget(list);
    const int idColumn = modelListColumns().indexOf(QStringLiteral("UNITMODELID"));
    QModelIndex target;
    for (int r = 0; r < model->rowCount(); ++r) {
        if (model->index(r, idColumn).data(Qt::EditRole).toString() == second) {
            target = model->index(r, idColumn);
        }
    }
    expect(target.isValid() && !(model->flags(target) & Qt::ItemIsEditable),
           QStringLiteral("列表里模板号不能改"));
    if (target.isValid()) {
        emit grid->view()->doubleClicked(target);
        settle();
        expect(window->currentPage() == window->findPage(QStringLiteral("db.model:") + second),
               QStringLiteral("双击模板列表的一行打开这个模板"));
    }
}

int elementCount(arp::canvas::PicturePage *page) {
    return page->document()->sceneData().elements().size();
}

QString firstOfKind(arp::canvas::PicturePage *page, qint64 graId) {
    const QList<arp::canvas::Element> &elements = page->document()->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements.at(i).graId == graId) {
            return elements.at(i).id;
        }
    }
    return QString();
}

void checkGraphics(StudioApp *app, StudioWindow *window) {
    arp::canvas::PicturePage *page =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    expect(page != nullptr && page->isLoaded(), QStringLiteral("打开合成主接线图"));
    if (page == nullptr) {
        return;
    }
    settle();
    expect(page->isEditable(), QStringLiteral("登录后画面可编辑"));
    expect(window->pageMenuSlot(PageMenu::Insert)->menuAction()->isVisible() &&
               window->pageMenuSlot(PageMenu::Arrange)->menuAction()->isVisible(),
           QStringLiteral("画面页激活时显示「插入」「排列」"));
    expect(window->activePageToolBars().size() == 4 &&
               window->activePageToolBars().value(0)->objectName() == QStringLiteral("toolbar.pictureFormat") &&
               window->activePageToolBars().value(2)->objectName() == QStringLiteral("toolbar.pictureDraw"),
           QStringLiteral("画面页有格式、排列、绘图、视图四条工具条"));
    checkIconBar(window->activePageToolBars().value(1), QStringLiteral("排列工具条"));
    checkIconBar(window->activePageToolBars().value(2), QStringLiteral("绘图工具条"));
    checkIconBar(window->activePageToolBars().value(3), QStringLiteral("画面视图工具条"));

    const int before = elementCount(page);
    const QString rect = page->insertShape(QStringLiteral("rect"), QPointF(100.0, 100.0));
    settle();
    expect(!rect.isEmpty() && elementCount(page) == before + 1 && page->isModified(), QStringLiteral("插入矩形"));
    window->undoAction()->trigger();
    settle();
    expect(elementCount(page) == before && !page->isModified(), QStringLiteral("撤销插入后回到原样"));

    expect(page->dropData(QLatin1String(kSignalMimeType), signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("1")),
                          QPointF(300.0, 300.0), QString()),
           QStringLiteral("遥信拖到空白处生成状态灯并关联"));
    settle();
    const arp::canvas::Element lamp = page->document()->sceneData().elements().last();
    const arp::canvas::PointBinding *binding = page->document()->sceneData().bindingForElement(lamp.id);
    expect(lamp.graId == arp::symbols::SymbolKindSignalLamp && binding != nullptr && binding->signalId == 1 &&
               binding->tableKind == arp::canvas::PointTableKind::RtDigital,
           QStringLiteral("新图元是状态灯，关联到遥信 1"));

    const QString breaker = firstOfKind(page, arp::symbols::SymbolKindBreaker);
    expect(!breaker.isEmpty(), QStringLiteral("样例画面里有断路器"));
    const int messages = app->messages()->rowCount();
    // 遥测拖到断路器上：在落点放一个遥测显示元件叠在设备上，断路器的关联不动（用户 2026-11-25
    // 「图形组态的遥测显示元件可以放置在设备内」）。
    const int elementsBefore = page->document()->sceneData().elements().size();
    const int steps = page->editor()->undoStack()->index();
    const arp::canvas::PointBinding *breakerBinding =
        page->document()->sceneData().bindingForElement(breaker);
    const qint64 breakerSignal = breakerBinding != nullptr ? breakerBinding->signalId : -1;
    expect(page->dropData(QLatin1String(kSignalMimeType),
                          signalMimeData(QStringLiteral("RTANALOG"), QStringLiteral("1")),
                          QPointF(300.0, 300.0), breaker),
           QStringLiteral("遥测拖到断路器上"));
    settle();
    const arp::canvas::Element &shown = page->document()->sceneData().elements().last();
    const arp::canvas::PointBinding *shownBinding =
        page->document()->sceneData().bindingForElement(shown.id);
    breakerBinding = page->document()->sceneData().bindingForElement(breaker);
    expect(page->document()->sceneData().elements().size() == elementsBefore + 1 &&
               shown.graId == arp::symbols::SymbolKindAnalogDisplay && shownBinding != nullptr &&
               shownBinding->tableKind == arp::canvas::PointTableKind::RtAnalog &&
               (breakerBinding != nullptr ? breakerBinding->signalId : -1) == breakerSignal,
           QStringLiteral("遥测拖到断路器上：落点放一个遥测显示元件，断路器的关联不动"));
    while (page->editor()->undoStack()->index() > steps) {
        page->editor()->undoStack()->undo();
    }
    settle();
    expect(app->messages()->rowCount() > messages, QStringLiteral("关联的结果写到信息输出"));
    const QString transformer = firstOfKind(page, arp::symbols::SymbolKindTransformer2);
    if (!transformer.isEmpty()) {
        expect(!page->dropData(QLatin1String(kSignalMimeType),
                               signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("1")),
                               QPointF(), transformer),
               QStringLiteral("遥信拖到变压器（无源一次设备）上被拒绝"));
    }

    page->dropData(QLatin1String(kSignalMimeType), signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("999")),
                   QPointF(400.0, 300.0), QString());
    settle();
    const QString orphan = page->document()->sceneData().elements().last().id;
    expect(page->checkAssociations(false) > 0, QStringLiteral("关联检查发现问题"));
    window->checkCurrent();
    int located = -1;
    for (int r = app->messages()->rowCount() - 1; r >= 0 && located < 0; --r) {
        if (app->messages()->entry(r).objectKey == orphan) {
            located = r;
        }
    }
    expect(located >= 0, QStringLiteral("点不存在的图元写进信息输出"));
    page->selectElements(QStringList());
    expect(located >= 0 && window->activateMessage(located) && page->selectedElements() == QStringList() << orphan,
           QStringLiteral("双击信息输出选中出问题的图元"));

    page->selectElements(QStringList() << lamp.id);
    const int count = elementCount(page);
    window->editAction(EditAction::Copy)->trigger();
    window->editAction(EditAction::Paste)->trigger();
    settle();
    expect(elementCount(page) == count + 1, QStringLiteral("复制粘贴图元"));
    page->selectElements(QStringList() << lamp.id);
    expect(page->editor()->rotate90(page->selectedElements()), QStringLiteral("旋转 90°"));
    settle();

    page->setPreview(true);
    expect(page->isPreviewing() && !page->supportsEdit(EditAction::Delete), QStringLiteral("运行预览时不能编辑"));
    page->setPreviewValue(true, 1, 1.0);
    page->setPreview(false);
    expect(!page->isPreviewing(), QStringLiteral("关掉运行预览"));

    const QByteArray content = page->document()->sceneData().toQtContent();
    arp::canvas::SceneData reread;
    QString error;
    expect(reread.loadFromQtContent(content, &error) && reread.elements().size() == elementCount(page),
           QStringLiteral("画面内容（格式 10）读回：") + error);
    expect(window->saveCurrent() && !page->isModified(), QStringLiteral("保存画面"));
    const int saved = elementCount(page);
    window->closePage(page);
    settle();
    arp::canvas::PicturePage *again =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    expect(again != nullptr && elementCount(again) == saved, QStringLiteral("关掉再打开，保存的图元都在"));
}

/* 外框右边没有属性停靠窗（用户 2026-11-30「组态内的属性窗口貌似冗余无必要」）：停靠窗只有配置导航
 * 和信息输出，都不在右边。 */
bool noRightDock(StudioWindow *window) {
    const QList<QDockWidget *> docks = window->findChildren<QDockWidget *>();
    bool ok = window->findChild<QDockWidget *>(QStringLiteral("dock.properties")) == nullptr;
    for (int i = 0; i < docks.size(); ++i) {
        ok = ok && window->dockWidgetArea(docks.at(i)) != Qt::RightDockWidgetArea;
    }
    return ok;
}

/* 画面页不占右侧属性栏，属性都在弹出窗里：双击空白处是画面属性，「图层…」是图层，
 * 运行预览打开时弹出预览点表，关掉它就退出预览。 */
void checkPicturePopups(StudioWindow *window) {
    arp::canvas::PicturePage *page =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    expect(page != nullptr, QStringLiteral("打开画面检查弹出窗"));
    if (page == nullptr) {
        return;
    }
    settle();
    expect(noRightDock(window), QStringLiteral("画面页不显示右侧属性栏"));
    QDialog *props = page->findChild<QDialog *>(QStringLiteral("picture.propsDialog"));
    QDialog *layers = page->findChild<QDialog *>(QStringLiteral("picture.layerDialog"));
    QDialog *preview = page->findChild<QDialog *>(QStringLiteral("picture.previewDialog"));
    expect(props != nullptr && layers != nullptr && preview != nullptr && !props->isVisible() &&
               !layers->isVisible() && !preview->isVisible(),
           QStringLiteral("画面属性、图层、预览窗平时不显示"));
    if (props == nullptr || layers == nullptr || preview == nullptr) {
        return;
    }
    layers->setAttribute(Qt::WA_DontShowOnScreen, true);
    preview->setAttribute(Qt::WA_DontShowOnScreen, true);
    QGraphicsView *view = page->findChild<QGraphicsView *>();
    QGraphicsSceneMouseEvent click(QEvent::GraphicsSceneMouseDoubleClick);
    click.setScenePos(view->sceneRect().topLeft() + QPointF(5.0, 5.0));
    click.setButton(Qt::LeftButton);
    click.setButtons(Qt::LeftButton);
    QApplication::sendEvent(view->scene(), &click);
    settle();
    expect(props->isVisible() && props->windowModality() != Qt::NonModal &&
               props->parentWidget()->window() == window,
           QStringLiteral("双击画面空白处弹出画面属性窗（模态）"));
    QDoubleSpinBox *grid = props->findChild<QDoubleSpinBox *>(QStringLiteral("picture.grid"));
    QPushButton *apply = props->findChild<QPushButton *>(QStringLiteral("picture.propsApply"));
    const qreal step = page->document()->sceneData().props().gridStep;
    if (grid != nullptr && apply != nullptr) {
        grid->setValue(step + 5.0);
        expect(page->document()->sceneData().props().gridStep == step,
               QStringLiteral("画面属性改了不点应用不生效"));
        apply->click();
        settle();
        expect(props->isVisible() && page->document()->sceneData().props().gridStep == step + 5.0,
               QStringLiteral("画面属性「应用」写进画面，窗不关"));
        window->undoAction()->trigger();
        settle();
        expect(page->document()->sceneData().props().gridStep == step,
               QStringLiteral("撤销画面属性"));
    }
    expect(grid != nullptr && apply != nullptr, QStringLiteral("画面属性窗有网格间距和「应用」"));
    // 画面属性（用户 2026-11-17 的 NS3000 截图）：背景图片导入、刷新间隔、遥控允许、图层的监控和五防。
    QSpinBox *refresh = props->findChild<QSpinBox *>(QStringLiteral("picture.refresh"));
    QCheckBox *allowControl = props->findChild<QCheckBox *>(QStringLiteral("picture.allowControl"));
    QTableWidget *layerTable = props->findChild<QTableWidget *>(QStringLiteral("picture.layerTable"));
    QTemporaryDir imageDir;
    const QString imagePath = imageDir.filePath(QStringLiteral("bg.png"));
    QImage image(8, 6, QImage::Format_RGB32);
    image.fill(QColor(30, 60, 90));
    image.save(imagePath, "PNG");
    expect(refresh != nullptr && allowControl != nullptr && layerTable != nullptr &&
               layerTable->columnCount() == 3 && layerTable->rowCount() == page->document()->sceneData().layers().size(),
           QStringLiteral("画面属性窗有背景图片、刷新间隔、选项和图层表"));
    if (refresh != nullptr && allowControl != nullptr && layerTable != nullptr && apply != nullptr &&
        layerTable->rowCount() > 0) {
        expect(page->importPictureBackground(imagePath), QStringLiteral("导入背景图片"));
        refresh->setValue(1500);
        allowControl->setChecked(false);
        layerTable->item(0, 2)->setCheckState(Qt::Checked);
        apply->click();
        settle();
        const arp::canvas::SceneData &d = page->document()->sceneData();
        expect(!d.props().backgroundImage.isEmpty() && d.props().backgroundImageName == QStringLiteral("bg.png") &&
                   d.props().refreshMs == 1500 && !d.props().allowControl && d.layers().first().interlock,
               QStringLiteral("画面属性的背景图片、刷新间隔、遥控允许、五防图层写进画面"));
        // 背景图片真的画在画面底下（用户 2026-11-25「无法将图片作为界面背景」）。
        arp::canvas::WiringScene *canvas = page->findChild<arp::canvas::WiringScene *>();
        QImage shot(4, 4, QImage::Format_RGB32);
        shot.fill(Qt::white);
        if (canvas != nullptr) {
            QPainter painter(&shot);
            canvas->render(&painter, QRectF(0, 0, 4, 4), QRectF(1, 1, 2, 2));
        }
        expect(canvas != nullptr && shot.pixelColor(1, 1) == QColor(30, 60, 90),
               QStringLiteral("背景图片画在画面底下：") + shot.pixelColor(1, 1).name());
        window->undoAction()->trigger();
        settle();
        expect(page->document()->sceneData().props().backgroundImage.isEmpty() &&
                   page->document()->sceneData().props().allowControl,
               QStringLiteral("撤销画面属性"));
    }
    props->reject();
    settle();
    // 图片元件把本机的图片原样存进画面（用户 2026-11-25「图片现有为虚假元件并非从本机导入图片到界面」）。
    const QString picture = page->insertImage(imagePath, QPointF(520.0, 520.0));
    const arp::canvas::Element *inserted =
        page->document()->sceneData().findElement(picture);
    arp::canvas::SceneData reloaded;
    QString loadError;
    const bool roundTrip =
        reloaded.loadFromQtContent(page->document()->sceneData().toQtContent(), &loadError);
    const arp::canvas::Element *kept = reloaded.findElement(picture);
    expect(inserted != nullptr && !inserted->style.imageData.isEmpty() &&
               inserted->style.imagePath == QStringLiteral("bg.png") && inserted->width == 8.0 &&
               inserted->height == 6.0 && roundTrip && kept != nullptr &&
               kept->style.imageData == inserted->style.imageData,
           QStringLiteral("插入图片：图片存进画面、按原大放，存盘读回还在：") + loadError);
    window->undoAction()->trigger();
    settle();
    QAction *layerAction = page->findChild<QAction *>(QStringLiteral("picture.layers"));
    if (layerAction != nullptr) {
        layerAction->trigger();
    }
    settle();
    expect(layers->isVisible(), QStringLiteral("「图层…」弹出图层窗"));
    layers->hide();
    page->setPreview(true);
    settle();
    expect(preview->isVisible(), QStringLiteral("打开运行预览时弹出预览点表"));
    // 预览点表写图元名称和点的完整描述（厂站 / 间隔 / 装置 / 信号名），不写图元号和点号。
    QTableWidget *points = preview->findChild<QTableWidget *>();
    QString badRow;
    bool described = points != nullptr && points->columnCount() == 4 && points->rowCount() > 0;
    for (int r = 0; described && r < points->rowCount(); ++r) {
        // 点表里没有的点（示例里故意绑了个不存在的 999）写「遥信 999」。
        const QString signal = points->item(r, 2)->text();
        described = (signal.contains(QStringLiteral(" / ")) ||
                     QRegularExpression(QStringLiteral("^\\S+ \\d+$")).match(signal).hasMatch()) &&
                    !points->item(r, 0)->text().startsWith(QStringLiteral("el-"));
        if (!described) {
            badRow = points->item(r, 0)->text() + QStringLiteral(" | ") + points->item(r, 2)->text();
        }
    }
    expect(described, QStringLiteral("预览点表写图元名称和点的完整描述：") + badRow);
    expect(!(preview->windowFlags() & Qt::WindowContextHelpButtonHint),
           QStringLiteral("预览窗标题栏没有「?」"));
    preview->reject();
    settle();
    expect(!page->isPreviewing() && !preview->isVisible(), QStringLiteral("关掉预览点表窗退出运行预览"));

    const QList<QToolBar *> bars = window->activePageToolBars();
    // 逐条接在后面，一行放不下的那条另起一行。
    bool placed = !bars.isEmpty();
    int used = window->commonToolBar()->sizeHint().width();
    for (int i = 0; i < bars.size(); ++i) {
        const int need = bars.at(i)->sizeHint().width();
        const bool wrap = used > 0 && used + need > window->width();
        placed = placed && window->toolBarBreak(bars.at(i)) == wrap;
        used = wrap ? need : used + need;
    }
    expect(placed, QStringLiteral("页工具条放得下时接在常用工具条后面，放不下的那条另起一行"));

    window->openPage(QStringLiteral("db.unit:1"));
    settle();
    expect(noRightDock(window) &&
               window->findChild<QTableWidget *>(QStringLiteral("inspector.db.unit:1")) == nullptr,
           QStringLiteral("装置页不再有右侧字段详情栏，字段就在表格里看、改"));
    window->openPage(QStringLiteral("picture:1"));
    settle();
    expect(noRightDock(window), QStringLiteral("切回画面页，右边也没有停靠窗"));
}

QDialog *openElementDialog(arp::canvas::PicturePage *page, const QString &id) {
    page->showElementProperties(id);
    settle();
    QDialog *dialog = page->findChild<QDialog *>(QStringLiteral("element.dialog"));
    return dialog != nullptr && dialog->isVisible() ? dialog : nullptr;
}

void closeDialog(QDialog *dialog) {
    if (dialog != nullptr) {
        dialog->reject();
        settle();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
}

QStringList tabTitles(QDialog *dialog) {
    QStringList titles;
    QTabWidget *tabs = dialog == nullptr
                           ? nullptr
                           : dialog->findChild<QTabWidget *>(QStringLiteral("element.tabs"));
    for (int i = 0; tabs != nullptr && i < tabs->count(); ++i) {
        titles << tabs->tabText(i);
    }
    return titles;
}

QString groupTitle(QDialog *dialog, const char *name) {
    QGroupBox *group = dialog->findChild<QGroupBox *>(QLatin1String(name));
    return group == nullptr ? QString() : group->title();
}

QString pathOf(QDialog *dialog, const char *name) {
    QPlainTextEdit *edit = dialog->findChild<QPlainTextEdit *>(QLatin1String(name));
    return edit == nullptr ? QString() : edit->toPlainText();
}

void click(QDialog *dialog, const char *name) {
    QAbstractButton *button = dialog->findChild<QAbstractButton *>(QLatin1String(name));
    expect(button != nullptr && button->isEnabled(),
           QStringLiteral("属性窗里有可按的「%1」").arg(QLatin1String(name)));
    if (button != nullptr) {
        button->click();
        settle();
    }
}

/* 「数据库链接」：选点窗是模态的，在里面按 厂站 → 间隔 → 装置 → 遥信/遥测 → 点 选中点号
 * signalId，按确定。 */
bool pickInDialog(QDialog *dialog, const char *connectButton, const QString &kindTitle,
                  qint64 signalId) {
    click(dialog, connectButton);
    QDialog *picker = dialog->findChild<QDialog *>(QStringLiteral("signalPicker"));
    expect(picker != nullptr && picker->isVisible() && picker->windowModality() != Qt::NonModal,
           QStringLiteral("「数据库链接」弹出模态的选点窗"));
    if (picker == nullptr) {
        return false;
    }
    QTreeWidget *tree = picker->findChild<QTreeWidget *>(QStringLiteral("signalPicker.tree"));
    bool chosen = false;
    for (QTreeWidgetItemIterator it(tree); *it != nullptr && !chosen; ++it) {
        QTreeWidgetItem *item = *it;
        if (item->parent() != nullptr && item->parent()->text(0) == kindTitle &&
            item->childCount() == 0 &&
            item->text(0).startsWith(QString::number(signalId) + QStringLiteral("  "))) {
            tree->setCurrentItem(item);
            chosen = true;
        }
    }
    expect(chosen, QStringLiteral("选点窗里有%1 %2").arg(kindTitle).arg(signalId));
    picker->accept();
    settle();
    return chosen;
}

/* NS3000 的关联路径：表.厂站.间隔.信号.字段（设备），表.厂站.装置.间隔.信号.字段（数值量）。 */
QString expectedPath(StudioApp *app, const QString &table, const char *key, const char *name,
                     qint64 id, bool unit, const QString &tag) {
    StudioStore *store = app->store();
    const int row = store->findRow(table, QLatin1String(key), QString::number(id));
    const QString site =
        store->cell(QStringLiteral("CFGSITE"),
                    store->findRow(QStringLiteral("CFGSITE"), QStringLiteral("SITEID"),
                                   store->cell(table, row, QStringLiteral("SITEID"))),
                    QStringLiteral("SITENAME"));
    const QString bay =
        store->cell(QStringLiteral("CFGBAY"),
                    store->findRow(QStringLiteral("CFGBAY"), QStringLiteral("BAYID"),
                                   store->cell(table, row, QStringLiteral("BAYID"))),
                    QStringLiteral("BAYNAME"));
    const QString unitName =
        store->cell(QStringLiteral("RTUNITINFO"),
                    store->findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"),
                                   store->cell(table, row, QStringLiteral("UNITID"))),
                    QStringLiteral("UNITNAME"));
    QStringList parts;
    parts << tag << site;
    if (unit) {
        parts << unitName;
    }
    parts << bay << store->cell(table, row, QLatin1String(name)) << QStringLiteral("实测值");
    return parts.join(QLatin1Char('.'));
}

/* 把图元单独画一张图，数色调与 color 相近的像素（细线抗锯齿后很少有像素正好等于电压色，按色调比）。
 */
int pixelsOfHue(QGraphicsItem *item, const QColor &color) {
    const QRectF bounds = item->boundingRect();
    QImage image(bounds.size().toSize() * 2 + QSize(4, 4), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::black);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.scale(2.0, 2.0);
    painter.translate(-bounds.topLeft());
    QStyleOptionGraphicsItem option;
    option.exposedRect = bounds;
    item->paint(&painter, &option, nullptr);
    painter.end();
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = QColor::fromRgb(image.pixel(x, y));
            if (c.saturation() > 120 && c.value() > 120 && qAbs(c.hue() - color.hue()) <= 12) {
                ++count;
            }
        }
    }
    return count;
}

/* 「设备」属性窗（一次设备，照 NS3000
 * 原界面）：单击只选中不弹窗，双击弹出模态窗；四个页签、四个分组； 数据库链接写出 NS3000
 * 的关联路径；应用是一条可撤销的命令；取消链接；电压等级改了图元跟着变色。 */
void checkDeviceDialog(StudioApp *app, StudioWindow *window, arp::canvas::PicturePage *page) {
    const QString breaker = firstOfKind(page, arp::symbols::SymbolKindBreaker);
    QGraphicsView *view = page->findChild<QGraphicsView *>();
    const QPointF center = page->elementRect(breaker).center();
    QGraphicsSceneMouseEvent press(QEvent::GraphicsSceneMousePress);
    press.setScenePos(center);
    press.setButton(Qt::LeftButton);
    press.setButtons(Qt::LeftButton);
    QApplication::sendEvent(view->scene(), &press);
    QGraphicsSceneMouseEvent release(QEvent::GraphicsSceneMouseRelease);
    release.setScenePos(center);
    release.setButton(Qt::LeftButton);
    QApplication::sendEvent(view->scene(), &release);
    settle();
    QDialog *open = page->findChild<QDialog *>(QStringLiteral("element.dialog"));
    expect((open == nullptr || !open->isVisible()) && page->selectedElements() == QStringList()
                                                                                      << breaker,
           QStringLiteral("单击图元只选中，不弹属性窗"));

    QGraphicsSceneMouseEvent twice(QEvent::GraphicsSceneMouseDoubleClick);
    twice.setScenePos(center);
    twice.setButton(Qt::LeftButton);
    twice.setButtons(Qt::LeftButton);
    QApplication::sendEvent(view->scene(), &twice);
    settle();
    QDialog *dialog = page->findChild<QDialog *>(QStringLiteral("element.dialog"));
    expect(dialog != nullptr && dialog->isVisible(), QStringLiteral("双击断路器弹出属性窗"));
    if (dialog == nullptr) {
        return;
    }
    expect(dialog->windowTitle() == QStringLiteral("设备"),
           QStringLiteral("一次设备的属性窗标题是「设备」：") + dialog->windowTitle());
    expect(dialog->windowModality() != Qt::NonModal && dialog->parentWidget() != nullptr &&
               dialog->parentWidget()->window() == window,
           QStringLiteral("属性窗是组态工具主窗口上的模态窗"));
    expect(tabTitles(dialog) == QStringList()
                                    << QStringLiteral("基本属性") << QStringLiteral("图符决策")
                                    << QStringLiteral("颜色决策") << QStringLiteral("背景决策"),
           QStringLiteral("「设备」四个页签：") + tabTitles(dialog).join(QLatin1Char(' ')));
    expect(groupTitle(dialog, "group.device") == QStringLiteral("设备") &&
               groupTitle(dialog, "group.graphic") == QStringLiteral("图形") &&
               groupTitle(dialog, "group.link") == QStringLiteral("设备关联") &&
               groupTitle(dialog, "group.hide") == QStringLiteral("隐藏关联"),
           QStringLiteral("基本属性页四组：设备、图形、设备关联、隐藏关联"));
    QDoubleSpinBox *x = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("graphic.x"));
    QSpinBox *opacity = dialog->findChild<QSpinBox *>(QStringLiteral("graphic.opacity"));
    expect(x != nullptr && x->decimals() == 2 && opacity != nullptr && opacity->maximum() == 100,
           QStringLiteral("图形组：坐标两位小数，透明度 0～100"));
    QComboBox *voltage = dialog->findChild<QComboBox *>(QStringLiteral("device.voltage"));
    expect(voltage != nullptr && voltage->findText(QStringLiteral("35kV")) > 1 &&
               voltage->findText(QStringLiteral("110kV")) > 1 &&
               voltage->itemText(0).startsWith(QStringLiteral("自动（按接线）")) &&
               voltage->itemText(1) == QStringLiteral("不着色"),
           QStringLiteral("电压等级下拉框：自动（按接线）、不着色，再按配色表列出"));

    const arp::canvas::PointBinding *found =
        page->document()->sceneData().bindingForElement(breaker);
    const qint64 before = found == nullptr ? 0 : found->signalId;
    const qint64 target = before == 2 ? 3 : 2;
    pickInDialog(dialog, "link.connect", QStringLiteral("遥信"), target);
    const QString path = pathOf(dialog, "link.path");
    const QString wanted = expectedPath(app, QStringLiteral("RTDIGITAL"), "YXSIGNALID",
                                        "YXSIGNALNAME", target, false, QStringLiteral("RTDigital"));
    expect(path == wanted && path.split(QLatin1Char('.')).size() == 5,
           QStringLiteral("设备关联路径是「表.厂站.间隔.信号.实测值」：") + path +
               QStringLiteral(" / ") + wanted);
    QLineEdit *site = dialog->findChild<QLineEdit *>(QStringLiteral("device.site"));
    expect(site != nullptr && site->isReadOnly() && !site->text().isEmpty() &&
               path.section(QLatin1Char('.'), 1, 1) == site->text(),
           QStringLiteral("厂站按关联点从库里取，只读"));
    click(dialog, "element.apply");
    found = page->document()->sceneData().bindingForElement(breaker);
    expect(dialog->isVisible() && found != nullptr && found->signalId == target,
           QStringLiteral("「应用」写进画面，窗不关"));
    window->undoAction()->trigger();
    settle();
    found = page->document()->sceneData().bindingForElement(breaker);
    expect((found == nullptr ? 0 : found->signalId) == before,
           QStringLiteral("撤销「应用」回到原来的关联"));
    window->redoAction()->trigger();
    settle();
    click(dialog, "link.disconnect");
    expect(pathOf(dialog, "link.path").isEmpty(), QStringLiteral("「取消链接」清掉关联路径"));
    click(dialog, "element.apply");
    expect(page->document()->sceneData().bindingForElement(breaker) == nullptr,
           QStringLiteral("取消链接应用后没有关联"));
    window->undoAction()->trigger();
    settle();
    found = page->document()->sceneData().bindingForElement(breaker);
    expect(found != nullptr && found->signalId == target, QStringLiteral("撤销取消链接，关联回来"));

    // 电压等级换一档（原来是 110kV 就换成 35kV，否则换成 110kV）：图元按新电压的颜色画
    // （编辑画布是黑底，一次设备取电压色）。
    arp::canvas::NodeGraphicsItem *node = nullptr;
    const QList<QGraphicsItem *> items = view->scene()->items();
    for (int i = 0; i < items.size(); ++i) {
        arp::canvas::NodeGraphicsItem *candidate =
            dynamic_cast<arp::canvas::NodeGraphicsItem *>(items.at(i));
        if (candidate != nullptr && candidate->elementId() == breaker) {
            node = candidate;
        }
    }
    const double oldKv = node == nullptr ? 0.0 : node->look().voltageKv;
    const double newKv = qAbs(oldKv - 110.0) < 0.1 ? 35.0 : 110.0;
    const QColor color = arp::ui::SymbolColors::voltage(newKv);
    const int beforeHue = node == nullptr ? -1 : pixelsOfHue(node, color);
    if (voltage != nullptr) {
        voltage->setCurrentIndex(voltage->findText(arp::ui::SymbolColors::voltageName(newKv)));
    }
    click(dialog, "element.ok");
    expect(!dialog->isVisible(), QStringLiteral("「确定」应用后关窗"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    node = nullptr;
    const QList<QGraphicsItem *> rebuilt = view->scene()->items();
    for (int i = 0; i < rebuilt.size(); ++i) {
        arp::canvas::NodeGraphicsItem *candidate =
            dynamic_cast<arp::canvas::NodeGraphicsItem *>(rebuilt.at(i));
        if (candidate != nullptr && candidate->elementId() == breaker) {
            node = candidate;
        }
    }
    const int afterHue = node == nullptr ? 0 : pixelsOfHue(node, color);
    expect(
        node != nullptr && qAbs(node->look().voltageKv - newKv) < 0.1 && afterHue > 20 &&
            beforeHue == 0,
        QStringLiteral("电压等级从 %1kV 改成 %2kV 后断路器按新电压的颜色画（同色调像素 %3 → %4）")
            .arg(oldKv)
            .arg(newKv)
            .arg(beforeHue)
            .arg(afterHue));
    window->undoAction()->trigger();
    settle();

    // 背景决策：合位闪烁，应用后策略写进画面（第 2 版编码），撤销后去掉。
    dialog = openElementDialog(page, breaker);
    QTabWidget *tabs = dialog == nullptr
                           ? nullptr
                           : dialog->findChild<QTabWidget *>(QStringLiteral("element.tabs"));
    QTableWidget *background =
        dialog == nullptr
            ? nullptr
            : dialog->findChild<QTableWidget *>(QStringLiteral("decision.background"));
    expect(tabs != nullptr && background != nullptr && background->rowCount() == 4,
           QStringLiteral("背景决策页按四个状态列出底色和闪烁"));
    if (tabs != nullptr && background != nullptr) {
        tabs->setCurrentIndex(3);
        QWidget *cell = background->cellWidget(1, 1);
        QCheckBox *blink = cell == nullptr ? nullptr : cell->findChild<QCheckBox *>();
        if (blink != nullptr) {
            blink->setChecked(!blink->isChecked());
        }
        click(dialog, "element.apply");
        const arp::canvas::Element *element = nullptr;
        for (int i = 0; i < page->document()->sceneData().elements().size(); ++i) {
            if (page->document()->sceneData().elements().at(i).id == breaker) {
                element = &page->document()->sceneData().elements().at(i);
            }
        }
        expect(element != nullptr && element->decision.remark.startsWith(QStringLiteral("v2;")) &&
                   element->decision.policyRowId > 0,
               QStringLiteral("背景决策应用后策略写进画面（第 2 版编码）"));
        window->undoAction()->trigger();
        settle();
        for (int i = 0; i < page->document()->sceneData().elements().size(); ++i) {
            if (page->document()->sceneData().elements().at(i).id == breaker) {
                element = &page->document()->sceneData().elements().at(i);
            }
        }
        expect(element != nullptr && element->decision.remark.isEmpty(),
               QStringLiteral("撤销后策略回到原样"));
    }
    closeDialog(dialog);
}

/* 「数值量」属性窗（遥测显示，照 NS3000 原界面）：三个页签、四组；显示格式
 * d+.dd；勾掉显示数值不显示值； 数据关联路径是「表.厂站.装置.间隔.信号.实测值」。 */
void checkAnalogDialog(StudioApp *app, StudioWindow *window, arp::canvas::PicturePage *page) {
    const QString id = page->insertShape(QStringLiteral("analog"), QPointF(260.0, 120.0));
    settle();
    QDialog *dialog = openElementDialog(page, id);
    expect(dialog != nullptr && dialog->windowTitle() == QStringLiteral("数值量"),
           QStringLiteral("遥测文本框的属性窗标题是「数值量」"));
    if (dialog == nullptr) {
        return;
    }
    expect(tabTitles(dialog) == QStringList()
                                    << QStringLiteral("基本属性") << QStringLiteral("显示决策")
                                    << QStringLiteral("背景决策"),
           QStringLiteral("「数值量」三个页签：") + tabTitles(dialog).join(QLatin1Char(' ')));
    expect(
        groupTitle(dialog, "group.value") == QStringLiteral("属性") &&
            groupTitle(dialog, "group.graphic") == QStringLiteral("图形") &&
            groupTitle(dialog, "group.link") == QStringLiteral("数据关联") &&
            groupTitle(dialog, "group.hide") == QStringLiteral("隐藏关联") &&
            dialog->findChild<QPushButton *>(QStringLiteral("graphic.stroke")) != nullptr &&
            dialog->findChild<QPushButton *>(QStringLiteral("graphic.text")) != nullptr,
        QStringLiteral("基本属性页四组：属性、图形（带设置图形、设置文字）、数据关联、隐藏关联"));
    QLineEdit *format = dialog->findChild<QLineEdit *>(QStringLiteral("value.format"));
    QCheckBox *showValue = dialog->findChild<QCheckBox *>(QStringLiteral("value.showValue"));
    QLabel *sample = dialog->findChild<QLabel *>(QStringLiteral("value.sample"));
    expect(format != nullptr && showValue != nullptr && sample != nullptr && showValue->isChecked(),
           QStringLiteral("属性组有显示格式、显示数值（缺省勾选）和示例"));
    if (format == nullptr || showValue == nullptr || sample == nullptr) {
        closeDialog(dialog);
        return;
    }
    format->setText(QStringLiteral("d+.dd"));
    expect(sample->text().contains(QStringLiteral("「12.35」")),
           QStringLiteral("d+.dd 把 12.345 显示成 12.35：") + sample->text());
    showValue->setChecked(false);
    expect(sample->text().contains(QStringLiteral("12.345 显示为「」")),
           QStringLiteral("勾掉显示数值后不显示值：") + sample->text());
    arp::canvas::AnalogTextFormat text;
    text.format = QStringLiteral("d+.dd");
    expect(arp::canvas::formatAnalogText(12.345, text) == QStringLiteral("12.35"),
           QStringLiteral("运行时按 d+.dd 显示 12.35"));
    text.showValue = false;
    expect(arp::canvas::formatAnalogText(12.345, text).isEmpty(),
           QStringLiteral("运行时不显示数值"));

    pickInDialog(dialog, "link.connect", QStringLiteral("遥测"), 1);
    const QString path = pathOf(dialog, "link.path");
    const QString wanted = expectedPath(app, QStringLiteral("RTANALOG"), "YCSIGNALID",
                                        "YCSIGNALNAME", 1, true, QStringLiteral("RTAnalog"));
    expect(path == wanted && path.split(QLatin1Char('.')).size() == 6,
           QStringLiteral("数据关联路径是「表.厂站.装置.间隔.信号.实测值」：") + path +
               QStringLiteral(" / ") + wanted);
    click(dialog, "element.ok");
    const arp::canvas::PointBinding *binding = page->document()->sceneData().bindingForElement(id);
    const arp::canvas::Element *element = nullptr;
    for (int i = 0; i < page->document()->sceneData().elements().size(); ++i) {
        if (page->document()->sceneData().elements().at(i).id == id) {
            element = &page->document()->sceneData().elements().at(i);
        }
    }
    expect(binding != nullptr && binding->signalId == 1 && element != nullptr &&
               !element->style.showValue && element->style.valueFormat == QStringLiteral("d+.dd"),
           QStringLiteral("数值量的格式、显示数值和关联写进画面"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    window->undoAction()->trigger();
    window->undoAction()->trigger();
    settle();
}

/* 每种图元双击打开自己的属性窗：标题、页签按种类。 */
/* 编辑画布的右键菜单（用户 2026-11-17「右键批量修改文字式样与决策式样及间隔关联」）：点在图元上
 * 有属性、文字样式、复制 / 粘贴决策样式、替换装置关联、按间隔复制；右键点在端子上是连线，不弹菜单。 */
void checkCanvasMenu(arp::canvas::PicturePage *page) {
    QGraphicsView *view = page->findChild<QGraphicsView *>();
    const arp::canvas::SceneData &data = page->document()->sceneData();
    QString device;
    for (int i = 0; i < data.elements().size() && device.isEmpty(); ++i) {
        if (arp::canvas::shapeKindOf(data.elements().at(i)).isEmpty()) {
            device = data.elements().at(i).id;
        }
    }
    const QRectF rect = page->elementRect(device);
    QStringList shown;
    QTimer::singleShot(0, [&shown]() {
        QMenu *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (menu != nullptr) {
            const QList<QAction *> actions = menu->actions();
            for (int i = 0; i < actions.size(); ++i) {
                shown << actions.at(i)->objectName();
            }
            menu->close();
        }
    });
    // 点在图元正中（不在端子上）。
    QGraphicsSceneContextMenuEvent event(QEvent::GraphicsSceneContextMenu);
    event.setScenePos(rect.center());
    event.setScreenPos(view->mapToGlobal(view->mapFromScene(rect.center())));
    QApplication::sendEvent(view->scene(), &event);
    settle();
    const char *wanted[] = {"context.properties", "context.textStyle", "context.copyDecision",
                            "context.pasteDecision", "context.rebind", "context.sameModelCopy"};
    bool all = !shown.isEmpty();
    for (size_t i = 0; i < sizeof(wanted) / sizeof(wanted[0]); ++i) {
        all = all && shown.contains(QLatin1String(wanted[i]));
    }
    expect(all, QStringLiteral("右键图元弹出菜单：属性、文字样式、决策样式、替换装置关联、按间隔复制"));
    expect(page->selectedElements() == QStringList() << device, QStringLiteral("右键没选中的图元时先选中它"));
}

/* 批量删除（用户 2026-11-19「图形组态批量删除卡顿」）：12000 个图元的画面（一半是文字、数值框
 * 这类基本图形，前后连线、各带一个绑点），选中一半删掉，删除连同重建剩下的图元要在 1 秒内。
 * 原先重建时基本图形一拿一放地换进场景，耗时随图元数平方增长，这个画面要好几秒。 */
// 批量删除自检的画面图元数（放在文件一级：MSVC 不让 lambda 不捕获就用局部常量）。
const int kBulkElements = 12000;

void checkBulkDelete(arp::canvas::PicturePage *page) {
    const int count = kBulkElements;
    QStringList ids;
    page->editor()->edit(QStringLiteral("批量图元"), [&ids](arp::canvas::SceneData &d) -> int {
        const QString layer = d.layers().first().id;
        for (int i = 0; i < kBulkElements; ++i) {
            arp::canvas::Element e;
            e.id = QStringLiteral("bulk-%1").arg(i);
            e.layerId = layer;
            e.x = 3000.0 + (i % 120) * 60.0;
            e.y = 3000.0 + (i / 120) * 80.0;
            if (i % 2 == 0) {
                e.graId = arp::symbols::SymbolKindBreaker;
                e.width = 20.0;
                e.height = 40.0;
            } else {
                e.kind = QString::fromLatin1(arp::canvas::kShapeKindPrefix) +
                         (i % 4 == 1 ? QStringLiteral("analog") : QStringLiteral("text"));
                e.width = 50.0;
                e.height = 20.0;
            }
            d.elements().append(e);
            ids << e.id;
            arp::canvas::PointBinding binding;
            binding.elementId = e.id;
            binding.signalId = i + 1;
            d.bindings().append(binding);
            if (i % 2 == 1) {
                arp::canvas::Wire wire;
                wire.id = QStringLiteral("bulk-wire-%1").arg(i);
                wire.layerId = layer;
                wire.fromElementId = ids.at(i - 1);
                wire.toElementId = e.id;
                d.wires().append(wire);
            }
        }
        return kBulkElements;
    });
    settle();
    QStringList half;
    for (int i = 0; i < ids.size(); i += 2) {
        half << ids.at(i);
    }
    page->selectElements(half);
    settle();
    const int before = page->document()->sceneData().elements().size();
    QElapsedTimer timer;
    timer.start();
    page->triggerEdit(arp::studio::EditAction::Delete);
    settle();
    const qint64 elapsed = timer.elapsed();
    const arp::canvas::SceneData &data = page->document()->sceneData();
    int bulkWires = 0;
    for (int i = 0; i < data.wires().size(); ++i) {
        bulkWires += data.wires().at(i).id.startsWith(QLatin1String("bulk-wire-")) ? 1 : 0;
    }
    int bulkBindings = 0;
    for (int i = 0; i < data.bindings().size(); ++i) {
        bulkBindings += data.bindings().at(i).elementId.startsWith(QLatin1String("bulk-")) ? 1 : 0;
    }
    expect(data.elements().size() == before - half.size() && bulkWires == 0 &&
               bulkBindings == count - half.size() && elapsed < 1000,
           QStringLiteral("12000 个图元的画面删掉一半（连同连线、绑点）并重建：%1 ms").arg(elapsed));
    page->undoStack()->undo();
    page->undoStack()->undo();
    settle();
}

/* 格式工具栏（用户 2026-11-17 的 NS3000 工具栏截图、「线宽线形需要能够配置」）：选中设备图元和连线
 * 一起改线宽、线型，一条撤销记录；文字改粗体和字号；字体、颜色、图层这几项都在。 */
void checkFormatBar(StudioWindow *window, arp::canvas::PicturePage *page) {
    QToolBar *bar = window->findChild<QToolBar *>(QStringLiteral("toolbar.pictureFormat"));
    expect(bar != nullptr, QStringLiteral("画面页有格式工具栏"));
    if (bar == nullptr) {
        return;
    }
    const char *names[] = {"format.layer", "format.font", "format.size", "format.textColor",
                           "format.lineColor", "format.fillColor", "format.lineStyle", "format.lineWidth"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        expect(bar->findChild<QWidget *>(QLatin1String(names[i])) != nullptr,
               QStringLiteral("格式工具栏有 ") + QLatin1String(names[i]));
    }
    const arp::canvas::SceneData &data = page->document()->sceneData();
    QString device;
    for (int i = 0; i < data.elements().size() && device.isEmpty(); ++i) {
        if (arp::canvas::shapeKindOf(data.elements().at(i)).isEmpty() && !data.elements().at(i).locked) {
            device = data.elements().at(i).id;
        }
    }
    expect(!device.isEmpty() && !data.wires().isEmpty(), QStringLiteral("样例画面有设备图元和连线"));
    if (device.isEmpty() || data.wires().isEmpty()) {
        return;
    }
    const QString wireId = data.wires().first().id;
    // 选中一个设备图元和一根连线（连线在编辑画面上可以点选）。
    page->selectElements(QStringList() << device);
    QGraphicsView *view = page->findChild<QGraphicsView *>();
    const QList<QGraphicsItem *> items = view->scene()->items();
    for (int i = 0; i < items.size(); ++i) {
        if (arp::canvas::WiringScene::wireIdOf(items.at(i)) == wireId) {
            expect(items.at(i)->flags() & QGraphicsItem::ItemIsSelectable, QStringLiteral("连线可以点选"));
            items.at(i)->setSelected(true);
        }
    }
    settle();
    QComboBox *width = bar->findChild<QComboBox *>(QStringLiteral("format.lineWidth"));
    QComboBox *style = bar->findChild<QComboBox *>(QStringLiteral("format.lineStyle"));
    // 画面上这一块画成图（改前改后比较，看改动真画出来了）。
    const auto shot = [view](const QRectF &rect) {
        QImage image(rect.size().toSize() + QSize(20, 20), QImage::Format_ARGB32);
        image.fill(Qt::black);
        QPainter painter(&image);
        view->scene()->render(&painter, QRectF(QPointF(0, 0), QSizeF(image.size())),
                              rect.adjusted(-10, -10, 10, 10));
        return image;
    };
    const QRectF deviceRect = page->elementRect(device);
    const QImage deviceBefore = shot(deviceRect);
    const int undoBefore = page->undoStack()->index();
    const int widthIndex = width->findData(3.0);
    width->setCurrentIndex(widthIndex);
    emit width->activated(widthIndex);
    // 改完线宽画面重建一次，连线要仍是选中的，接着改线型才落到它上面（「线条没有实际应用」）。
    settle();
    const int styleIndex = style->findData(static_cast<int>(Qt::DashLine));
    style->setCurrentIndex(styleIndex);
    emit style->activated(styleIndex);
    settle();
    const arp::canvas::Element *element = nullptr;
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == device) {
            element = &data.elements().at(i);
        }
    }
    const arp::canvas::Wire *wire = nullptr;
    for (int i = 0; i < data.wires().size(); ++i) {
        if (data.wires().at(i).id == wireId) {
            wire = &data.wires().at(i);
        }
    }
    expect(element != nullptr && wire != nullptr && element->style.lineWidth == 3.0 &&
               element->style.lineStyle == Qt::DashLine && wire->lineWidth == 3.0 &&
               wire->lineStyle == Qt::DashLine,
           QStringLiteral("格式工具栏给选中的图元和连线一起设线宽、线型，改完一项连线仍选中"));
    expect(page->undoStack()->index() == undoBefore + 2, QStringLiteral("线宽、线型各一条撤销记录"));
    expect(shot(deviceRect) != deviceBefore, QStringLiteral("线宽、线型画到画面上"));
    page->undoStack()->undo();
    page->undoStack()->undo();
    settle();
    for (int i = 0; i < data.wires().size(); ++i) {
        if (data.wires().at(i).id == wireId) {
            expect(data.wires().at(i).lineWidth == 0.0 && data.wires().at(i).lineStyle == Qt::SolidLine,
                   QStringLiteral("撤销后连线回到缺省线宽、实线"));
        }
    }
    // 文字：粗体和字号。
    const QString text = page->insertShape(QStringLiteral("text"), QPointF(40.0, 40.0));
    page->selectElements(QStringList() << text);
    settle();
    QAction *bold = bar->findChild<QAction *>(QStringLiteral("format.bold"));
    QComboBox *size = bar->findChild<QComboBox *>(QStringLiteral("format.size"));
    if (bold != nullptr && size != nullptr) {
        bold->trigger();
        const int sizeIndex = size->findData(18);
        size->setCurrentIndex(sizeIndex);
        emit size->activated(sizeIndex);
        settle();
        bool ok = false;
        for (int i = 0; i < data.elements().size(); ++i) {
            if (data.elements().at(i).id == text) {
                ok = data.elements().at(i).style.bold && data.elements().at(i).style.fontPointSize == 18;
            }
        }
        expect(ok, QStringLiteral("格式工具栏给文字设粗体和字号"));
    }
    expect(bold != nullptr && size != nullptr, QStringLiteral("格式工具栏有粗体、字号"));
    page->undoStack()->undo();
    page->undoStack()->undo();
    page->undoStack()->undo();
    settle();

    // 字体（「修改字体没有实际应用」）：给设备设一个字体后选一个没设字体的动态元件，下拉框显示界面
    // 字体而不是留着上一个的；再选回那个字体也写进图元。图元里写的读数跟着粗体变。
    QFontComboBox *fonts = bar->findChild<QFontComboBox *>(QStringLiteral("format.font"));
    const QString gauge =
        page->insertSymbol(arp::symbols::SymbolKindStorageSoc, QString(), QPointF(300.0, 300.0));
    settle();
    expect(fonts != nullptr && bold != nullptr && !gauge.isEmpty(),
           QStringLiteral("格式工具栏有字体，画面上放得下储能元件"));
    if (fonts == nullptr || bold == nullptr || gauge.isEmpty()) {
        return;
    }
    page->selectElements(QStringList() << device);
    settle();
    const int other = fonts->currentIndex() == 0 ? 1 : 0;
    fonts->setCurrentIndex(other);
    emit fonts->activated(other);
    settle();
    const QString chosen = fonts->currentFont().family();
    page->selectElements(QStringList() << gauge);
    settle();
    expect(fonts->currentFont().family() != chosen,
           QStringLiteral("选中没设字体的图元，字体框显示界面字体，不留着上一个图元的"));
    fonts->setCurrentIndex(other);
    emit fonts->activated(other);
    settle();
    const QRectF gaugeRect = page->elementRect(gauge);
    const QImage plain = shot(gaugeRect);
    bold->trigger();
    settle();
    const arp::canvas::Element *styled = nullptr;
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == gauge) {
            styled = &data.elements().at(i);
        }
    }
    expect(styled != nullptr && styled->style.fontFamily == chosen && styled->style.bold &&
               styled->nameLabel.fontFamily == chosen,
           QStringLiteral("再选同一个字体也写进图元；字体、粗体写进图元样式和名称标注"));
    expect(shot(gaugeRect) != plain, QStringLiteral("动态元件里写的读数按粗体画"));
    for (int i = 0; i < 4; ++i) {
        page->undoStack()->undo();
    }
    settle();
}

/* 曲线元件（用户 2026-11-17「曲线统计图要能配置曲线数量与 xy 轴分辨率与各线路颜色」「曲线与柱形图
 * 拖动显示效果还是半成品」）：放到画面上是 440×240 的整张图（2026-11-30 按 8 的网格收小）；属性窗第一页「曲线配置」改曲线数量、
 * 各条线的颜色和关联的遥测、坐标轴，确定后写进画面，画面上按新颜色画出曲线。 */
void checkChartConfig(arp::canvas::PicturePage *page) {
    const QString id =
        page->insertSymbol(arp::symbols::SymbolKindRealtimeCurve, QString(), QPointF(900.0, 600.0));
    settle();
    const QRectF placed = page->elementRect(id);
    expect(qAbs(placed.width() - 440.0) < 0.5 && qAbs(placed.height() - 240.0) < 0.5,
           QStringLiteral("实时曲线放到画面上是 440×240 的整张图：%1×%2")
               .arg(placed.width())
               .arg(placed.height()));
    QDialog *dialog = openElementDialog(page, id);
    QSpinBox *count =
        dialog == nullptr ? nullptr : dialog->findChild<QSpinBox *>(QStringLiteral("chart.count"));
    QTableWidget *table = dialog == nullptr
                              ? nullptr
                              : dialog->findChild<QTableWidget *>(QStringLiteral("chart.curves"));
    QDoubleSpinBox *xMax = dialog == nullptr
                               ? nullptr
                               : dialog->findChild<QDoubleSpinBox *>(QStringLiteral("chart.xMax"));
    QDoubleSpinBox *yMax = dialog == nullptr
                               ? nullptr
                               : dialog->findChild<QDoubleSpinBox *>(QStringLiteral("chart.yMax"));
    expect(
        dialog != nullptr && tabTitles(dialog).value(0) == QStringLiteral("曲线配置") &&
            count != nullptr && table != nullptr && xMax != nullptr && yMax != nullptr &&
            table->rowCount() == 1,
        QStringLiteral("实时曲线的属性窗第一页是曲线配置：曲线数量、曲线表、坐标轴，缺省一条曲线"));
    if (dialog == nullptr || count == nullptr || table == nullptr || xMax == nullptr ||
        yMax == nullptr) {
        closeDialog(dialog);
        page->editor()->undoStack()->undo();
        settle();
        return;
    }
    // 曲线表不被压扁（用户 2026-11-19「显示不完整」）：六条曲线全露出来，列不出横向滚动条。
    count->setValue(6);
    settle();
    const int lastRow = table->rowCount() - 1;
    expect(table->rowCount() == 6 &&
               table->rowViewportPosition(lastRow) + table->rowHeight(lastRow) <=
                   table->viewport()->height() &&
               table->horizontalHeader()->length() <= table->viewport()->width() &&
               !table->horizontalScrollBar()->isVisible() &&
               !table->verticalScrollBar()->isVisible(),
           QStringLiteral("曲线表六行和所有列都露出来，表里不滚动：视口 %1×%2，列宽合计 %3，"
                          "第六行底 %4")
               .arg(table->viewport()->width())
               .arg(table->viewport()->height())
               .arg(table->horizontalHeader()->length())
               .arg(table->rowViewportPosition(lastRow) + table->rowHeight(lastRow)));
    bool cellsFit = true;
    for (int row = 0; row < table->rowCount(); ++row) {
        for (int column = 0; column < table->columnCount(); ++column) {
            const QWidget *cell = table->cellWidget(row, column);
            cellsFit = cellsFit && (cell == nullptr ||
                                    (cell->height() >= cell->minimumSizeHint().height() &&
                                     cell->width() >= cell->minimumSizeHint().width()));
        }
    }
    expect(cellsFit, QStringLiteral("曲线表格子里的控件不被压得比最小尺寸还小"));
    count->setValue(3);
    expect(table->rowCount() == 3, QStringLiteral("曲线数量改成 3，曲线表三行"));
    const QColor magenta(200, 30, 160);
    QTimer::singleShot(0, [magenta]() {
        QColorDialog *colors = qobject_cast<QColorDialog *>(QApplication::activeModalWidget());
        if (colors != nullptr) {
            colors->setCurrentColor(magenta);
            colors->accept();
        }
    });
    click(dialog, "chart.curveColor1");
    pickInDialog(dialog, "chart.pick2", QStringLiteral("遥测"), 1);
    xMax->setValue(30.0);
    yMax->setValue(200.0);
    click(dialog, "element.ok");
    const arp::canvas::Element *element = nullptr;
    const arp::canvas::SceneData &data = page->document()->sceneData();
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == id) {
            element = &data.elements().at(i);
        }
    }
    const arp::canvas::ChartStyle style =
        element != nullptr ? element->chart.style : arp::canvas::ChartStyle();
    expect(element != nullptr &&
               element->chart.kind == arp::canvas::ChartElementKind::RealtimeCurve &&
               style.curves.size() == 3 && style.curves.at(1).color == magenta &&
               style.curves.at(2).signalId == 1 && style.xMax == 30.0 && style.yMax == 200.0,
           QStringLiteral("曲线数量、第二条线的颜色、第三条线的遥测、横轴和纵轴的最大值写进画面"));

    QGraphicsView *view = page->findChild<QGraphicsView *>();
    QImage image(placed.size().toSize(), QImage::Format_ARGB32);
    image.fill(Qt::black);
    QPainter painter(&image);
    view->scene()->render(&painter, QRectF(QPointF(0.0, 0.0), QSizeF(image.size())),
                          page->elementRect(id));
    painter.end();
    int hits = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = QColor::fromRgb(image.pixel(x, y));
            const int diff = qAbs(c.hue() - magenta.hue());
            if (c.saturation() > 120 && c.value() > 120 && qMin(diff, 360 - diff) <= 12) {
                ++hits;
            }
        }
    }
    expect(hits > 40, QStringLiteral("画面上第二条曲线按配置的颜色画：%1 个像素").arg(hits));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    page->editor()->undoStack()->undo();
    page->editor()->undoStack()->undo();
    settle();
}

/* 控件的动态数据连接（用户 2026-11-17，NS3000「动态数据连接」）：类型有不连接、画面跳转、系统量；
 * 系统量的参数是八项；选全站清闪确定后写进画面；换回画面跳转时参数列画面。 */
void checkControlLink(arp::canvas::PicturePage *page) {
    const QString id = page->insertShape(QStringLiteral("button"), QPointF(700.0, 500.0));
    settle();
    QDialog *dialog = openElementDialog(page, id);
    QComboBox *type = dialog == nullptr
                          ? nullptr
                          : dialog->findChild<QComboBox *>(QStringLiteral("control.type"));
    QComboBox *parameter =
        dialog == nullptr ? nullptr
                          : dialog->findChild<QComboBox *>(QStringLiteral("control.parameter"));
    expect(dialog != nullptr && dialog->windowTitle() == QStringLiteral("控件") &&
               type != nullptr && parameter != nullptr && type->count() == 3 &&
               !parameter->isEnabled(),
           QStringLiteral("控件的属性窗有连接类型（三种）和参数，缺省不连接、参数不能选"));
    if (dialog == nullptr || type == nullptr || parameter == nullptr) {
        closeDialog(dialog);
        page->editor()->undoStack()->undo();
        settle();
        return;
    }
    type->setCurrentIndex(type->findText(QStringLiteral("系统量")));
    emit type->activated(type->currentIndex());
    QStringList functions;
    for (int i = 0; i < parameter->count(); ++i) {
        functions << parameter->itemText(i);
    }
    expect(functions == QStringList() << QStringLiteral("系统时间") << QStringLiteral("遥控性质")
                                      << QStringLiteral("全站总复归") << QStringLiteral("事故试音")
                                      << QStringLiteral("报警试音") << QStringLiteral("清音")
                                      << QStringLiteral("画面清闪") << QStringLiteral("全站清闪"),
           QStringLiteral("系统量的参数是八项：") + functions.join(QLatin1Char(' ')));
    parameter->setCurrentIndex(parameter->findText(QStringLiteral("全站清闪")));
    click(dialog, "element.ok");
    const arp::canvas::SceneData &data = page->document()->sceneData();
    const arp::canvas::Element *element = nullptr;
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == id) {
            element = &data.elements().at(i);
        }
    }
    expect(element != nullptr &&
               arp::canvas::controlLinkOf(*element) == arp::canvas::ControlLink::System &&
               arp::canvas::systemFunctionOf(*element) ==
                   arp::canvas::SystemFunction::StationClearFlash,
           QStringLiteral("选了系统量「全站清闪」写进画面"));
    dialog = openElementDialog(page, id);
    type = dialog == nullptr ? nullptr
                             : dialog->findChild<QComboBox *>(QStringLiteral("control.type"));
    parameter = dialog == nullptr
                    ? nullptr
                    : dialog->findChild<QComboBox *>(QStringLiteral("control.parameter"));
    if (type != nullptr && parameter != nullptr) {
        expect(type->currentText() == QStringLiteral("系统量") &&
                   parameter->currentText() == QStringLiteral("全站清闪"),
               QStringLiteral("再打开属性窗显示系统量「全站清闪」"));
        type->setCurrentIndex(type->findText(QStringLiteral("画面跳转")));
        emit type->activated(type->currentIndex());
        expect(parameter->isEnabled() && parameter->findText(QStringLiteral("全站清闪")) < 0,
               QStringLiteral("换成画面跳转时参数列画面"));
    }
    closeDialog(dialog);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    page->editor()->undoStack()->undo();
    page->editor()->undoStack()->undo();
    settle();
}

/* 变压器接线方式（用户 2026-11-17）：新放的双绕组变压器缺省高压侧 YN、低压侧 Δ；属性窗「设备」组
 * 有高压侧、低压侧接线（三绕组另有中压侧），没有数据关联；改了确定后写进画面。 */
void checkWindings(arp::canvas::PicturePage *page) {
    const QString id =
        page->insertSymbol(arp::symbols::SymbolKindTransformer2, QString(), QPointF(500.0, 700.0));
    const QString three =
        page->insertSymbol(arp::symbols::SymbolKindTransformer3, QString(), QPointF(600.0, 700.0));
    settle();
    const arp::canvas::SceneData &data = page->document()->sceneData();
    const arp::canvas::Element *element = nullptr;
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == id) {
            element = &data.elements().at(i);
        }
    }
    expect(element != nullptr && element->windingHigh == arp::symbols::WindingYn &&
               element->windingLow == arp::symbols::WindingDelta,
           QStringLiteral("新放的双绕组变压器缺省高压侧 YN、低压侧 Δ"));
    QDialog *dialog = openElementDialog(page, id);
    QComboBox *high = dialog == nullptr
                          ? nullptr
                          : dialog->findChild<QComboBox *>(QStringLiteral("device.windingHigh"));
    QComboBox *low = dialog == nullptr
                         ? nullptr
                         : dialog->findChild<QComboBox *>(QStringLiteral("device.windingLow"));
    expect(dialog != nullptr && high != nullptr && low != nullptr &&
               dialog->findChild<QComboBox *>(QStringLiteral("device.windingMiddle")) == nullptr &&
               dialog->findChild<QGroupBox *>(QStringLiteral("group.link")) == nullptr &&
               high->currentText() == QStringLiteral("星形带中性点 YN") && high->count() == 4,
           QStringLiteral("双绕组变压器的属性窗有高压侧、低压侧接线，没有数据关联"));
    if (dialog != nullptr && high != nullptr && low != nullptr) {
        high->setCurrentIndex(high->findText(QStringLiteral("三角形 Δ")));
        low->setCurrentIndex(low->findText(QStringLiteral("星形 Y")));
        click(dialog, "element.ok");
    }
    element = nullptr;
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == id) {
            element = &data.elements().at(i);
        }
    }
    expect(element != nullptr && element->windingHigh == arp::symbols::WindingDelta &&
               element->windingLow == arp::symbols::WindingY,
           QStringLiteral("改成 Δ/Y 写进画面"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    dialog = openElementDialog(page, three);
    expect(dialog != nullptr &&
               dialog->findChild<QComboBox *>(QStringLiteral("device.windingMiddle")) != nullptr,
           QStringLiteral("三绕组变压器另有中压侧接线"));
    closeDialog(dialog);
    page->editor()->undoStack()->undo();
    page->editor()->undoStack()->undo();
    page->editor()->undoStack()->undo();
    settle();
}

void checkDialogKinds(arp::canvas::PicturePage *page) {
    struct Kind {
        qint64 graId;
        const char *shape;
        const char *title;
        int tabs;
        // 第一个页签：曲线元件是「曲线配置」，其余是「基本属性」。
        bool chart;
    };
    const Kind kinds[] = {
        {arp::symbols::SymbolKindBusbar, "", "设备", 1, false},
        {arp::symbols::SymbolKindTransformer2, "", "设备", 1, false},
        {arp::symbols::SymbolKindGenerator, "", "设备", 4, false},
        {arp::symbols::SymbolKindSignalLamp, "", "信号灯", 3, false},
        {arp::symbols::SymbolKindAnnunciatorPanel, "", "光字牌", 3, false},
        {arp::symbols::SymbolKindSoftStrap, "", "软压板", 3, false},
        {arp::symbols::SymbolKindHardStrap, "", "硬压板", 3, false},
        {arp::symbols::SymbolKindRemoteLocal, "", "远方就地", 2, false},
        {arp::symbols::SymbolKindNetStatus, "", "网络状态", 2, false},
        {arp::symbols::SymbolKindAnalogDisplay, "", "数值量", 3, false},
        {arp::symbols::SymbolKindRemoteControl, "", "遥控", 1, false},
        {arp::symbols::SymbolKindSetpoint, "", "遥调", 1, false},
        {arp::symbols::SymbolKindRealtimeCurve, "", "实时曲线", 2, true},
        {arp::symbols::SymbolKindHistCurve, "", "历史曲线", 2, true},
        {arp::symbols::SymbolKindStatChart, "", "统计图", 2, true},
        {0, "text", "文字", 1, false},
        {0, "button", "控件", 1, false},
        {0, "image", "图片", 1, false},
        {0, "rect", "矩形", 2, false},
        {0, "line", "直线", 2, false},
        {0, "ellipse", "椭圆", 2, false},
    };
    QStringList wrong;
    int inserted = 0;
    // 图片元件要先选图片文件（插入菜单弹文件框），自检直接给一个临时图片。
    QTemporaryDir pictureDir;
    const QString picturePath = pictureDir.filePath(QStringLiteral("element.png"));
    QImage pictureImage(6, 4, QImage::Format_RGB32);
    pictureImage.fill(QColor(200, 120, 40));
    pictureImage.save(picturePath, "PNG");
    for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); ++k) {
        const QPointF at(80.0 + 30.0 * k, 80.0);
        const QString shape = QLatin1String(kinds[k].shape);
        const QString id = kinds[k].graId != 0 ? page->insertSymbol(kinds[k].graId, QString(), at)
                           : shape == QLatin1String("image") ? page->insertImage(picturePath, at)
                                                             : page->insertShape(shape, at);
        settle();
        inserted += id.isEmpty() ? 0 : 1;
        QDialog *dialog = openElementDialog(page, id);
        const QStringList tabs = tabTitles(dialog);
        if (dialog == nullptr || dialog->windowTitle() != QString::fromUtf8(kinds[k].title) ||
            tabs.size() != kinds[k].tabs ||
            tabs.value(0) !=
                (kinds[k].chart ? QStringLiteral("曲线配置") : QStringLiteral("基本属性")) ||
            dialog->windowModality() == Qt::NonModal) {
            wrong << QStringLiteral("%1→%2[%3]")
                         .arg(QString::fromUtf8(kinds[k].title))
                         .arg(dialog == nullptr ? QString() : dialog->windowTitle())
                         .arg(tabs.join(QLatin1Char('/')));
        }
        closeDialog(dialog);
    }
    expect(wrong.isEmpty(), QStringLiteral("每种图元打开自己的属性窗（标题、页签），不对的：") +
                                wrong.join(QStringLiteral("、")));
    for (int i = 0; i < inserted; ++i) {
        page->editor()->undoStack()->undo();
    }
    settle();
}

const arp::canvas::Element *elementById(arp::canvas::PicturePage *page, const QString &id) {
    const arp::canvas::SceneData &data = page->document()->sceneData();
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == id) {
            return &data.elements().at(i);
        }
    }
    return nullptr;
}

/* A/B 双网元件（用户 2026-11-17）：属性窗有「双网」组，按装置带出两路遥信和型号（RTUNITINFO 的
 * AYXID、BYXID，型号取装置模板名），也能各自选、清除；遥信拖到元件上先填 A网再填 B网，遥测拒绝。 */
void checkDualNet(StudioApp *app, arp::canvas::PicturePage *page) {
    StudioStore *store = app->store();
    const int unitRow =
        store->findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), QStringLiteral("1"));
    const RecordRow original =
        unitRow >= 0 ? store->row(QStringLiteral("RTUNITINFO"), unitRow) : RecordRow();
    QString error;
    if (unitRow >= 0) {
        RecordRow wired = original;
        wired[store->columnIndex(QStringLiteral("RTUNITINFO"), QStringLiteral("AYXID"))] =
            QStringLiteral("2");
        wired[store->columnIndex(QStringLiteral("RTUNITINFO"), QStringLiteral("BYXID"))] =
            QStringLiteral("3");
        expect(store->updateRow(QStringLiteral("RTUNITINFO"), unitRow, wired, &error),
               QStringLiteral("给 1 号装置填 A、B 网遥信：") + error);
    }
    const QString id =
        page->insertSymbol(arp::symbols::SymbolKindDualNetDevice, QString(), QPointF(800.0, 900.0));
    settle();
    QDialog *dialog = openElementDialog(page, id);
    QComboBox *source = dialog == nullptr
                            ? nullptr
                            : dialog->findChild<QComboBox *>(QStringLiteral("dualNet.source"));
    QLineEdit *model = dialog == nullptr
                           ? nullptr
                           : dialog->findChild<QLineEdit *>(QStringLiteral("dualNet.model"));
    QLineEdit *a =
        dialog == nullptr ? nullptr : dialog->findChild<QLineEdit *>(QStringLiteral("dualNet.a"));
    expect(dialog != nullptr && dialog->windowTitle() == QStringLiteral("双网装置") &&
               source != nullptr && model != nullptr && a != nullptr &&
               source->count() == store->rowCount(QStringLiteral("RTUNITINFO")) + 1 &&
               dialog->findChild<QGroupBox *>(QStringLiteral("group.link")) == nullptr,
           QStringLiteral("双网装置的属性窗有「双网」组，装置清单列全部装置"));
    if (dialog != nullptr && source != nullptr && model != nullptr && a != nullptr) {
        source->setCurrentIndex(1);
        emit source->activated(1);
        expect(a->text() == store->cell(
                                QStringLiteral("RTDIGITAL"),
                                store->findRow(QStringLiteral("RTDIGITAL"),
                                               QStringLiteral("YXSIGNALID"), QStringLiteral("2")),
                                QStringLiteral("YXSIGNALNAME")) &&
                   !model->text().isEmpty(),
               QStringLiteral("按装置带出 A网遥信和型号：") + a->text() + QStringLiteral(" / ") +
                   model->text());
        pickInDialog(dialog, "dualNet.b.pick", QStringLiteral("遥信"), 4);
        click(dialog, "element.ok");
    }
    const arp::canvas::Element *element = elementById(page, id);
    expect(element != nullptr && element->netAYxId == 2 && element->netBYxId == 4 &&
               !element->netModel.isEmpty() && !element->label.isEmpty(),
           QStringLiteral("A网、B网遥信、型号和名称写进画面"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    const QString fresh = page->insertSymbol(arp::symbols::SymbolKindDualNetSwitch, QString(),
                                             QPointF(1100.0, 900.0));
    settle();
    page->dropData(QLatin1String(kSignalMimeType),
                   signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("5")), QPointF(),
                   fresh);
    page->dropData(QLatin1String(kSignalMimeType),
                   signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("6")), QPointF(),
                   fresh);
    const bool refused = !page->dropData(
        QLatin1String(kSignalMimeType),
        signalMimeData(QStringLiteral("RTANALOG"), QStringLiteral("1")), QPointF(), fresh);
    settle();
    element = elementById(page, fresh);
    expect(element != nullptr && element->netAYxId == 5 && element->netBYxId == 6 && refused,
           QStringLiteral("遥信拖到双网元件上先填 A网再填 B网，遥测拒绝"));
    for (int i = 0; i < 5; ++i) {
        page->editor()->undoStack()->undo();
    }
    settle();
    if (unitRow >= 0) {
        store->updateRow(QStringLiteral("RTUNITINFO"), unitRow, original, &error);
    }
}

/* 信号表格（用户 2026-11-23「设置一个表格元件用于遥测 遥信显示 … 按拖动到表格上顺序显示」）：
 * 遥测拖到遥测表格上按拖的次序排进各行；遥信、重复的遥测拒绝；属性窗第一页是表格配置，改行数、
 * 调次序后写进画面，高度按原来的行高跟着变；行排满后再拖拒绝。 */
bool dropSignal(arp::canvas::PicturePage *page, const char *table, const char *key,
                const QString &target) {
    return page->dropData(QLatin1String(kSignalMimeType),
                          signalMimeData(QLatin1String(table), QLatin1String(key)), QPointF(),
                          target);
}

/* 遥测拖到遥测文本框上按测点名给相别色（sld-style 第 7 节，2026-11-30 实机「相序的颜色丢失」）：
 * A 相黄、B 相绿、C 相红，其他量测白；换关联的测点时跟着换；属性窗、格式栏里另设过的颜色保留。 */
void checkAnalogPhaseColor(StudioApp *app, arp::canvas::PicturePage *page) {
    StudioStore *store = app->store();
    QString phased;
    QString plain;
    QString phasedName;
    QString plainName;
    for (int row = 0; row < store->rowCount(QStringLiteral("RTANALOG")); ++row) {
        const QString table = QStringLiteral("RTANALOG");
        const QString name = store->cell(table, row, QStringLiteral("YCSIGNALNAME"));
        const QString id = store->cell(table, row, QStringLiteral("YCSIGNALID"));
        const arp::canvas::MeasurePhase phase = arp::canvas::measurePhaseOf(name);
        if (phased.isEmpty() && phase != arp::canvas::MeasurePhase::None) {
            phased = id;
            phasedName = name;
        } else if (plain.isEmpty() && phase == arp::canvas::MeasurePhase::None) {
            plain = id;
            plainName = name;
        }
    }
    expect(!phased.isEmpty() && !plain.isEmpty(),
           QStringLiteral("示例点表里有带相别的遥测和不带相别的遥测"));
    if (phased.isEmpty() || plain.isEmpty()) {
        return;
    }
    const QString id = page->insertShape(QStringLiteral("analog"), QPointF(300.0, 160.0));
    settle();
    const QByteArray phasedKey = phased.toLatin1();
    const QByteArray plainKey = plain.toLatin1();
    expect(dropSignal(page, "RTANALOG", phasedKey.constData(), id),
           QStringLiteral("遥测拖到遥测文本框上关联"));
    settle();
    const arp::canvas::Element *element = elementById(page, id);
    const QColor phaseColor = arp::canvas::measureTextColor(phasedName);
    expect(element != nullptr && element->style.textColor == phaseColor,
           QStringLiteral("%1 关联后字色是相别色 %2").arg(phasedName, phaseColor.name()));
    dropSignal(page, "RTANALOG", plainKey.constData(), id);
    settle();
    element = elementById(page, id);
    expect(element != nullptr &&
               element->style.textColor == arp::ui::SymbolColors::measureText(),
           QStringLiteral("换成 %1 后字色换成量测白").arg(plainName));
    const QColor custom(0, 160, 255);
    const std::function<int(arp::canvas::SceneData &)> recolor =
        [id, custom](arp::canvas::SceneData &d) -> int {
        arp::canvas::Element *target = d.findElement(id);
        if (target == nullptr) {
            return 0;
        }
        target->style.textColor = custom;
        return 1;
    };
    page->editor()->edit(QStringLiteral("字色"), recolor);
    dropSignal(page, "RTANALOG", phasedKey.constData(), id);
    settle();
    element = elementById(page, id);
    expect(element != nullptr && element->style.textColor == custom,
           QStringLiteral("用户另设的字色换关联时保留"));
    page->editor()->undoStack()->undo();
    settle();
    element = elementById(page, id);
    expect(element != nullptr && element->style.textColor == custom,
           QStringLiteral("撤销一步回到换关联之前"));
    for (int i = 0; i < 4; ++i) {
        page->editor()->undoStack()->undo();
    }
    settle();
}

/* 点表里遥测的描述和单位（RTANALOG.YCSIGNALNAME，SIGUNITNAMEID → STDVALUNIT.VALUNITNAME）。 */
QString analogNameOf(StudioStore *store, qint64 id) {
    const int row = store->findRow(QStringLiteral("RTANALOG"), QStringLiteral("YCSIGNALID"),
                                   QString::number(id));
    return row < 0 ? QString()
                   : store->cell(QStringLiteral("RTANALOG"), row, QStringLiteral("YCSIGNALNAME"));
}

QString analogUnitOf(StudioStore *store, qint64 id) {
    const int row = store->findRow(QStringLiteral("RTANALOG"), QStringLiteral("YCSIGNALID"),
                                   QString::number(id));
    const QString unitId =
        row < 0 ? QString()
                : store->cell(QStringLiteral("RTANALOG"), row, QStringLiteral("SIGUNITNAMEID"));
    const int unitRow = unitId.isEmpty() ? -1
                                         : store->findRow(QStringLiteral("STDVALUNIT"),
                                                          QStringLiteral("VALUNITID"), unitId);
    return unitRow < 0
               ? QString()
               : store->cell(QStringLiteral("STDVALUNIT"), unitRow, QStringLiteral("VALUNITNAME"));
}

/* 拖进表格的遥测带出描述和单位（用户 2026-11-23「信号描述与单位都应该从拖动数据关联时自动填入」）：
 * 量纲表在组态工具的缓存里，拖入时单位按 SIGUNITNAMEID 取出来；描述、单位留空的行属性窗里按点表
 * 填上，画面上也按点表显示。 */
void checkTableAutoFill(StudioApp *app, arp::canvas::PicturePage *page, const QString &id) {
    StudioStore *store = app->store();
    expect(store->rowCount(QStringLiteral("STDVALUNIT")) > 0 && !analogUnitOf(store, 2).isEmpty(),
           QStringLiteral("量纲表在缓存里，示例遥测带量纲"));
    const arp::canvas::Element *element = elementById(page, id);
    bool filled = element != nullptr && element->table.rows.size() == 3;
    QString seen;
    for (int r = 0; filled && r < 3; ++r) {
        const arp::canvas::TableRow &row = element->table.rows.at(r);
        filled = !row.name.isEmpty() && row.name == analogNameOf(store, row.signalId) &&
                 !row.unit.isEmpty() && row.unit == analogUnitOf(store, row.signalId);
        seen += row.name + QLatin1Char('/') + row.unit + QLatin1Char(' ');
    }
    expect(filled, QStringLiteral("拖进表格的遥测带出点表的描述和单位：") + seen);

    // 描述、单位清空的行（老画面）：画面上按点表显示，属性窗里按点表填上。
    page->editor()->edit(QStringLiteral("清空第一行"), [id](arp::canvas::SceneData &d) -> int {
        arp::canvas::Element *target = d.findElement(id);
        if (target == nullptr || target->table.rows.isEmpty()) {
            return 0;
        }
        target->table.rows[0].name.clear();
        target->table.rows[0].unit.clear();
        return 1;
    });
    settle();
    element = elementById(page, id);
    const qint64 blankId = element != nullptr ? element->table.rows.at(0).signalId : 0;
    arp::canvas::WiringScene *scene = page->findChild<arp::canvas::WiringScene *>();
    const arp::canvas::NodeGraphicsItem *node = nullptr;
    const QList<QGraphicsItem *> items =
        scene != nullptr ? scene->items() : QList<QGraphicsItem *>();
    for (int i = 0; i < items.size() && node == nullptr; ++i) {
        const arp::canvas::NodeGraphicsItem *candidate =
            dynamic_cast<const arp::canvas::NodeGraphicsItem *>(items.at(i));
        if (candidate != nullptr && candidate->elementId() == id) {
            node = candidate;
        }
    }
    expect(element != nullptr && element->table.rows.at(0).name.isEmpty() && node != nullptr &&
               node->tableStyle().rows.at(0).name == analogNameOf(store, blankId) &&
               node->tableStyle().rows.at(0).unit ==
                   arp::canvas::displayUnitText(analogUnitOf(store, blankId)),
           QStringLiteral("描述、单位留空的行画面上按点表显示"));
    QDialog *dialog = openElementDialog(page, id);
    QTableWidget *bound =
        dialog != nullptr ? dialog->findChild<QTableWidget *>(QStringLiteral("table.rows")) : nullptr;
    expect(bound != nullptr && bound->rowCount() == 3 && bound->item(0, 0) != nullptr &&
               bound->item(0, 0)->text() == analogNameOf(store, blankId) &&
               bound->item(0, 1)->text() == analogUnitOf(store, blankId),
           QStringLiteral("属性窗里留空的描述、单位按点表填上"));
    closeDialog(dialog);
    page->editor()->undoStack()->undo();
    settle();
}

void checkSignalTable(StudioApp *app, arp::canvas::PicturePage *page) {
    const QString id = page->insertSymbol(arp::symbols::SymbolKindTelemetryTable, QString(),
                                          QPointF(1200.0, 1300.0));
    settle();
    const QRectF placed = page->elementRect(id);
    const char *order[] = {"2", "1", "3"};
    int added = 0;
    for (int i = 0; i < 3; ++i) {
        added += dropSignal(page, "RTANALOG", order[i], id) ? 1 : 0;
    }
    const bool digitalRefused = !dropSignal(page, "RTDIGITAL", "1", id);
    const bool duplicateRefused = !dropSignal(page, "RTANALOG", "2", id);
    settle();
    const arp::canvas::Element *element = elementById(page, id);
    expect(element != nullptr && added == 3 && digitalRefused && duplicateRefused &&
               element->table.rows.size() == 3 && element->table.rows.at(0).signalId == 2 &&
               element->table.rows.at(1).signalId == 1 && element->table.rows.at(2).signalId == 3,
           QStringLiteral("遥测按拖的次序排进遥测表格（2、1、3），遥信和重复的拒绝"));
    checkTableAutoFill(app, page, id);

    QDialog *dialog = openElementDialog(page, id);
    QSpinBox *rows = nullptr;
    QTableWidget *bound = nullptr;
    QTableWidget *columns = nullptr;
    if (dialog != nullptr) {
        rows = dialog->findChild<QSpinBox *>(QStringLiteral("table.rowCount"));
        bound = dialog->findChild<QTableWidget *>(QStringLiteral("table.rows"));
        columns = dialog->findChild<QTableWidget *>(QStringLiteral("table.columns"));
    }
    expect(dialog != nullptr && dialog->windowTitle() == QStringLiteral("遥测表格") &&
               tabTitles(dialog) == (QStringList() << QStringLiteral("表格配置")
                                                   << QStringLiteral("基本属性")) &&
               rows != nullptr && rows->value() == 8 && bound != nullptr &&
               bound->rowCount() == 3 && columns != nullptr && columns->rowCount() == 3,
           QStringLiteral("遥测表格的属性窗第一页是表格配置：行数 8、三列、三个已关联的信号"));
    if (dialog != nullptr && rows != nullptr && bound != nullptr) {
        rows->setValue(3);
        bound->selectRow(2);
        click(dialog, "table.rowUp");
        click(dialog, "table.rowUp");
        click(dialog, "element.ok");
        settle();
    } else {
        closeDialog(dialog);
    }
    element = elementById(page, id);
    const QRectF resized = page->elementRect(id);
    expect(element != nullptr && element->table.rowCount == 3 && element->table.rows.size() == 3 &&
               element->table.rows.at(0).signalId == 3 && element->table.rows.at(1).signalId == 2 &&
               qAbs(resized.height() - qRound(placed.height() / 9.0 * 4.0)) < 1.0 &&
               qAbs(resized.width() - placed.width()) < 0.5,
           QStringLiteral("行数改成 3、第三行移到最前写进画面，高度按行高跟着变：%1→%2")
               .arg(placed.height())
               .arg(resized.height()));
    expect(!dropSignal(page, "RTANALOG", "4", id), QStringLiteral("行排满后再拖进来拒绝"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    for (int i = 0; i < 5; ++i) {
        page->editor()->undoStack()->undo();
    }
    settle();
    expect(elementById(page, id) == nullptr, QStringLiteral("撤销后表格从画面上去掉"));
}

/* 新能源动态元件（用户 2026-11-17）：储能 SOC 新放时显示格式一位小数，属性窗有 SOC 关联（遥测）、
 * 充放电功率和额定功率（用户 2026-12-04，定充放电箭头的快慢），选好后写进画面；风向新放时一位
 * 小数（风速同格式，5.6 m/s 不写成 6）；日照新放时量程 1200，属性窗只有量程；遥信拖上去拒绝。 */
void checkGauges(arp::canvas::PicturePage *page) {
    const QString soc =
        page->insertSymbol(arp::symbols::SymbolKindStorageSoc, QString(), QPointF(800.0, 1100.0));
    const QString sun =
        page->insertSymbol(arp::symbols::SymbolKindIrradiance, QString(), QPointF(1000.0, 1100.0));
    const QString wind = page->insertSymbol(arp::symbols::SymbolKindWindDirection, QString(),
                                            QPointF(1200.0, 1100.0));
    settle();
    const arp::canvas::Element *direction = elementById(page, wind);
    expect(direction != nullptr && direction->style.valueFormat == QStringLiteral("###.#"),
           QStringLiteral("新放的风向一位小数（风速同格式）"));
    const arp::canvas::Element *element = elementById(page, soc);
    const arp::canvas::Element *irradiance = elementById(page, sun);
    expect(element != nullptr && element->style.valueFormat == QStringLiteral("##.#") &&
               irradiance != nullptr && irradiance->fullScale == 1200.0,
           QStringLiteral("新放的储能 SOC 一位小数，日照量程 1200"));
    QDialog *dialog = openElementDialog(page, soc);
    expect(dialog != nullptr && dialog->windowTitle() == QStringLiteral("储能SOC") &&
               groupTitle(dialog, "group.link") == QStringLiteral("SOC关联") &&
               dialog->findChild<QLineEdit *>(QStringLiteral("gauge.aux")) != nullptr &&
               dialog->findChild<QDoubleSpinBox *>(QStringLiteral("gauge.fullScale")) != nullptr,
           QStringLiteral("储能 SOC 的属性窗有 SOC 关联、充放电功率和额定功率"));
    if (dialog != nullptr) {
        pickInDialog(dialog, "link.connect", QStringLiteral("遥测"), 1);
        // 上一个选点窗关掉后要等事件循环删掉，才找得到新开的那个。
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        pickInDialog(dialog, "gauge.aux.pick", QStringLiteral("遥测"), 2);
        click(dialog, "element.ok");
    }
    element = elementById(page, soc);
    const arp::canvas::PointBinding *binding = page->document()->sceneData().bindingForElement(soc);
    expect(element != nullptr && element->auxYcId == 2 && binding != nullptr &&
               binding->signalId == 1 &&
               binding->tableKind == arp::canvas::PointTableKind::RtAnalog,
           QStringLiteral("SOC 关联遥测 1、充放电功率遥测 2 写进画面"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    dialog = openElementDialog(page, sun);
    QDoubleSpinBox *scale =
        dialog == nullptr ? nullptr
                          : dialog->findChild<QDoubleSpinBox *>(QStringLiteral("gauge.fullScale"));
    expect(dialog != nullptr && scale != nullptr && scale->value() == 1200.0 &&
               dialog->findChild<QLineEdit *>(QStringLiteral("gauge.aux")) == nullptr,
           QStringLiteral("日照的属性窗只有量程，是 1200"));
    closeDialog(dialog);
    expect(!page->dropData(QLatin1String(kSignalMimeType),
                           signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("1")),
                           QPointF(), sun),
           QStringLiteral("遥信拖到日照元件上被拒绝"));
    for (int i = 0; i < 4; ++i) {
        page->editor()->undoStack()->undo();
    }
    settle();
}

/* 组合图元（用户 2026-11-17「需要允许自行使用基础图元组合图元」）：画面上选中矩形、文字、直线，
 * 存成模板后出现在「模板」页签（有预览图）；模板内容左上角在原点；拖到画面上三个图形整组放下、
 * 左上角落在放下的位置、一条撤销记录；改名、删除后页签跟着变。 */
void checkComposedTemplates(StudioApp *app, StudioWindow *window, arp::canvas::PicturePage *page) {
    QTabWidget *tabs = window->findChild<QTabWidget *>(QStringLiteral("nav.graphics"));
    QListWidget *list = window->findChild<QListWidget *>(QStringLiteral("templates.list"));
    int templateTab = -1;
    for (int t = 0; tabs != nullptr && t < tabs->count(); ++t) {
        if (tabs->tabText(t) == QStringLiteral("模板")) {
            templateTab = t;
        }
    }
    expect(templateTab >= 0 && list != nullptr && tabs->widget(templateTab)->isAncestorOf(list),
           QStringLiteral("图形组态有「模板」页签"));
    if (list == nullptr) {
        return;
    }
    const int before = list->count();
    const QStringList ids = QStringList()
                            << page->insertShape(QStringLiteral("rect"), QPointF(200.0, 220.0))
                            << page->insertShape(QStringLiteral("text"), QPointF(240.0, 230.0))
                            << page->insertShape(QStringLiteral("line"), QPointF(200.0, 280.0));
    settle();
    page->selectElements(ids);
    const qint64 graId = page->saveSelectionAsTemplate(QStringLiteral("合成模板"));
    settle();
    arp::canvas::TemplateRepository *repository =
        arp::canvas::TemplateRepository::of(app->context());
    const arp::canvas::TemplateEntry entry = repository->entry(graId);
    arp::canvas::SceneClip clip;
    QString error;
    const bool loaded = arp::canvas::TemplateRepository::clipOf(entry, &clip, &error);
    qreal left = 1e9;
    qreal top = 1e9;
    for (int i = 0; i < clip.elements.size(); ++i) {
        left = qMin(left, clip.elements.at(i).x);
        top = qMin(top, clip.elements.at(i).y);
    }
    expect(graId >= arp::canvas::TemplateRepository::kFirstGraId && loaded &&
               clip.elements.size() == 3 && left == 0.0 && top == 0.0,
           QStringLiteral("选中的三个图形存成模板，左上角在原点：") + error);
    expect(list->count() == before + 1 &&
               list->item(list->count() - 1)->text() == QStringLiteral("合成模板"),
           QStringLiteral("模板出现在「模板」页签"));
    if (list->count() == before + 1) {
        const QImage icon =
            list->item(list->count() - 1)->icon().pixmap(list->iconSize()).toImage();
        int lit = 0;
        for (int y = 0; y < icon.height(); ++y) {
            for (int x = 0; x < icon.width(); ++x) {
                lit += QColor::fromRgb(icon.pixel(x, y)).value() > 80 ? 1 : 0;
            }
        }
        expect(lit > 20, QStringLiteral("模板页签里有预览图：%1 个亮像素").arg(lit));
    }

    const int elements = elementCount(page);
    const int undoAt = page->editor()->undoStack()->index();
    expect(page->dropData(QLatin1String(arp::studio::kTemplateMimeType), QByteArray::number(graId),
                          QPointF(600.0, 620.0), QString()),
           QStringLiteral("模板拖到画面上放得下"));
    settle();
    const arp::canvas::SceneData &data = page->document()->sceneData();
    QSet<QString> groups;
    qreal placedLeft = 1e9;
    qreal placedTop = 1e9;
    for (int i = elements; i < data.elements().size(); ++i) {
        groups.insert(data.elements().at(i).groupId);
        placedLeft = qMin(placedLeft, data.elements().at(i).x);
        placedTop = qMin(placedTop, data.elements().at(i).y);
    }
    expect(elementCount(page) == elements + 3 && groups.size() == 1 &&
               !groups.values().first().isEmpty() && qAbs(placedLeft - 600.0) <= 20.0 &&
               qAbs(placedTop - 620.0) <= 20.0 &&
               page->editor()->undoStack()->index() == undoAt + 1,
           QStringLiteral("模板放下三个图形，编成一组，左上角在放下的位置，一条撤销记录"));
    page->editor()->undoStack()->undo();
    settle();
    expect(elementCount(page) == elements, QStringLiteral("撤销一次整组拿掉"));

    expect(repository->rename(graId, QStringLiteral("合成模板二"), &error) &&
               list->item(list->count() - 1)->text() == QStringLiteral("合成模板二"),
           QStringLiteral("模板改名后页签跟着变"));
    expect(repository->remove(graId, &error) && list->count() == before,
           QStringLiteral("删除模板后页签里没了"));
    for (int i = 0; i < 3; ++i) {
        page->editor()->undoStack()->undo();
    }
    settle();
}

/* 编辑器快捷键（用户 2026-11-17）：画面页挂的快捷键互不重复，也不和主窗口的（保存、撤销、剪切、
 * 复制、粘贴、删除、全选）重；提示里带上按键，「快捷键一览」列得到。真按 Ctrl+D 复制一份、Ctrl+G
 * 组合；Ctrl+方向键挪 1 像素；Esc 取消选择；按住空格拖得动画布。 */
void checkShortcuts(StudioWindow *window, arp::canvas::PicturePage *page) {
    const QList<QAction *> actions = page->shortcutActions();
    QSet<QString> seen;
    QStringList clashes;
    const QKeySequence::StandardKey reserved[] = {
        QKeySequence::Save, QKeySequence::Undo,  QKeySequence::Redo,   QKeySequence::Cut,
        QKeySequence::Copy, QKeySequence::Paste, QKeySequence::Delete, QKeySequence::SelectAll};
    for (size_t i = 0; i < sizeof(reserved) / sizeof(reserved[0]); ++i) {
        seen.insert(QKeySequence(reserved[i]).toString(QKeySequence::PortableText));
    }
    bool tips = true;
    for (int i = 0; i < actions.size(); ++i) {
        const QString key = actions.at(i)->shortcut().toString(QKeySequence::PortableText);
        if (key.isEmpty() || seen.contains(key)) {
            clashes << actions.at(i)->text() + QLatin1Char('=') + key;
        }
        seen.insert(key);
        tips = tips &&
               actions.at(i)->toolTip().contains(
                   actions.at(i)->shortcut().toString(QKeySequence::NativeText)) &&
               actions.at(i)->shortcutContext() == Qt::WidgetWithChildrenShortcut;
    }
    expect(
        actions.size() >= 18 && clashes.isEmpty(),
        QStringLiteral("画面页挂了 %1 个快捷键，互不重复、不和主窗口的重：").arg(actions.size()) +
            clashes.join(QStringLiteral("、")));
    expect(tips, QStringLiteral("挂了快捷键的动作提示里带按键，只在画面页起作用"));
    const QStringList rows = page->shortcutRows();
    expect(rows.contains(QStringLiteral("复制一份\t") +
                         QKeySequence(Qt::CTRL + Qt::Key_D).toString(QKeySequence::NativeText)) &&
               rows.contains(QStringLiteral("拖动画布\t按住空格拖动，或中键拖动")),
           QStringLiteral("快捷键一览列出画面页的快捷键和画布上的键盘鼠标操作"));

    QGraphicsView *view = page->findChild<QGraphicsView *>(QStringLiteral("picture.view"));
    const QString rect = page->insertShape(QStringLiteral("rect"), QPointF(300.0, 340.0));
    settle();
    if (view == nullptr || rect.isEmpty()) {
        expect(false, QStringLiteral("快捷键自检：画布或矩形没有"));
        return;
    }
    window->activateWindow();
    QApplication::setActiveWindow(window);
    view->setFocus(Qt::OtherFocusReason);
    page->selectElements(QStringList() << rect);
    settle();
    const int before = elementCount(page);
    const auto press = [view](int key, Qt::KeyboardModifiers modifiers) {
        // 和真按键一样先走快捷键分派（QTest 的做法），没被快捷键吃掉才交给画布。
        if (::qt_sendShortcutOverrideEvent(view, 0, key, modifiers, QString(), false, 1)) {
            return;
        }
        QKeyEvent down(QEvent::KeyPress, key, modifiers);
        QApplication::sendEvent(view, &down);
        QKeyEvent up(QEvent::KeyRelease, key, modifiers);
        QApplication::sendEvent(view, &up);
    };
    press(Qt::Key_D, Qt::ControlModifier);
    settle();
    expect(elementCount(page) == before + 1, QStringLiteral("Ctrl+D 复制一份"));
    page->selectElements(QStringList()
                         << rect << page->document()->sceneData().elements().last().id);
    press(Qt::Key_G, Qt::ControlModifier);
    settle();
    const arp::canvas::Element *first = elementById(page, rect);
    expect(first != nullptr && !first->groupId.isEmpty(), QStringLiteral("Ctrl+G 组合"));
    page->selectElements(QStringList() << rect);
    const qreal x = first != nullptr ? first->x : 0.0;
    press(Qt::Key_Right, Qt::ControlModifier);
    settle();
    first = elementById(page, rect);
    expect(first != nullptr && qAbs(first->x - x - 1.0) < 0.01,
           QStringLiteral("Ctrl+右方向键挪 1 像素"));
    press(Qt::Key_Escape, Qt::NoModifier);
    settle();
    expect(view->scene()->selectedItems().isEmpty(), QStringLiteral("Esc 取消选择"));

    const QTransform zoom = view->transform();
    // 按用户的方式放大（「放大」7 次，约 4.8 倍）：直接设变换的话，用户还没缩放过的视图在尺寸
    // 一变时会重新适合窗口（Windows 上自检途中会来尺寸变化），放大就没了。
    QAction *zoomIn = nullptr;
    const QList<QAction *> pageActions = page->findChildren<QAction *>();
    for (int i = 0; i < pageActions.size(); ++i) {
        if (pageActions.at(i)->text() == QStringLiteral("放大")) {
            zoomIn = pageActions.at(i);
        }
    }
    expect(zoomIn != nullptr, QStringLiteral("画面菜单有放大"));
    for (int i = 0; zoomIn != nullptr && i < 7; ++i) {
        zoomIn->trigger();
    }
    settle();
    // 放大后视图停在哪里随平台不同（Windows 上停在最左边，再往右拖就滚不动），先滚到中间。
    QScrollBar *bar = view->horizontalScrollBar();
    bar->setValue((bar->minimum() + bar->maximum()) / 2);
    const int scroll = bar->value();
    expect(bar->maximum() - bar->minimum() > 120, QStringLiteral("放大后画布能横向滚动"));
    QKeyEvent space(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
    QApplication::sendEvent(view, &space);
    const QPoint from = view->viewport()->rect().center();
    QMouseEvent down(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton,
                     Qt::NoModifier);
    QApplication::sendEvent(view->viewport(), &down);
    QMouseEvent move(QEvent::MouseMove, from + QPoint(60, 0), Qt::NoButton, Qt::LeftButton,
                     Qt::NoModifier);
    QApplication::sendEvent(view->viewport(), &move);
    QMouseEvent up(QEvent::MouseButtonRelease, from + QPoint(60, 0), Qt::LeftButton, Qt::NoButton,
                   Qt::NoModifier);
    QApplication::sendEvent(view->viewport(), &up);
    QKeyEvent spaceUp(QEvent::KeyRelease, Qt::Key_Space, Qt::NoModifier);
    QApplication::sendEvent(view, &spaceUp);
    expect(view->horizontalScrollBar()->value() == scroll - 60,
           QStringLiteral("按住空格拖动画布：滚动 %1 → %2")
               .arg(scroll)
               .arg(view->horizontalScrollBar()->value()));
    view->setTransform(zoom);
    for (int i = 0; i < 4; ++i) {
        page->editor()->undoStack()->undo();
    }
    settle();
}

void checkLineAttach(arp::canvas::PicturePage *page);

void checkElementDialog(StudioApp *app, StudioWindow *window) {
    arp::canvas::PicturePage *page =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    expect(page != nullptr, QStringLiteral("打开画面检查图元属性窗"));
    if (page == nullptr) {
        return;
    }
    settle();
    expect(noRightDock(window), QStringLiteral("右侧栏不显示图元属性，画布占满"));
    checkDeviceDialog(app, window, page);
    checkAnalogDialog(app, window, page);
    checkAnalogPhaseColor(app, page);
    checkDialogKinds(page);
    checkChartConfig(page);
    checkControlLink(page);
    checkWindings(page);
    checkDualNet(app, page);
    checkGauges(page);
    checkSignalTable(app, page);
    checkComposedTemplates(app, window, page);
    checkShortcuts(window, page);
    checkBulkDelete(page);
    checkLineAttach(page);
    checkFormatBar(window, page);
    checkCanvasMenu(page);
    window->editAction(EditAction::SelectAll)->trigger();
    settle();
}

/* 拖动和缩放时 QGraphicsView 只重画图元 boundingRect 盖住的地方；画出界的部分会留下拖影。
 * 每个图元（含选中框、端子、名称）在几种缩放比下单独画一遍，画出的像素都要落在 boundingRect 里。 */
void checkPaintBounds(StudioWindow *window) {
    arp::canvas::PicturePage *page =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    expect(page != nullptr, QStringLiteral("打开画面检查图元的绘制范围"));
    if (page == nullptr) {
        return;
    }
    QGraphicsScene *scene = page->findChild<QGraphicsView *>()->scene();
    window->editAction(EditAction::SelectAll)->trigger();
    settle();
    const qreal zooms[] = {0.3, 1.0, 3.6};
    QStringList outside;
    const QList<QGraphicsItem *> items = scene->items();
    for (int i = 0; i < items.size(); ++i) {
        QGraphicsItem *item = items.at(i);
        if (!item->isVisible() || (item->flags() & QGraphicsItem::ItemIgnoresTransformations)) {
            continue;
        }
        for (size_t z = 0; z < sizeof(zooms) / sizeof(zooms[0]); ++z) {
            const QTransform toDevice =
                item->sceneTransform() * QTransform::fromScale(zooms[z], zooms[z]);
            const QRect bounds = toDevice.mapRect(item->boundingRect()).toAlignedRect();
            const int margin = 40;
            QImage image(bounds.size() + QSize(margin * 2, margin * 2),
                         QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setTransform(toDevice *
                                 QTransform::fromTranslate(margin - bounds.left(), margin - bounds.top()));
            QStyleOptionGraphicsItem option;
            option.exposedRect = item->boundingRect();
            item->paint(&painter, &option, nullptr);
            painter.end();
            // QGraphicsView 重画时四周多留 2 像素给抗锯齿。
            const QRect allowed(margin - 2, margin - 2, bounds.width() + 4, bounds.height() + 4);
            int stray = 0;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    if (qAlpha(image.pixel(x, y)) > 0 && !allowed.contains(x, y)) {
                        ++stray;
                    }
                }
            }
            if (stray > 0) {
                outside << QStringLiteral("%1@%2:%3").arg(QLatin1String(typeid(*item).name()))
                               .arg(zooms[z]).arg(stray);
            }
        }
    }
    expect(outside.isEmpty(), QStringLiteral("图元画出了 boundingRect（会留拖影）：") +
                                  outside.join(QStringLiteral("，")));
    page->selectElements(QStringList());

}

void sendMouse(QGraphicsView *view, QEvent::Type type, const QPointF &scenePos, Qt::MouseButtons buttons) {
    const QPoint at = view->mapFromScene(scenePos);
    QMouseEvent event(type, at, view->viewport()->mapToGlobal(at),
                      type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, buttons, Qt::NoModifier);
    QApplication::sendEvent(view->viewport(), &event);
}

/* 工具栏画的直线像连线一样跟元件走（用户 2026-11-19）：选中直线有两个端点圆点；按住末端拖到断路器
 * 上端子附近松开，端点吸到端子上（一条撤销记录）；拖着断路器走，线的末端跟着走、首端不动；
 * 编辑数据算出来的端子位置和画面上的端子一致；整根线拖开后不再吸附。 */
void checkLineAttach(arp::canvas::PicturePage *page) {
    QGraphicsView *view = page->findChild<QGraphicsView *>();
    const QString breaker =
        page->insertSymbol(arp::symbols::SymbolKindBreaker, QString(), QPointF(1400.0, 1400.0));
    const QString line = page->insertShape(QStringLiteral("line"), QPointF(1300.0, 1300.0));
    settle();
    page->selectElements(QStringList() << line);
    settle();
    view->centerOn(QPointF(1380.0, 1380.0));
    settle();
    const auto element = [page](const QString &id) -> const arp::canvas::Element * {
        const QList<arp::canvas::Element> &all = page->document()->sceneData().elements();
        for (int i = 0; i < all.size(); ++i) {
            if (all.at(i).id == id) {
                return &all.at(i);
            }
        }
        return nullptr;
    };
    QList<QGraphicsItem *> ends;
    const QList<QGraphicsItem *> items = view->scene()->items();
    for (int i = 0; i < items.size(); ++i) {
        if (items.at(i)->type() == QGraphicsEllipseItem::Type &&
            (items.at(i)->flags() & QGraphicsItem::ItemIgnoresTransformations)) {
            ends << items.at(i);
        }
    }
    const arp::canvas::Element *cb = element(breaker);
    const arp::canvas::Element *ln = element(line);
    expect(cb != nullptr && ln != nullptr && ends.size() == 2,
           QStringLiteral("选中直线有两个端点圆点：%1 个").arg(ends.size()));
    if (cb == nullptr || ln == nullptr || ends.size() != 2) {
        return;
    }
    // 编辑数据算的端子位置与画面上图元的端子一致。
    QPointF portOnScene;
    for (int i = 0; i < items.size(); ++i) {
        const arp::canvas::NodeGraphicsItem *node =
            dynamic_cast<arp::canvas::NodeGraphicsItem *>(items.at(i));
        if (node != nullptr && node->elementId() == breaker) {
            portOnScene = node->portScenePos(0);
        }
    }
    const QPointF port = arp::canvas::elementTerminals(*cb).value(0);
    expect(QLineF(port, portOnScene).length() < 0.01,
           QStringLiteral("按数据算的端子位置和画面上的端子一致"));
    const QPointF tail = arp::canvas::lineVertices(*ln).last();
    QGraphicsItem *tailHandle =
        QLineF(ends.at(0)->pos(), tail).length() < QLineF(ends.at(1)->pos(), tail).length()
            ? ends.at(0)
            : ends.at(1);
    const int undoBefore = page->undoStack()->index();
    sendMouse(view, QEvent::MouseButtonPress, tailHandle->pos(), Qt::LeftButton);
    sendMouse(view, QEvent::MouseMove, port + QPointF(4.0, 3.0), Qt::LeftButton);
    sendMouse(view, QEvent::MouseButtonRelease, port + QPointF(4.0, 3.0), Qt::NoButton);
    settle();
    ln = element(line);
    const QPointF head = arp::canvas::lineVertices(*ln).first();
    expect(ln->endElementId == breaker && ln->endPort == 0 &&
               QLineF(arp::canvas::lineVertices(*ln).last(), port).length() < 0.01 &&
               page->undoStack()->index() == undoBefore + 1,
           QStringLiteral("末端拖到端子附近吸到断路器上端子，一条撤销记录"));

    // 拖断路器：线的末端跟着端子走，首端不动。
    page->selectElements(QStringList() << breaker);
    settle();
    const QPointF grab = page->elementRect(breaker).center();
    sendMouse(view, QEvent::MouseButtonPress, grab, Qt::LeftButton);
    sendMouse(view, QEvent::MouseMove, grab + QPointF(30.0, 20.0), Qt::LeftButton);
    settle();
    sendMouse(view, QEvent::MouseMove, grab + QPointF(60.0, 40.0), Qt::LeftButton);
    sendMouse(view, QEvent::MouseButtonRelease, grab + QPointF(60.0, 40.0), Qt::NoButton);
    settle();
    cb = element(breaker);
    ln = element(line);
    const QPointF moved = arp::canvas::elementTerminals(*cb).value(0);
    expect(QLineF(moved, port).length() > 20.0 && ln->endElementId == breaker &&
               QLineF(arp::canvas::lineVertices(*ln).last(), moved).length() < 0.01 &&
               QLineF(arp::canvas::lineVertices(*ln).first(), head).length() < 0.01,
           QStringLiteral("拖着断路器走，线的末端跟着端子走、首端不动"));

    // 整根线拖开：不再吸附。
    page->selectElements(QStringList() << line);
    settle();
    const QVector<QPointF> vertices = arp::canvas::lineVertices(*ln);
    const QPointF middle = (vertices.first() + vertices.last()) / 2.0;
    sendMouse(view, QEvent::MouseButtonPress, middle, Qt::LeftButton);
    sendMouse(view, QEvent::MouseMove, middle + QPointF(-40.0, -40.0), Qt::LeftButton);
    sendMouse(view, QEvent::MouseButtonRelease, middle + QPointF(-40.0, -40.0), Qt::NoButton);
    settle();
    ln = element(line);
    expect(ln->endElementId.isEmpty() &&
               QLineF(arp::canvas::lineVertices(*ln).last(), moved).length() > 20.0,
           QStringLiteral("整根线拖开后不再吸附"));
    while (page->undoStack()->index() > undoBefore - 2) {
        page->undoStack()->undo();
    }
    settle();
}

/* 控制点外框：八个不随缩放变化的控制点所在位置的外接矩形。 */
QRectF handleBox(QGraphicsScene *scene) {
    QPointF low;
    QPointF high;
    int count = 0;
    const QList<QGraphicsItem *> items = scene->items();
    for (int i = 0; i < items.size(); ++i) {
        if (items.at(i)->flags() & QGraphicsItem::ItemIgnoresTransformations) {
            const QPointF p = items.at(i)->pos();
            low = count == 0 ? p : QPointF(qMin(low.x(), p.x()), qMin(low.y(), p.y()));
            high = count == 0 ? p : QPointF(qMax(high.x(), p.x()), qMax(high.y(), p.y()));
            ++count;
        }
    }
    return count == 8 ? QRectF(low, high) : QRectF();
}

/* 鼠标点文字图元选中它；拖动选中的图元时八个控制点跟着走，不留在原处。 */
void checkPointerEditing(StudioWindow *window) {
    arp::canvas::PicturePage *page =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    QGraphicsView *view = page == nullptr ? nullptr : page->findChild<QGraphicsView *>();
    expect(view != nullptr, QStringLiteral("打开画面检查鼠标编辑"));
    if (view == nullptr) {
        return;
    }
    const QString text = page->insertShape(QStringLiteral("text"), QPointF(600.0, 600.0));
    settle();
    const QPointF textCenter = page->elementRect(text).center();
    page->selectElements(QStringList());
    sendMouse(view, QEvent::MouseButtonPress, textCenter, Qt::LeftButton);
    sendMouse(view, QEvent::MouseButtonRelease, textCenter, Qt::NoButton);
    settle();
    expect(page->selectedElements() == QStringList() << text, QStringLiteral("点文字图元选中它"));

    // 字比框大：缺省框 100x24，换成长文字、大字号后，出框的字也点得中，外框跟着变大。
    page->editor()->edit(QStringLiteral("改文字"), [text](arp::canvas::SceneData &d) -> int {
        for (int i = 0; i < d.elements().size(); ++i) {
            if (d.elements().at(i).id == text) {
                d.elements()[i].label = QStringLiteral("一段比文字框长得多的说明文字");
                d.elements()[i].style.fontPointSize = 20;
                return 1;
            }
        }
        return 0;
    });
    settle();
    const QRectF grown = page->elementRect(text);
    expect(grown.width() > 200.0 && grown.height() > 24.0,
           QStringLiteral("文字框包住整段字：%1x%2").arg(grown.width()).arg(grown.height()));
    const QPointF tail(grown.right() - 6.0, grown.center().y());
    page->selectElements(QStringList());
    sendMouse(view, QEvent::MouseButtonPress, tail, Qt::LeftButton);
    sendMouse(view, QEvent::MouseButtonRelease, tail, Qt::NoButton);
    settle();
    expect(page->selectedElements() == QStringList() << text, QStringLiteral("点出框的字也选中文字图元"));

    // 名称框里没有字的空白不算图元：「844」很短，名称框（图形右边 4 起、宽 96）右端是空的。
    const QString breaker = firstOfKind(page, arp::symbols::SymbolKindBreaker);
    const QList<QGraphicsItem *> all = view->scene()->items();
    arp::canvas::NodeGraphicsItem *node = nullptr;
    for (int i = 0; i < all.size() && node == nullptr; ++i) {
        arp::canvas::NodeGraphicsItem *candidate = dynamic_cast<arp::canvas::NodeGraphicsItem *>(all.at(i));
        if (candidate != nullptr && candidate->elementId() == breaker) {
            node = candidate;
        }
    }
    expect(node != nullptr, QStringLiteral("找到断路器图元"));
    if (node != nullptr) {
        const QRectF symbol = node->symbolRect();
        expect(node->shape().contains(symbol.center()) &&
                   !node->shape().contains(QPointF(symbol.right() + 4.0 + 94.0, symbol.center().y())),
               QStringLiteral("断路器的命中范围是图形和名称的字，不含名称框右端的空白"));
    }

    page->selectElements(QStringList() << breaker);
    settle();
    const QRectF start = page->elementRect(breaker);
    const QPointF grip = start.center();
    sendMouse(view, QEvent::MouseButtonPress, grip, Qt::LeftButton);
    for (int step = 1; step <= 4; ++step) {
        sendMouse(view, QEvent::MouseMove, grip + QPointF(step * 10.0, step * 5.0), Qt::LeftButton);
    }
    const QRectF moved = page->elementRect(breaker);
    const QRectF handles = handleBox(view->scene());
    expect(moved.topLeft() != start.topLeft() && !handles.isNull() &&
               QLineF(handles.topLeft(), moved.topLeft()).length() < 0.5 &&
               QLineF(handles.bottomRight(), moved.bottomRight()).length() < 0.5,
           QStringLiteral("拖动中控制点跟着图元走"));
    sendMouse(view, QEvent::MouseButtonRelease, grip + QPointF(40.0, 20.0), Qt::NoButton);
    settle();
    expect(page->isModified(), QStringLiteral("拖动后画面有修改"));
    window->undoAction()->trigger();
    settle();
}

const arp::canvas::Element *elementOf(arp::canvas::PicturePage *page, const QString &id) {
    const QList<arp::canvas::Element> &elements = page->document()->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements.at(i).id == id) {
            return &elements.at(i);
        }
    }
    return nullptr;
}

void dragTo(QGraphicsView *view, const QPointF &from, const QPointF &to) {
    sendMouse(view, QEvent::MouseButtonPress, from, Qt::LeftButton);
    for (int step = 1; step <= 4; ++step) {
        sendMouse(view, QEvent::MouseMove, from + (to - from) * step / 4.0, Qt::LeftButton);
    }
    sendMouse(view, QEvent::MouseButtonRelease, to, Qt::NoButton);
    settle();
}

/* 名称标注与图元分开（sld-style 第 6 节）：单独拖动名称记下偏移、图元不动；拖动图元名称跟着走；
 * 双击名称弹出文字属性窗（模态），改字号和隐藏是一条可撤销的命令；运行画面按保存的位置画。 */
void checkNameLabels(StudioWindow *window) {
    arp::canvas::PicturePage *page =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    QGraphicsView *view = page == nullptr ? nullptr : page->findChild<QGraphicsView *>();
    arp::canvas::WiringScene *scene =
        view == nullptr ? nullptr : qobject_cast<arp::canvas::WiringScene *>(view->scene());
    expect(scene != nullptr, QStringLiteral("打开画面检查名称标注"));
    if (scene == nullptr) {
        return;
    }
    QUndoStack *undo = page->editor()->undoStack();
    const int undoAt = undo->index();
    const QString breaker = firstOfKind(page, arp::symbols::SymbolKindBreaker);
    page->selectElements(QStringList());
    settle();
    arp::canvas::NameLabelItem *label = scene->nameLabelOf(breaker);
    expect(label != nullptr && label->nameShown(), QStringLiteral("断路器带名称标注"));
    if (label == nullptr) {
        return;
    }
    const QPointF nodeAt = label->node()->pos();
    const QPointF grip = label->mapToScene(label->nameRect().center());
    dragTo(view, grip, grip + QPointF(37.0, -23.0));
    const arp::canvas::Element *element = elementOf(page, breaker);
    const QPointF offset =
        element == nullptr ? QPointF() : QPointF(element->nameLabel.dx, element->nameLabel.dy);
    label = scene->nameLabelOf(breaker);
    expect(element != nullptr && element->nameLabel.placed && label != nullptr &&
               QLineF(label->pos(), label->node()->pos() + offset).length() < 0.01 &&
               QLineF(label->node()->pos(), nodeAt).length() < 0.01 && page->isModified(),
           QStringLiteral("单独拖动名称：记下偏移，图元不动"));

    page->selectElements(QStringList() << breaker);
    settle();
    const QPointF center = page->elementRect(breaker).center();
    dragTo(view, center, center + QPointF(60.0, 40.0));
    label = scene->nameLabelOf(breaker);
    expect(label != nullptr && label->node()->pos() != nodeAt &&
               QLineF(label->pos(), label->node()->pos() + offset).length() < 0.01,
           QStringLiteral("拖动图元名称跟着走"));

    page->selectElements(QStringList());
    settle();
    const QPointF nameAt = label->mapToScene(label->nameRect().center());
    const auto openByDoubleClick = [scene, page, nameAt]() -> QDialog * {
        QGraphicsSceneMouseEvent twice(QEvent::GraphicsSceneMouseDoubleClick);
        twice.setScenePos(nameAt);
        twice.setButton(Qt::LeftButton);
        twice.setButtons(Qt::LeftButton);
        QApplication::sendEvent(scene, &twice);
        settle();
        QDialog *opened = page->findChild<QDialog *>(QStringLiteral("label.dialog"));
        return opened != nullptr && opened->isVisible() ? opened : nullptr;
    };
    QDialog *dialog = openByDoubleClick();
    expect(dialog != nullptr && dialog->isModal(),
           QStringLiteral("双击名称弹出文字属性窗（模态）"));
    QDialogButtonBox *untouched =
        dialog == nullptr ? nullptr : dialog->findChild<QDialogButtonBox *>();
    const int unchangedAt = undo->index();
    if (untouched != nullptr) {
        untouched->button(QDialogButtonBox::Ok)->click();
        settle();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    expect(undo->index() == unchangedAt, QStringLiteral("文字属性窗没改什么就确定，不入撤销栈"));
    dialog = openByDoubleClick();
    QSpinBox *size =
        dialog == nullptr ? nullptr : dialog->findChild<QSpinBox *>(QStringLiteral("label.size"));
    QCheckBox *hidden = dialog == nullptr
                            ? nullptr
                            : dialog->findChild<QCheckBox *>(QStringLiteral("label.hidden"));
    QDialogButtonBox *buttons =
        dialog == nullptr ? nullptr : dialog->findChild<QDialogButtonBox *>();
    if (size == nullptr || hidden == nullptr || buttons == nullptr) {
        expect(false, QStringLiteral("文字属性窗有字号、隐藏和确定"));
        return;
    }
    expect(size->value() == 14 && !hidden->isChecked(),
           QStringLiteral("文字属性窗按缺省 14 磅、显示"));
    size->setValue(20);
    hidden->setChecked(true);
    const int before = undo->index();
    buttons->button(QDialogButtonBox::Ok)->click();
    settle();
    element = elementOf(page, breaker);
    expect(element != nullptr && element->nameLabel.styled &&
               element->nameLabel.fontPointSize == 20 && element->nameLabel.hidden &&
               undo->index() == before + 1,
           QStringLiteral("文字属性改字号、隐藏是一条命令"));
    label = scene->nameLabelOf(breaker);
    expect(label != nullptr && label->nameFaded(),
           QStringLiteral("隐藏的名称在编辑画面上淡淡地画"));

    // 运行画面按保存的位置画，隐藏的不画。
    arp::canvas::Document runtimeDoc;
    runtimeDoc.sceneData() = page->document()->sceneData();
    arp::canvas::WiringScene runtime;
    runtime.setRuntimeLook(true);
    runtime.setDocument(&runtimeDoc);
    arp::canvas::NameLabelItem *shown = runtime.nameLabelOf(breaker);
    expect(shown != nullptr &&
               QLineF(shown->pos(), shown->node()->pos() + offset).length() < 0.01 &&
               !shown->nameShown(),
           QStringLiteral("运行画面按保存的位置画名称，隐藏的不画"));

    undo->undo();
    settle();
    element = elementOf(page, breaker);
    expect(element != nullptr && !element->nameLabel.styled && !element->nameLabel.hidden,
           QStringLiteral("撤销文字属性"));
    undo->setIndex(undoAt);
    settle();
}

/* 图元库是「设备」页签的全部内容：按符号组分段，每个图元一格预览图；段标题占一整行，
 * 图元格一行排几个；搜索按名称筛；格子拖出去的数据放到画面上生成对应的图元。 */
void checkAnnunciatorRelink(StudioApp *app, arp::canvas::PicturePage *page,
                            const QString &tileId, const QString &firstLabel);

void checkSymbolPalette(StudioApp *app, StudioWindow *window) {
    for (int i = 0; i < window->sectionCount(); ++i) {
        if (window->sectionTitle(i) == QStringLiteral("图形组态")) {
            window->navigator()->setCurrentIndex(i);
        }
    }
    QTabWidget *tabs = window->findChild<QTabWidget *>(QStringLiteral("nav.graphics"));
    QListWidget *list = window->findChild<QListWidget *>(QStringLiteral("nav.symbols.list"));
    int equipTab = -1;
    for (int t = 0; tabs != nullptr && t < tabs->count(); ++t) {
        if (tabs->tabText(t) == QStringLiteral("设备")) {
            equipTab = t;
        }
    }
    expect(tabs != nullptr && list != nullptr && equipTab >= 0 &&
               tabs->widget(equipTab)->isAncestorOf(list) &&
               tabs->widget(equipTab)->objectName() == QStringLiteral("nav.symbols") &&
               tabs->widget(equipTab)->findChild<QTreeWidget *>() == nullptr,
           QStringLiteral("设备页签只放图元库，没有设备树"));
    if (tabs == nullptr || list == nullptr || equipTab < 0) {
        return;
    }
    tabs->setCurrentIndex(equipTab);
    settle();
    int headers = 0;
    int tiles = 0;
    QStringList blank;
    QListWidgetItem *firstHeader = nullptr;
    QListWidgetItem *breaker = nullptr;
    QList<QImage> previews;
    for (int i = 0; i < list->count(); ++i) {
        QListWidgetItem *item = list->item(i);
        if (!(item->flags() & Qt::ItemIsDragEnabled)) {
            ++headers;
            firstHeader = firstHeader == nullptr ? item : firstHeader;
            continue;
        }
        ++tiles;
        if (item->text() == QStringLiteral("断路器")) {
            breaker = item;
        }
        const QImage image = item->icon().pixmap(QSize(48, 48)).toImage();
        int inked = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                inked += qAlpha(image.pixel(x, y)) > 64 ? 1 : 0;
            }
        }
        if (inked < 20) {
            blank << item->text();
        }
        if (!previews.contains(image)) {
            previews.append(image);
        }
    }
    expect(headers >= 4 && tiles >= 20, QStringLiteral("图元库有 %1 段、%2 个图元").arg(headers).arg(tiles));
    expect(blank.isEmpty(), QStringLiteral("每个图元格都有预览图，空的：") + blank.join(QStringLiteral("、")));
    expect(previews.size() * 10 >= tiles * 9, QStringLiteral("预览图各不相同"));
    expect(firstHeader != nullptr && firstHeader->text() == QStringLiteral("一次设备"),
           QStringLiteral("第一段是「一次设备」"));
    if (firstHeader != nullptr && list->count() > 3) {
        const QRect head = list->visualItemRect(firstHeader);
        const QRect a = list->visualItemRect(list->item(1));
        const QRect b = list->visualItemRect(list->item(2));
        expect(head.width() * 2 > list->viewport()->width() && a.top() > head.top() && a.top() == b.top() &&
                   b.left() > a.left(),
               QStringLiteral("段标题占一行，图元格横着排"));
    }
    expect(breaker != nullptr, QStringLiteral("图元库里有断路器"));
    if (breaker == nullptr) {
        return;
    }
    QMimeData *mime = list->model()->mimeData(QModelIndexList() << list->model()->index(list->row(breaker), 0));
    const QByteArray data = mime == nullptr ? QByteArray() : mime->data(QLatin1String(kSymbolMimeType));
    delete mime;
    expect(data == QByteArray::number(arp::symbols::SymbolKindBreaker) + "|" +
                       QStringLiteral("断路器").toUtf8() + "|35",
           QStringLiteral("拖出断路器的数据是「GRAID|名称|电压等级」（缺省 35kV）：") +
               QString::fromUtf8(data));

    QLineEdit *search = window->findChild<QLineEdit *>(QStringLiteral("nav.symbols.search"));
    if (search != nullptr) {
        search->setText(QStringLiteral("断路器"));
        int shown = 0;
        for (int i = 0; i < list->count(); ++i) {
            shown += list->item(i)->isHidden() ? 0 : 1;
        }
        expect(shown == 3 && !breaker->isHidden(),
               QStringLiteral("搜索「断路器」只剩竖向、横向两种和它们的段标题"));
        search->clear();
    }

    arp::canvas::PicturePage *page =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    if (page != nullptr) {
        const int before = page->document()->sceneData().elements().size();
        expect(page->dropData(QLatin1String(kSymbolMimeType), data, QPointF(700.0, 700.0),
                              QString()) &&
                   page->document()->sceneData().elements().size() == before + 1 &&
                   page->document()->sceneData().elements().last().graId ==
                       arp::symbols::SymbolKindBreaker &&
                   page->document()->sceneData().elements().last().voltageKv == 35.0,
               QStringLiteral("从图元库拖断路器到画面上，带上 35kV"));
        expect(page->document()->sceneData().elements().last().label == QStringLiteral("断路器"),
               QStringLiteral("断路器从图元库拖出来带名称"));
        window->undoAction()->trigger();
        settle();
        // 光字牌（以及信号灯、压板）从图元库拖出来不带名称；把遥信拖上去，关联并写成信号描述，
        // 一次撤销把关联和描述一起撤掉（用户 2026-11-17）。
        const QByteArray tile = QByteArray::number(arp::symbols::SymbolKindAnnunciatorPanel) + "|" +
                                QStringLiteral("光字牌").toUtf8() + "|0";
        expect(page->dropData(QLatin1String(kSymbolMimeType), tile, QPointF(760.0, 700.0), QString()) &&
                   page->document()->sceneData().elements().last().label.isEmpty(),
               QStringLiteral("光字牌从图元库拖出来不带名称"));
        const QString tileId = page->document()->sceneData().elements().last().id;
        expect(page->dropData(QLatin1String(kSignalMimeType),
                              signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("1")), QPointF(), tileId),
               QStringLiteral("遥信拖到光字牌上关联"));
        const arp::canvas::SceneData &scene = page->document()->sceneData();
        QString label;
        for (int i = 0; i < scene.elements().size(); ++i) {
            if (scene.elements().at(i).id == tileId) {
                label = scene.elements().at(i).label;
            }
        }
        const arp::canvas::PointBinding *bound = scene.bindingForElement(tileId);
        expect(bound != nullptr && !label.isEmpty() && label == bound->signalName,
               QStringLiteral("光字牌写成关联遥信的描述：") + label);
        checkAnnunciatorRelink(app, page, tileId, label);
        window->undoAction()->trigger();
        settle();
        label.clear();
        for (int i = 0; i < scene.elements().size(); ++i) {
            if (scene.elements().at(i).id == tileId) {
                label = scene.elements().at(i).label;
            }
        }
        expect(scene.bindingForElement(tileId) == nullptr && label.isEmpty(),
               QStringLiteral("一次撤销把关联和描述一起撤掉"));
        window->undoAction()->trigger();
        settle();
    }
}

/* 光字牌重新关联（用户 2026-11-23「光字牌也是拖动时将描述展示在光字牌」）：已有名称的光字牌再拖一个
 * 遥信上去，名称换成新信号的描述，一次撤销回到原来的关联和名称；字写在牌面里；属性窗里选点名称
 * 也跟着换。 */
void checkAnnunciatorRelink(StudioApp *app, arp::canvas::PicturePage *page,
                            const QString &tileId, const QString &firstLabel) {
    // 光字牌的字和牌子一体（用户 2026-11-25「光字牌元件拖动信号关联应该将文字与元件合并避免后期移动
    // 导致的错位」）：字不能单独选中、拖开；以前单独挪开过的字，拖遥信关联时收回牌面。
    page->editor()->edit(QStringLiteral("自检挪开光字牌的字"),
                         [tileId](arp::canvas::SceneData &d) -> int {
                             for (int i = 0; i < d.elements().size(); ++i) {
                                 if (d.elements().at(i).id == tileId) {
                                     d.elements()[i].nameLabel.placed = true;
                                     d.elements()[i].nameLabel.dx = 200.0;
                                     return 1;
                                 }
                             }
                             return 0;
                         });
    settle();
    page->dropData(QLatin1String(kSignalMimeType),
                   signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("2")), QPointF(),
                   tileId);
    settle();
    {
        const arp::canvas::Element *merged = elementById(page, tileId);
        arp::canvas::WiringScene *scene = page->findChild<arp::canvas::WiringScene *>();
        arp::canvas::NameLabelItem *name = scene != nullptr ? scene->nameLabelOf(tileId) : nullptr;
        expect(merged != nullptr && !merged->nameLabel.placed && name != nullptr &&
                   name->mergedWithSymbol() && !(name->flags() & QGraphicsItem::ItemIsMovable) &&
                   !(name->flags() & QGraphicsItem::ItemIsSelectable) &&
                   name->acceptedMouseButtons() == Qt::NoButton &&
                   page->elementRect(tileId).contains(name->mapRectToScene(name->nameRect())),
               QStringLiteral("光字牌拖遥信关联：字合回牌面，不能单独选中、拖开"));
    }
    page->editor()->undoStack()->undo();
    page->editor()->undoStack()->undo();
    settle();
    expect(page->dropData(QLatin1String(kSignalMimeType),
                          signalMimeData(QStringLiteral("RTDIGITAL"), QStringLiteral("2")),
                          QPointF(), tileId),
           QStringLiteral("已关联的光字牌再拖一个遥信上去"));
    settle();
    const arp::canvas::Element *tile = elementById(page, tileId);
    const arp::canvas::PointBinding *bound = page->document()->sceneData().bindingForElement(tileId);
    expect(tile != nullptr && bound != nullptr && bound->signalId == 2 &&
               tile->label == bound->signalName && tile->label != firstLabel,
           QStringLiteral("光字牌名称换成新遥信的描述：") +
               (tile != nullptr ? tile->label : QString()));
    arp::canvas::WiringScene *scene = page->findChild<arp::canvas::WiringScene *>();
    arp::canvas::NameLabelItem *name = scene != nullptr ? scene->nameLabelOf(tileId) : nullptr;
    const QRectF board = page->elementRect(tileId);
    const QRectF text =
        name != nullptr ? name->mapRectToScene(name->nameRect()) : QRectF();
    expect(name != nullptr && name->nameShown() && tile != nullptr && name->text() == tile->label &&
               board.contains(text) && !text.isEmpty(),
           QStringLiteral("光字牌的描述写在牌面里：牌子 %1×%2，字框 %3×%4")
               .arg(board.width())
               .arg(board.height())
               .arg(text.width())
               .arg(text.height()));
    page->editor()->undoStack()->undo();
    settle();
    tile = elementById(page, tileId);
    bound = page->document()->sceneData().bindingForElement(tileId);
    expect(tile != nullptr && bound != nullptr && bound->signalId == 1 && tile->label == firstLabel,
           QStringLiteral("一次撤销回到原来的关联和名称"));

    QDialog *dialog = openElementDialog(page, tileId);
    QLineEdit *field =
        dialog != nullptr ? dialog->findChild<QLineEdit *>(QStringLiteral("device.name")) : nullptr;
    if (dialog != nullptr && field != nullptr) {
        pickInDialog(dialog, "link.connect", QStringLiteral("遥信"), 3);
    }
    StudioStore *store = app->store();
    const int row = store->findRow(QStringLiteral("RTDIGITAL"), QStringLiteral("YXSIGNALID"),
                                   QStringLiteral("3"));
    const QString third =
        row < 0 ? QString()
                : store->cell(QStringLiteral("RTDIGITAL"), row, QStringLiteral("YXSIGNALNAME"));
    expect(field != nullptr && !third.isEmpty() && field->text() == third,
           QStringLiteral("属性窗里给光字牌选遥信，名称跟着换成信号描述：") +
               (field != nullptr ? field->text() : QString()));
    closeDialog(dialog);
}

/* 接线图的导入、导出（入口在图形页签的右键菜单）：导出的文件导入后是一幅新画面，图元一个不少；
 * 不是接线图文件的拒绝导入，画面清单不变。 */
void checkPictureFiles(StudioApp *app) {
    arp::canvas::PictureRepository *repository = arp::canvas::PictureRepository::of(app->context());
    QTemporaryDir dir;
    const QString file = dir.filePath(QStringLiteral("主接线图.arppic"));
    QString error;
    expect(repository->exportToFile(1, file, &error), QStringLiteral("导出接线图：") + error);
    const int before = repository->pictures().size();
    qint64 imported = 0;
    expect(repository->importFromFile(file, 1, &imported, &error) && imported > 1,
           QStringLiteral("导入接线图：") + error);
    expect(repository->pictures().size() == before + 1 &&
               repository->entry(imported).name == repository->entry(1).name,
           QStringLiteral("导入后多一幅同名画面"));
    arp::canvas::Document original;
    arp::canvas::Document copy;
    expect(repository->load(1, &original, &error) && repository->load(imported, &copy, &error) &&
               copy.sceneData().elements().size() == original.sceneData().elements().size() &&
               copy.sceneData().wires().size() == original.sceneData().wires().size(),
           QStringLiteral("导入的画面图元、连线与原画面一致：") + error);

    const QString junk = dir.filePath(QStringLiteral("junk.arppic"));
    QFile out(junk);
    expect(out.open(QIODevice::WriteOnly) && out.write("not a picture") > 0,
           QStringLiteral("写坏文件"));
    out.close();
    expect(!repository->importFromFile(junk, 1, &imported, &error) && !error.isEmpty() &&
               repository->pictures().size() == before + 1,
           QStringLiteral("不是接线图文件的拒绝导入"));
}

void checkCommUndoAndLegacyMount(StudioApp *app, StudioWindow *window) {
    StudioStore *store = app->store();
    const QString portsTable = QStringLiteral("CFGCOMMPORT");
    QString portId;
    int portRow = -1;
    for (int r = 0; r < store->rowCount(portsTable); ++r) {
        if (store->cell(portsTable, r, QStringLiteral("PORTUSAGE")) != QLatin1String("0") &&
            !store->cell(portsTable, r, QStringLiteral("SECTID")).trimmed().isEmpty()) {
            portRow = r;
            portId = store->primaryKeyOf(portsTable, r);
            break;
        }
    }
    expect(portRow >= 0 && !portId.isEmpty(), QStringLiteral("示例库里有板卡上的采集口"));
    if (portRow < 0) {
        return;
    }

    // 1. 老库挂接规则：PORTLOGICID 为空，只按 (NODEALIAID, SECTID, MAINPORTINSECTID) 挂接的装置应显示在端口页里。
    const QString unitsTable = QStringLiteral("RTUNITINFO");
    const TableDef *unitDef = findTable(unitsTable);
    expect(unitDef != nullptr, QStringLiteral("有 RTUNITINFO 表定义"));
    if (unitDef == nullptr) {
        return;
    }
    const QString legacyUnitId = store->suggestId(unitsTable);
    RecordRow legacyRow = store->blankRow(unitsTable);
    legacyRow[unitDef->indexOf(QStringLiteral("UNITID"))] = legacyUnitId;
    legacyRow[unitDef->indexOf(QStringLiteral("UNITNAME"))] = QStringLiteral("老库挂接装置");
    legacyRow[unitDef->indexOf(QStringLiteral("PORTLOGICID"))] = QString();
    legacyRow[unitDef->indexOf(QStringLiteral("NODEALIAID"))] =
        store->cell(portsTable, portRow, QStringLiteral("NODEALIAID"));
    legacyRow[unitDef->indexOf(QStringLiteral("SECTID"))] =
        store->cell(portsTable, portRow, QStringLiteral("SECTID"));
    legacyRow[unitDef->indexOf(QStringLiteral("MAINPORTINSECTID"))] =
        store->cell(portsTable, portRow, QStringLiteral("PORTINSECTID"));
    legacyRow[unitDef->indexOf(QStringLiteral("SITEID"))] =
        store->cell(portsTable, portRow, QStringLiteral("SITEID"));
    QString error;
    expect(store->insertRow(unitsTable, legacyRow, &error),
           QStringLiteral("插入老库挂接装置：") + error);

    RecordPage *portPage =
        qobject_cast<RecordPage *>(window->openPage(QStringLiteral("comm.port:") + portId));
    expect(portPage != nullptr && !portPage->grids().isEmpty(), QStringLiteral("打开采集端口页"));
    if (portPage != nullptr && !portPage->grids().isEmpty()) {
        RecordGrid *unitGrid = portPage->grids().first();
        expect(unitGrid->buffer()->table() == unitsTable &&
                   unitGrid->buffer()->findKey(legacyUnitId) >= 0,
               QStringLiteral("端口页装置表显示按 (NODEALIAID, SECTID, MAINPORTINSECTID) 挂接的老库装置"));

        // 2. 规约参数严格按实际规约展示：COM1（IEC 103）只展示 IEC 103 轮询/调度参数，不出现 IEC 104 或 Modbus 项，
        //    且装置工具栏隐藏 Modbus「规约解析配置…」动作。
        QLineEdit *respEdit =
            portPage->findChild<QLineEdit *>(QStringLiteral("comm.param.RESPONSETIMEOUT"));
        QAction *com1ModbusAct =
            portPage->recordToolBar() != nullptr
                ? portPage->recordToolBar()->findChild<QAction *>(
                      QStringLiteral("comm.port.unitModbusRules"))
                : nullptr;
        expect(respEdit != nullptr && respEdit->isEnabled() &&
                   portPage->findChild<QLineEdit *>(QStringLiteral("comm.param.GIPERIOD")) ==
                       nullptr &&
                   portPage->findChild<QComboBox *>(
                       QStringLiteral("comm.param.MODBUSBYTEORDER")) == nullptr &&
                   com1ModbusAct != nullptr && !com1ModbusAct->isVisible(),
               QStringLiteral("IEC 103 端口只显示 IEC 103 规约参数且隐藏 Modbus 解析入口"));

        // 通讯组态撤销栈接入外框「编辑 → 撤销/重做」：在规约参数页签修改后直接经外框撤销、重做。
        if (respEdit != nullptr) {
            const QString oldText = respEdit->text();
            const QString oldResInfo = store->cell(portsTable, portRow, QStringLiteral("RESINFO"));
            respEdit->setText(QStringLiteral("1500"));
            emit respEdit->editingFinished();
            settle();
            expect(store->cell(portsTable, portRow, QStringLiteral("RESINFO"))
                       .contains(QStringLiteral("RESPONSETIMEOUT=1500")) &&
                       window->undoAction()->isEnabled(),
                   QStringLiteral("修改规约参数后外框「撤销」可用"));
            window->undoAction()->trigger();
            settle();
            expect(store->cell(portsTable, portRow, QStringLiteral("RESINFO")) == oldResInfo &&
                       respEdit->text() == oldText,
                   QStringLiteral("外框「撤销」撤回通讯组态规约参数修改"));
            window->redoAction()->trigger();
            settle();
            expect(store->cell(portsTable, portRow, QStringLiteral("RESINFO"))
                       .contains(QStringLiteral("RESPONSETIMEOUT=1500")) &&
                       respEdit->text() == QStringLiteral("1500"),
                   QStringLiteral("外框「重做」恢复通讯组态规约参数修改"));
            window->undoAction()->trigger();
            settle();
            expect(store->cell(portsTable, portRow, QStringLiteral("RESINFO")) == oldResInfo &&
                       window->redoAction()->isEnabled(),
                   QStringLiteral("再次撤销后恢复原值且可重做"));
        }
    }

    // 3. ETH2（IEC 104 采集口）与 ETH3（IEC 104 监控口）各显示对应方向的 IEC 104 参数，并在切换规约时动态切换面板。
    RecordPage *iec104Acq =
        qobject_cast<RecordPage *>(window->openPage(QStringLiteral("comm.port:2")));
    RecordPage *iec104Mon =
        qobject_cast<RecordPage *>(window->openPage(QStringLiteral("comm.port:3")));
    QComboBox *isoCombo =
        iec104Acq != nullptr
            ? iec104Acq->findChild<QComboBox *>(QStringLiteral("comm.param.ISOLATION"))
            : nullptr;
    QComboBox *timeCombo =
        iec104Acq != nullptr
            ? iec104Acq->findChild<QComboBox *>(QStringLiteral("comm.param.CP56TIMEBASE"))
            : nullptr;
    QComboBox *spTypeCombo =
        iec104Acq != nullptr
            ? iec104Acq->findChild<QComboBox *>(QStringLiteral("comm.param.SETPOINTTYPE"))
            : nullptr;
    QComboBox *spSboCombo =
        iec104Acq != nullptr
            ? iec104Acq->findChild<QComboBox *>(QStringLiteral("comm.param.SETPOINTSBO"))
            : nullptr;
    expect(iec104Acq != nullptr && isoCombo != nullptr && timeCombo != nullptr &&
               spTypeCombo != nullptr && spSboCombo != nullptr &&
               iec104Acq->findChild<QLineEdit *>(QStringLiteral("comm.param.GIPERIOD")) !=
                   nullptr &&
               iec104Acq->findChild<QComboBox *>(
                   QStringLiteral("comm.param.MODBUSBYTEORDER")) == nullptr &&
               iec104Acq->findChild<QLineEdit *>(QStringLiteral("comm.param.YXADDRBASE")) ==
                   nullptr,
           QStringLiteral("IEC 104 采集口隔离方式与时标基准均改为下拉框且只显示采集参数"));
    expect(iec104Mon != nullptr &&
               iec104Mon->findChild<QComboBox *>(QStringLiteral("comm.param.ISOLATION")) !=
                   nullptr &&
               iec104Mon->findChild<QComboBox *>(QStringLiteral("comm.param.CP56TIMEBASE")) !=
                   nullptr &&
               iec104Mon->findChild<QComboBox *>(QStringLiteral("comm.param.SBFLAG")) != nullptr &&
               iec104Mon->findChild<QComboBox *>(QStringLiteral("comm.param.REQUIRESWITCHSBO")) !=
                   nullptr &&
               iec104Mon->findChild<QLineEdit *>(QStringLiteral("comm.param.YXADDRBASE")) !=
                   nullptr &&
               iec104Mon->findChild<QLineEdit *>(QStringLiteral("comm.param.GIPERIOD")) ==
                   nullptr &&
               iec104Mon->findChild<QComboBox *>(
                   QStringLiteral("comm.param.MODBUSBYTEORDER")) == nullptr,
           QStringLiteral("IEC 104 监控口隔离方式、时标基准、置数透传与遥控先选后执均改为下拉框"));
    if (isoCombo != nullptr && timeCombo != nullptr) {
        const int port2Row = store->findRow(portsTable, QStringLiteral("PORTID"), QStringLiteral("2"));
        const QString oldRes2 = store->cell(portsTable, port2Row, QStringLiteral("RESINFO"));
        const int fwdIdx = isoCombo->findData(QStringLiteral("FORWARD"));
        const int locIdx = timeCombo->findData(QStringLiteral("LOCAL"));
        expect(fwdIdx >= 0 && locIdx >= 0, QStringLiteral("隔离与时标下拉包含 FORWARD 与 LOCAL 选项"));
        isoCombo->setCurrentIndex(fwdIdx);
        timeCombo->setCurrentIndex(locIdx);
        settle();
        const QString updatedRes2 = store->cell(portsTable, port2Row, QStringLiteral("RESINFO"));
        expect(updatedRes2.contains(QStringLiteral("ISOLATION=FORWARD")) &&
                   updatedRes2.contains(QStringLiteral("CP56TIMEBASE=LOCAL")),
               QStringLiteral("选择隔离与时标下拉项自动写回 RESINFO"));
        window->undoAction()->trigger();
        window->undoAction()->trigger();
        settle();
        expect(store->cell(portsTable, port2Row, QStringLiteral("RESINFO")) == oldRes2,
               QStringLiteral("外框撤销可回退隔离与时标下拉修改"));
    }
    if (iec104Acq != nullptr && !iec104Acq->forms().isEmpty()) {
        RecordBuffer *pBuf = iec104Acq->forms().first()->buffer();
        const int pCol = pBuf->definition()->indexOf(QStringLiteral("PORTPROTOCOLID"));
        QAction *eth2ModbusAct =
            iec104Acq->recordToolBar() != nullptr
                ? iec104Acq->recordToolBar()->findChild<QAction *>(
                      QStringLiteral("comm.port.unitModbusRules"))
                : nullptr;
        if (pCol >= 0 && pBuf->count() > 0) {
            // 切换为 Modbus TCP（PROTOCOLID = 4）-> 立即切换为 Modbus 参数（字节序/类型/功能码/块读均为下拉）并显示「规约解析配置…」
            iec104Acq->undoStack()->push(
                RecordBuffer::makeSetCell(pBuf, 0, pCol, QStringLiteral("4")));
            settle();
            expect(iec104Acq->findChild<QComboBox *>(
                       QStringLiteral("comm.param.MODBUSBYTEORDER")) != nullptr &&
                       iec104Acq->findChild<QComboBox *>(
                           QStringLiteral("comm.param.MODBUSAITYPE")) != nullptr &&
                       iec104Acq->findChild<QComboBox *>(
                           QStringLiteral("comm.param.MODBUSDIFC")) != nullptr &&
                       iec104Acq->findChild<QComboBox *>(
                           QStringLiteral("comm.param.MODBUSAIFC")) != nullptr &&
                       iec104Acq->findChild<QComboBox *>(
                           QStringLiteral("comm.param.MODBUSBLOCKREAD")) != nullptr &&
                       iec104Acq->findChild<QLineEdit *>(QStringLiteral("comm.param.GIPERIOD")) ==
                           nullptr &&
                       eth2ModbusAct != nullptr && eth2ModbusAct->isVisible(),
                   QStringLiteral("端口规约切为 Modbus 时动态切换 Modbus 下拉参数并显示规约解析配置入口"));

            // 切换为 IEC 61850（PROTOCOLID = 61850）-> 立即切换为 61850 MMS 参数并隐藏 Modbus 解析入口
            iec104Acq->undoStack()->push(
                RecordBuffer::makeSetCell(pBuf, 0, pCol, QStringLiteral("61850")));
            settle();
            expect(iec104Acq->findChild<QLineEdit *>(QStringLiteral("comm.param.ARCBNO")) !=
                       nullptr &&
                       iec104Acq->findChild<QComboBox *>(
                           QStringLiteral("comm.param.AWAITCMDTERM")) != nullptr &&
                       iec104Acq->findChild<QComboBox *>(
                           QStringLiteral("comm.param.MODBUSBYTEORDER")) == nullptr &&
                       eth2ModbusAct != nullptr && !eth2ModbusAct->isVisible(),
                   QStringLiteral("端口规约切为 IEC 61850 时动态切换 MMS 参数并隐藏 Modbus 解析入口"));

            iec104Acq->undoStack()->undo();
            iec104Acq->undoStack()->undo();
            settle();
        }
    }
    window->closePages(
        QStringList() << QStringLiteral("comm.port:2") << QStringLiteral("comm.port:3"), QString());
    settle();

    const int insertedRow = store->findRow(unitsTable, QStringLiteral("UNITID"), legacyUnitId);
    if (insertedRow >= 0) {
        store->removeRow(unitsTable, insertedRow, &error);
    }
}

void checkBulkDelete(StudioWindow *window) {
    arp::canvas::PicturePage *page =
        qobject_cast<arp::canvas::PicturePage *>(window->openPage(QStringLiteral("picture:1")));
    expect(page != nullptr && page->isEditable(), QStringLiteral("批量删除自检：打开可编辑画面"));
    if (page == nullptr || !page->isEditable()) {
        return;
    }
    const int originalCount = elementCount(page);
    const int kAdd = 2000;
    const int kDelete = 1500;
    QStringList addedIds;
    addedIds.reserve(kAdd);
    QStringList deleteIds;
    deleteIds.reserve(kDelete);
    page->editor()->edit(QStringLiteral("批量生成图元"),
                         [kAdd, kDelete, &addedIds, &deleteIds](arp::canvas::SceneData &d) -> int {
        d.ensureDefaultLayers();
        const QString layer = d.layers().first().id;
        for (int i = 1; i <= kAdd; ++i) {
            arp::canvas::Element e;
            e.id = QStringLiteral("bulk-del-%1").arg(i);
            e.layerId = layer;
            if (i % 2 == 0) {
                e.kind = QLatin1String(arp::canvas::kShapeKindPrefix) + QStringLiteral("rect");
                e.width = 40.0;
                e.height = 24.0;
            } else {
                e.graId = arp::symbols::SymbolKindBreaker;
                e.kind = QStringLiteral("断路器");
                e.label = QStringLiteral("B%1").arg(i);
            }
            e.x = (i % 50) * 60.0;
            e.y = (i / 50) * 60.0;
            d.elements().append(e);
            addedIds.append(e.id);
            if (i <= kDelete) {
                deleteIds.append(e.id);
            }
            arp::canvas::PointBinding b;
            b.elementId = e.id;
            b.tableKind = arp::canvas::PointTableKind::RtDigital;
            b.signalId = 1;
            d.bindings().append(b);
        }
        return kAdd;
    });
    settle();
    expect(elementCount(page) == originalCount + kAdd, QStringLiteral("批量生成 2000 个混合图元"));

    page->selectElements(deleteIds);
    QElapsedTimer timer;
    timer.start();
    window->editAction(EditAction::Delete)->trigger();
    settle();
    const qint64 deleteMs = timer.elapsed();
    expect(elementCount(page) == originalCount + (kAdd - kDelete) && deleteMs < 2000,
           QStringLiteral("画布批量删除 1500/2000 个图元流畅完成 (%1 ms)").arg(deleteMs));

    window->undoAction()->trigger();
    settle();
    expect(elementCount(page) == originalCount + kAdd, QStringLiteral("画布批量删除撤销恢复全部图元"));

    // 撤回批量生成，保持画面整洁。
    window->undoAction()->trigger();
    settle();
    expect(elementCount(page) == originalCount, QStringLiteral("撤回批量生成图元"));
}

/* ------------------------------------------------------------------ 工程主线 */

/* 工程主线里建的间隔与两台装置：一台建时按模板生成点，一台之后在装置页里按需导入。 */
struct FlowBay {
    QString bay;
    QString name;
    QString generated;
    QString later;
};

const char *pointNameColumn(const QString &table) {
    if (table == QLatin1String("RTANALOG")) {
        return "YCSIGNALNAME";
    }
    if (table == QLatin1String("RTDIGITAL")) {
        return "YXSIGNALNAME";
    }
    if (table == QLatin1String("RTCONTROL")) {
        return "CTRLSIGNALNAME";
    }
    if (table == QLatin1String("RTPOWER")) {
        return "YMSIGNALNAME";
    }
    return "YSSIGNALNAME";
}

/* 一台装置在一张点表里的点名（只数挂在 bayId 间隔下的）。 */
QStringList unitPointNames(const StudioStore *store, const QString &table, const QString &unitId,
                           const QString &bayId) {
    QStringList names;
    for (int r = 0; r < store->rowCount(table); ++r) {
        if (sameKey(store->cell(table, r, QStringLiteral("UNITID")), unitId) &&
            sameKey(store->cell(table, r, QStringLiteral("BAYID")), bayId)) {
            names.append(store->cell(table, r, QLatin1String(pointNameColumn(table))));
        }
    }
    return names;
}

bool allPrefixed(const QStringList &names, const QString &prefix) {
    for (int i = 0; i < names.size(); ++i) {
        if (!names.at(i).startsWith(prefix)) {
            return false;
        }
    }
    return !names.isEmpty();
}

/* HTDAYSTORE 里一个点的登记行；没有时 -1。 */
int storeRegistration(const StudioStore *store, const QString &sigType, const QString &sigId) {
    for (int r = 0; r < store->rowCount(QStringLiteral("HTDAYSTORE")); ++r) {
        if (sameKey(store->cell(QStringLiteral("HTDAYSTORE"), r, QStringLiteral("SIGTYPE")),
                    sigType) &&
            sameKey(store->cell(QStringLiteral("HTDAYSTORE"), r, QStringLiteral("SIGID")), sigId)) {
            return r;
        }
    }
    return -1;
}

/* 保存一页，失败时报出原因（原因在保存之后再拼进消息）。 */
bool expectSaved(RecordPage *page, const QString &what) {
    QString error;
    const bool saved = page->save(&error);
    expect(saved, what + error);
    return saved;
}

/* 新建间隔只建间隔；装置在二次设备配置里建、选所属间隔，点描述自动带间隔名（用户
 * 2026-11-25「间隔只创建间隔 间隔内多少设备与设备点表信息均在二次设备内配置」）。 */
FlowBay checkNewBay(StudioApp *app) {
    StudioStore *store = app->store();
    FlowBay flow;
    NewBayRequest request;
    request.name = QStringLiteral("自检 2201 线");
    request.pt = QStringLiteral("2200");
    request.ct = QStringLiteral("600");
    NewBayRequest bad = request;
    bad.name = cellByKey(store, QStringLiteral("CFGBAY"), QStringLiteral("1"), "BAYNAME");
    expect(!newBayProblem(store, QStringLiteral("1"), bad).isEmpty(),
           QStringLiteral("新建间隔：本厂站重名的间隔被拒"));
    bad = request;
    bad.pt = QStringLiteral("abc");
    expect(!newBayProblem(store, QStringLiteral("1"), bad).isEmpty(),
           QStringLiteral("新建间隔：PT 变比不是数被拒"));
    QString error;
    expect(createBayRecord(app->context(), QStringLiteral("1"), request, &flow.bay, &error) &&
               !flow.bay.isEmpty(),
           QStringLiteral("新建间隔：") + error);
    flow.name = request.name;
    expect(
        cellByKey(store, QStringLiteral("CFGBAY"), flow.bay, "BAYNAME") == request.name &&
            sameKey(cellByKey(store, QStringLiteral("CFGBAY"), flow.bay, "SITEID"),
                    QStringLiteral("1")) &&
            cellByKey(store, QStringLiteral("CFGBAY"), flow.bay, "PT").toDouble() == 2200.0 &&
            cellByKey(store, QStringLiteral("CFGBAY"), flow.bay, "CT").toDouble() == 600.0 &&
            rowsWhere(store, QStringLiteral("RTUNITINFO"), QStringLiteral("BAYID"), flow.bay) == 0,
        QStringLiteral("新建的间隔带名称、厂站与 PT、CT 变比，只建间隔不带装置"));
    NewUnitRequest protect;
    protect.name = QStringLiteral("自检 2201 保护测控");
    protect.bayId = flow.bay;
    protect.modelId = QStringLiteral("1");
    NewUnitRequest terminal = protect;
    terminal.name = QStringLiteral("自检 2201 智能终端");
    terminal.generate = false;
    int created = 0;
    int none = -1;
    expect(createUnitRecord(app->context(), QStringLiteral("1"), protect, &flow.generated, &created,
                            &error) &&
               createUnitRecord(app->context(), QStringLiteral("1"), terminal, &flow.later, &none,
                                &error) &&
               created == 4 && none == 0,
           QStringLiteral("在间隔里建两台装置，一台按模板生成 4 个点、一台先不生成：") + error);
    const QString prefix = request.name + QLatin1Char(' ');
    const QStringList analogs =
        unitPointNames(store, QStringLiteral("RTANALOG"), flow.generated, flow.bay);
    const QStringList digitals =
        unitPointNames(store, QStringLiteral("RTDIGITAL"), flow.generated, flow.bay);
    const QStringList controls =
        unitPointNames(store, QStringLiteral("RTCONTROL"), flow.generated, flow.bay);
    expect(analogs.size() == 2 && digitals.size() == 1 && controls.size() == 1 &&
               allPrefixed(analogs, prefix) && allPrefixed(digitals, prefix) &&
               allPrefixed(controls, prefix),
           QStringLiteral("马上生成的装置按模板建好点，点描述是「间隔名 测点名」：") +
               analogs.join(QLatin1Char('|')));
    expect(rowsWhere(store, QStringLiteral("RTANALOG"), QStringLiteral("UNITID"), flow.later) == 0,
           QStringLiteral("没勾「马上生成」的装置先不建点"));
    return flow;
}

/* 装置页里按需信号导入：同间隔已有的点名不收；改过导入名后收下，保存时写库；再开时都标成已导入。 */
void checkSignalImport(StudioApp *app, StudioWindow *window, const FlowBay &flow) {
    StudioStore *store = app->store();
    UnitPage *page =
        dynamic_cast<UnitPage *>(window->openPage(QStringLiteral("db.unit:") + flow.later));
    expect(page != nullptr &&
               tabTexts(page->tabs()) == words("装置参数 遥测 遥信 遥控 遥脉 遥设 一次设备") &&
               page->pointGrid(QStringLiteral("RTANALOG"))->buffer()->count() == 0,
           QStringLiteral("按需导入的装置的装置页打开，点表还是空的"));
    if (page == nullptr) {
        return;
    }
    std::unique_ptr<SignalImportDialog> dialog(page->createImportDialog(window));
    expect(dialog->importableCount(QStringLiteral("RTANALOG")) == 2 &&
               dialog->importableCount(QStringLiteral("RTDIGITAL")) == 1 &&
               dialog->importableCount(QStringLiteral("RTCONTROL")) == 1,
           QStringLiteral("信号导入：按本装置的模板列出全部可导入的点"));
    QString error;
    expect(!dialog->collect(&error) && error.contains(QStringLiteral("已经有了")),
           QStringLiteral("信号导入：导入名与同间隔别的装置的点重名时不收，并说明：") + error);
    const char *tables[] = {"RTANALOG", "RTDIGITAL", "RTCONTROL", "RTPOWER", "ARPSET"};
    for (size_t t = 0; t < sizeof(tables) / sizeof(tables[0]); ++t) {
        QTableWidget *view = dialog->findChild<QTableWidget *>(QStringLiteral("signalImport.") +
                                                               QLatin1String(tables[t]));
        for (int r = 0; view != nullptr && r < view->rowCount(); ++r) {
            view->item(r, 4)->setText(view->item(r, 4)->text() + QStringLiteral("（终端）"));
        }
    }
    expect(dialog->collect(&error) && dialog->points().size() == 4,
           QStringLiteral("信号导入：改过导入名后收下 4 个点：") + error);
    expect(
        page->importPoints(dialog->points()) == 4 && page->isModified() &&
            rowsWhere(store, QStringLiteral("RTANALOG"), QStringLiteral("UNITID"), flow.later) == 0,
        QStringLiteral("导入的点进装置页，保存前不写库"));
    expectSaved(page, QStringLiteral("保存信号导入："));
    const QStringList analogs =
        unitPointNames(store, QStringLiteral("RTANALOG"), flow.later, flow.bay);
    expect(analogs.size() == 2 && allPrefixed(analogs, flow.name + QLatin1Char(' ')),
           QStringLiteral("保存后导入的点写进库，挂在所属间隔、名称带间隔名"));
    dialog.reset(page->createImportDialog(window));
    expect(dialog->importableCount(QStringLiteral("RTANALOG")) == 0,
           QStringLiteral("再开信号导入：已经导入的点标成已导入"));
}

/* 一次设备在装置页里配：开关类设备连带位置遥信与遥控，同一次保存写回四处；解绑、删除时引用一并清掉。
 */
void checkEquipLinking(StudioApp *app, UnitPage *page, const FlowBay &flow) {
    StudioStore *store = app->store();
    const QString yx = store->primaryKeyOf(QStringLiteral("RTDIGITAL"),
                                           firstRowWhere(store, QStringLiteral("RTDIGITAL"),
                                                         QStringLiteral("UNITID"), flow.generated));
    const QString yk = store->primaryKeyOf(QStringLiteral("RTCONTROL"),
                                           firstRowWhere(store, QStringLiteral("RTCONTROL"),
                                                         QStringLiteral("UNITID"), flow.generated));
    EquipEdit edit;
    edit.values.insert(QStringLiteral("EQUIPNAME"), QStringLiteral("自检 2201 断路器"));
    edit.values.insert(QStringLiteral("EQUIPDISPLABEL"), QStringLiteral("2201"));
    edit.values.insert(QStringLiteral("EQUIPTYPE"), QStringLiteral("1"));
    edit.values.insert(QStringLiteral("VOLTID"), QStringLiteral("1"));
    edit.values.insert(QStringLiteral("LINKUNITID"), flow.generated);
    edit.stateYx = yx;
    edit.control = yk;
    const QString equip = page->applyEquipEdit(QString(), edit);
    const EquipEdit pending = page->equipEditOf(equip);
    expect(!equip.isEmpty() && pending.stateYx == yx && pending.control == yk &&
               page->equipBuffer()->count() == 1,
           QStringLiteral("一次设备：装置页里添加断路器，位置遥信与遥控一起绑上（还没保存）"));
    expectSaved(page, QStringLiteral("保存一次设备："));
    const QString equips = QStringLiteral("CFGEQUIP");
    expect(sameKey(cellByKey(store, equips, equip, "STATEYXID"), yx) &&
               sameKey(cellByKey(store, equips, equip, "BAYID"), flow.bay) &&
               sameKey(cellByKey(store, equips, equip, "LINKUNITID"), flow.generated) &&
               sameKey(cellByKey(store, QStringLiteral("RTDIGITAL"), yx, "EQUIPID"), equip) &&
               sameKey(cellByKey(store, QStringLiteral("RTDIGITAL"), yx, "LINKCTRLID"), yk) &&
               sameKey(cellByKey(store, QStringLiteral("RTCONTROL"), yk, "EQUIPID"), equip),
           QStringLiteral(
               "一次设备联动：设备挂在装置所属间隔、关联本装置；STATEYXID、RTDIGITAL.EQUIPID "
               "与 LINKCTRLID、RTCONTROL.EQUIPID 同一次保存写回"));
    edit.stateYx.clear();
    edit.control.clear();
    page->applyEquipEdit(equip, edit);
    expectSaved(page, QStringLiteral("保存一次设备解绑："));
    expect(sameKey(cellByKey(store, equips, equip, "STATEYXID"), QStringLiteral("-1")) &&
               cellByKey(store, QStringLiteral("RTDIGITAL"), yx, "LINKCTRLID").isEmpty() &&
               sameKey(cellByKey(store, QStringLiteral("RTCONTROL"), yk, "EQUIPID"),
                       QStringLiteral("0")),
           QStringLiteral("一次设备解绑：位置遥信写 -1，旧遥信不再指向遥控，旧遥控的 EQUIPID 回到 "
                          "0（列不许空）"));
    edit.stateYx = yx;
    edit.control = yk;
    page->applyEquipEdit(equip, edit);
    QString error;
    expect(page->removeEquip(equip, &error), QStringLiteral("删除一次设备：") + error);
    expectSaved(page, QStringLiteral("保存删除一次设备："));
    expect(store->findRow(equips, QStringLiteral("EQUIPID"), equip) < 0 &&
               sameKey(cellByKey(store, QStringLiteral("RTDIGITAL"), yx, "EQUIPID"),
                       QStringLiteral("0")) &&
               sameKey(cellByKey(store, QStringLiteral("RTCONTROL"), yk, "EQUIPID"),
                       QStringLiteral("0")) &&
               cellByKey(store, QStringLiteral("RTDIGITAL"), yx, "LINKCTRLID").isEmpty(),
           QStringLiteral("删除绑着点的一次设备：点上的引用先清掉，同一次保存删掉设备"));
}

/* 装置页的变比与历史存储：所属间隔的 PT×CT 写进选中点的变比；存储方式、周期改了，同一次保存登记
 * HTDAYSTORE。 */
void checkRatioAndStorage(StudioApp *app, UnitPage *page, const FlowBay &flow) {
    StudioStore *store = app->store();
    RecordGrid *analog = page->pointGrid(QStringLiteral("RTANALOG"));
    RecordBuffer *buffer = analog->buffer();
    const int ratioColumn = buffer->definition()->indexOf(QStringLiteral("PTORCT"));
    QList<int> lines;
    for (int i = 0; i < buffer->count(); ++i) {
        lines << i;
    }
    QString error;
    expect(page->applyRatio(analog, lines, UnitPage::Ratio::PtCt, &error) && lines.size() == 2 &&
               buffer->value(0, ratioColumn).toDouble() == 1320000.0 &&
               buffer->value(lines.last(), ratioColumn).toDouble() == 1320000.0,
           QStringLiteral("应用间隔变比：所属间隔的 PT×CT 写进选中遥测的变比：") + error);
    expect(!page->applyRatio(page->pointGrid(QStringLiteral("RTDIGITAL")), QList<int>() << 0,
                             UnitPage::Ratio::Pt, &error),
           QStringLiteral("变比不能用在遥信上"));
    expect(!page->applyStorage(analog, lines, 1, 7, &error) && !error.isEmpty(),
           QStringLiteral("分钟级存储的周期不能整除 1440 时被拒：") + error);
    expect(page->applyStorage(analog, QList<int>() << 0 << 1, 1, 15, &error),
           QStringLiteral("批量设置历史存储：分钟级 15 分钟：") + error);
    RecordGrid *power = page->pointGrid(QStringLiteral("RTPOWER"));
    RecordRow pulse = power->buffer()->newRow(power->rowDefaults());
    const TableDef *powerDef = power->buffer()->definition();
    pulse[powerDef->indexOf(QStringLiteral("UNITID"))] = flow.generated;
    pulse[powerDef->indexOf(QStringLiteral("YMSIGNALNAME"))] =
        flow.name + QStringLiteral(" 正向有功电度");
    page->undoStack()->push(
        RecordBuffer::makeInsert(power->buffer(), power->buffer()->count(), pulse));
    expect(page->applyStorage(power, QList<int>() << power->buffer()->count() - 1, 2, 10, &error),
           QStringLiteral("遥脉设置秒级存储：") + error);
    const QString first = buffer->keyOf(0);
    const QString pulseId = power->buffer()->keyOf(power->buffer()->count() - 1);
    expectSaved(page, QStringLiteral("保存变比与存储："));
    const QString reg = QStringLiteral("HTDAYSTORE");
    const int yc = storeRegistration(store, QStringLiteral("1"), first);
    const int ym = storeRegistration(store, QStringLiteral("3"), pulseId);
    expect(
        yc >= 0 &&
            sameKey(store->cell(reg, yc, QStringLiteral("STOREMODE")), QStringLiteral("1")) &&
            sameKey(store->cell(reg, yc, QStringLiteral("STOREPERIOD")), QStringLiteral("15")) &&
            store->cell(reg, yc, QStringLiteral("BAYNAME")) == flow.name &&
            store->cell(reg, yc, QStringLiteral("SIGNAME")) ==
                cellByKey(store, QStringLiteral("RTANALOG"), first, "YCSIGNALNAME") &&
            !store->cell(reg, yc, QStringLiteral("SITENAME")).isEmpty(),
        QStringLiteral("保存时登记 HTDAYSTORE：遥测（SIGTYPE 1）、分钟级 15 分钟、带厂站和间隔名"));
    expect(
        ym >= 0 && sameKey(store->cell(reg, ym, QStringLiteral("STOREMODE")), QStringLiteral("2")),
        QStringLiteral("保存时登记 HTDAYSTORE：遥脉（SIGTYPE 3）秒级"));
    expect(cellByKey(store, QStringLiteral("RTANALOG"), first, "PTORCT").toDouble() == 1320000.0,
           QStringLiteral("变比随同一次保存写库"));
    expect(page->applyStorage(analog, QList<int>() << 0, 0, 0, &error),
           QStringLiteral("改成不存储：") + error);
    page->undoStack()->push(
        RecordBuffer::makeRemove(power->buffer(), power->buffer()->count() - 1));
    expectSaved(page, QStringLiteral("保存改成不存储与删点："));
    expect(storeRegistration(store, QStringLiteral("1"), first) < 0 &&
               storeRegistration(store, QStringLiteral("3"), pulseId) < 0 &&
               storeRegistration(store, QStringLiteral("1"), buffer->keyOf(1)) >= 0,
           QStringLiteral("改成不存储、删掉的点：登记一起删，其余的留着"));
}

/* 间隔总览的右键三项（对齐 NS3000）：添加一次设备、五遥信号导入、间隔信号单元选择，都直接写库。 */
void checkBayActions(StudioApp *app, const FlowBay &flow) {
    StudioStore *store = app->store();
    EquipEdit edit;
    edit.values.insert(QStringLiteral("EQUIPNAME"), QStringLiteral("自检 2201 刀闸"));
    edit.values.insert(QStringLiteral("EQUIPTYPE"), QStringLiteral("2"));
    edit.values.insert(QStringLiteral("LINKUNITID"), flow.later);
    QString equip;
    QString error;
    expect(
        insertBayEquip(store, flow.bay, edit, &equip, &error) &&
            sameKey(cellByKey(store, QStringLiteral("CFGEQUIP"), equip, "BAYID"), flow.bay) &&
            sameKey(cellByKey(store, QStringLiteral("CFGEQUIP"), equip, "LINKUNITID"), flow.later),
        QStringLiteral("间隔右键添加一次设备：设备挂在间隔下、关联选的装置，直接写库：") + error);
    NewUnitRequest spare;
    spare.name = QStringLiteral("自检 2201 备用装置");
    spare.bayId = flow.bay;
    spare.modelId = QStringLiteral("1");
    spare.generate = false;
    QString spareId;
    expect(createUnitRecord(app->context(), QStringLiteral("1"), spare, &spareId, nullptr, &error),
           QStringLiteral("间隔里再建一台不生成点的装置：") + error);
    std::unique_ptr<SignalImportDialog> dialog(
        createBayImportDialog(app->context(), flow.bay, spareId, nullptr));
    QTableWidget *analogs =
        dialog->findChild<QTableWidget *>(QStringLiteral("signalImport.RTANALOG"));
    for (int r = 0; analogs != nullptr && r < analogs->rowCount(); ++r) {
        analogs->item(r, 4)->setText(analogs->item(r, 4)->text() + QStringLiteral("（备用）"));
    }
    const char *others[] = {"RTDIGITAL", "RTCONTROL"};
    for (size_t t = 0; t < sizeof(others) / sizeof(others[0]); ++t) {
        QTableWidget *view = dialog->findChild<QTableWidget *>(QStringLiteral("signalImport.") +
                                                               QLatin1String(others[t]));
        for (int r = 0; view != nullptr && r < view->rowCount(); ++r) {
            view->item(r, 0)->setCheckState(Qt::Unchecked);
        }
    }
    expect(dialog->collect(&error) && dialog->points().size() == 2 &&
               insertBaySignals(store, flow.bay, spareId, dialog->points(), &error) == 2 &&
               rowsWhere(store, QStringLiteral("RTANALOG"), QStringLiteral("UNITID"), spareId) == 2,
           QStringLiteral("间隔右键五遥信号导入：选装置、勾两个遥测，直接写库：") + error);
    const int spareAnalog =
        firstRowWhere(store, QStringLiteral("RTANALOG"), QStringLiteral("UNITID"), spareId);
    expect(
        setBayUnits(store, flow.bay, QStringList() << flow.generated << flow.later, &error) &&
            !sameKey(cellByKey(store, QStringLiteral("RTUNITINFO"), spareId, "BAYID"), flow.bay) &&
            spareAnalog >= 0 &&
            !sameKey(store->cell(QStringLiteral("RTANALOG"), spareAnalog, QStringLiteral("BAYID")),
                     flow.bay) &&
            sameKey(cellByKey(store, QStringLiteral("RTUNITINFO"), flow.later, "BAYID"), flow.bay),
        QStringLiteral("间隔信号单元选择：取消勾选的装置移出间隔，名下的点跟着移：") + error);
    expect(setBayUnits(store, flow.bay, QStringList() << flow.generated << flow.later << spareId,
                       &error) &&
               sameKey(cellByKey(store, QStringLiteral("RTUNITINFO"), spareId, "BAYID"), flow.bay),
           QStringLiteral("间隔信号单元选择：勾上的装置移进间隔：") + error);
    QString copyId;
    expect(copyBay(store, flow.bay, QStringLiteral("1"), &copyId, &error) &&
               cellByKey(store, QStringLiteral("CFGBAY"), copyId, "BAYNAME") ==
                   flow.name + QStringLiteral(" 副本") &&
               cellByKey(store, QStringLiteral("CFGBAY"), copyId, "PT").toDouble() == 2200.0 &&
               rowsWhere(store, QStringLiteral("RTUNITINFO"), QStringLiteral("BAYID"), copyId) == 0,
           QStringLiteral("间隔右键复制、粘贴：照抄间隔参数，名称加「副本」，不带装置：") + error);
    expect(moveBayToSite(store, copyId, QStringLiteral("1"), &error) &&
               replaceBayNames(store, QStringLiteral("1"), QStringLiteral(" 副本"),
                               QStringLiteral(" 备用"), &error) == 1 &&
               cellByKey(store, QStringLiteral("CFGBAY"), copyId, "BAYNAME") ==
                   flow.name + QStringLiteral(" 备用"),
           QStringLiteral("间隔右键查找替换：本站间隔名称里的字全部换掉：") + error);
    store->beginBatch();
    store->removeRow(QStringLiteral("CFGBAY"),
                     store->findRow(QStringLiteral("CFGBAY"), QStringLiteral("BAYID"), copyId),
                     &error);
    const char *const tables[] = {"RTANALOG", "RTDIGITAL", "RTCONTROL", "RTPOWER", "ARPSET"};
    for (size_t t = 0; t < sizeof(tables) / sizeof(tables[0]); ++t) {
        const QString table = QLatin1String(tables[t]);
        for (int r = store->rowCount(table) - 1; r >= 0; --r) {
            if (sameKey(store->cell(table, r, QStringLiteral("UNITID")), spareId)) {
                store->removeRow(table, r, &error);
            }
        }
    }
    store->removeRow(
        QStringLiteral("RTUNITINFO"),
        store->findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), spareId), &error);
    store->removeRow(QStringLiteral("CFGEQUIP"),
                     store->findRow(QStringLiteral("CFGEQUIP"), QStringLiteral("EQUIPID"), equip),
                     &error);
    expect(store->endBatch(&error), QStringLiteral("清掉自检备用装置和刀闸：") + error);
}

/* 服务器运行参数（对齐 NS3000）：单 / 双服务器、单 /
 * 双前置是下拉；默认主服务器只列服务器；校时设置列前置逻辑号。 */
void checkServerParams(StudioApp *app) {
    const QVector<ParamSpec> specs = sysParamSpecs(QStringLiteral("server"));
    const auto specOf = [&specs](const char *column) {
        for (int i = 0; i < specs.size(); ++i) {
            if (specs.at(i).column == QLatin1String(column)) {
                return specs.at(i);
            }
        }
        return ParamSpec();
    };
    const auto values = [app](const ParamSpec &spec) {
        QStringList list;
        const QVector<ParamChoice> choices = choicesOf(spec, app->store());
        for (int i = 0; i < choices.size(); ++i) {
            list << choices.at(i).value;
        }
        return list;
    };
    expect(specOf("SERVERMODE").kind == ParamKind::Choice &&
               values(specOf("SERVERMODE")) == words("0 1") &&
               specOf("FRONTERMODE").kind == ParamKind::Choice &&
               values(specOf("FRONTERMODE")) == words("0 1"),
           QStringLiteral("主备服务器、主备前置机模式是「否 / 是」下拉"));
    QStringList servers;
    const StudioStore *store = app->store();
    for (int r = 0; r < store->rowCount(QStringLiteral("RTNODEINFO")); ++r) {
        if (store->cell(QStringLiteral("RTNODEINFO"), r, QStringLiteral("NODETYPE")).trimmed() ==
            QLatin1String("2")) {
            servers << store->cell(QStringLiteral("RTNODEINFO"), r, QStringLiteral("NODENAME"));
        }
    }
    expect(!servers.isEmpty() && values(specOf("DEFAULTMAINSERVER")) == servers,
           QStringLiteral("默认主服务器只列服务器类节点：") +
               values(specOf("DEFAULTMAINSERVER")).join(QLatin1Char('|')));
    const QStringList fronts = values(specOf("CHECKTIMEALIAFRONTER"));
    expect(fronts.contains(QStringLiteral("0")) && fronts.contains(QStringLiteral("10")) &&
               !fronts.contains(QStringLiteral("1")) && !fronts.contains(QStringLiteral("3")),
           QStringLiteral("后台校时设置列「不接受校时」与前置逻辑号，不列服务器和操作员站：") +
               fronts.join(QLatin1Char('|')));
}

/* 信号树：不属于间隔的公用装置单列「未归属间隔」组；遥控、遥调按控制类别（CONTROLTYPE）分。 */
void checkSignalTreeGroups(StudioApp *app, StudioWindow *window) {
    StudioStore *store = app->store();
    QHash<QString, QString> values;
    values.insert(QStringLiteral("UNITNAME"), QStringLiteral("自检公用测控"));
    values.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
    values.insert(QStringLiteral("BAYID"), QStringLiteral("0"));
    const QString unit = insertCopy(store, QStringLiteral("RTUNITINFO"),
                                    firstRowWhere(store, QStringLiteral("RTUNITINFO"),
                                                  QStringLiteral("UNITID"), QStringLiteral("1")),
                                    values);
    const int controlTemplate = firstRowWhere(store, QStringLiteral("RTCONTROL"),
                                              QStringLiteral("UNITID"), QStringLiteral("1"));
    values.clear();
    values.insert(QStringLiteral("UNITID"), unit);
    values.insert(QStringLiteral("BAYID"), QStringLiteral("0"));
    values.insert(QStringLiteral("CTRLSIGNALNAME"), QStringLiteral("自检公用遥控"));
    values.insert(QStringLiteral("CONTROLTYPE"), QStringLiteral("1"));
    const QString switching =
        insertCopy(store, QStringLiteral("RTCONTROL"), controlTemplate, values);
    values.insert(QStringLiteral("CTRLSIGNALNAME"), QStringLiteral("自检公用遥调"));
    values.insert(QStringLiteral("CONTROLTYPE"), QStringLiteral("5"));
    const QString regulating =
        insertCopy(store, QStringLiteral("RTCONTROL"), controlTemplate, values);
    settle();
    NavigatorTree *tree = window->findChild<NavigatorTree *>(QStringLiteral("nav.signals"));
    QHash<QString, QTreeWidgetItem *> items;
    for (QTreeWidgetItemIterator it(tree != nullptr ? tree->tree() : nullptr);
         tree != nullptr && *it != nullptr; ++it) {
        items.insert(NavigatorTree::nodeKeyOf(*it), *it);
    }
    QTreeWidgetItem *loose = items.value(QStringLiteral("sig.bay.none:1"));
    QTreeWidgetItem *unitItem = items.value(QStringLiteral("sig.unit:") + unit);
    expect(loose != nullptr && loose->text(0) == QStringLiteral("未归属间隔") &&
               unitItem != nullptr && unitItem->parent() == loose,
           QStringLiteral("信号树：不属于间隔的公用装置列在「未归属间隔」组下"));
    QTreeWidgetItem *yk = items.value(QStringLiteral("sig.point:RTCONTROL:") + switching);
    QTreeWidgetItem *yt = items.value(QStringLiteral("sig.point:RTCONTROL:") + regulating);
    expect(yk != nullptr && yt != nullptr && yk->parent()->text(0) == QStringLiteral("遥控") &&
               yt->parent()->text(0) == QStringLiteral("遥调"),
           QStringLiteral("信号树：CONTROLTYPE 0～3 列在遥控下，4～7 列在遥调下"));
    QString error;
    store->beginBatch();
    store->removeRow(
        QStringLiteral("RTCONTROL"),
        store->findRow(QStringLiteral("RTCONTROL"), QStringLiteral("CTRLSIGNALID"), regulating),
        &error);
    store->removeRow(
        QStringLiteral("RTCONTROL"),
        store->findRow(QStringLiteral("RTCONTROL"), QStringLiteral("CTRLSIGNALID"), switching),
        &error);
    store->removeRow(QStringLiteral("RTUNITINFO"),
                     store->findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), unit),
                     &error);
    expect(store->endBatch(&error), QStringLiteral("清掉自检公用装置：") + error);
}

/* 对上通讯：调度转发表批量加信号，调度序号接着编、一次撤销，不在点表里的跳过。 */
void checkForwardBatch(StudioApp *app, StudioWindow *window, const FlowBay &flow) {
    StudioStore *store = app->store();
    RecordPage *page = qobject_cast<RecordPage *>(window->openPage(QStringLiteral("comm.dd:1")));
    RecordGrid *grid = nullptr;
    for (int i = 0; page != nullptr && i < page->grids().size(); ++i) {
        if (page->grids().at(i)->buffer()->table() == QLatin1String("CFGDIAODUSIG")) {
            grid = page->grids().at(i);
        }
    }
    bool hasBatch = false;
    const QList<QAction *> actions =
        page != nullptr ? page->recordToolBar()->actions() : QList<QAction *>();
    for (int i = 0; i < actions.size(); ++i) {
        hasBatch = hasBatch || actions.at(i)->objectName() == QLatin1String("comm.dd.batchAdd");
    }
    expect(grid != nullptr && hasBatch, QStringLiteral("调度转发页有转发表和「批量添加信号…」"));
    if (grid == nullptr) {
        return;
    }
    RecordBuffer *buffer = grid->buffer();
    const int seqColumn = buffer->definition()->indexOf(QStringLiteral("DDSEQID"));
    const int typeColumn = buffer->definition()->indexOf(QStringLiteral("SIGTYPE"));
    qlonglong seq = 0;
    for (int i = 0; i < buffer->count(); ++i) {
        seq = qMax(seq, buffer->value(i, seqColumn).toLongLong());
    }
    const int before = buffer->count();
    const int undoBefore = page->undoStack()->count();
    QList<QPair<QString, QString> > points;
    const char *tables[] = {"RTANALOG", "RTDIGITAL", "RTCONTROL"};
    for (size_t t = 0; t < sizeof(tables) / sizeof(tables[0]); ++t) {
        const QString table = QLatin1String(tables[t]);
        for (int r = 0; r < store->rowCount(table); ++r) {
            if (sameKey(store->cell(table, r, QStringLiteral("UNITID")), flow.generated)) {
                points << qMakePair(table, store->primaryKeyOf(table, r));
            }
        }
    }
    points << qMakePair(QStringLiteral("RTANALOG"), QStringLiteral("987654321"));
    const int added = arp::commcfg::appendForwardSignals(page, points);
    QStringList seqs;
    QStringList types;
    for (int i = before; i < buffer->count(); ++i) {
        seqs << buffer->value(i, seqColumn);
        types << buffer->value(i, typeColumn);
    }
    expect(
        added == 4 && buffer->count() == before + 4 && page->undoStack()->count() == undoBefore + 1,
        QStringLiteral("对上批量加转发信号：一次加 4 条、一次撤销，不在点表里的跳过"));
    expect(seqs == (QStringList() << QString::number(seq + 1) << QString::number(seq + 2)
                                  << QString::number(seq + 3) << QString::number(seq + 4)) &&
               types == words("1 1 2 4"),
           QStringLiteral(
               "批量加的转发信号调度序号接着编，信号类型按点表（1 遥测、2 遥信、4 遥控）：") +
               seqs.join(QLatin1Char(' ')));
    page->undoStack()->undo();
    expect(buffer->count() == before, QStringLiteral("撤销一次去掉整批转发信号"));
}

/*
 * 工程主线（用户 2026-11-25，对齐
 * NS3000）：间隔只建间隔；装置建时选所属间隔、点描述带间隔名；在装置页
 * 按需信号导入、配一次设备（开关连带位置遥信与遥控）、变比和历史存储（同步
 * HTDAYSTORE）；间隔右键添加
 * 一次设备、五遥信号导入、间隔信号单元选择；服务器运行参数是单双机下拉；信号树有
 * 「未归属间隔」组、遥调按控制类别分；对上转发表批量加信号（对下批量挂装置在
 * arp_commcfg_tree_check）。
 */
void checkEngineeringFlow(StudioApp *app, StudioWindow *window) {
    const FlowBay flow = checkNewBay(app);
    if (flow.generated.isEmpty() || flow.later.isEmpty()) {
        return;
    }
    checkSignalImport(app, window, flow);
    UnitPage *page =
        dynamic_cast<UnitPage *>(window->openPage(QStringLiteral("db.unit:") + flow.generated));
    expect(page != nullptr, QStringLiteral("打开按模板生成了点的装置的装置页"));
    if (page != nullptr) {
        checkEquipLinking(app, page, flow);
        checkRatioAndStorage(app, page, flow);
    }
    checkBayActions(app, flow);
    checkServerParams(app);
    checkSignalTreeGroups(app, window);
    checkForwardBatch(app, window, flow);
    window->setCloseAnswer(CloseAnswer::Discard);
    window->closePages(QStringList() << QStringLiteral("db.unit:") + flow.generated
                                     << QStringLiteral("db.unit:") + flow.later
                                     << QStringLiteral("comm.dd:1"),
                       QString());
    settle();
}

void checkSeqInNodeAndValidators(StudioApp *app, StudioWindow *window) {
    // 1) P0-5：信号位掩码与限值/互斥规则（含 0.0 下限合法、死区重叠拒绝、延时/计次互斥）。
    {
        const TableDef *ycDef = findTable(QStringLiteral("RTANALOG"));
        const TableDef *yxDef = findTable(QStringLiteral("RTDIGITAL"));
        StudioStore tmp;
        RecordRow ycOk = tmp.blankRow(QStringLiteral("RTANALOG"));
        ycOk[ycDef->indexOf(QStringLiteral("YCSIGNALID"))] = QStringLiteral("1");
        ycOk[ycDef->indexOf(QStringLiteral("YCSIGNALNAME"))] = QStringLiteral("正常遥测");
        ycOk[ycDef->indexOf(QStringLiteral("ALARMAVAILBLE"))] = QStringLiteral("3");  // 上限 + 下限
        ycOk[ycDef->indexOf(QStringLiteral("ALARMTOP"))] = QStringLiteral("100");
        ycOk[ycDef->indexOf(QStringLiteral("ALARMBOTTOM"))] = QStringLiteral("0");
        ycOk[ycDef->indexOf(QStringLiteral("ALARMTOPDEATH"))] = QStringLiteral("5");
        ycOk[ycDef->indexOf(QStringLiteral("ALARMBOTTOMDEATH"))] = QStringLiteral("5");
        expect(checkSignalRowRules(QStringLiteral("RTANALOG"), ycOk).isEmpty(),
               QStringLiteral("P0-5：ALARMAVAILBLE=0x03 且下限 0.0、上限 100 合法"));

        RecordRow ycBadOrder = ycOk;
        ycBadOrder[ycDef->indexOf(QStringLiteral("ALARMTOP"))] = QStringLiteral("50");
        ycBadOrder[ycDef->indexOf(QStringLiteral("ALARMBOTTOM"))] = QStringLiteral("60");
        expect(!checkSignalRowRules(QStringLiteral("RTANALOG"), ycBadOrder).isEmpty(),
               QStringLiteral("P0-5：上限小于下限时拒绝"));

        RecordRow ycBadDeadband = ycOk;
        ycBadDeadband[ycDef->indexOf(QStringLiteral("ALARMTOPDEATH"))] = QStringLiteral("60");
        ycBadDeadband[ycDef->indexOf(QStringLiteral("ALARMBOTTOMDEATH"))] = QStringLiteral("50");
        expect(!checkSignalRowRules(QStringLiteral("RTANALOG"), ycBadDeadband).isEmpty(),
               QStringLiteral("P0-5：上下限死区重叠时拒绝"));

        RecordRow ycBadChange = ycOk;
        ycBadChange[ycDef->indexOf(QStringLiteral("ALARMAVAILBLE"))] = QStringLiteral("16");
        ycBadChange[ycDef->indexOf(QStringLiteral("ALARMCHANGEVALUE"))] = QStringLiteral("0");
        expect(!checkSignalRowRules(QStringLiteral("RTANALOG"), ycBadChange).isEmpty(),
               QStringLiteral("P0-5：投入差值告警(0x10)但差值<=0 时拒绝"));

        RecordRow ycBadProp = ycOk;
        ycBadProp[ycDef->indexOf(QStringLiteral("PROPERTY"))] = QStringLiteral("9");  // 0x08 | 0x01
        expect(!checkSignalRowRules(QStringLiteral("RTANALOG"), ycBadProp).isEmpty(),
               QStringLiteral("P0-5：PROPERTY 计算量(0x08)与通道采集(0x01)互斥"));

        RecordRow yxOk = tmp.blankRow(QStringLiteral("RTDIGITAL"));
        yxOk[yxDef->indexOf(QStringLiteral("YXSIGNALID"))] = QStringLiteral("1");
        yxOk[yxDef->indexOf(QStringLiteral("YXSIGNALNAME"))] = QStringLiteral("正常遥信");
        yxOk[yxDef->indexOf(QStringLiteral("ALARMFLAGOPEN"))] = QStringLiteral("15");
        yxOk[yxDef->indexOf(QStringLiteral("ALARMFLAGCLOSE"))] = QStringLiteral("5");
        expect(checkSignalRowRules(QStringLiteral("RTDIGITAL"), yxOk).isEmpty(),
               QStringLiteral("P0-5：遥信 4 位告警掩码 0..15 合法"));

        RecordRow yxBadMutex = yxOk;
        yxBadMutex[yxDef->indexOf(QStringLiteral("DELAYALARMONFLAG"))] = QStringLiteral("1");
        yxBadMutex[yxDef->indexOf(QStringLiteral("FILTERALARMONFLAG"))] = QStringLiteral("1");
        expect(!checkSignalRowRules(QStringLiteral("RTDIGITAL"), yxBadMutex).isEmpty(),
               QStringLiteral("P0-5：遥信延时告警与计次过滤严格互斥"));

        RecordRow yxBadMask = yxOk;
        yxBadMask[yxDef->indexOf(QStringLiteral("ALARMFLAGOPEN"))] = QStringLiteral("16");
        expect(!checkSignalRowRules(QStringLiteral("RTDIGITAL"), yxBadMask).isEmpty(),
               QStringLiteral("P0-5：遥信告警掩码越界(>15)拒绝"));

        expect(formatAlarmAvailableMask(0x13).contains(QStringLiteral("上限")) &&
                   formatAlarmAvailableMask(0x13).contains(QStringLiteral("下限")) &&
                   formatAlarmAvailableMask(0x13).contains(QStringLiteral("差值")) &&
                   formatDigitalAlarmFlagMask(0x05).contains(QStringLiteral("推画面")) &&
                   formatDigitalAlarmFlagMask(0x05).contains(QStringLiteral("告警窗")) &&
                   formatSignalPropertyMask(0x21, true).contains(QStringLiteral("取反")),
               QStringLiteral("P0-5：位掩码文案格式化正确"));
    }

    // 2) P0-4：SEQINNODE
    // 全量重算器（主备双机共享槽位、模板全集排序、合成双点、遥控合跳停、幂等性）。
    {
        StudioStore store;
        QString err;
        const auto addRow = [&store, &err](const char *table,
                                           const QHash<QString, QString> &vals) -> bool {
            const QString t = QLatin1String(table);
            const TableDef *def = findTable(t);
            RecordRow row = store.blankRow(t);
            for (QHash<QString, QString>::const_iterator it = vals.constBegin();
                 it != vals.constEnd(); ++it) {
                row[def->indexOf(it.key())] = it.value();
            }
            return store.appendFixture(t, row, &err);
        };
        QHash<QString, QString> site;
        site.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
        site.insert(QStringLiteral("SITENAME"), QStringLiteral("合成站"));
        expect(addRow("CFGSITE", site), QStringLiteral("SEQINNODE 夹具厂站：") + err);

        QHash<QString, QString> bay;
        bay.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
        bay.insert(QStringLiteral("BAYNAME"), QStringLiteral("合成间隔"));
        bay.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
        expect(addRow("CFGBAY", bay), QStringLiteral("SEQINNODE 夹具间隔：") + err);

        QHash<QString, QString> model;
        model.insert(QStringLiteral("UNITMODELID"), QStringLiteral("10"));
        model.insert(QStringLiteral("UNITMODELNAME"), QStringLiteral("M_SEQ"));
        model.insert(QStringLiteral("UNITTYPE"), QStringLiteral("1"));
        expect(addRow("CFGUNITMODEL", model), QStringLiteral("SEQINNODE 夹具模板：") + err);

        const TableDef &ptDef = unitModelPointTable();
        QVector<RecordRow> tplPts;
        const auto mkTpl = [&ptDef](int id, const char *col, const char *val) {
            RecordRow r(ptDef.columns.size());
            r[ptDef.indexOf(QStringLiteral("ID"))] = QString::number(id);
            r[ptDef.indexOf(QLatin1String(col))] = QLatin1String(val);
            return r;
        };
        tplPts << mkTpl(1, "YCTYPE", "1") << mkTpl(2, "YCTYPE", "1") << mkTpl(3, "YXTYPE", "1")
               << mkTpl(4, "YXTYPE", "1") << mkTpl(5, "YKTYPE", "1") << mkTpl(6, "YKTYPE", "1")
               << mkTpl(7, "YMTYPE", "1") << mkTpl(8, "YSTYPE", "1");
        expect(store.saveModelPoints(QStringLiteral("M_SEQ"), tplPts, &err),
               QStringLiteral("SEQINNODE 模板点表写入：") + err);

        // 主备双机（UNITID=101, 102，共用 UNITLOGICID=1）与独立装置（UNITID=103，UNITLOGICID=2）
        const int uIds[] = {101, 102, 103};
        const int uLogics[] = {1, 1, 2};
        for (int i = 0; i < 3; ++i) {
            QHash<QString, QString> u;
            u.insert(QStringLiteral("UNITID"), QString::number(uIds[i]));
            u.insert(QStringLiteral("UNITNAME"), QStringLiteral("装置%1").arg(uIds[i]));
            u.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
            u.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
            u.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
            u.insert(QStringLiteral("UNITLOGICID"), QString::number(uLogics[i]));
            u.insert(QStringLiteral("UNITLOGICNAME"), QStringLiteral("逻辑装置%1").arg(uLogics[i]));
            u.insert(QStringLiteral("UNITMODELID"), QStringLiteral("10"));
            expect(addRow("RTUNITINFO", u), QStringLiteral("SEQINNODE 夹具装置：") + err);
        }
        // 为主备机 101/102 和 103 分别放遥测点 1、2（故意倒序插入），验证模板槽位与双机共享
        const int ycUnit[] = {101, 102, 103};
        const int ycPt[] = {2, 2, 1};
        for (int i = 0; i < 3; ++i) {
            QHash<QString, QString> yc;
            yc.insert(QStringLiteral("YCSIGNALID"), QString::number(i + 1));
            yc.insert(QStringLiteral("YCSIGNALNAME"), QStringLiteral("遥测%1").arg(i + 1));
            yc.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
            yc.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
            yc.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
            yc.insert(QStringLiteral("UNITID"), QString::number(ycUnit[i]));
            yc.insert(QStringLiteral("UNITMODELID"), QStringLiteral("10"));
            yc.insert(QStringLiteral("POINTID"), QString::number(ycPt[i]));
            expect(addRow("RTANALOG", yc), QStringLiteral("SEQINNODE 夹具遥测：") + err);
        }
        // 合成双点遥信（CLOSEPOINTID=3, OPENPOINTID=4）与带急停的遥控（CLOSE=5, TRIP=6, STOP=99）
        QHash<QString, QString> yx;
        yx.insert(QStringLiteral("YXSIGNALID"), QStringLiteral("1"));
        yx.insert(QStringLiteral("YXSIGNALNAME"), QStringLiteral("双点位置"));
        yx.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
        yx.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
        yx.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
        yx.insert(QStringLiteral("UNITID"), QStringLiteral("101"));
        yx.insert(QStringLiteral("UNITMODELID"), QStringLiteral("10"));
        yx.insert(QStringLiteral("POINTID"), QStringLiteral("3"));
        yx.insert(QStringLiteral("CLOSEPOINTID"), QStringLiteral("3"));
        yx.insert(QStringLiteral("OPENPOINTID"), QStringLiteral("4"));
        expect(addRow("RTDIGITAL", yx), QStringLiteral("SEQINNODE 夹具遥信：") + err);

        QHash<QString, QString> yk;
        yk.insert(QStringLiteral("CTRLSIGNALID"), QStringLiteral("1"));
        yk.insert(QStringLiteral("CTRLSIGNALNAME"), QStringLiteral("调压遥控"));
        yk.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
        yk.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
        yk.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
        yk.insert(QStringLiteral("UNITID"), QStringLiteral("101"));
        yk.insert(QStringLiteral("UNITMODELID"), QStringLiteral("10"));
        yk.insert(QStringLiteral("CLOSEPOINTID"), QStringLiteral("5"));
        yk.insert(QStringLiteral("TRIPPOINTID"), QStringLiteral("6"));
        yk.insert(QStringLiteral("STOPPOINTID"), QStringLiteral("99"));
        expect(addRow("RTCONTROL", yk), QStringLiteral("SEQINNODE 夹具遥控：") + err);

        SeqInNodeReport rep1;
        expect(rebuildSeqInNode(&store, QString(), &rep1, &err) && rep1.nodesProcessed == 1 &&
                   rep1.unitsProcessed == 3 && rep1.totalUpdated() > 0,
               QStringLiteral("P0-4：首次 SEQINNODE 重算成功：") + err);
        expect(store.cell(QStringLiteral("RTUNITINFO"), 0, QStringLiteral("UNITINNODESEQID")) ==
                       QLatin1String("1") &&
                   store.cell(QStringLiteral("RTUNITINFO"), 1, QStringLiteral("UNITINNODESEQID")) ==
                       QLatin1String("1") &&
                   store.cell(QStringLiteral("RTUNITINFO"), 2, QStringLiteral("UNITINNODESEQID")) ==
                       QLatin1String("2"),
               QStringLiteral("P0-4：主备双机共享节点内装置序 1，独立装置排 2"));
        expect(store.cell(QStringLiteral("RTANALOG"), 0, QStringLiteral("SEQINNODE")) ==
                       QLatin1String("2") &&
                   store.cell(QStringLiteral("RTANALOG"), 1, QStringLiteral("SEQINNODE")) ==
                       QLatin1String("2") &&
                   store.cell(QStringLiteral("RTANALOG"), 2, QStringLiteral("SEQINNODE")) ==
                       QLatin1String("3"),
               QStringLiteral("P0-4：模板点 2 在双机均得 SEQINNODE=2，下一逻辑装置点 1 紧接得 3"));
        expect(store.cell(QStringLiteral("RTDIGITAL"), 0, QStringLiteral("SEQINNODE")) ==
                       QLatin1String("1") &&
                   store.cell(QStringLiteral("RTDIGITAL"), 0, QStringLiteral("CLOSESEQINNODE")) ==
                       QLatin1String("1") &&
                   store.cell(QStringLiteral("RTDIGITAL"), 0, QStringLiteral("OPENSEQINNODE")) ==
                       QLatin1String("2"),
               QStringLiteral("P0-4：合成双点遥信 CLOSESEQINNODE/OPENSEQINNODE 精确映射"));
        expect(store.cell(QStringLiteral("RTCONTROL"), 0, QStringLiteral("CLOSESEQINNODE")) ==
                       QLatin1String("1") &&
                   store.cell(QStringLiteral("RTCONTROL"), 0, QStringLiteral("TRIPSEQINNODE")) ==
                       QLatin1String("2") &&
                   store.cell(QStringLiteral("RTCONTROL"), 0, QStringLiteral("STOPSEQINNODE")) ==
                       QLatin1String("3"),
               QStringLiteral("P0-4：遥控合/分/急停三序号精确映射（含模板外扩展急停槽位）"));

        SeqInNodeReport rep2;
        expect(rebuildSeqInNode(&store, QString(), &rep2, &err) && rep2.totalUpdated() == 0,
               QStringLiteral("P0-4：二次重算严格幂等（0 行更新）"));

        // 3) P0-6：StudioValidator 9 类全库校验规则命中与结构化定位键。
        QHash<QString, QString> eq1;
        eq1.insert(QStringLiteral("EQUIPID"), QStringLiteral("1"));
        eq1.insert(QStringLiteral("EQUIPNAME"), QStringLiteral("断路器A"));
        eq1.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
        eq1.insert(QStringLiteral("STATEYXID"), QStringLiteral("9999"));  // 悬空 FK
        eq1.insert(QStringLiteral("WFEQUIPSN"), QStringLiteral("SN-001"));
        addRow("CFGEQUIP", eq1);

        QHash<QString, QString> chDupYc;
        chDupYc.insert(QStringLiteral("YCSIGNALID"), QStringLiteral("98"));
        chDupYc.insert(QStringLiteral("YCSIGNALNAME"), QStringLiteral("通道冲突遥测"));
        chDupYc.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
        chDupYc.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
        chDupYc.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
        chDupYc.insert(QStringLiteral("UNITID"), QStringLiteral("101"));
        chDupYc.insert(QStringLiteral("UNITMODELID"), QStringLiteral("10"));
        chDupYc.insert(QStringLiteral("POINTID"), QStringLiteral("2"));  // 与遥测 1 通道重占
        addRow("RTANALOG", chDupYc);

        QHash<QString, QString> badYc;
        badYc.insert(QStringLiteral("YCSIGNALID"), QStringLiteral("99"));
        badYc.insert(QStringLiteral("YCSIGNALNAME"), QStringLiteral("遥测1"));  // 同间隔重名
        badYc.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
        badYc.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
        badYc.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
        badYc.insert(QStringLiteral("UNITID"), QStringLiteral("101"));
        badYc.insert(QStringLiteral("UNITMODELID"), QStringLiteral("10"));
        badYc.insert(QStringLiteral("POINTID"), QStringLiteral("2"));
        badYc.insert(QStringLiteral("YCSN"), QStringLiteral("SN-001"));  // 与 WFEQUIPSN 跨表冲突
        badYc.insert(QStringLiteral("PROPERTY"), QStringLiteral("8"));   // 计算量但 CALCID=0
        addRow("RTANALOG", badYc);

        QHash<QString, QString> badUnit;
        badUnit.insert(QStringLiteral("UNITID"), QStringLiteral("104"));
        badUnit.insert(QStringLiteral("UNITNAME"), QStringLiteral("双机冲突装置"));
        badUnit.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
        badUnit.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
        badUnit.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
        badUnit.insert(QStringLiteral("UNITLOGICID"), QStringLiteral("1"));
        badUnit.insert(QStringLiteral("UNITLOGICNAME"), QStringLiteral("写错的逻辑名"));
        badUnit.insert(QStringLiteral("UNITMODELID"), QStringLiteral("10"));
        badUnit.insert(QStringLiteral("IPA"), QStringLiteral("999.0.0.1"));  // 非法 IPv4
        addRow("RTUNITINFO", badUnit);

        const QVector<ValidationIssue> issues = validateDatabaseConfig(&store);
        QSet<QString> ruleIds;
        bool allHaveText = true;
        for (int i = 0; i < issues.size(); ++i) {
            ruleIds.insert(issues.at(i).ruleId);
            if (issues.at(i).text.isEmpty()) {
                allHaveText = false;
            }
        }
        expect(
            allHaveText && ruleIds.contains(QStringLiteral("DB.FK")) &&
                ruleIds.contains(QStringLiteral("DB.DUP_NAME")) &&
                ruleIds.contains(QStringLiteral("DB.CH_CONFLICT")) &&
                ruleIds.contains(QStringLiteral("DB.UNIT_NET")) &&
                ruleIds.contains(QStringLiteral("DB.TWIN_UNIT")) &&
                ruleIds.contains(QStringLiteral("DB.SN_UNIQUE")) &&
                ruleIds.contains(QStringLiteral("DB.CALC_REF")),
            QStringLiteral(
                "P0-6：StudioValidator "
                "命中悬空外键/同级重名/通道重占/非法IP/双机逻辑名冲突/跨表SN唯一/计算量引用规则"));

        // 同一 IEC 104 采集口下不同 COMMADDR 的多台通管机逻辑装置共用端口级 IP:PORT 不误报 DB.UNIT_NET，
        // 而不同采集口争抢同一 IP:PORT 时准确命中 DB.UNIT_NET。
        StudioStore gwStore;
        QString gwErr;
        const auto addGw = [&gwStore, &gwErr](const char *table,
                                              const QHash<QString, QString> &vals) {
            const QString t = QLatin1String(table);
            const TableDef *def = findTable(t);
            RecordRow row = gwStore.blankRow(t);
            for (QHash<QString, QString>::const_iterator it = vals.constBegin();
                 it != vals.constEnd(); ++it) {
                row[def->indexOf(it.key())] = it.value();
            }
            return gwStore.appendFixture(t, row, &gwErr);
        };
        addGw("CFGSITE", {{QStringLiteral("SITEID"), QStringLiteral("1")},
                          {QStringLiteral("SITENAME"), QStringLiteral("通管站")}});
        addGw("CFGBAY", {{QStringLiteral("BAYID"), QStringLiteral("1")},
                         {QStringLiteral("BAYNAME"), QStringLiteral("间隔1")},
                         {QStringLiteral("SITEID"), QStringLiteral("1")}});
        addGw("CFGUNITMODEL", {{QStringLiteral("UNITMODELID"), QStringLiteral("1")},
                               {QStringLiteral("UNITMODELNAME"), QStringLiteral("M104")},
                               {QStringLiteral("UNITTYPE"), QStringLiteral("1")}});
        addGw("RTUNITINFO", {{QStringLiteral("UNITID"), QStringLiteral("1")},
                             {QStringLiteral("UNITNAME"), QStringLiteral("测控1")},
                             {QStringLiteral("SITEID"), QStringLiteral("1")},
                             {QStringLiteral("BAYID"), QStringLiteral("1")},
                             {QStringLiteral("UNITMODELID"), QStringLiteral("1")},
                             {QStringLiteral("NODEALIAID"), QStringLiteral("10")},
                             {QStringLiteral("PORTLOGICID"), QStringLiteral("1")},
                             {QStringLiteral("PROTOCOL"), QStringLiteral("104")},
                             {QStringLiteral("COMMADDR"), QStringLiteral("1")},
                             {QStringLiteral("IPA"), QStringLiteral("127.0.0.1")},
                             {QStringLiteral("PORTA"), QStringLiteral("2404")}});
        addGw("RTUNITINFO", {{QStringLiteral("UNITID"), QStringLiteral("2")},
                             {QStringLiteral("UNITNAME"), QStringLiteral("测控2")},
                             {QStringLiteral("SITEID"), QStringLiteral("1")},
                             {QStringLiteral("BAYID"), QStringLiteral("1")},
                             {QStringLiteral("UNITMODELID"), QStringLiteral("1")},
                             {QStringLiteral("NODEALIAID"), QStringLiteral("10")},
                             {QStringLiteral("PORTLOGICID"), QStringLiteral("1")},
                             {QStringLiteral("PROTOCOL"), QStringLiteral("104")},
                             {QStringLiteral("COMMADDR"), QStringLiteral("2")},
                             {QStringLiteral("IPA"), QStringLiteral("127.0.0.1")},
                             {QStringLiteral("PORTA"), QStringLiteral("2404")}});
        const QVector<ValidationIssue> gwOkIssues = validateDatabaseConfig(&gwStore);
        bool gwFalseNetErr = false;
        for (int i = 0; i < gwOkIssues.size(); ++i) {
            if (gwOkIssues.at(i).ruleId == QLatin1String("DB.UNIT_NET")) {
                gwFalseNetErr = true;
            }
        }
        expect(!gwFalseNetErr,
               QStringLiteral("同采集口不同通讯地址的多台 IEC 104 装置共用通管机 IP:PORT 不误报地址冲突"));

        addGw("RTUNITINFO", {{QStringLiteral("UNITID"), QStringLiteral("3")},
                             {QStringLiteral("UNITNAME"), QStringLiteral("跨口冲突测控")},
                             {QStringLiteral("SITEID"), QStringLiteral("1")},
                             {QStringLiteral("BAYID"), QStringLiteral("1")},
                             {QStringLiteral("UNITMODELID"), QStringLiteral("1")},
                             {QStringLiteral("NODEALIAID"), QStringLiteral("10")},
                             {QStringLiteral("PORTLOGICID"), QStringLiteral("2")},
                             {QStringLiteral("PROTOCOL"), QStringLiteral("104")},
                             {QStringLiteral("COMMADDR"), QStringLiteral("1")},
                             {QStringLiteral("IPA"), QStringLiteral("127.0.0.1")},
                             {QStringLiteral("PORTA"), QStringLiteral("2404")}});
        const QVector<ValidationIssue> gwConflictIssues = validateDatabaseConfig(&gwStore);
        bool gwCaughtCrossPort = false;
        for (int i = 0; i < gwConflictIssues.size(); ++i) {
            if (gwConflictIssues.at(i).ruleId == QLatin1String("DB.UNIT_NET")) {
                gwCaughtCrossPort = true;
            }
        }
        expect(gwCaughtCrossPort,
               QStringLiteral("不同采集口争抢同一对端 IP:PORT 时命中 DB.UNIT_NET 冲突"));
    }

    // 4) 外框检查全覆盖：单页检查（总览页/二次设备页/通讯节点页/报表页）、未保存业务规则实时检出、
    //    隐藏的信息输出自动弹出、六大分区全库检查以及一键自动修复。
    const QStringList singleCheckKeys = QStringList()
                                        << QStringLiteral("db.network")
                                        << QStringLiteral("db.units:1")
                                        << QStringLiteral("comm.node:10")
                                        << QStringLiteral("report:builtin:1");
    for (int i = 0; i < singleCheckKeys.size(); ++i) {
        ConfigPage *pg = window->openPage(singleCheckKeys.at(i));
        const int beforeOne = app->context()->messages()->rowCount();
        window->checkCurrent();
        expect(pg != nullptr && app->context()->messages()->rowCount() > beforeOne,
               QStringLiteral("单页检查实际输出消息：") + singleCheckKeys.at(i));
    }

    // 端口详情页未保存非法 IPv4 时点工具栏「检查当前页」，不再假通过，而是通过内存快照触发业务规则报错。
    if (RecordPage *ethPort =
            qobject_cast<RecordPage *>(window->openPage(QStringLiteral("comm.port:2")))) {
        RecordBuffer *pBuf = ethPort->forms().first()->buffer();
        const int ipCol = pBuf->definition()->indexOf(QStringLiteral("PARANETADDR"));
        if (ipCol >= 0 && pBuf->count() > 0) {
            ethPort->undoStack()->push(
                RecordBuffer::makeSetCell(pBuf, 0, ipCol, QStringLiteral("999.1.1.1")));
            const int beforePortCheck = app->context()->messages()->rowCount();
            window->checkCurrent();
            bool caughtIpError = false;
            for (int r = beforePortCheck; r < app->context()->messages()->rowCount(); ++r) {
                if (app->context()->messages()->entry(r).level == MessageLevel::Error &&
                    app->context()->messages()->entry(r).text.contains(QStringLiteral("999.1.1.1"))) {
                    caughtIpError = true;
                }
            }
            expect(caughtIpError,
                   QStringLiteral("通讯端口页未保存非法 IP 时「检查当前页」触发业务规则报错"));
            ethPort->undoStack()->undo();
        }
    }

    // 顺控票详情页未保存悬空控制目标时，「检查当前页」与「全库检查」均能检出未保存错误；同时自动弹出被关闭的信息输出栏。
    QDockWidget *logDock = window->findChild<QDockWidget *>(QStringLiteral("dock.messages"));
    if (RecordPage *seqTicket =
            qobject_cast<RecordPage *>(window->openPage(QStringLiteral("seq.ticket:1")))) {
        RecordBuffer *itemBuf = seqTicket->grids().first()->buffer();
        const int devCol = itemBuf->definition()->indexOf(QStringLiteral("DEVICEID"));
        if (devCol >= 0 && itemBuf->count() > 0) {
            seqTicket->undoStack()->push(
                RecordBuffer::makeSetCell(itemBuf, 0, devCol, QStringLiteral("999999")));
            const int beforeSeqCheck = app->context()->messages()->rowCount();
            window->checkCurrent();
            bool caughtSeqSingle = false;
            for (int r = beforeSeqCheck; r < app->context()->messages()->rowCount(); ++r) {
                if (app->context()->messages()->entry(r).level == MessageLevel::Error &&
                    app->context()->messages()->entry(r).text.contains(QStringLiteral("999999"))) {
                    caughtSeqSingle = true;
                }
            }
            expect(caughtSeqSingle,
                   QStringLiteral("顺控票页未保存悬空目标时「检查当前页」检出错误"));

            if (logDock != nullptr) {
                logDock->hide();
            }
            const int beforeProjDirty = app->context()->messages()->rowCount();
            window->checkProject();
            bool caughtSeqProj = false;
            QSet<QString> seenModules;
            for (int r = beforeProjDirty; r < app->context()->messages()->rowCount(); ++r) {
                const MessageEntry &ent = app->context()->messages()->entry(r);
                seenModules.insert(ent.module);
                if (ent.level == MessageLevel::Error &&
                    ent.text.contains(QStringLiteral("999999"))) {
                    caughtSeqProj = true;
                }
            }
            expect(caughtSeqProj && (logDock == nullptr || logDock->isVisible()),
                   QStringLiteral("全库检查合并打开页未保存改动并自动重新弹出信息输出停靠窗"));
            expect(seenModules.size() >= 6,
                   QStringLiteral("全库检查覆盖数据库、图形、报表、通讯、程序化操作与 AGVC 六大分区"));
            seqTicket->undoStack()->undo();
        }
    }

    const int beforeLogs = app->context()->messages()->rowCount();
    window->checkProject();
    expect(app->context()->messages()->rowCount() > beforeLogs,
           QStringLiteral("P0-6：StudioWindow::checkProject 触发全工程静态校验并输出消息"));
    window->setCloseAnswer(CloseAnswer::Discard);
    window->closePages(QStringList(), QString());
    settle();
    expect(window->repairProject(),
           QStringLiteral("StudioWindow::repairProject 执行数据库与通讯自动修复成功"));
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
