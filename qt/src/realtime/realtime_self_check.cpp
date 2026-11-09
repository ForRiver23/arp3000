#include "realtime_self_check.h"

#include "binding_model.h"
#include "memory_store.h"
#include "realtime_page.h"
#include "realtime_table_model.h"

#include <QApplication>
#include <QAbstractItemView>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QRegExp>
#include <QScrollArea>
#include <QScrollBar>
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
    const char *titles[] = {"遥测", "遥信", "遥脉", "遥控", "计算", "越限"};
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

void checkWindow(QStringList *errors)
{
    RealtimeWindow window;
    window.page()->setPumpEnabled(false);
    window.resize(420, 640);
    window.show();
    for (int i = 0; i < 8; ++i) {
        QApplication::processEvents();
    }
    RealtimePage *page = window.page();
    if (page->tabCount() != 6) {
        fail(errors, QStringLiteral("窗口页签数不是 6"));
    }
    const QStringList titles = QStringList()
        << QStringLiteral("遥测")
        << QStringLiteral("遥信")
        << QStringLiteral("遥脉")
        << QStringLiteral("遥控")
        << QStringLiteral("计算")
        << QStringLiteral("越限");
    for (int index = 0; index < titles.size(); ++index) {
        if (page->tabTitle(index) != titles.at(index)) {
            fail(errors, QStringLiteral("页签文案不符：") + page->tabTitle(index));
        }
        if (page->tableName(index) == QLatin1String("HTBREAKLIMITLOG") && index != 5) {
            fail(errors, QStringLiteral("越限表不在最后一页"));
        }
    }
    if (page->tableName(5) != QLatin1String("HTBREAKLIMITLOG")) {
        fail(errors, QStringLiteral("最后一页不是 HTBREAKLIMITLOG"));
    }
    if (page->columnName(0, 2) != QLatin1String("REALVALUE") || page->columnHeader(0, 2) != QStringLiteral("实时值")) {
        fail(errors, QStringLiteral("遥测实时值列没有用中文表头绑 REALVALUE"));
    }
    if (page->columnName(5, 0) != QLatin1String("LOCALID") || page->columnHeader(5, 0) != QStringLiteral("本地序号")) {
        fail(errors, QStringLiteral("越限表头没有绑 LOCALID"));
    }
    page->setFilter(0, QStringLiteral("线路电流"));
    if (page->visibleRowCount(0) != 1 || page->sourceRowCount(0) != 4) {
        fail(errors, QStringLiteral("过滤没有只留下匹配行"));
    }
    page->setFilter(0, QString());
    if (page->visibleRowCount(0) != 4) {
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

    for (int index = 0; index < page->tabCount(); ++index) {
        page->setCurrentTab(index);
        for (int step = 0; step < 4; ++step) {
            QApplication::processEvents();
        }
        const QList<QLabel *> labels = page->findChildren<QLabel *>();
        for (int i = 0; i < labels.size(); ++i) {
            QLabel *label = labels.at(i);
            if (!label->isVisible() || label->objectName() == QLatin1String("colorChip") || label->text().isEmpty()) {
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
    }

    page->setCurrentTab(3);
    for (int step = 0; step < 4; ++step) {
        QApplication::processEvents();
    }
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
    if (!page->selectFirstControlRow() || !page->submitCurrentCommand(CommandStep::Execute)) {
        fail(errors, QStringLiteral("窗口里的遥控入口没有入队"));
    }
    if (page->store()->stats().commandDepth != 1) {
        fail(errors, QStringLiteral("窗口命令队列深度不是 1"));
    }
    const int controlRow = page->store()->rowOf(TableKind::Control, "CTRLSIGNALID", 201);
    if (page->store()->cellByName(TableKind::Control, controlRow, "CLOSEDESCRIPTION").toString() != QStringLiteral("合闸")) {
        fail(errors, QStringLiteral("窗口命令改写了合闸描述"));
    }

    window.resize(420, 320);
    for (int step = 0; step < 4; ++step) {
        QApplication::processEvents();
    }
    QScrollArea *outer = window.findChild<QScrollArea *>(QStringLiteral("realtimeScroll"));
    if (outer == 0
        || outer->horizontalScrollBar()->maximum() <= 0
        || outer->verticalScrollBar()->maximum() <= 0) {
        fail(errors, QStringLiteral("缩小窗口后页面不能滚动"));
    }

    window.resize(1100, 720);
    page->setCurrentTab(0);
    for (int step = 0; step < 4; ++step) {
        QApplication::processEvents();
    }
    QScrollArea *rail = page->findChild<QScrollArea *>(QStringLiteral("realtimeRail"));
    QTableView *analog = page->tableView(0);
    if (rail == 0 || analog == 0 || analog->width() + 1 < rail->width() * 2) {
        const int tableWidth = analog == 0 ? 0 : analog->width();
        const int railWidth = rail == 0 ? 0 : rail->width();
        fail(errors, QStringLiteral("表格主区不够宽：表 %1，边栏 %2").arg(tableWidth).arg(railWidth));
    }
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
