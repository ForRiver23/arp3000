#include "arp/realtime/realtime_self_check.h"

#include "binding_model.h"
#include "arp/realtime/memory_store.h"
#include "arp/realtime/point_check_model.h"
#include "arp/realtime/realtime_page.h"
#include "arp/realtime/realtime_table_model.h"
#include "arp/realtime/live_data_source.h"
#include "arp/realtime/memory_manual_port.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/symbol_colors.h"

#include <QApplication>
#include <QDateTime>
#include <QFontMetrics>
#include <QFile>
#include <QGuiApplication>
#include <QPalette>
#include <QSettings>
#include <QTemporaryDir>
#include <QAbstractItemView>
#include <QAction>
#include <QBrush>
#include <QColor>
#include <QComboBox>
#include <QHash>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QMenu>
#include <QLabel>
#include <QLayout>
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

bool redDominant(const QColor &color)
{
    return color.isValid()
        && color.red() > 180
        && color.red() > color.green() + 20
        && color.red() > color.blue() + 20;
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

QString tipAt(QTableView *view, int row, int column)
{
    if (view == 0 || view->model() == 0 || row < 0 || column < 0) {
        return QString();
    }
    return view->model()->data(view->model()->index(row, column), Qt::ToolTipRole).toString();
}

QColor foregroundAt(QTableView *view, int row, int column)
{
    if (view == 0 || view->model() == 0 || row < 0 || column < 0) {
        return QColor();
    }
    const QVariant value =
        view->model()->data(view->model()->index(row, column), Qt::ForegroundRole);
    return value.canConvert<QBrush>() ? value.value<QBrush>().color() : QColor();
}

// 监视页默认只显示 shown 里的列，其余列隐藏。
void checkShown(RealtimePage *page, int tab, const QStringList &shown, QStringList *errors)
{
    QTableView *view = page->tableView(tab);
    for (int column = 0; column < page->columnCount(tab); ++column) {
        const bool want = shown.contains(page->columnName(tab, column));
        if (view->isColumnHidden(column) == want) {
            fail(errors, page->tabTitle(tab) + QStringLiteral(" 列的显示不对：")
                             + page->columnHeader(tab, column));
        }
    }
}

// 监视页：默认列、记住显示设置、限值悬浮、提示里没有表名列名、品质和遥信颜色、告警级别。
// 样例队列由 topUp 补到 4 项，取到队列空永远不会结束。这里数出排在前面的项，
// 取到自己放进去的那一项为止（队列是先进先出，topUp 只往后面补）。
void pumpThrough(MemoryStore *store, const YcQueueItem &item, QStringList *errors)
{
    const int ahead = store->stats().ycDepth;
    if (!store->enqueueYc(item)) {
        fail(errors, QStringLiteral("品质测试项没有进队列"));
        return;
    }
    for (int i = 0; i <= ahead; ++i) {
        store->pump();
    }
}

// 默认可见列按规范的顺序排，表头用短名（信号名称、实时值、品质……）。
void checkDefaultOrder(RealtimePage *page, int tab, const QStringList &headers, QStringList *errors)
{
    QStringList shown;
    for (int column = 0; column < page->columnCount(tab); ++column) {
        if (!page->tableView(tab)->isColumnHidden(column)) {
            shown.append(page->columnHeader(tab, column));
        }
    }
    if (shown != headers) {
        fail(errors,
             page->tabTitle(tab) + QStringLiteral(" 默认列不对：") + shown.join(QLatin1Char(' ')));
    }
}

// 最后一个可见列的右边缘到视口右边缘之间没有空白。
/* 列宽按内容（用户 2026-11-17「列宽应该按需展开，多余部分允许空白」）：最后一个可见列不拉满，
 * 宽度不超过它的内容和表头要的宽度，表格右边多出来的留空。 */
bool lastColumnFitsContent(QTableView *view)
{
    QHeaderView *header = view->horizontalHeader();
    if (header->stretchLastSection()) {
        return false;
    }
    const QAbstractItemView *items = view;
    const QFontMetrics metrics(header->font());
    for (int visual = header->count() - 1; visual >= 0; --visual) {
        const int column = header->logicalIndex(visual);
        if (!view->isColumnHidden(column)) {
            const QString title =
                view->model()->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString();
            const int want = qMax(qMax(items->sizeHintForColumn(column), header->sectionSizeHint(column)),
                                  metrics.boundingRect(title).width() + 28);
            return header->sectionSize(column) <= want + 4;
        }
    }
    return false;
}

void checkMonitorView(RealtimePage *page, QSettings *settings, QStringList *errors)
{
    checkShown(page, 0,
               QStringList() << QStringLiteral("YCSIGNALNAME") << QStringLiteral("REALVALUE")
                             << QStringLiteral("STATUS") << QStringLiteral("BREAKLIMIT")
                             << QStringLiteral("CURRENTTIMETAG") << QStringLiteral("BAYID")
                             << QStringLiteral("UNITID") << QStringLiteral("PTORCT")
                             << QStringLiteral("TIMESPARA") << QStringLiteral("ADDPARA"),
               errors);
    checkShown(page, 1,
               QStringList() << QStringLiteral("YXSIGNALNAME") << QStringLiteral("REALVALUE")
                             << QStringLiteral("STATUS") << QStringLiteral("ALARMSIGNALTYPE")
                             << QStringLiteral("CURRENTTIMETAG") << QStringLiteral("BAYID")
                             << QStringLiteral("UNITID"),
               errors);
    checkShown(page, 2,
               QStringList() << QStringLiteral("YMSIGNALNAME") << QStringLiteral("REALVALUE")
                             << QStringLiteral("STATUS") << QStringLiteral("CURRENTTIMETAG")
                             << QStringLiteral("BAYID") << QStringLiteral("UNITID")
                             << QStringLiteral("PTORCT") << QStringLiteral("TIMESPARA")
                             << QStringLiteral("ADDPARA"),
               errors);

    checkDefaultOrder(page, 0,
                      QStringList() << QStringLiteral("信号名称") << QStringLiteral("实时值")
                                    << QStringLiteral("品质") << QStringLiteral("越限")
                                    << QStringLiteral("时标") << QStringLiteral("间隔")
                                    << QStringLiteral("装置") << QStringLiteral("变比")
                                    << QStringLiteral("乘系数") << QStringLiteral("偏移"),
                      errors);
    checkDefaultOrder(page, 1,
                      QStringList() << QStringLiteral("信号名称") << QStringLiteral("状态")
                                    << QStringLiteral("品质") << QStringLiteral("告警级别")
                                    << QStringLiteral("时标") << QStringLiteral("间隔")
                                    << QStringLiteral("装置"),
                      errors);
    checkDefaultOrder(page, 2,
                      QStringList() << QStringLiteral("名称") << QStringLiteral("值")
                                    << QStringLiteral("品质") << QStringLiteral("时标")
                                    << QStringLiteral("间隔") << QStringLiteral("装置")
                                    << QStringLiteral("变比") << QStringLiteral("乘系数")
                                    << QStringLiteral("偏移"),
                      errors);

    // 显示过的隐藏列，在新开的页面里仍然显示。
    const int limit = columnOf(page, 0, "ALARMTOP");
    page->setColumnVisible(0, limit, true);
    RealtimePage reopened(0, settings);
    if (reopened.tableView(0)->isColumnHidden(limit)) {
        fail(errors, QStringLiteral("表头勾选的列没有记住"));
    }
    page->setColumnVisible(0, limit, false);

    QTableView *analog = page->tableView(0);
    const int analogName = columnOf(page, 0, "YCSIGNALNAME");
    const int analogValue = columnOf(page, 0, "REALVALUE");
    const int analogStatus = columnOf(page, 0, "STATUS");
    const int analogBreak = columnOf(page, 0, "BREAKLIMIT");
    const int highRow = rowContaining(analog, analogName, QStringLiteral("线路电流"));
    const int normalRow = rowContaining(analog, analogName, QStringLiteral("母线电压"));
    if (highRow >= 0) {
        const QString tip = tipAt(analog, highRow, analogValue);
        if (tip != tipAt(analog, highRow, analogBreak)) {
            fail(errors, QStringLiteral("限值提示在实时值和越限单元格上不一致"));
        }
        const QStringList wanted =
            QStringList() << QStringLiteral("告警上限：400") << QStringLiteral("告警下限：0")
                          << QStringLiteral("上上限：500") << QStringLiteral("当前：越上限");
        for (int i = 0; i < wanted.size(); ++i) {
            if (!tip.contains(wanted.at(i))) {
                fail(errors, QStringLiteral("限值提示缺少：") + wanted.at(i));
            }
        }
    }
    if (normalRow >= 0
        && !tipAt(analog, normalRow, analogBreak).contains(QStringLiteral("当前：正常"))) {
        fail(errors, QStringLiteral("正常遥测的限值提示没有写当前正常"));
    }

    // 提示和表头里不出现大写的表名、列名。
    const QRegExp identifier(QStringLiteral("[A-Z]{4,}"));
    for (int tab = 0; tab < 3; ++tab) {
        QTableView *view = page->tableView(tab);
        for (int column = 0; column < page->columnCount(tab); ++column) {
            const QString header =
                view->model()->headerData(column, Qt::Horizontal, Qt::ToolTipRole).toString();
            if (header.contains(identifier)) {
                fail(errors, QStringLiteral("表头提示里有列名：") + header);
            }
        }
    }
    for (int row = 0; row < analog->model()->rowCount() && highRow >= 0; ++row) {
        if (tipAt(analog, row, analogValue).contains(identifier)) {
            fail(errors, QStringLiteral("限值提示里有列名"));
            break;
        }
    }
    const QTableView *binding = page->findChild<QTableView *>(QStringLiteral("bindingView"));
    if (binding != 0) {
        for (int column = 0; column < 4; ++column) {
            if (tipAt(const_cast<QTableView *>(binding), 0, column).contains(identifier)) {
                fail(errors, QStringLiteral("信号绑定的提示里有列名"));
            }
        }
    }

    // 遥信：合红、分绿；告警级别缺省是事故，写文字并着色。
    // 放在品质测试之前读：品质测试要取队列，取一次也会推进遥信和 SOE 队列，读到的就不是样例初值了。
    QTableView *digital = page->tableView(1);
    const int digitalName = columnOf(page, 1, "YXSIGNALNAME");
    const int digitalValue = columnOf(page, 1, "REALVALUE");
    const int digitalType = columnOf(page, 1, "ALARMSIGNALTYPE");
    const int breakerRow = rowContaining(digital, digitalName, QStringLiteral("断路器位置"));
    const int switchRow = rowContaining(digital, digitalName, QStringLiteral("隔离开关位置"));
    if (breakerRow < 0 || switchRow < 0) {
        fail(errors, QStringLiteral("遥信样例行找不到"));
    } else {
        if (cellText(digital, breakerRow, digitalValue) != QStringLiteral("合")
            || foregroundAt(digital, breakerRow, digitalValue) != ui::SymbolColors::closed()) {
            fail(errors, QStringLiteral("合位没有写「合」或颜色不是合闸红"));
        }
        if (cellText(digital, switchRow, digitalValue) != QStringLiteral("分")
            || foregroundAt(digital, switchRow, digitalValue) != ui::SymbolColors::open()) {
            fail(errors, QStringLiteral("分位没有写「分」或颜色不是分闸绿"));
        }
        if (cellText(digital, breakerRow, digitalType) != QStringLiteral("事故")
            || !foregroundAt(digital, breakerRow, digitalType).isValid()) {
            fail(errors, QStringLiteral("告警级别没有写「事故」或没有着色"));
        }
    }

    // 品质异常：标签写中文，着色，值文字变灰；恢复正常后颜色消失。
    if (normalRow >= 0) {
        MemoryStore *store = page->store();
        YcQueueItem item;
        item.YCSIGNALID = 101;
        item.REALVALUE = 110.4;
        item.STATUS = 0x80;
        item.BREAKLIMIT = 0;
        item.CURRENTTIMETAG = QDateTime::currentDateTime();
        pumpThrough(store, item, errors);
        const QPalette palette = QGuiApplication::palette();
        if (cellText(analog, normalRow, analogStatus) != QStringLiteral("无效")
            || !backgroundAt(analog, normalRow, analogStatus).isValid()) {
            fail(errors, QStringLiteral("无效品质没有写「无效」或没有着色"));
        }
        if (foregroundAt(analog, normalRow, analogValue)
            != palette.color(QPalette::Disabled, QPalette::Text)) {
            fail(errors, QStringLiteral("品质异常时实时值没有变灰"));
        }
        item.STATUS = 0;
        pumpThrough(store, item, errors);
        if (cellText(analog, normalRow, analogStatus) != QStringLiteral("正常")
            || !greenDominant(foregroundAt(analog, normalRow, analogStatus))) {
            fail(errors, QStringLiteral("品质恢复正常后未显示绿色"));
        }
        if (!greenDominant(foregroundAt(analog, normalRow, analogBreak))) {
            fail(errors, QStringLiteral("越限正常时未显示绿色"));
        }
        if (highRow >= 0 && !backgroundAt(analog, highRow, analogBreak).isValid()) {
            fail(errors, QStringLiteral("越上限告警时未着色"));
        }
    }

    // 间隔列与装置列：表头写「间隔」「装置」，样例里能取到名称的显示名称。
    const int bayColumn = columnOf(page, 0, "BAYID");
    const int unitColumn = columnOf(page, 0, "UNITID");
    if (page->columnHeader(0, bayColumn) != QStringLiteral("间隔")
        || (normalRow >= 0
            && cellText(analog, normalRow, bayColumn) != QStringLiteral("示例 1 号间隔"))) {
        fail(errors, QStringLiteral("间隔列没有显示名称"));
    }
    if (page->columnHeader(0, unitColumn) != QStringLiteral("装置")
        || (normalRow >= 0
            && cellText(analog, normalRow, unitColumn) != QStringLiteral("示例 1 号测控"))) {
        fail(errors, QStringLiteral("装置列没有显示名称"));
    }
}

QAction *menuAction(QMenu *menu, const QString &objectName)
{
    const QList<QAction *> actions = menu->actions();
    for (int i = 0; i < actions.size(); ++i) {
        if (actions.at(i)->objectName() == objectName) {
            return actions.at(i);
        }
    }
    return 0;
}

/*
 * 人工操作：正常运行态（manualSetEnabled=false）只提供封锁/解除封锁，不提供人工置数入口，工具栏写
 * 「只看封锁点」，直接调置数也被拒；调试对点态（manualSetEnabled=true）开放人工置数/取消置数与对点页
 * 右键菜单，工具栏切为「只看置数/封锁点」；品质带「人工置数」、过滤与拒绝/权限/断链提示均核对。
 */
void checkManualOperations(RealtimeWindow *window, RealtimePage *page, QStringList *errors)
{
    realtime::MemoryManualPort port;
    QString lastText;
    const QMetaObject::Connection link =
        QObject::connect(page, &RealtimePage::operationFinished,
                         [&lastText](const QString &text) { lastText = text; });
    page->setManualPort(&port);
    const int analog = 0;
    const int digital = 1;
    const int control = 3;
    const int a101 = page->store()->rowOf(TableKind::Analog, "YCSIGNALID", 101);
    const int d301 = page->store()->rowOf(TableKind::Digital, "YXSIGNALID", 301);
    QHash<qint64, int> states;

    QAction *manualOnly = window->findChild<QAction *>(QStringLiteral("realtimeManualOnly"));
    if (page->manualSetEnabled() || manualOnly == 0
        || manualOnly->text() != QStringLiteral("只看封锁点")) {
        fail(errors, QStringLiteral("正常运行态默认不应开启人工置数或工具栏文案不对"));
    }

    QMenu *menu = page->makeRowMenu(analog, a101);
    if (menuAction(menu, QStringLiteral("manual.1")) != 0
        || menuAction(menu, QStringLiteral("manual.2")) != 0
        || menuAction(menu, QStringLiteral("manual.3")) == 0
        || !menuAction(menu, QStringLiteral("manual.3"))->isEnabled()
        || menuAction(menu, QStringLiteral("manual.4")) == 0
        || menuAction(menu, QStringLiteral("manual.4"))->isEnabled()) {
        fail(errors, QStringLiteral("正常运行态右键菜单应只显示封锁/解除封锁，不应显示人工置数"));
    }
    delete menu;

    const int beforeDenied = port.commandCount();
    page->runManual(analog, a101, 1, 123.5);
    if (port.commandCount() != beforeDenied
        || !lastText.contains(QStringLiteral("正常运行态不支持人工置数"))) {
        fail(errors, QStringLiteral("正常运行态仍允许下发人工置数：") + lastText);
    }

    // 正常运行态保留封锁、解除封锁及「只看封锁点」过滤。
    page->runManual(analog, a101, 3, 0);
    page->pollManualResults();
    port.manualStates(1, &states);
    if (lastText != QStringLiteral("母线电压：封锁成功") || states.value(101, 0) != 2) {
        fail(errors, QStringLiteral("正常运行态封锁未生效：") + lastText);
    }
    page->setManualOnly(true);
    if (page->visibleRowCount(analog) != 1) {
        fail(errors, QStringLiteral("正常运行态只看封锁点：遥测只该剩 1 行"));
    }
    page->setManualOnly(false);
    page->runManual(analog, a101, 4, 0);
    page->pollManualResults();
    port.manualStates(1, &states);
    if (lastText != QStringLiteral("母线电压：解除封锁成功") || states.contains(101)) {
        fail(errors, QStringLiteral("正常运行态解除封锁未恢复：") + lastText);
    }

    // 切换到调试对点态：开放人工置数、取消置数及对点页右键菜单。
    page->setPointCheckVisible(true);
    page->setManualSetEnabled(true);
    if (manualOnly == 0 || manualOnly->text() != QStringLiteral("只看置数/封锁点")) {
        fail(errors, QStringLiteral("调试对点态工具栏未切为「只看置数/封锁点」"));
    }

    menu = page->makeRowMenu(analog, a101);
    if (menuAction(menu, QStringLiteral("manual.1")) == 0
        || !menuAction(menu, QStringLiteral("manual.1"))->isEnabled()
        || menuAction(menu, QStringLiteral("manual.2")) == 0
        || menuAction(menu, QStringLiteral("manual.2"))->isEnabled()
        || !menuAction(menu, QStringLiteral("manual.3"))->isEnabled()
        || menuAction(menu, QStringLiteral("manual.4"))->isEnabled()) {
        fail(errors, QStringLiteral("调试对点态未置数的遥测点：应能置数、封锁"));
    }
    delete menu;

    QMenu *checkMenu = page->makeCheckRowMenu(0);
    if (menuAction(checkMenu, QStringLiteral("manual.1")) == 0
        || !menuAction(checkMenu, QStringLiteral("manual.1"))->isEnabled()
        || menuAction(checkMenu, QStringLiteral("manual.3")) == 0) {
        fail(errors, QStringLiteral("对点页右键菜单缺少人工置数或封锁项"));
    }
    delete checkMenu;

    menu = page->makeRowMenu(control, 0);
    if (!menu->actions().isEmpty()) {
        fail(errors, QStringLiteral("遥控页不给人工操作菜单"));
    }
    delete menu;

    page->runManual(analog, a101, 1, 123.5);
    page->pollManualResults();
    port.manualStates(1, &states);
    if (lastText != QStringLiteral("母线电压：人工置数成功") || states.value(101, 0) != 1) {
        fail(errors, QStringLiteral("置数没有经出口下发并读回成功：") + lastText);
    }
    const int analogRow =
        rowContaining(page->tableView(analog), columnOf(page, analog, "YCSIGNALNAME"),
                      QStringLiteral("母线电压"));
    if (analogRow < 0
        || cellText(page->tableView(analog), analogRow, columnOf(page, analog, "STATUS"))
               != QStringLiteral("人工置数")) {
        fail(errors, QStringLiteral("置数后品质没有显示「人工置数」"));
    }
    if (page->pointCheck() != 0 && page->pointCheck()->rowCount() > 0) {
        const QString checkQuality =
            page->pointCheck()->data(page->pointCheck()->index(0, PointCheckModel::ColumnQuality))
                .toString();
        if (checkQuality != QStringLiteral("人工置数")) {
            fail(errors, QStringLiteral("置数后对点页品质没有显示「人工置数」：") + checkQuality);
        }
    }

    page->setManualOnly(true);
    if (page->visibleRowCount(analog) != 1) {
        fail(errors, QStringLiteral("只看置数、封锁的点：遥测只该剩 1 行"));
    }
    page->setManualOnly(false);
    if (page->visibleRowCount(analog) != page->sourceRowCount(analog)) {
        fail(errors, QStringLiteral("关掉只看置数、封锁后，遥测行数没有恢复"));
    }

    page->runManual(digital, d301, 1, 0);
    page->pollManualResults();
    const int digitalRow =
        rowContaining(page->tableView(digital), columnOf(page, digital, "YXSIGNALNAME"),
                      QStringLiteral("断路器位置"));
    if (lastText != QStringLiteral("断路器位置：人工置数成功") || digitalRow < 0
        || cellText(page->tableView(digital), digitalRow, columnOf(page, digital, "STATUS"))
               != QStringLiteral("人工置数")) {
        fail(errors, QStringLiteral("遥信置数为分后品质没有显示「人工置数」：") + lastText);
    }

    port.rejectNext(3, 1, 101, QStringLiteral("点没有实时值"));
    page->runManual(analog, a101, 3, 0);
    page->pollManualResults();
    if (lastText != QStringLiteral("母线电压：封锁被拒绝：点没有实时值")) {
        fail(errors, QStringLiteral("被拒绝的封锁没有把原因显示出来：") + lastText);
    }

    page->runManual(analog, a101, 2, 0);
    page->pollManualResults();
    port.manualStates(1, &states);
    if (lastText != QStringLiteral("母线电压：取消置数成功") || states.contains(101)) {
        fail(errors, QStringLiteral("取消置数没有恢复：") + lastText);
    }

    port.setOperable(false, QStringLiteral("没有操作权限"));
    menu = page->makeRowMenu(analog, a101);
    if (menuAction(menu, QStringLiteral("manual.reason")) == 0
        || menuAction(menu, QStringLiteral("manual.reason"))->text()
               != QStringLiteral("没有操作权限")
        || menuAction(menu, QStringLiteral("manual.1"))->isEnabled()) {
        fail(errors, QStringLiteral("没有权限时菜单没有说明原因或仍可置数"));
    }
    delete menu;
    const int before = port.commandCount();
    page->runManual(analog, a101, 1, 1.0);
    if (port.commandCount() != before || lastText != QStringLiteral("母线电压：没有操作权限")) {
        fail(errors, QStringLiteral("没有权限时命令仍然下发了：") + lastText);
    }
    port.setOperable(true, QString());

    page->setManualPort(0);
    menu = page->makeRowMenu(analog, a101);
    if (menuAction(menu, QStringLiteral("manual.reason")) == 0
        || menuAction(menu, QStringLiteral("manual.reason"))->text()
               != QStringLiteral("未接入实时库")) {
        fail(errors, QStringLiteral("没有接入实时库时菜单没有说明"));
    }
    delete menu;
    page->setManualSetEnabled(false);
    page->setPointCheckVisible(false);
    if (manualOnly == 0 || manualOnly->text() != QStringLiteral("只看封锁点")) {
        fail(errors, QStringLiteral("退出调试对点态后工具栏文案未恢复「只看封锁点」"));
    }
    QObject::disconnect(link);
}

void checkWindow(QStringList *errors)
{
    // 列的显示设置写进临时文件，不碰用户的 QSettings。
    QTemporaryDir dir;
    if (!dir.isValid()) {
        fail(errors, QStringLiteral("无法建立自检用的临时目录"));
        return;
    }
    QSettings settings(dir.path() + QStringLiteral("/realtime.ini"), QSettings::IniFormat);
    RealtimeWindow window(0, &settings);
    window.page()->setPumpEnabled(false);
    window.resize(420, 640);
    window.show();
    for (int i = 0; i < 8; ++i) {
        QApplication::processEvents();
    }
    RealtimePage *page = window.page();
    if (page->tabCount() != 6 || page->tableTabCount() != 6 || page->pointCheckVisible()) {
        fail(errors, QStringLiteral("普通用户实时数据窗口默认应只显示六张运行表，不开放对点页"));
    }
    const QStringList titles = QStringList()
        << QStringLiteral("遥测")
        << QStringLiteral("遥信")
        << QStringLiteral("遥脉")
        << QStringLiteral("遥控")
        << QStringLiteral("计算量")
        << QStringLiteral("越限告警");
    for (int index = 0; index < titles.size(); ++index) {
        if (page->tabTitle(index) != titles.at(index)) {
            fail(errors, QStringLiteral("页签文案不符：") + page->tabTitle(index));
        }
        if (page->tableName(index) == QLatin1String("HTBREAKLIMITLOG") && index != 5) {
            fail(errors, QStringLiteral("越限表不在最后一页"));
        }
    }
    page->setPointCheckVisible(true);
    if (page->tabCount() != 7 || page->tabTitle(6) != QStringLiteral("对点")) {
        fail(errors, QStringLiteral("调试开启对点页后第七页不是对点"));
    }
    page->setPointCheckVisible(false);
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
                if (view->isColumnHidden(column)) {
                    continue;
                }
                const QString text = view->model()->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString();
                const int needed = metrics.boundingRect(text).width();
                if (view->columnWidth(column) + 1 < needed) {
                    fail(errors, page->tabTitle(index) + QStringLiteral(" 表头被裁切：") + text);
                }
            }
        }
    }

    /* 实时数据只看不控：六张表页没有按钮、下拉框和命令队列，遥控页的表格不可编辑。
     * 对点页的装置下拉框和导出按钮不下发命令，不在此列。 */
    for (int index = 0; index < page->tableTabCount(); ++index) {
        QWidget *tabPage = page->findChild<QTabWidget *>()->widget(index);
        if (!tabPage->findChildren<QPushButton *>().isEmpty()
            || !tabPage->findChildren<QComboBox *>().isEmpty()
            || tabPage->findChild<QTableView *>(QStringLiteral("commandView")) != 0) {
            fail(errors, QStringLiteral("实时数据里仍有遥控操作：") + page->tabTitle(index));
        }
    }
    QWidget *controlPage = page->findChild<QTabWidget *>()->widget(3);
    if (controlPage->findChildren<QTableView *>().size() != 1
        || page->tableView(3)->editTriggers() != QAbstractItemView::NoEditTriggers) {
        fail(errors, QStringLiteral("遥控页不是只读的一张表"));
    }

    /* 越限配色取 arp_ui 的统一状态色（纸面一组），不在实时页另定义。 */
    const QColor lowBack = ui::StatusColors::paperBackground(ui::StatusTone::LowAlarm, true);
    const QColor lowFore = ui::StatusColors::paperForeground(ui::StatusTone::LowAlarm, true);
    if (greenDominant(lowBack) || greenDominant(lowFore)) {
        fail(errors, QStringLiteral("超下限配色仍偏绿"));
    }
    if (lowBack == ui::StatusColors::paperBackground(ui::StatusTone::Alarm, true)) {
        fail(errors, QStringLiteral("超下限和越上限用了同一底色"));
    }

    /* 零 QSS：实时页及其子控件不能有样式表。 */
    if (!page->styleSheet().isEmpty()) {
        fail(errors, QStringLiteral("实时页使用了样式表"));
    }
    for (int index = 1; index < page->tabCount(); ++index) {
        if (bar->tabTextColor(index) != bar->tabTextColor(0)) {
            fail(errors, QStringLiteral("页签文字色不一致"));
        }
    }

    const QMargins root = page->layout()->contentsMargins();
    if (root.left() != 4 || root.top() != 4 || root.right() != 4 || root.bottom() != 4
        || page->layout()->spacing() != 4) {
        fail(errors, QStringLiteral("根边距或间距不是 4"));
    }

    const QStringList bannedUi = QStringList()
        << QStringLiteral("RTCONTROL")
        << QStringLiteral("HTBREAKLIMITLOG")
        << QStringLiteral("scada")
        << QStringLiteral("SCADA");
    const QList<QLabel *> labels = page->findChildren<QLabel *>();
    for (int i = 0; i < labels.size(); ++i) {
        const QString text = labels.at(i)->text();
        for (int word = 0; word < bannedUi.size(); ++word) {
            if (text.contains(bannedUi.at(word), Qt::CaseInsensitive)) {
                fail(errors, QStringLiteral("界面仍有开发者句：") + text);
            }
        }
        if (text == QStringLiteral("告警") || text.startsWith(QStringLiteral("告警"))) {
            const QColor foreground = labels.at(i)->palette().color(labels.at(i)->foregroundRole());
            if (redDominant(foreground) || labels.at(i)->styleSheet().contains(QStringLiteral("background"))) {
                fail(errors, QStringLiteral("无告警时告警仍常红：") + text);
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
        const QColor normalBg = backgroundAt(analog, normalRow, analogValue);
        if (normalBg.isValid() || greenDominant(normalBg) || normalValue.contains(QStringLiteral("▲"))
            || normalValue.contains(QStringLiteral("▼")) || !normalValue.contains(QStringLiteral("千伏"))) {
            fail(errors, QStringLiteral("正常遥测被着色或没有单位：") + normalValue);
        }
        if (cellText(analog, normalRow, analogStatus) != QStringLiteral("正常")
            || !greenDominant(foregroundAt(analog, normalRow, analogStatus))
            || redDominant(backgroundAt(analog, normalRow, analogStatus))) {
            fail(errors, QStringLiteral("正常品质不是中文或未显示绿色"));
        }
        if (cellText(analog, normalRow, analogBreak) != QStringLiteral("正常")
            || !greenDominant(foregroundAt(analog, normalRow, analogBreak))
            || redDominant(backgroundAt(analog, normalRow, analogBreak))) {
            fail(errors, QStringLiteral("未越限未显示绿色"));
        }
        const QString highValue = cellText(analog, highRow, analogValue);
        const QColor highBg = backgroundAt(analog, highRow, analogBreak);
        if (highValue != QStringLiteral("420 安")
            || backgroundAt(analog, highRow, analogValue).isValid()) {
            fail(errors, QStringLiteral("越限的实时值不是「420 安」或被着色：") + highValue);
        }
        if (cellText(analog, highRow, analogBreak) != QStringLiteral("越上限")
            || !redDominant(highBg) || greenDominant(highBg)) {
            fail(errors, QStringLiteral("越上限标签没有中文或颜色不对"));
        }
        if (!cellText(analog, frequencyRow, analogValue).contains(QStringLiteral("赫兹"))) {
            fail(errors, QStringLiteral("频率没有单位"));
        }
        if (cellText(analog, normalRow, analogAllow) != QStringLiteral("是")
            || cellText(analog, normalRow, analogWatch) != QStringLiteral("否")) {
            fail(errors, QStringLiteral("是否标志没有写成是或否"));
        }
    }

    checkMonitorView(page, &settings, errors);
    QTableView *power = page->tableView(2);
    const int powerName = columnOf(page, 2, "YMSIGNALNAME");
    const int powerValue = columnOf(page, 2, "REALVALUE");
    const int powerRow = rowContaining(power, powerName, QStringLiteral("正向有功电量"));
    if (powerRow < 0 || !cellText(power, powerRow, powerValue).contains(QStringLiteral("千瓦时"))) {
        fail(errors, QStringLiteral("电量没有单位"));
    }

    const int controlCheck = columnOf(page, 3, "NEEDCHECKSTATE");
    if (cellText(page->tableView(3), 0, controlCheck) != QStringLiteral("是")) {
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
        const QColor lowBg = backgroundAt(breaks, lowRow, eventColumn);
        const QString lowType = cellText(breaks, lowRow, typeColumn);
        if (lowEvent.contains(QStringLiteral("▲")) || lowEvent.contains(QStringLiteral("▼"))
            || lowBg.isValid() || greenDominant(lowBg) || lowType != QStringLiteral("超下限")
            || backgroundAt(breaks, lowRow, typeColumn).isValid()) {
            fail(errors, QStringLiteral("超下限仍被着色：") + lowEvent + QStringLiteral(" / ") + lowType);
        }
        const QColor limitHighBg = backgroundAt(breaks, limitHighRow, eventColumn);
        if (!cellText(breaks, limitHighRow, eventColumn).contains(QStringLiteral("▲"))
            || !redDominant(limitHighBg) || greenDominant(limitHighBg)) {
            fail(errors, QStringLiteral("未恢复越上限没有告警标记"));
        }
    }

    const QList<QTableView *> tinted = page->findChildren<QTableView *>();
    for (int viewIndex = 0; viewIndex < tinted.size(); ++viewIndex) {
        QTableView *view = tinted.at(viewIndex);
        if (view->model() == 0) {
            continue;
        }
        const int expect = view->fontMetrics().height() + 6;
        if (view->verticalHeader()->defaultSectionSize() != expect) {
            fail(errors, view->objectName() + QStringLiteral(" 行高不是 fontMetrics+6"));
        }
        for (int row = 0; row < view->model()->rowCount(); ++row) {
            for (int column = 0; column < view->model()->columnCount(); ++column) {
                const QString colName =
                    view->model()->headerData(column, Qt::Horizontal, Qt::UserRole).toString();
                if (colName == QLatin1String("STATUS") || colName == QLatin1String("BREAKLIMIT")) {
                    continue;
                }
                const QColor color = backgroundAt(view, row, column);
                if (greenDominant(color)) {
                    fail(errors, view->objectName() + QStringLiteral(" 非状态列出现绿底"));
                }
            }
        }
    }

    /* 页签里不放侧栏：表格占满页宽，随窗口变宽而变宽；筛选在窗口工具条上。 */
    if (!page->findChildren<QSplitter *>().isEmpty() || !page->findChildren<QScrollArea *>().isEmpty()) {
        fail(errors, QStringLiteral("实时页仍有侧栏"));
    }
    window.resize(900, 720);
    page->setCurrentTab(0);
    for (int step = 0; step < 4; ++step) {
        QApplication::processEvents();
    }
    const int narrowWidth = page->tableView(0)->width();
    window.resize(1200, 720);
    for (int step = 0; step < 4; ++step) {
        QApplication::processEvents();
    }
    if (page->tableView(0)->width() <= narrowWidth) {
        fail(errors, QStringLiteral("表格没有随窗口变宽"));
    }
    for (int index = 0; index < page->tabCount(); ++index) {
        page->setCurrentTab(index);
        for (int step = 0; step < 4; ++step) {
            QApplication::processEvents();
        }
        QWidget *tabPage = page->findChild<QTabWidget *>()->widget(index);
        const QMargins tabMargins = tabPage->layout()->contentsMargins();
        if (tabMargins.left() != 4 || tabMargins.right() != 4 || tabPage->layout()->spacing() != 4) {
            fail(errors, page->tabTitle(index) + QStringLiteral(" 页内边距或间距不是 4"));
        }
        if (page->tableView(index)->width() != tabPage->width() - tabMargins.left() - tabMargins.right()) {
            fail(errors, page->tabTitle(index) + QStringLiteral(" 表格没有占满页宽"));
        }
        if (index < 3 && !lastColumnFitsContent(page->tableView(index))) {
            fail(errors, page->tabTitle(index) + QStringLiteral(" 最后一列没有按内容定宽"));
        }
    }

    checkManualOperations(&window, page, errors);
}

/*
 * 没有实时库实例时（自检、离线）用内存数据源：样例点表照常，值、品质、未确认从数据源读；
 * 数据源上的人工置数也跟着进窗口。接上数据源后不再推进样例队列。
 */
void checkMemoryLive(QStringList *errors)
{
    QTemporaryDir dir;
    if (!dir.isValid()) {
        fail(errors, QStringLiteral("无法建立自检用的临时目录"));
        return;
    }
    QSettings settings(dir.path() + QStringLiteral("/live.ini"), QSettings::IniFormat);
    RealtimePage page(0, &settings);
    page.setPumpEnabled(false);
    realtime::MemoryLiveDataSource source;
    realtime::LivePoint analog;
    analog.value = 111.1;
    analog.timeTag = QDateTime(QDate(2026, 11, 14), QTime(10, 0, 0)).toMSecsSinceEpoch();
    analog.hasBreakLimit = true;
    source.setAnalog(101, analog);
    realtime::LivePoint digital;
    digital.value = 0;
    digital.unacked = true;
    source.setDigital(301, digital);
    realtime::LivePoint power;
    power.value = 2000;
    source.setPower(401, power);
    page.setLiveSource(&source);

    QTableView *analogView = page.tableView(0);
    const int analogRow =
        rowContaining(analogView, columnOf(&page, 0, "YCSIGNALNAME"), QStringLiteral("母线电压"));
    const int analogValue = columnOf(&page, 0, "REALVALUE");
    if (cellText(analogView, analogRow, analogValue) != QStringLiteral("111.1 千伏")
        || cellText(analogView, analogRow, columnOf(&page, 0, "CURRENTTIMETAG"))
               != QStringLiteral("2026-11-14 10:00:00")) {
        fail(errors, QStringLiteral("内存数据源的遥测值没有进窗口：")
                         + cellText(analogView, analogRow, analogValue));
    }
    QTableView *digitalView = page.tableView(1);
    const int digitalRow =
        rowContaining(digitalView, columnOf(&page, 1, "YXSIGNALNAME"), QStringLiteral("断路器位置"));
    const QModelIndex digitalIndex = digitalView->model()->index(digitalRow, 0);
    if (cellText(digitalView, digitalRow, columnOf(&page, 1, "REALVALUE")) != QStringLiteral("分")
        || !digitalView->model()->data(digitalIndex, RealtimeTableModel::kUnackedRole).toBool()) {
        fail(errors, QStringLiteral("内存数据源的遥信值或未确认没有进窗口"));
    }
    QTableView *powerView = page.tableView(2);
    const int powerRow =
        rowContaining(powerView, columnOf(&page, 2, "YMSIGNALNAME"), QStringLiteral("正向有功电量"));
    if (cellText(powerView, powerRow, columnOf(&page, 2, "REALVALUE")) != QStringLiteral("2000 千瓦时")) {
        fail(errors, QStringLiteral("内存数据源的遥脉值没有进窗口：")
                         + cellText(powerView, powerRow, columnOf(&page, 2, "REALVALUE")));
    }
    if (page.sourceText() != QStringLiteral("数据来源：实时库")) {
        fail(errors, QStringLiteral("接上数据源后数据来源不对：") + page.sourceText());
    }

    realtime::ManualRequest request;
    request.action = 1;
    request.pointType = 1;
    request.pointId = 101;
    request.value = 5;
    QString error;
    source.requestManual(request, &error);
    page.refreshLive();
    if (cellText(analogView, analogRow, analogValue) != QStringLiteral("5 千伏")
        || cellText(analogView, analogRow, columnOf(&page, 0, "STATUS")) != QStringLiteral("人工置数")) {
        fail(errors, QStringLiteral("数据源上的人工置数没有进窗口：")
                         + cellText(analogView, analogRow, analogValue));
    }
    // 对点页走同一条数据路径：1 号测控的母线电压显示置数后的值和品质。
    PointCheckModel *check = page.pointCheck();
    check->setDevice(21);
    int checkRow = -1;
    for (int row = 0; row < check->rowCount(); ++row) {
        if (check->data(check->index(row, PointCheckModel::ColumnName)).toString()
            == QStringLiteral("母线电压")) {
            checkRow = row;
        }
    }
    if (checkRow < 0
        || check->data(check->index(checkRow, PointCheckModel::ColumnValue)).toString()
               != QStringLiteral("5 千伏")
        || check->data(check->index(checkRow, PointCheckModel::ColumnQuality)).toString()
               != QStringLiteral("人工置数")
        || check->data(check->index(checkRow, PointCheckModel::ColumnTime)).toString().isEmpty()) {
        fail(errors, QStringLiteral("对点页没有跟数据源走"));
    }
    // 样例队列不再推进：重载只读数据源，其余样例点的值不变。
    const int other = rowContaining(analogView, columnOf(&page, 0, "YCSIGNALNAME"), QStringLiteral("线路电流"));
    const QString before = cellText(analogView, other, analogValue);
    page.reload();
    if (cellText(analogView, other, analogValue) != before) {
        fail(errors, QStringLiteral("接上数据源后样例队列仍在推进"));
    }
}

/*
 * 对点页：支持按装置与按调度转发双视角，完整覆盖遥测、遥信、遥脉、遥控、遥调全四遥；
 * 支持多选批量标记/取消「已对」、按类别与状态筛选、遥控/遥调预置→执行闭环试发令与导出 CSV。
 */
void checkPointCheck(QStringList *errors)
{
    QTemporaryDir dir;
    if (!dir.isValid()) {
        fail(errors, QStringLiteral("无法建立自检用的临时目录"));
        return;
    }
    QSettings settings(dir.path() + QStringLiteral("/check.ini"), QSettings::IniFormat);
    RealtimePage page(0, &settings);
    page.setPumpEnabled(false);
    page.setPointCheckVisible(true);
    page.setManualSetEnabled(true);
    realtime::MemoryDebugControlPort debugPort;
    page.setDebugControlPort(&debugPort);

    PointCheckModel *check = page.pointCheck();
    const QList<qint64> devices = check->devices();
    if (devices != (QList<qint64>() << 21 << 22 << 23 << 24)) {
        fail(errors, QStringLiteral("对点的装置列表不是样例里的四个装置"));
        return;
    }
    QComboBox *box = page.findChild<QComboBox *>(QStringLiteral("checkDevice"));
    if (box == 0 || box->count() != 4 || box->itemText(1) != QStringLiteral("示例 2 号测控")) {
        fail(errors, QStringLiteral("对点的装置下拉框没有列出装置名"));
        return;
    }
    box->setCurrentIndex(1);
    const int checkTab = page.tableTabCount();
    if (check->device() != 22 || page.sourceRowCount(checkTab) != 7) {
        fail(errors, QStringLiteral("2 号测控含遥控应有 7 个点，实际 %1")
                         .arg(page.sourceRowCount(checkTab)));
        return;
    }
    QStringList order;
    for (int row = 0; row < check->rowCount(); ++row) {
        order << check->data(check->index(row, PointCheckModel::ColumnKind)).toString()
                     + check->data(check->index(row, PointCheckModel::ColumnPoint)).toString();
    }
    if (order != (QStringList() << QStringLiteral("遥测2") << QStringLiteral("遥测3")
                                << QStringLiteral("遥信1") << QStringLiteral("遥信2")
                                << QStringLiteral("遥信4") << QStringLiteral("遥控1/2")
                                << QStringLiteral("遥控4/5"))) {
        fail(errors, QStringLiteral("对点的四遥顺序不对：") + order.join(QLatin1Char(' ')));
    }
    QTableView *monitor = page.tableView(0);
    const int monitorRow =
        rowContaining(monitor, columnOf(&page, 0, "YCSIGNALNAME"), QStringLiteral("线路电流"));
    if (check->data(check->index(0, PointCheckModel::ColumnValue)).toString()
            != cellText(monitor, monitorRow, columnOf(&page, 0, "REALVALUE"))
        || check->data(check->index(0, PointCheckModel::ColumnQuality)).toString()
               != cellText(monitor, monitorRow, columnOf(&page, 0, "STATUS"))) {
        fail(errors, QStringLiteral("对点的值或品质与遥测页不一致"));
    }
    // 遥控行自动关联位置遥信状态
    if (!check->data(check->index(5, PointCheckModel::ColumnValue)).toString()
             .contains(QStringLiteral("位置：合"))) {
        fail(errors, QStringLiteral("对点的遥控行未关联显示断路器位置遥信"));
    }

    const QModelIndex done = check->index(0, PointCheckModel::ColumnDone);
    const QModelIndex note = check->index(0, PointCheckModel::ColumnNote);
    if (!(check->flags(done) & Qt::ItemIsUserCheckable) || !(check->flags(note) & Qt::ItemIsEditable)
        || (check->flags(check->index(0, PointCheckModel::ColumnValue)) & Qt::ItemIsEditable)) {
        fail(errors, QStringLiteral("对点只有「已对」能勾、备注能填"));
    }

    // 多选批量标记已对：表格支持 ExtendedSelection，一次选中 3 行批量标记并持久化。
    QTableView *checkView = page.tableView(checkTab);
    if (checkView == 0 || checkView->selectionMode() != QAbstractItemView::ExtendedSelection
        || !checkView->horizontalHeader()->stretchLastSection()) {
        fail(errors, QStringLiteral("对点表未启用多选或备注列自适应"));
    } else {
        QItemSelection sel(checkView->model()->index(0, 0),
                           checkView->model()->index(2, PointCheckModel::ColumnCount - 1));
        checkView->selectionModel()->select(sel,
                                            QItemSelectionModel::ClearAndSelect
                                                | QItemSelectionModel::Rows);
        if (page.markSelectedPointsChecked(true) != 3) {
            fail(errors, QStringLiteral("多选批量标记 3 项已对返回变更数不符"));
        }
        checkView->selectionModel()->select(
            QItemSelection(checkView->model()->index(1, 0),
                           checkView->model()->index(2, PointCheckModel::ColumnCount - 1)),
            QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        if (page.markSelectedPointsChecked(false) != 2) {
            fail(errors, QStringLiteral("多选批量取消 2 项已对返回变更数不符"));
        }
    }

    check->setData(note, QStringLiteral("与调度核对, 一致"), Qt::EditRole);
    QLabel *progress = page.findChild<QLabel *>(QStringLiteral("checkProgress"));
    if (check->checkedCount() != 1 || progress == 0
        || progress->text() != QStringLiteral("已对 1 / 7")) {
        fail(errors, QStringLiteral("勾了已对后进度不是 1 / 7"));
    }
    {
        RealtimePage reopened(0, &settings);
        reopened.setPumpEnabled(false);
        reopened.pointCheck()->setDevice(22);
        PointCheckModel *again = reopened.pointCheck();
        if (again->data(again->index(0, PointCheckModel::ColumnDone), Qt::CheckStateRole).toInt()
                != Qt::Checked
            || again->data(again->index(0, PointCheckModel::ColumnNote)).toString()
                   != QStringLiteral("与调度核对, 一致")) {
            fail(errors, QStringLiteral("已对和备注没有存进本机设置"));
        }
    }

    // 遥控试合（预置→自动执行）闭环与结果回显验证
    if (!page.runDebugControl(5, 1 /* 合闸 */, 0.0, 0 /* 预置→执行 */)) {
        fail(errors, QStringLiteral("对点遥控试合下发失败"));
    } else {
        page.pollDebugControlResults();
        if (debugPort.requests().size() != 2
            || debugPort.requests().at(0).controlStep != 1
            || debugPort.requests().at(1).controlStep != 2
            || !check->data(check->index(5, PointCheckModel::ColumnValue)).toString()
                    .contains(QStringLiteral("合闸执行成功"))) {
            fail(errors, QStringLiteral("对点遥控预置→执行闭环或结果回显不正确"));
        }
    }

    const QString path = dir.path() + QStringLiteral("/check.csv");
    QString error;
    if (!check->exportCsv(path, &error)) {
        fail(errors, QStringLiteral("对点表导出失败：") + error);
        return;
    }
    QFile file(path);
    file.open(QIODevice::ReadOnly);
    const QByteArray bytes = file.readAll();
    // 每行以 CRLF 结尾，最后一段是空串。
    QStringList lines = QString::fromUtf8(bytes.mid(3)).split(QStringLiteral("\r\n"));
    if (!lines.isEmpty() && lines.last().isEmpty()) {
        lines.removeLast();
    }
    if (!bytes.startsWith("\xEF\xBB\xBF") || lines.size() != 8
        || lines.at(0) != QStringLiteral("装置,类别,点号,信号名称,最近值,品质,最近时标,已对,备注")
        || !lines.at(1).startsWith(QStringLiteral("示例 2 号测控,遥测,2,线路电流,"))
        || !lines.at(1).endsWith(QStringLiteral(",是,\"与调度核对, 一致\""))
        || !lines.at(2).contains(QStringLiteral(",否,"))) {
        fail(errors, QStringLiteral("导出的对点表不对：") + lines.join(QStringLiteral(" | ")));
    }

    // 切换至「按调度转发」视角：完整列出遥测、遥信、遥脉、遥控、遥调五类转发信号，并试发遥调设点。
    QComboBox *scopeBox = page.findChild<QComboBox *>(QStringLiteral("checkScope"));
    if (scopeBox == 0) {
        fail(errors, QStringLiteral("缺少对点视角下拉框"));
    } else {
        scopeBox->setCurrentIndex(1);  // ScopeDispatch
        if (check->rowCount() != 5) {
            fail(errors, QStringLiteral("调度转发视角应有 5 类样例转发点，实际 %1")
                             .arg(check->rowCount()));
        } else if (!page.runDebugControl(4 /* 遥调 25089 -> ARPSET 601 */, 1, 112.5, 0)) {
            fail(errors, QStringLiteral("调度转发视角遥调设点下发失败"));
        } else {
            page.pollDebugControlResults();
            if (!check->data(check->index(4, PointCheckModel::ColumnValue)).toString()
                     .contains(QStringLiteral("设点 112.5执行成功"))) {
                fail(errors, QStringLiteral("调度转发视角遥调设点回显不正确"));
            }
        }
        scopeBox->setCurrentIndex(0);
        box->setCurrentIndex(1);
    }

    page.setFilter(checkTab, QStringLiteral("断路器"));
    if (page.visibleRowCount(checkTab) != 2) {
        fail(errors, QStringLiteral("筛选词没有作用到对点页（断路器位置+断路器遥控应为2行）"));
    }
    page.setFilter(checkTab, QString());

    // 越限记录整表重置不应触发信号绑定表重建，避免越限刷新重扫大点表。
    MemoryStore *s = page.store();
    BindingModel bindingModel(s);
    int bindingResets = 0;
    QObject::connect(&bindingModel, &QAbstractItemModel::modelReset,
                     [&bindingResets]() { ++bindingResets; });
    s->replaceTable(TableKind::BreakLimit, s->table(TableKind::BreakLimit));
    if (bindingResets != 0) {
        fail(errors, QStringLiteral("越限记录重置不应触发 BindingModel 重建"));
    }
    s->replaceTable(TableKind::Analog, s->table(TableKind::Analog));
    if (bindingResets != 1) {
        fail(errors, QStringLiteral("遥测点表重置未触发 BindingModel 重建"));
    }
    if (s->rowOf(TableKind::Digital, "YXSIGNALID", 301) != 0
        || s->rowOf(TableKind::Digital, "YXSIGNALID", 999999) != -1) {
        fail(errors, QStringLiteral("MemoryStore::rowOf 哈希索引定位结果错误"));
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
    checkMemoryLive(&errors);
    checkPointCheck(&errors);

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
