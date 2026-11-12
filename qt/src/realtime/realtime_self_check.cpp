#include "realtime_self_check.h"

#include "binding_model.h"
#include "memory_store.h"
#include "realtime_page.h"
#include "realtime_style.h"
#include "realtime_table_model.h"

#include "arp/ui/palette.h"
#include "arp/ui/status_tone.h"

#include <QApplication>
#include <QAbstractItemView>
#include <QBrush>
#include <QColor>
#include <QHeaderView>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QRegExp>
#include <QScrollArea>
#include <QScrollBar>
#include <QSplitter>
#include <QStringList>
#include <QTabBar>
#include <QTabWidget>
#include <QTableView>
#include <QTextStream>

namespace arp {

namespace {

void fail(QStringList *errors, const QString &message)
{
    errors->append(message);
}

void checkColumns(QStringList *errors)
{
    if (tableCount() != 6) {
        fail(errors, QStringLiteral("页签数不是 6"));
    }
    const char *titles[] = {"遥测", "遥信", "遥脉", "遥控", "计算量", "越限告警"};
    const char *tables[] = {"RTANALOG", "RTDIGITAL", "RTPOWER", "RTCONTROL", "RTCALCULATION", "HTBREAKLIMITLOG"};
    for (int index = 0; index < tableCount(); ++index) {
        const TableSpec &spec = tableSpecAt(index);
        if (qstrcmp(spec.tableName, tables[index]) != 0) {
            fail(errors, QStringLiteral("表顺序不符：") + QString::fromLatin1(spec.tableName));
        }
        if (qstrcmp(spec.tabTitle, titles[index]) != 0) {
            fail(errors, QStringLiteral("页签标题不符：") + QString::fromUtf8(spec.tabTitle));
        }
        QStringList display;
        for (int column = 0; column < spec.columnCount; ++column) {
            const QString name = QString::fromLatin1(spec.columns[column].name);
            if (name.isEmpty() || spec.columns[column].header == 0 || spec.columns[column].header[0] == '\0') {
                fail(errors, QStringLiteral("空列：") + QString::fromLatin1(spec.tableName));
            }
            if (display.contains(name)) {
                fail(errors, QStringLiteral("重复列：") + name);
            }
            display.append(name);
        }
        QStringList sql;
        for (int column = 0; column < sqlColumnCount(spec.kind); ++column) {
            sql.append(QString::fromLatin1(sqlColumnAt(spec.kind, column)));
        }
        if (display.size() != sql.size()) {
            fail(errors, QString::fromLatin1(spec.tableName) + QStringLiteral(" 列数 %1，结构 %2")
                 .arg(display.size()).arg(sql.size()));
        }
        for (int column = 0; column < sql.size(); ++column) {
            if (!display.contains(sql.at(column))) {
                fail(errors, QString::fromLatin1(spec.tableName) + QStringLiteral(" 缺少 ") + sql.at(column));
            }
        }
        for (int column = 0; column < display.size(); ++column) {
            if (!sql.contains(display.at(column))) {
                fail(errors, QString::fromLatin1(spec.tableName) + QStringLiteral(" 多出 ") + display.at(column));
            }
        }
    }

    const char *analogNeed[] = {
        "REALVALUE", "STATUS", "BREAKLIMIT", "ALARMTOP", "ALARMTOPDEATH", "ALARMBOTTOM",
        "ALARMBOTTOMDEATH", "ALARMHITOP", "ALARMLOWBOTTOM", "CALCID"
    };
    for (int i = 0; i < int(sizeof(analogNeed) / sizeof(analogNeed[0])); ++i) {
        if (columnIndex(TableKind::Analog, analogNeed[i]) < 0) {
            fail(errors, QStringLiteral("遥测缺少 ") + QString::fromLatin1(analogNeed[i]));
        }
    }
    const char *banned[] = {
        "AUTOACKOVERLIMITNUM", "AUTOACKOVERLIMITTIME", "OVERLIMITCLASSIFICATIONON",
        "OVERLIMITID", "ALARMTOP", "EXPRESSION", "REALVALUE"
    };
    for (int i = 0; i < int(sizeof(banned) / sizeof(banned[0])); ++i) {
        if (columnIndex(TableKind::BreakLimit, banned[i]) >= 0) {
            fail(errors, QStringLiteral("越限列表混入了 ") + QString::fromLatin1(banned[i]));
        }
    }
}

void checkSecrets(MemoryStore *store, QStringList *errors)
{
    const QRegExp ip(QStringLiteral("\\d{1,3}\\.\\d{1,3}\\.\\d{1,3}\\.\\d{1,3}"));
    const QStringList bannedWords = QStringList()
        << QStringLiteral("口令")
        << QStringLiteral("password")
        << QStringLiteral("passwd")
        << QStringLiteral("变电站");
    for (int index = 0; index < tableCount(); ++index) {
        RealtimeTableModel model(store, tableSpecAt(index).kind);
        for (int row = 0; row < model.rowCount(); ++row) {
            for (int column = 0; column < model.columnCount(); ++column) {
                const QString shown = model.data(model.index(row, column), Qt::DisplayRole).toString();
                const QString raw = model.data(model.index(row, column), Qt::UserRole).toString();
                const QStringList texts = QStringList() << shown << raw;
                for (int textIndex = 0; textIndex < texts.size(); ++textIndex) {
                    const QString &text = texts.at(textIndex);
                    if (ip.indexIn(text) >= 0) {
                        fail(errors, QStringLiteral("出现了 IP：") + text);
                    }
                    for (int word = 0; word < bannedWords.size(); ++word) {
                        if (text.contains(bannedWords.at(word), Qt::CaseInsensitive)) {
                            fail(errors, QStringLiteral("出现了禁用词：") + text);
                        }
                    }
                }
            }
        }
    }
    for (int row = 0; row < store->rowCount(TableKind::BreakLimit); ++row) {
        const QString site = store->cellByName(TableKind::BreakLimit, row, "SITENAME").toString();
        const QString bay = store->cellByName(TableKind::BreakLimit, row, "BAYNAME").toString();
        const QString equip = store->cellByName(TableKind::BreakLimit, row, "EQUIPNAME").toString();
        if (!site.isEmpty() || !bay.isEmpty() || !equip.isEmpty()) {
            fail(errors, QStringLiteral("越限样例写了名称字段"));
        }
    }
}

void checkData(MemoryStore *store, QStringList *errors)
{
    if (!store->loadError().isEmpty()) {
        fail(errors, QStringLiteral("样例列名无效：") + store->loadError());
    }
    if (store->rowCount(TableKind::Analog) != 4 || store->rowCount(TableKind::BreakLimit) != 2) {
        fail(errors, QStringLiteral("样例行数不符"));
    }
    checkSecrets(store, errors);

    RealtimeTableModel calculation(store, TableKind::Calculation);
    const int expression = columnIndex(TableKind::Calculation, "EXPRESSION");
    const int calc501 = store->rowOf(TableKind::Calculation, "CALCID", 501);
    const int calc502 = store->rowOf(TableKind::Calculation, "CALCID", 502);
    const QString configured = calculation.data(calculation.index(calc501, expression), Qt::DisplayRole).toString();
    const QString empty = calculation.data(calculation.index(calc502, expression), Qt::DisplayRole).toString();
    if (!configured.startsWith(QStringLiteral("已配置"))) {
        fail(errors, QStringLiteral("表达式未按字节数显示：") + configured);
    }
    if (empty != QStringLiteral("未配置")) {
        fail(errors, QStringLiteral("空表达式显示不符：") + empty);
    }
    if (configured.contains(QStringLiteral("+")) || configured.contains(QStringLiteral("return"))) {
        fail(errors, QStringLiteral("表达式被当成公式显示"));
    }

    BindingModel binding(store);
    bool found = false;
    for (int row = 0; row < binding.rowCount(); ++row) {
        const QString table = binding.data(binding.index(row, 0), Qt::UserRole).toString();
        const QString id = binding.data(binding.index(row, 1), Qt::DisplayRole).toString();
        const QString calc = binding.data(binding.index(row, 3), Qt::DisplayRole).toString();
        if (binding.data(binding.index(row, 3), Qt::UserRole).toString() != QLatin1String("CALCID")) {
            fail(errors, QStringLiteral("绑定列没有落到 CALCID"));
        }
        if (calc == QLatin1String("0")) {
            fail(errors, QStringLiteral("绑定列出了空 CALCID"));
        }
        if (table == QLatin1String("RTANALOG") && id == QLatin1String("102") && calc == QLatin1String("501")) {
            found = true;
        }
    }
    if (!found) {
        fail(errors, QStringLiteral("没有找到线路电流到计算量 501 的绑定"));
    }

    const int analogRow = store->rowOf(TableKind::Analog, "YCSIGNALID", 102);
    const double top = store->cellByName(TableKind::Analog, analogRow, "ALARMTOP").toDouble();
    const int breakRows = store->rowCount(TableKind::BreakLimit);
    if (store->stats().ycDepth != 3) {
        fail(errors, QStringLiteral("初始遥测队列深度不符"));
    }
    store->pump();
    if (store->cellByName(TableKind::Analog, analogRow, "REALVALUE").toDouble() != 390.0) {
        fail(errors, QStringLiteral("遥测队列没有写入 REALVALUE"));
    }
    if (store->cellByName(TableKind::Analog, analogRow, "BREAKLIMIT").toLongLong() != 0) {
        fail(errors, QStringLiteral("遥测队列没有写入 BREAKLIMIT"));
    }
    if (store->cellByName(TableKind::Analog, analogRow, "ALARMTOP").toDouble() != top) {
        fail(errors, QStringLiteral("队列改动了限值列"));
    }
    if (store->rowCount(TableKind::BreakLimit) != breakRows) {
        fail(errors, QStringLiteral("队列改写了 HTBREAKLIMITLOG"));
    }
    const int digitalRow = store->rowOf(TableKind::Digital, "YXSIGNALID", 303);
    if (store->cellByName(TableKind::Digital, digitalRow, "REALVALUE").toLongLong() != 1) {
        fail(errors, QStringLiteral("SOE 没有刷新遥信实时值"));
    }
    if (columnIndex(TableKind::Digital, "STARTMS") >= 0 || columnIndex(TableKind::Digital, "MSEC") >= 0) {
        fail(errors, QStringLiteral("遥信表被加了毫秒列"));
    }
    const QueueStats stats = store->stats();
    if (!stats.hasLastSoe || stats.lastSoeId != 303 || stats.lastSoeMsec != 15) {
        fail(errors, QStringLiteral("SOE 毫秒没有留在队列语义里"));
    }
    if (stats.ycDepth > MemoryStore::kQueueCap) {
        fail(errors, QStringLiteral("队列超过上限"));
    }

    const int controlRow = store->rowOf(TableKind::Control, "CTRLSIGNALID", 201);
    const qint64 closePoint = store->cellByName(TableKind::Control, controlRow, "CLOSEPOINTID").toLongLong();
    const QString closeText = store->cellByName(TableKind::Control, controlRow, "CLOSEDESCRIPTION").toString();
    if (!store->submitCommand(controlRow, CommandStep::Select, closeText)) {
        fail(errors, QStringLiteral("命令没有入队"));
    }
    if (store->commandTraceCount() != 1 || !store->commandTraceAt(0).inQueue) {
        fail(errors, QStringLiteral("命令跟踪不在队列中"));
    }
    store->pump();
    if (store->stats().commandDepth != 0) {
        fail(errors, QStringLiteral("命令队列没有出队"));
    }
    if (store->commandTraceAt(0).inQueue) {
        fail(errors, QStringLiteral("出队后仍显示在队列中"));
    }
    if (store->cellByName(TableKind::Control, controlRow, "CLOSEPOINTID").toLongLong() != closePoint
        || store->cellByName(TableKind::Control, controlRow, "CLOSEDESCRIPTION").toString() != closeText) {
        fail(errors, QStringLiteral("命令桩改写了 RTCONTROL"));
    }

    int dropped = 0;
    for (int i = 0; i < 80; ++i) {
        YcQueueItem item;
        item.YCSIGNALID = 101;
        item.REALVALUE = 1.0;
        item.STATUS = 0;
        item.BREAKLIMIT = 0;
        item.CURRENTTIMETAG = QDateTime::currentDateTime();
        if (!store->enqueueYc(item)) {
            ++dropped;
        }
    }
    if (store->stats().ycDepth != MemoryStore::kQueueCap || dropped <= 0) {
        fail(errors, QStringLiteral("队列上限没有挡住新项"));
    }
}

bool greenDominant(const QColor &color)
{
    return color.isValid()
        && color.green() > 80
        && color.green() > color.red() + 10
        && color.green() > color.blue() + 10;
}

int columnOf(RealtimePage *page, int tab, const char *name)
{
    for (int column = 0; column < page->columnCount(tab); ++column) {
        if (page->columnName(tab, column) == QLatin1String(name)) {
            return column;
        }
    }
    return -1;
}

QString cellText(QTableView *view, int row, int column)
{
    if (view == 0 || view->model() == 0 || row < 0 || column < 0) {
        return QString();
    }
    return view->model()->data(view->model()->index(row, column), Qt::DisplayRole).toString();
}

int rowContaining(QTableView *view, int column, const QString &piece)
{
    if (view == 0 || view->model() == 0 || column < 0) {
        return -1;
    }
    for (int row = 0; row < view->model()->rowCount(); ++row) {
        if (cellText(view, row, column).contains(piece)) {
            return row;
        }
    }
    return -1;
}

QColor backgroundAt(QTableView *view, int row, int column)
{
    if (view == 0 || view->model() == 0 || row < 0 || column < 0) {
        return QColor();
    }
    const QVariant value = view->model()->data(view->model()->index(row, column), Qt::BackgroundRole);
    if (!value.isValid()) {
        return QColor();
    }
    return value.value<QBrush>().color();
}

QSplitter *controlSplit(RealtimePage *page)
{
    const QList<QSplitter *> splits = page->findChildren<QSplitter *>(QStringLiteral("realtimeSplit"));
    return splits.size() == 1 ? splits.first() : 0;
}

QScrollArea *railOf(QWidget *widget)
{
    QWidget *parent = widget == 0 ? 0 : widget->parentWidget();
    while (parent != 0) {
        QScrollArea *area = qobject_cast<QScrollArea *>(parent);
        if (area != 0 && area->objectName() == QLatin1String("realtimeRailRight")) {
            return area;
        }
        parent = parent->parentWidget();
    }
    return 0;
}

bool buttonInRail(QScrollArea *rail, QWidget *widget)
{
    if (rail == 0 || widget == 0 || rail->viewport() == 0) {
        return false;
    }
    const QRect button(widget->mapTo(rail->viewport(), QPoint(0, 0)), widget->size());
    const QRect viewport(QPoint(0, 0), rail->viewport()->size());
    return viewport.contains(button);
}

bool widgetCanShow(QWidget *widget, QString *why)
{
    if (widget == 0 || !widget->isVisible()) {
        *why = QStringLiteral("控件不可见");
        return false;
    }
    const int hint = widget->sizeHint().width();
    if (widget->width() + 1 >= hint) {
        return true;
    }
    QWidget *parent = widget->parentWidget();
    while (parent != 0) {
        QScrollArea *area = qobject_cast<QScrollArea *>(parent);
        if (area != 0 && area->widget() != 0) {
            const QPoint corner = widget->mapTo(area->widget(), QPoint(widget->width(), 0));
            if (area->widget()->width() >= corner.x()
                && area->horizontalScrollBarPolicy() != Qt::ScrollBarAlwaysOff) {
                return true;
            }
        }
        parent = parent->parentWidget();
    }
    *why = QStringLiteral("宽度 %1 小于需要的 %2").arg(widget->width()).arg(hint);
    return false;
}

void settle()
{
    for (int i = 0; i < 6; ++i) {
        QApplication::processEvents();
    }
}

/* 页签、表头和过滤：六页的文案和表；页头一个过滤框按页各记一份文字；表格不省略、不换行。 */
void checkTabsAndFilter(RealtimePage *page, QStringList *errors)
{
    if (page->tabCount() != 6) {
        fail(errors, QStringLiteral("窗口页签数不是 6"));
    }
    const QStringList titles = QStringList()
        << QStringLiteral("遥测") << QStringLiteral("遥信") << QStringLiteral("遥脉")
        << QStringLiteral("遥控") << QStringLiteral("计算量") << QStringLiteral("越限告警");
    for (int index = 0; index < titles.size(); ++index) {
        if (page->tabTitle(index) != titles.at(index)) {
            fail(errors, QStringLiteral("页签文案不符：") + page->tabTitle(index));
        }
    }
    if (page->tableName(5) != QLatin1String("HTBREAKLIMITLOG")) {
        fail(errors, QStringLiteral("最后一页不是 HTBREAKLIMITLOG"));
    }
    if (page->currentTab() != 0) {
        fail(errors, QStringLiteral("打开窗口时不在遥测页"));
    }
    if (page->columnName(0, 2) != QLatin1String("REALVALUE") || page->columnHeader(0, 2) != QStringLiteral("实时值")) {
        fail(errors, QStringLiteral("遥测实时值列没有用中文表头绑 REALVALUE"));
    }
    if (page->columnName(5, 0) != QLatin1String("LOCALID") || page->columnHeader(5, 0) != QStringLiteral("本地序号")) {
        fail(errors, QStringLiteral("越限表头没有绑 LOCALID"));
    }

    QLineEdit *filter = page->findChild<QLineEdit *>(QStringLiteral("realtimeFilter"));
    if (filter == 0 || !filter->isClearButtonEnabled() || filter->placeholderText().isEmpty()) {
        fail(errors, QStringLiteral("页头缺少过滤框"));
        return;
    }
    if (page->summaryText() != QStringLiteral("共 4 点")) {
        fail(errors, QStringLiteral("页头点数摘要不符：") + page->summaryText());
    }
    if (page->alarmSummaryText() != QStringLiteral("越限 1")) {
        fail(errors, QStringLiteral("页头越限摘要不符：") + page->alarmSummaryText());
    }
    page->setFilter(0, QStringLiteral("线路电流"));
    if (page->visibleRowCount(0) != 1 || page->sourceRowCount(0) != 4 || filter->text() != QStringLiteral("线路电流")) {
        fail(errors, QStringLiteral("过滤没有只留下匹配行"));
    }
    if (page->summaryText() != QStringLiteral("显示 1 / 共 4 点")) {
        fail(errors, QStringLiteral("过滤后摘要没有写明显示几点：") + page->summaryText());
    }
    page->setCurrentTab(1);
    settle();
    if (!filter->text().isEmpty() || page->visibleRowCount(1) != page->sourceRowCount(1)) {
        fail(errors, QStringLiteral("换页后过滤框没有换成该页的过滤文字"));
    }
    page->setCurrentTab(0);
    settle();
    if (filter->text() != QStringLiteral("线路电流")) {
        fail(errors, QStringLiteral("回到遥测页后过滤文字丢了"));
    }
    page->setFilter(0, QString());
    if (page->visibleRowCount(0) != 4 || !filter->text().isEmpty()) {
        fail(errors, QStringLiteral("清空过滤后行数没有恢复"));
    }

    const QList<QTableView *> views = page->findChildren<QTableView *>();
    for (int viewIndex = 0; viewIndex < views.size(); ++viewIndex) {
        QTableView *view = views.at(viewIndex);
        if (view->textElideMode() != Qt::ElideNone || view->horizontalHeader()->textElideMode() != Qt::ElideNone) {
            fail(errors, view->objectName() + QStringLiteral(" 仍会省略文字"));
        }
        if (view->wordWrap()) {
            fail(errors, view->objectName() + QStringLiteral(" 单元格换行"));
        }
    }
    QTabBar *bar = page->findChild<QTabWidget *>()->tabBar();
    if (bar->elideMode() != Qt::ElideNone) {
        fail(errors, QStringLiteral("页签会省略文字"));
    }
    for (int index = 1; index < page->tabCount(); ++index) {
        if (bar->tabTextColor(index) != bar->tabTextColor(0)) {
            fail(errors, QStringLiteral("页签文字色不一致"));
        }
    }
}

/* 每页的文字不被裁切：说明按换行高度撑开，单行文字要么够宽要么在可横向滚动的区里；表头不被裁切。 */
void checkNothingClipped(RealtimePage *page, QStringList *errors)
{
    for (int index = 0; index < page->tabCount(); ++index) {
        page->setCurrentTab(index);
        settle();
        const QList<QLabel *> labels = page->findChildren<QLabel *>();
        for (int i = 0; i < labels.size(); ++i) {
            QLabel *label = labels.at(i);
            if (!label->isVisible() || label->text().isEmpty()) {
                continue;
            }
            if (label->wordWrap()) {
                const int needed = label->heightForWidth(qMax(1, label->width()));
                if (label->height() + 2 < needed) {
                    fail(errors, QStringLiteral("说明被裁切：") + label->text());
                }
                continue;
            }
            QString why;
            if (!widgetCanShow(label, &why)) {
                fail(errors, label->text() + QStringLiteral(" ") + why);
            }
        }
        QTableView *view = page->tableView(index);
        if (view->model() != 0) {
            const QFontMetrics metrics(view->horizontalHeader()->font());
            for (int column = 0; column < view->model()->columnCount(); ++column) {
                const QString text = view->model()->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString();
                const int needed = metrics.boundingRect(text).width();
                if (view->columnWidth(column) + 1 < needed) {
                    fail(errors, page->tabTitle(index) + QStringLiteral(" 表头被裁切：") + text);
                }
            }
        }
        // 表格占满页宽：没有侧栏的页，表格宽度就是页签内容宽度减去边距。
        if (index != 3) {
            QWidget *tabPage = page->findChild<QTabWidget *>()->widget(index);
            if (view->width() + 2 * 4 + 1 < tabPage->width()) {
                fail(errors, page->tabTitle(index) + QStringLiteral(" 表格没有占满宽度"));
            }
        }
    }
}

/* 遥控：右侧操作栏写明当前遥控，三个按钮可见可达，按钮按主次着色；命令只入队，不改遥控表。 */
void checkControl(RealtimeWindow *window, QStringList *errors)
{
    RealtimePage *page = window->page();
    page->setCurrentTab(3);
    settle();
    const QList<QPushButton *> buttons = page->findChildren<QPushButton *>();
    if (buttons.size() < 3) {
        fail(errors, QStringLiteral("遥控按钮不全"));
    }
    for (int i = 0; i < buttons.size(); ++i) {
        if (!buttons.at(i)->isVisible()) {
            continue;
        }
        QString why;
        if (!widgetCanShow(buttons.at(i), &why)) {
            fail(errors, buttons.at(i)->text() + QStringLiteral(" ") + why);
        }
    }
    QLabel *target = page->findChild<QLabel *>(QStringLiteral("commandTarget"));
    if (target == 0 || !target->text().contains(QStringLiteral("断路器遥控"))) {
        fail(errors, QStringLiteral("遥控操作栏没有写明当前遥控"));
    }
    if (!page->selectFirstControlRow() || !page->submitCurrentCommand(CommandStep::Execute)) {
        fail(errors, QStringLiteral("窗口里的遥控入口没有入队"));
    }
    if (page->store()->stats().commandDepth != 1) {
        fail(errors, QStringLiteral("窗口命令队列深度不是 1"));
    }
    if (!page->queueText().contains(QStringLiteral("命令 1/64"))) {
        fail(errors, QStringLiteral("页脚队列没有跟上命令入队：") + page->queueText());
    }
    const int controlRow = page->store()->rowOf(TableKind::Control, "CTRLSIGNALID", 201);
    if (page->store()->cellByName(TableKind::Control, controlRow, "CLOSEDESCRIPTION").toString() != QStringLiteral("合闸")) {
        fail(errors, QStringLiteral("窗口命令改写了合闸描述"));
    }
    QPushButton *selectButton = page->findChild<QPushButton *>(QStringLiteral("selectButton"));
    QPushButton *executeButton = page->findChild<QPushButton *>(QStringLiteral("executeButton"));
    QPushButton *cancelButton = page->findChild<QPushButton *>(QStringLiteral("cancelButton"));
    if (selectButton == 0 || executeButton == 0 || cancelButton == 0) {
        fail(errors, QStringLiteral("遥控按钮缺失"));
        return;
    }
    const QColor executeFill = executeButton->palette().color(QPalette::Button);
    if (executeFill != arp::ui::Palette::accent() || !executeButton->font().bold()) {
        fail(errors, QStringLiteral("执行按钮不是主按钮样式"));
    }
    if (cancelButton->palette().color(QPalette::Button) == executeFill || cancelButton->font().bold()) {
        fail(errors, QStringLiteral("执行和撤销样式没有分开"));
    }
    QScrollArea *rail = railOf(cancelButton);
    if (rail == 0 || rail->verticalScrollBarPolicy() == Qt::ScrollBarAlwaysOff) {
        fail(errors, QStringLiteral("遥控操作不在可滚侧栏里"));
    } else if (target != 0 && (selectButton->mapTo(rail->widget(), QPoint(0, 0)).y()
                               <= target->mapTo(rail->widget(), QPoint(0, 0)).y())) {
        fail(errors, QStringLiteral("遥控按钮没有排在当前遥控下面"));
    }
}

/* 版面：页头、页签、页脚三段，根边距和间距 4；遥控页是表格加右侧栏的两栏，加宽时只长表格。 */
void checkLayout(RealtimeWindow *window, QStringList *errors)
{
    RealtimePage *page = window->page();
    const QMargins root = page->layout()->contentsMargins();
    if (root.left() != 4 || root.top() != 4 || root.right() != 4 || root.bottom() != 4
        || page->layout()->spacing() != 4) {
        fail(errors, QStringLiteral("根边距或间距不是 4"));
    }
    QWidget *header = page->findChild<QWidget *>(QStringLiteral("realtimeHeader"));
    QWidget *footer = page->findChild<QWidget *>(QStringLiteral("realtimeFooter"));
    QTabWidget *tabs = page->findChild<QTabWidget *>(QStringLiteral("realtimeTabs"));
    if (header == 0 || footer == 0 || tabs == 0
        || !(header->geometry().bottom() < tabs->geometry().top() && tabs->geometry().bottom() < footer->geometry().top())) {
        fail(errors, QStringLiteral("页头、页签、页脚没有上下排开"));
    }
    if (header != 0 && header->palette().color(QPalette::Window) != arp::ui::Palette::panel()) {
        fail(errors, QStringLiteral("页头不是面板色"));
    }

    page->setCurrentTab(3);
    window->resize(900, 720);
    settle();
    QSplitter *split = controlSplit(page);
    if (split == 0 || split->count() != 2 || split->handleWidth() != 4) {
        fail(errors, QStringLiteral("遥控页两栏结构不符"));
        return;
    }
    const QList<int> narrow = split->sizes();
    window->resize(1300, 720);
    settle();
    const QList<int> wide = split->sizes();
    if (narrow.size() != 2 || wide.size() != 2 || wide.at(0) <= narrow.at(0) || qAbs(wide.at(1) - narrow.at(1)) > 2) {
        fail(errors, QStringLiteral("遥控页加宽时不是只长表格"));
    }
    QScrollArea *right = qobject_cast<QScrollArea *>(split->widget(1));
    if (right == 0 || right->minimumWidth() != 200 || right->maximumWidth() != 320
        || wide.at(1) < 200 || wide.at(1) > 320 || wide.at(0) <= wide.at(1)) {
        fail(errors, QStringLiteral("遥控页栏宽不在范围内"));
    }
    if (page->findChildren<QSplitter *>().size() != 1) {
        fail(errors, QStringLiteral("只有遥控页有侧栏"));
    }
}

/* 着色：正常不着色，越上限红底 ▲，超下限琥珀底 ▼，品质异常灰紫；都取 arp_ui 的状态色，没有绿底。 */
void checkColors(RealtimePage *page, QStringList *errors)
{
    if (realtimeAlarmBackground() != arp::ui::StatusColors::background(arp::ui::StatusTone::Alarm, true)
        || realtimeLowAlarmBackground() != arp::ui::StatusColors::background(arp::ui::StatusTone::LowAlarm, true)
        || realtimeInvalidBackground() != arp::ui::StatusColors::background(arp::ui::StatusTone::CommBreak, true)) {
        fail(errors, QStringLiteral("实时页着色没有用共享状态色"));
    }
    if (greenDominant(realtimeLowAlarmBackground()) || greenDominant(realtimeLowAlarmForeground())) {
        fail(errors, QStringLiteral("超下限配色仍偏绿"));
    }
    if (realtimeLowAlarmBackground() == realtimeAlarmBackground()
        || realtimeInvalidBackground() == realtimeAlarmBackground()) {
        fail(errors, QStringLiteral("越上限、超下限、品质异常的底色没有分开"));
    }
    const QList<QWidget *> swatches = page->findChildren<QWidget *>(QStringLiteral("legendSwatch"));
    if (swatches.size() != 3) {
        fail(errors, QStringLiteral("页脚图例不是三项"));
    }
    if (!page->styleSheet().isEmpty()) {
        fail(errors, QStringLiteral("实时页使用了样式表"));
    }
    const QList<QWidget *> children = page->findChildren<QWidget *>();
    for (int i = 0; i < children.size(); ++i) {
        if (!children.at(i)->styleSheet().isEmpty()) {
            fail(errors, QStringLiteral("实时页控件使用了样式表：") + children.at(i)->objectName());
        }
    }

    const QStringList bannedUi = QStringList()
        << QStringLiteral("RTCONTROL") << QStringLiteral("HTBREAKLIMITLOG")
        << QStringLiteral("scada") << QStringLiteral("SCADA");
    const QList<QLabel *> labels = page->findChildren<QLabel *>();
    for (int i = 0; i < labels.size(); ++i) {
        for (int word = 0; word < bannedUi.size(); ++word) {
            if (labels.at(i)->text().contains(bannedUi.at(word), Qt::CaseInsensitive)) {
                fail(errors, QStringLiteral("界面仍有开发者句：") + labels.at(i)->text());
            }
        }
    }

    QTableView *analog = page->tableView(0);
    const int analogName = columnOf(page, 0, "YCSIGNALNAME");
    const int analogValue = columnOf(page, 0, "REALVALUE");
    const int analogStatus = columnOf(page, 0, "STATUS");
    const int analogBreak = columnOf(page, 0, "BREAKLIMIT");
    const int analogAllow = columnOf(page, 0, "ALARMAVAILBLE");
    const int analogWatch = columnOf(page, 0, "CHANGELESSONFLAG");
    const int normalRow = rowContaining(analog, analogName, QStringLiteral("母线电压"));
    const int highRow = rowContaining(analog, analogName, QStringLiteral("线路电流"));
    const int frequencyRow = rowContaining(analog, analogName, QStringLiteral("系统频率"));
    if (normalRow < 0 || highRow < 0 || frequencyRow < 0) {
        fail(errors, QStringLiteral("遥测样例行找不到"));
    } else {
        const QString normalValue = cellText(analog, normalRow, analogValue);
        if (backgroundAt(analog, normalRow, analogValue).isValid() || normalValue.contains(QStringLiteral("▲"))
            || normalValue.contains(QStringLiteral("▼")) || !normalValue.contains(QStringLiteral("千伏"))) {
            fail(errors, QStringLiteral("正常遥测被着色或没有单位：") + normalValue);
        }
        if (cellText(analog, normalRow, analogStatus) != QStringLiteral("正常")
            || backgroundAt(analog, normalRow, analogStatus).isValid()) {
            fail(errors, QStringLiteral("正常品质不是中文或被着色"));
        }
        if (cellText(analog, normalRow, analogBreak) != QStringLiteral("否")
            || backgroundAt(analog, normalRow, analogBreak).isValid()) {
            fail(errors, QStringLiteral("未越限被着色"));
        }
        const QString highValue = cellText(analog, highRow, analogValue);
        if (!highValue.contains(QStringLiteral("▲")) || !highValue.contains(QStringLiteral("安"))
            || backgroundAt(analog, highRow, analogValue) != realtimeAlarmBackground()) {
            fail(errors, QStringLiteral("越上限没有标记或颜色不对：") + highValue);
        }
        if (!cellText(analog, highRow, analogBreak).contains(QStringLiteral("越上限"))) {
            fail(errors, QStringLiteral("越限标志没有中文"));
        }
        if (!cellText(analog, frequencyRow, analogValue).contains(QStringLiteral("赫兹"))) {
            fail(errors, QStringLiteral("频率没有单位"));
        }
        if (cellText(analog, normalRow, analogAllow) != QStringLiteral("是")
            || cellText(analog, normalRow, analogWatch) != QStringLiteral("否")) {
            fail(errors, QStringLiteral("是否标志没有写成是或否"));
        }
    }

    QTableView *power = page->tableView(2);
    const int powerRow = rowContaining(power, columnOf(page, 2, "YMSIGNALNAME"), QStringLiteral("正向有功电量"));
    if (powerRow < 0 || !cellText(power, powerRow, columnOf(page, 2, "REALVALUE")).contains(QStringLiteral("千瓦时"))) {
        fail(errors, QStringLiteral("电量没有单位"));
    }
    if (cellText(page->tableView(3), 0, columnOf(page, 3, "NEEDCHECKSTATE")) != QStringLiteral("是")) {
        fail(errors, QStringLiteral("遥控是否项没有写成是"));
    }

    QTableView *breaks = page->tableView(5);
    const int eventColumn = columnOf(page, 5, "EVENTNAME");
    const int typeColumn = columnOf(page, 5, "BREAKLIMITTYPE");
    const int lowRow = rowContaining(breaks, eventColumn, QStringLiteral("越下限"));
    const int limitHighRow = rowContaining(breaks, eventColumn, QStringLiteral("越上限"));
    if (lowRow < 0 || limitHighRow < 0) {
        fail(errors, QStringLiteral("越限样例行找不到"));
    } else {
        const QString lowEvent = cellText(breaks, lowRow, eventColumn);
        if (lowEvent.contains(QStringLiteral("▲")) || lowEvent.contains(QStringLiteral("▼"))
            || backgroundAt(breaks, lowRow, eventColumn).isValid()
            || cellText(breaks, lowRow, typeColumn) != QStringLiteral("超下限")
            || backgroundAt(breaks, lowRow, typeColumn).isValid()) {
            fail(errors, QStringLiteral("已恢复的超下限仍被着色：") + lowEvent);
        }
        if (!cellText(breaks, limitHighRow, eventColumn).contains(QStringLiteral("▲"))
            || backgroundAt(breaks, limitHighRow, eventColumn) != realtimeAlarmBackground()) {
            fail(errors, QStringLiteral("未恢复越上限没有告警标记"));
        }
    }
    page->setCurrentTab(5);
    settle();
    if (page->alarmSummaryText() != QStringLiteral("未恢复 1") || page->summaryText() != QStringLiteral("共 2 条")) {
        fail(errors, QStringLiteral("越限页摘要不符：") + page->summaryText() + QStringLiteral(" ") + page->alarmSummaryText());
    }
    page->setCurrentTab(3);
    settle();
    if (!page->alarmSummaryText().isEmpty()) {
        fail(errors, QStringLiteral("遥控页不该显示越限摘要"));
    }

    const QList<QTableView *> tinted = page->findChildren<QTableView *>();
    for (int viewIndex = 0; viewIndex < tinted.size(); ++viewIndex) {
        QTableView *view = tinted.at(viewIndex);
        if (view->model() == 0) {
            continue;
        }
        if (view->verticalHeader()->defaultSectionSize() != view->fontMetrics().height() + 6) {
            fail(errors, view->objectName() + QStringLiteral(" 行高不是 fontMetrics+6"));
        }
        for (int row = 0; row < view->model()->rowCount(); ++row) {
            for (int column = 0; column < view->model()->columnCount(); ++column) {
                if (greenDominant(backgroundAt(view, row, column))) {
                    fail(errors, view->objectName() + QStringLiteral(" 出现绿底"));
                }
            }
        }
    }
}

/* 暂停刷新：按下后定时器停、文字变「继续刷新」，再按恢复。 */
void checkPause(RealtimePage *page, QStringList *errors)
{
    QPushButton *pause = page->findChild<QPushButton *>(QStringLiteral("pauseButton"));
    if (pause == 0 || !pause->isCheckable()) {
        fail(errors, QStringLiteral("页头缺少暂停刷新"));
        return;
    }
    pause->click();
    if (!page->isPaused() || pause->text() != QStringLiteral("继续刷新")) {
        fail(errors, QStringLiteral("暂停刷新没有生效"));
    }
    pause->click();
    if (page->isPaused() || pause->text() != QStringLiteral("暂停刷新")) {
        fail(errors, QStringLiteral("继续刷新没有恢复"));
    }
}

/* 缩窗：页面整体可横向滚动，遥控按钮在侧栏里滚得到。 */
void checkNarrow(RealtimeWindow *window, QStringList *errors)
{
    RealtimePage *page = window->page();
    page->setCurrentTab(3);
    window->resize(480, 240);
    settle();
    // 480 宽时遥控页两栏应当正好放得下，不必横向滚动。
    QScrollArea *outer = window->findChild<QScrollArea *>(QStringLiteral("realtimeScroll"));
    if (outer == 0 || page->minimumSizeHint().width() > 480) {
        fail(errors, QStringLiteral("遥控页最窄宽度超过 480：%1").arg(page->minimumSizeHint().width()));
    }
    window->resize(320, 240);
    settle();
    if (outer == 0 || outer->horizontalScrollBar()->maximum() <= 0) {
        fail(errors, QStringLiteral("缩小窗口后页面不能横向滚动"));
    }
    QPushButton *cancel = page->findChild<QPushButton *>(QStringLiteral("cancelButton"));
    QPushButton *select = page->findChild<QPushButton *>(QStringLiteral("selectButton"));
    QPushButton *execute = page->findChild<QPushButton *>(QStringLiteral("executeButton"));
    QScrollArea *rail = railOf(cancel);
    if (cancel == 0 || select == 0 || execute == 0 || rail == 0 || rail->widget() == 0 || outer == 0) {
        fail(errors, QStringLiteral("撤销不在可滚侧栏里"));
        return;
    }
    const QList<QPushButton *> actions = QList<QPushButton *>() << select << execute << cancel;
    for (int i = 0; i < actions.size(); ++i) {
        outer->ensureWidgetVisible(actions.at(i), 2, 2);
        rail->ensureWidgetVisible(actions.at(i), 2, 2);
        QApplication::processEvents();
        const QRect onScreen(actions.at(i)->mapTo(outer->viewport(), QPoint(0, 0)), actions.at(i)->size());
        const QRect outerView(QPoint(0, 0), outer->viewport()->size());
        if (!buttonInRail(rail, actions.at(i)) || !outerView.contains(onScreen)) {
            fail(errors, actions.at(i)->text() + QStringLiteral(" 缩窗后不可达"));
        }
    }
}

void checkWindow(QStringList *errors)
{
    RealtimeWindow window;
    window.page()->setPumpEnabled(false);
    window.resize(1100, 720);
    window.show();
    for (int i = 0; i < 8; ++i) {
        QApplication::processEvents();
    }
    RealtimePage *page = window.page();
    checkTabsAndFilter(page, errors);
    checkNothingClipped(page, errors);
    checkControl(&window, errors);
    checkLayout(&window, errors);
    checkColors(page, errors);
    checkPause(page, errors);
    checkNarrow(&window, errors);
}

} // namespace

int runRealtimeSelfCheck()
{
    QStringList errors;
    checkColumns(&errors);
    MemoryStore store;
    checkData(&store, &errors);
    checkWindow(&errors);

    QTextStream out(stdout);
    out.setCodec("UTF-8");
    if (!errors.isEmpty()) {
        for (int i = 0; i < errors.size(); ++i) {
            out << errors.at(i) << '\n';
        }
        out.flush();
        return 1;
    }
    out << QStringLiteral("实时数据自检通过\n");
    out.flush();
    return 0;
}

} // namespace arp
