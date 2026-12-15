/*
 * arp_proto_page_check：报文监视窗口的自检（docs/ui/protocol-monitor.md 第 7 节）。
 *   --check（缺省）：装入演示记录，核对过滤（方向、类别、只看解析失败、端口树单击端口、板卡、
 *     节点和多选）、报文表的列（双网通道六列缺省隐藏、可勾出）和行、解析失败的标记、端口树按节点
 *     和板卡分、没启用的口灰显、计数与断开时长、暂停与继续的缓冲、自动滚动的取消与恢复、查找文字
 *     和十六进制串、解析与原文、双击小窗、保存文本与 CSV 再读回、打开文件与回到接收、条件记在本机、
 *     窄窗口、版面；再接一个本地监视通道（名字每次运行唯一）看实时报文进表、前置没报的口灰显、
 *     61850 装置。
 *   --layout-check <宽x高>：版面检查。
 *   --snap <目录>：存几张截图。
 */

#include "arp/proto_debug/monitor_publisher.h"
#include "arp/proto_page/monitor_filter_bar.h"
#include "arp/proto_page/monitor_port_tree.h"
#include "arp/proto_page/monitor_record_detail.h"
#include "arp/proto_page/monitor_record_file.h"
#include "arp/proto_page/monitor_table_model.h"
#include "arp/proto_page/port_directory.h"
#include "arp/proto_page/proto_monitor_page.h"
#include "arp/proto_page/proto_page_ui.h"
#include "arp/proto_page/record_field_parser.h"
#include "arp/ui/layout_audit.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QRandomGenerator>
#include <QSet>
#include <QSettings>
#include <QSize>
#include <QSplitter>
#include <QStringList>
#include <QTableView>
#include <QTemporaryDir>
#include <QTextStream>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

#include <functional>
#include <memory>

namespace {

using arp::proto_page::MonitorRecord;
using arp::proto_page::MonitorRecordList;
using arp::proto_page::MonitorTableModel;
using arp::proto_page::ProtoMonitorPage;

const char kProgram[] = "arp_proto_page_check";
const char kVersion[] = "0.2.0";

void printLine(FILE *stream, const QString &text) {
    QTextStream out(stream);
    out.setCodec("UTF-8");
    out << text << QLatin1Char('\n');
}

void printError(const QString &text) {
    printLine(stderr, QString::fromLatin1(kProgram) + QStringLiteral(": ") + text);
}

void settle() {
    for (int i = 0; i < 6; ++i) {
        QApplication::processEvents();
    }
}

bool parseSize(const QString &value, QSize *size) {
    const QStringList parts = value.split(QLatin1Char('x'));
    const int width = parts.size() == 2 ? parts.at(0).toInt() : 0;
    const int height = parts.size() == 2 ? parts.at(1).toInt() : 0;
    if (width < 320 || height < 240) {
        return false;
    }
    *size = QSize(width, height);
    return true;
}

/* 记录一条核对：不成立时记下说明。 */
class Checks {
public:
    void expect(bool ok, const QString &what) {
        if (!ok) {
            m_problems << what;
        }
        ++m_count;
    }
    void add(const QStringList &problems) { m_problems += problems; }
    const QStringList &problems() const { return m_problems; }
    int count() const { return m_count; }

private:
    QStringList m_problems;
    int m_count = 0;
};

/* 按屏幕物理像素和当前缩放摆一页报文监视（不上屏），装入演示记录。 */
void preparePage(ProtoMonitorPage *page, const QSize &screen) {
    const qreal ratio = qApp->devicePixelRatio();
    const QSize logical(qRound(screen.width() / ratio), qRound(screen.height() / ratio));
    page->setAttribute(Qt::WA_DontShowOnScreen, true);
    page->loadDemoRecords();
    page->resize(logical.width() * 3 / 4, logical.height() * 3 / 4);
    page->show();
    settle();
}

/* 前置进程会推来的那种记录：真实的 104、Modbus TCP 帧，端口号、规约号、走的网侧都带上。 */
MonitorRecord liveRecord(int index) {
    using namespace arp::proto_debug;
    struct Sample {
        qint64 port;
        bool sent;
        MessageCategory category;
        const char *hex;
        const char *brief;
    };
    static const Sample kSamples[] = {
        {1, true, kCatCommand, "680407000000", "104 U STARTDT act"},
        {1, false, kCatCommand, "68040b000000", "104 U STARTDT con"},
        {1, false, kCatYc, "6812040002000d01030001000b0000000040c400",
         "104 I N(S)=2 N(R)=1 M_ME_NC_1 COT=3 CA=1 N=1 IOA=11"},
        {2, true, kCatYc, "000100000006010300000002", "Modbus TCP TID=1 UID=1 FC=3 REG=0 QTY=2"},
        {2, false, kCatYc, "00010000000701030400640000", "Modbus TCP TID=1 UID=1 FC=3 BYTES=4"},
    };
    const Sample &sample = kSamples[index % 5];
    ObservedDraft draft;
    draft.time = QDateTime::currentDateTimeUtc().addMSecs(index);
    draft.direction = sample.sent ? kDirSend : kDirReceive;
    draft.module = kModuleFrontProtocol;
    draft.category = sample.category;
    draft.endpoint.portId = sample.port;
    draft.endpoint.protocolId = sample.port == 1 ? 104 : 502;
    draft.dualNet.bDoubleNet = sample.port == 1 ? 1 : 0;
    draft.dualNet.card1Status = 1;
    draft.dualNet.card2Status = sample.port == 1 ? 1 : -1;
    draft.dualNet.boundNet = 1;
    draft.dualNet.ifOpened = 1;
    draft.raw = QByteArray::fromHex(QByteArray(sample.hex));
    draft.briefParse = QString::fromUtf8(sample.brief);
    draft.parseOk = true;
    return sealObserved(draft);
}

MonitorRecordList liveRecords(int count) {
    MonitorRecordList records;
    for (int i = 0; i < count; ++i) {
        records << liveRecord(i);
    }
    return records;
}

bool waitFor(const std::function<bool()> &done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 5000) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

/* 字段级解析的替身：第二项对应原文的第 2 到第 5 个字节。 */
class FakeParser : public arp::proto_page::RecordFieldParser {
public:
    QList<arp::proto_page::ParsedField> parseFields(const MonitorRecord &) const override {
        QList<arp::proto_page::ParsedField> fields;
        arp::proto_page::ParsedField head;
        head.name = QStringLiteral("APCI");
        head.offset = 0;
        head.length = 6;
        arp::proto_page::ParsedField length;
        length.level = 1;
        length.name = QStringLiteral("长度");
        length.offset = 1;
        length.length = 4;
        fields << head << length;
        return fields;
    }
};

QTreeWidgetItem *treeItem(ProtoMonitorPage *page, const QString &text) {
    QTreeWidget *view = page->findChild<QTreeWidget *>(QStringLiteral("MonitorPortTreeView"));
    const QList<QTreeWidgetItem *> found =
        view->findItems(text, Qt::MatchExactly | Qt::MatchRecursive, 0);
    return found.isEmpty() ? nullptr : found.first();
}

/* 在端口树上只选这一项（同单击）。 */
void clickTreeItem(ProtoMonitorPage *page, QTreeWidgetItem *item) {
    page->findChild<QTreeWidget *>(QStringLiteral("MonitorPortTreeView"))->clearSelection();
    if (item != nullptr) {
        item->setSelected(true);
    }
}

int columnOf(QTableView *table, const QString &header) {
    for (int column = 0; column < table->model()->columnCount(); ++column) {
        if (table->model()->headerData(column, Qt::Horizontal).toString() == header) {
            return column;
        }
    }
    return -1;
}

/* 过滤：方向、类别、只看解析失败、端口树单击（端口、板卡、节点）和 Ctrl 多选。演示记录 12 条：
 * 发 5 条；遥测 3 条；解析失败 1 条；1 号口 6 条、2 号口 3 条（这两个在网口板上）、3 号口 1 条。 */
void checkFilters(ProtoMonitorPage *page, Checks *checks) {
    MonitorTableModel *model = page->tableModel();
    QLabel *count = page->findChild<QLabel *>(QStringLiteral("MonitorCountLabel"));
    checks->expect(model->rowCount() == 12 && count != nullptr &&
                       count->text() == QStringLiteral("显示 12 / 12 条"),
                   QStringLiteral("演示记录没有全部列出"));
    QComboBox *direction = page->findChild<QComboBox *>(QStringLiteral("DirectionFilterCombo"));
    direction->setCurrentIndex(2);
    checks->expect(model->rowCount() == 5, QStringLiteral("按发送过滤后不是 5 条"));
    direction->setCurrentIndex(0);
    arp::proto_page::MonitorFilterBar *bar = page->filterBar();
    for (int i = 0; i < arp::proto_debug::kCatCount; ++i) {
        bar->setCategoryChecked(arp::proto_page::MessageCategory(i), i == arp::proto_debug::kCatYc);
    }
    QToolButton *category = page->findChild<QToolButton *>(QStringLiteral("CategoryFilterButton"));
    checks->expect(model->rowCount() == 3 && category->text() == QStringLiteral("遥测"),
                   QStringLiteral("只选遥测后不是 3 条，或类别按钮没写「遥测」"));
    for (int i = 0; i < arp::proto_debug::kCatCount; ++i) {
        bar->setCategoryChecked(arp::proto_page::MessageCategory(i), true);
    }
    QCheckBox *errors = page->findChild<QCheckBox *>(QStringLiteral("OnlyErrorsCheck"));
    errors->setChecked(true);
    const bool oneError = model->rowCount() == 1;
    const QModelIndex failed = model->index(0, MonitorTableModel::kColLength);
    checks->expect(
        oneError && model->data(failed, Qt::BackgroundRole).isValid() &&
            !model->data(failed, Qt::DecorationRole).isNull() &&
            model->index(0, MonitorTableModel::kColParse)
                .data()
                .toString()
                .startsWith(QStringLiteral("解析失败：")),
        QStringLiteral("解析失败的一行没有标记（提醒底色、行尾小标、「解析失败：原因」）"));
    errors->setChecked(false);

    arp::proto_page::MonitorPortTree *tree = page->portTree();
    tree->selectPorts(QList<qint64>() << 2);
    checks->expect(model->rowCount() == 3, QStringLiteral("单击 2 号口后不是 3 条"));
    tree->selectPorts(QList<qint64>() << 1 << 3);
    checks->expect(model->rowCount() == 7, QStringLiteral("多选 1、3 号口后不是 7 条"));
    clickTreeItem(page, treeItem(page, QStringLiteral("板卡 网口板")));
    checks->expect(model->rowCount() == 9 && tree->selectedPorts() == (QSet<qint64>() << 1 << 2),
                   QStringLiteral("单击网口板后不是它上面 1、2 号口的 9 条"));
    clickTreeItem(page, treeItem(page, QStringLiteral("前置机")));
    checks->expect(model->rowCount() == 10 && tree->selectedPorts().size() == 4,
                   QStringLiteral("单击节点后不是它下面四个口（有报文的三个口 10 条）"));
    tree->selectPorts(QList<qint64>());
    checks->expect(model->rowCount() == 12, QStringLiteral("端口不选后不是 12 条"));

    // 「更多条件」的双网各项写成文字，另有主备标志：演示记录的主备标志都是 0（A机），选 B机 一条不剩。
    QComboBox *ab = page->findChild<QComboBox *>(QStringLiteral("AbFlagFilterCombo"));
    QComboBox *card2 = page->findChild<QComboBox *>(QStringLiteral("Card2StatusFilterCombo"));
    checks->expect(ab != nullptr && card2 != nullptr && ab->count() == 4 &&
                       ab->itemText(2) == QStringLiteral("A机") &&
                       ab->itemText(3) == QStringLiteral("B机") &&
                       card2->itemText(2) == QStringLiteral("断开") &&
                       card2->itemText(3) == QStringLiteral("连通"),
                   QStringLiteral("更多条件里没有主备标志，或双网选项没写成文字"));
    if (ab != nullptr) {
        ab->setCurrentIndex(3);
        checks->expect(model->rowCount() == 0 && bar->filter().abFlag == 1,
                       QStringLiteral("按主备标志 B机 过滤后还有记录"));
        ab->setCurrentIndex(2);
        checks->expect(model->rowCount() > 0, QStringLiteral("按主备标志 A机 过滤后一条也没有"));
        ab->setCurrentIndex(0);
    }
}

/* 报文表：行高 1.4 倍字高、不折行；双网通道六列缺省隐藏、表头右键可勾出；方向两种字色。 */
void checkTable(ProtoMonitorPage *page, Checks *checks) {
    QTableView *table = page->findChild<QTableView *>(QStringLiteral("MonitorTableView"));
    bool sameHeight = true;
    for (int row = 1; row < table->model()->rowCount(); ++row) {
        sameHeight = sameHeight && table->rowHeight(row) == table->rowHeight(0);
    }
    checks->expect(sameHeight && !table->wordWrap() &&
                       table->rowHeight(0) >= table->fontMetrics().height() * 7 / 5,
                   QStringLiteral("报文表行高不一致、不到 1.4 倍字高或会折行"));
    const QStringList dualNet = QStringList()
                                << QStringLiteral("A/B网") << QStringLiteral("主备标志")
                                << QStringLiteral("A网通道") << QStringLiteral("B网通道")
                                << QStringLiteral("端口绑定") << QStringLiteral("端口打开");
    for (int i = 0; i < dualNet.size(); ++i) {
        const int column = columnOf(table, dualNet.at(i));
        checks->expect(column >= 0 && table->isColumnHidden(column),
                       QStringLiteral("双网通道一列没有缺省隐藏：") + dualNet.at(i));
    }
    page->setColumnShown(MonitorTableModel::kColBoundNet, true);
    checks->expect(
        !table->isColumnHidden(MonitorTableModel::kColBoundNet) &&
            table->model()->index(0, MonitorTableModel::kColBoundNet).data().toString() ==
                QStringLiteral("A网"),
        QStringLiteral("勾出端口绑定列后没有显示「A网」"));
    page->setColumnShown(MonitorTableModel::kColBoundNet, false);
    // 双网各列写成文字，不露 0、1：1 号口双网、A机、两网都连通、端口打开。
    const int dualRow = 0;
    const QAbstractItemModel *rows = table->model();
    QStringList dualTexts;
    const int dualColumns[] = {MonitorTableModel::kColDoubleNet, MonitorTableModel::kColAbFlag,
                               MonitorTableModel::kColCard1Status, MonitorTableModel::kColCard2Status,
                               MonitorTableModel::kColIfOpened};
    for (int i = 0; i < 5; ++i) {
        dualTexts << rows->index(dualRow, dualColumns[i]).data().toString();
    }
    const QStringList dualWords = QStringList() << QStringLiteral("单网") << QStringLiteral("双网")
                                                << QStringLiteral("A机") << QStringLiteral("B机")
                                                << QStringLiteral("断开") << QStringLiteral("连通")
                                                << QStringLiteral("未上报") << QStringLiteral("关闭")
                                                << QStringLiteral("打开");
    bool allWords = true;
    for (int i = 0; i < dualTexts.size(); ++i) {
        allWords = allWords && dualWords.contains(dualTexts.at(i));
    }
    checks->expect(allWords && dualTexts.at(1) == QStringLiteral("A机") &&
                       dualTexts.at(2) == QStringLiteral("连通") &&
                       dualTexts.at(4) == QStringLiteral("打开"),
                   QStringLiteral("双网各列没写成文字：") + dualTexts.join(QLatin1Char(' ')));
    checks->expect(arp::proto_page::ProtoPageUi::abFlagText(7) == QStringLiteral("7") &&
                       arp::proto_page::ProtoPageUi::channelStateText(-1) == QStringLiteral("未上报"),
                   QStringLiteral("双网的别的取值没照原值写、没上报的没写「未上报」"));
    const QVariant receive =
        table->model()->index(1, MonitorTableModel::kColDirection).data(Qt::ForegroundRole);
    const QVariant send =
        table->model()->index(0, MonitorTableModel::kColDirection).data(Qt::ForegroundRole);
    checks->expect(
        receive.isValid() && send.isValid() && receive != send &&
            table->model()->index(0, MonitorTableModel::kColDirection).data().toString() ==
                QStringLiteral("← 发"),
        QStringLiteral("方向列不是「← 发」或收发没有两种字色"));
    const QModelIndex port = table->model()->index(1, MonitorTableModel::kColPort);
    checks->expect(port.data().toString() == QStringLiteral("网口板 ETH1 · IEC 104 · 采集") &&
                       port.data(Qt::ToolTipRole).toString() ==
                           QStringLiteral("前置机\n板卡 网口板\nETH1 · IEC 104 · 采集") &&
                       table->model()->index(10, MonitorTableModel::kColPort).data().toString() ==
                           QStringLiteral("实时库"),
                   QStringLiteral("端口列没有写板卡和端口名（悬停写节点、板卡），或没有端口的记录"
                                  "没写模块名：") +
                       port.data().toString());
}

/* 端口树：前置规约下照组态分节点、板卡，组态里的四个口都列出，没启用的 4 号口灰显写「未启用」；
 * 收发条数；3 号口断开写断了多久；合计收、发、解析失败。 */
void checkPortTree(ProtoMonitorPage *page, Checks *checks) {
    arp::proto_page::MonitorPortTree *tree = page->portTree();
    const arp::proto_page::MonitorPortTree::Counts totals = tree->totals();
    checks->expect(tree->ports() == (QList<qint64>() << 1 << 2 << 3 << 4),
                   QStringLiteral("端口树不是组态里的 1 到 4 号口"));
    const QStringList eth = QStringList() << QStringLiteral("前置规约") << QStringLiteral("前置机")
                                          << QStringLiteral("板卡 网口板");
    const QStringList com = QStringList() << QStringLiteral("前置规约") << QStringLiteral("前置机")
                                          << QStringLiteral("板卡 串口板");
    checks->expect(tree->portPath(1) == eth && tree->portPath(2) == eth &&
                       tree->portPath(3) == com && tree->portPath(4) == com,
                   QStringLiteral("端口没有挂在所属节点、板卡下：") +
                       tree->portPath(1).join(QLatin1Char('/')));
    QTreeWidgetItem *first = treeItem(page, QStringLiteral("ETH1 · IEC 104 · 采集"));
    QTreeWidgetItem *node = treeItem(page, QStringLiteral("前置机"));
    checks->expect(first != nullptr && node != nullptr &&
                       node->child(0)->text(0) == QStringLiteral("板卡 网口板") &&
                       node->child(1)->text(0) == QStringLiteral("板卡 串口板") &&
                       first->parent()->indexOfChild(first) == 0,
                   QStringLiteral("端口名不是组态树的写法，或板卡、端口没按次序排"));
    checks->expect(
        tree->portIdle(4) && tree->portStatusText(4) == QStringLiteral("未启用") &&
            !tree->portIdle(1) && !tree->portIdle(3),
        QStringLiteral("没启用的 4 号口没有灰显写「未启用」：") + tree->portStatusText(4));
    checks->expect(tree->portStatusText(1) == QStringLiteral("收 3  发 3"),
                   QStringLiteral("1 号口的收发条数不对：") + tree->portStatusText(1));
    checks->expect(tree->portStatusText(3).startsWith(QStringLiteral("断开 00:02:")),
                   QStringLiteral("3 号口断开没有写断了多久：") + tree->portStatusText(3));
    checks->expect(totals.received == 7 && totals.sent == 5 && totals.errors == 1,
                   QStringLiteral("合计不是收 7 发 5 解析失败 1"));
}

/* 暂停：新报文进缓冲不显示，按钮写新来几条；继续后接到表尾。自动滚动：选中一行时取消，
 * 提示停在第几条、新来几条，点提示回到最新。 */
void checkPauseAndScroll(ProtoMonitorPage *page, Checks *checks) {
    MonitorTableModel *model = page->tableModel();
    QToolButton *pause = page->findChild<QToolButton *>(QStringLiteral("monitor.pause"));
    const int before = model->rowCount();
    pause->click();
    page->appendRecords(liveRecords(2));
    checks->expect(page->isPaused() && model->rowCount() == before && page->pendingCount() == 2 &&
                       pause->text() == QStringLiteral("继续（新 2 条）") &&
                       page->statusText().startsWith(QStringLiteral("已暂停，新来的 2 条")),
                   QStringLiteral("暂停后新报文进了表，或按钮、提示没写新来 2 条"));
    pause->click();
    checks->expect(
        !page->isPaused() && model->rowCount() == before + 2 && page->pendingCount() == 0,
        QStringLiteral("继续后缓冲的报文没有接到表尾"));

    QTableView *table = page->findChild<QTableView *>(QStringLiteral("MonitorTableView"));
    checks->expect(page->autoScroll(), QStringLiteral("自动滚动缺省没有勾上"));
    table->selectRow(0);
    page->appendRecords(liveRecords(1));
    checks->expect(!page->autoScroll() && page->newSinceStop() == 1 &&
                       page->statusText().startsWith(QStringLiteral("已停在第 1 条，新报文 1 条")),
                   QStringLiteral("选中一行后没有停下，或提示不对：") + page->statusText());
    QToolButton *status = page->findChild<QToolButton *>(QStringLiteral("monitor.status"));
    status->click();
    checks->expect(page->autoScroll() && page->statusText().isEmpty(),
                   QStringLiteral("点提示后没有回到自动滚动"));
}

/* 查找：十六进制串按字节边界找，文字不分大小写；找不到时提示。 */
void checkFind(ProtoMonitorPage *page, Checks *checks) {
    QTableView *table = page->findChild<QTableView *>(QStringLiteral("MonitorTableView"));
    table->clearSelection();
    const bool hexFound = page->find(QStringLiteral("68 04"), true);
    const QModelIndexList rows = table->selectionModel()->selectedRows();
    checks->expect(hexFound && !rows.isEmpty() &&
                       page->tableModel()
                           ->recordAt(rows.first().row())
                           .raw.startsWith(QByteArray::fromHex("6804")),
                   QStringLiteral("查找「68 04」没有选中以 68 04 开头的报文"));
    checks->expect(page->find(QStringLiteral("startdt con"), true) &&
                       page->tableModel()
                           ->index(table->selectionModel()->selectedRows().first().row(),
                                   MonitorTableModel::kColParse)
                           .data()
                           .toString()
                           .contains(QStringLiteral("STARTDT con")),
                   QStringLiteral("查找文字没有选中解析里有它的报文"));
    checks->expect(!page->find(QStringLiteral("没有这个"), true) &&
                       page->statusText().contains(QStringLiteral("没有找到")),
                   QStringLiteral("找不到时没有提示"));

    ProtoMonitorPage single;
    MonitorRecord record = liveRecord(0);
    record.raw = QByteArray::fromHex("6804");
    record.briefParse = QStringLiteral("x");
    single.setReadOnlyRecords(MonitorRecordList() << record);
    checks->expect(
        !single.find(QStringLiteral("80"), true) && single.find(QStringLiteral("04"), true),
        QStringLiteral("十六进制查找没有按字节边界"));
}

/* 解析与原文：选中一条时显示，原文每行 16 字节；选中解析项时原文对应字节加底色。双击开小窗。 */
void checkDetail(ProtoMonitorPage *page, Checks *checks) {
    QTableView *table = page->findChild<QTableView *>(QStringLiteral("MonitorTableView"));
    arp::proto_page::MonitorRecordDetail *detail = page->detail();
    table->clearSelection();
    checks->expect(!detail->isVisible(), QStringLiteral("没选中时解析与原文没有收起"));
    table->selectRow(0);
    QPlainTextEdit *hex = detail->findChild<QPlainTextEdit *>(QStringLiteral("MonitorHexView"));
    checks->expect(
        detail->isVisible() && hex != nullptr &&
            hex->toPlainText().startsWith(QStringLiteral("0000  68 04 07 00 00 00")),
        QStringLiteral("选中后原文区不对：") + (hex != nullptr ? hex->toPlainText() : QString()));
    checks->expect(detail->selectField(0) == 6, QStringLiteral("选中整条解析时原文没有全部加底色"));
    // 1440 宽的窗口：原文区放得下一整行（16 字节十六进制加 ASCII），右边不截；解析树至少留四成。
    {
        const QSize wide = page->size();
        page->resize(1440, 810);
        settle();
        table->selectRow(0);
        settle();
        QSplitter *split = page->findChild<QSplitter *>(QStringLiteral("MonitorDetailSplit"));
        const QString fullLine = arp::proto_page::MonitorRecordDetail::hexDump(QByteArray(16, 'A'))
                                     .split(QLatin1Char('\n'))
                                     .first();
        const int lineWidth = hex != nullptr ? hex->fontMetrics().horizontalAdvance(fullLine) : 0;
        const QList<int> sizes = split != nullptr ? split->sizes() : QList<int>();
        checks->expect(hex != nullptr && split != nullptr &&
                           split->orientation() == Qt::Horizontal && sizes.size() == 2 &&
                           hex->viewport()->width() >= lineWidth &&
                           sizes.at(0) * 100 >= (sizes.at(0) + sizes.at(1)) * 40,
                       QStringLiteral("1440 宽时原文区放不下一整行（%1 < %2），或解析树不到四成")
                           .arg(hex != nullptr ? hex->viewport()->width() : 0)
                           .arg(lineWidth));
        page->resize(wide);
        settle();
    }
    // 104 的记录（演示里 1 号口带规约编号 104）逐字段解析：解析树里有 APCI，选中它时标出 6 个字节。
    table->selectRow(3);
    QTreeWidget *fields = detail->findChild<QTreeWidget *>(QStringLiteral("MonitorParseTree"));
    QStringList names;
    for (QTreeWidgetItemIterator it(fields); *it != nullptr; ++it) {
        names << (*it)->text(0);
    }
    int apci = -1;
    for (QTreeWidgetItemIterator it(fields); *it != nullptr && apci < 0; ++it) {
        if ((*it)->text(0) == QStringLiteral("APCI")) {
            apci = (*it)->data(0, Qt::UserRole + 1).toInt();
        }
    }
    checks->expect(
        names.contains(QStringLiteral("IEC 104")) && apci > 0 && detail->selectField(apci) == 6,
        QStringLiteral("104 报文没有逐字段解析（解析树里没有 IEC 104、APCI）：") +
            names.join(QLatin1Char(',')));
    table->selectRow(0);
    page->setFieldParser(std::unique_ptr<arp::proto_page::RecordFieldParser>(new FakeParser));
    checks->expect(detail->selectField(1) == 4,
                   QStringLiteral("选中解析项时原文没有标出对应的 4 个字节"));
    page->setFieldParser(std::unique_ptr<arp::proto_page::RecordFieldParser>());
    const QString dump = arp::proto_page::MonitorRecordDetail::hexDump(QByteArray(20, 'A'));
    checks->expect(dump.split(QLatin1Char('\n')).size() == 2 &&
                       dump.startsWith(QStringLiteral("0000  41 41")) &&
                       dump.contains(QStringLiteral("0010  41 41 41 41")),
                   QStringLiteral("原文每行不是 16 字节"));
    QWidget *window = page->openRecordWindow(0);
    checks->expect(
        window != nullptr && window->findChild<arp::proto_page::MonitorRecordDetail *>() != nullptr,
        QStringLiteral("双击没有开出这条报文的小窗"));
    if (window != nullptr) {
        window->close();
    }
}

/* 保存：文本读回字段一致；CSV 带 BOM；「当前显示」只存过滤后的。打开文件：只读，暂停按钮置灰，
 * 回到接收时其间收到的接在后面。 */
void checkFiles(ProtoMonitorPage *page, Checks *checks) {
    QTemporaryDir dir;
    if (!dir.isValid()) {
        checks->expect(false, QStringLiteral("建不了临时目录"));
        return;
    }
    using Scope = ProtoMonitorPage::SaveScope;
    using Format = ProtoMonitorPage::SaveFormat;
    const QString text = dir.filePath(QStringLiteral("all.txt"));
    QString error;
    checks->expect(page->saveRecords(text, Scope::All, Format::Text, &error),
                   QStringLiteral("存文本失败：") + error);
    MonitorRecordList loaded;
    const bool read = arp::proto_page::MonitorRecordFile::readText(text, &loaded, &error);
    bool same = read && loaded.size() == page->recordCount();
    const MonitorRecordList original = page->tableModel()->records();
    for (int i = 0; same && i < loaded.size() && i < original.size(); ++i) {
        const MonitorRecord &a = loaded.at(i);
        const MonitorRecord &b = original.at(i);
        same = a.time == b.time && a.direction == b.direction && a.module == b.module &&
               a.endpoint.portId == b.endpoint.portId &&
               a.endpoint.protocolId == b.endpoint.protocolId &&
               a.peerEndpoint == b.peerEndpoint &&
               a.dualNet.bDoubleNet == b.dualNet.bDoubleNet &&
               a.dualNet.boundNet == b.dualNet.boundNet && a.category == b.category &&
               a.parseOk == b.parseOk && a.briefParse == b.briefParse && a.raw == b.raw;
    }
    checks->expect(same, QStringLiteral("文本存了再读回不一致：") + error);

    const QString csv = dir.filePath(QStringLiteral("shown.csv"));
    page->findChild<QComboBox *>(QStringLiteral("DirectionFilterCombo"))->setCurrentIndex(2);
    const int shown = page->tableModel()->rowCount();
    checks->expect(page->saveRecords(csv, Scope::Shown, Format::Csv, &error),
                   QStringLiteral("存 CSV 失败：") + error);
    page->findChild<QComboBox *>(QStringLiteral("DirectionFilterCombo"))->setCurrentIndex(0);
    QFile file(csv);
    file.open(QIODevice::ReadOnly);
    const QByteArray bytes = file.readAll();
    checks->expect(bytes.startsWith("\xEF\xBB\xBF") && bytes.count("\r\n") == shown + 1,
                   QStringLiteral("CSV 没有 BOM，或行数不是当前显示的条数加表头"));

    const int live = page->recordCount();
    checks->expect(page->openFile(text, &error) && page->showingFile(),
                   QStringLiteral("打开保存的文件失败：") + error);
    QLabel *source = page->findChild<QLabel *>(QStringLiteral("MonitorSourceLabel"));
    QToolButton *pause = page->findChild<QToolButton *>(QStringLiteral("monitor.pause"));
    checks->expect(source->isVisible() &&
                       source->text() == QStringLiteral("文件 all.txt（只读）") &&
                       !pause->isEnabled(),
                   QStringLiteral("看文件时来源没写文件名，或暂停没有置灰"));
    page->appendRecords(liveRecords(3));
    checks->expect(page->recordCount() == live, QStringLiteral("看文件时实时报文混进来了"));
    page->backToLive();
    checks->expect(!page->showingFile() && page->recordCount() == live + 3 && pause->isEnabled(),
                   QStringLiteral("回到接收后其间的报文没有接上"));
    MonitorRecordList none;
    QFile bad(dir.filePath(QStringLiteral("bad.txt")));
    bad.open(QIODevice::WriteOnly);
    bad.write("not a monitor file\n");
    bad.close();
    checks->expect(!page->openFile(bad.fileName(), &error) && !page->showingFile(),
                   QStringLiteral("不认识的文件也打开了"));
}

/* 过滤条件和显示的列记在本机：换一页同样的设置时沿用。 */
void checkSettings(Checks *checks) {
    QTemporaryDir dir;
    QSettings settings(dir.filePath(QStringLiteral("monitor.ini")), QSettings::IniFormat);
    {
        ProtoMonitorPage page;
        page.setSettings(&settings);
        page.findChild<QComboBox *>(QStringLiteral("DirectionFilterCombo"))->setCurrentIndex(2);
        page.filterBar()->setMoreShown(true);
        page.setColumnShown(MonitorTableModel::kColModule, true);
    }
    ProtoMonitorPage again;
    again.setSettings(&settings);
    again.loadDemoRecords();
    checks->expect(
        again.findChild<QComboBox *>(QStringLiteral("DirectionFilterCombo"))->currentIndex() == 2 &&
            again.tableModel()->rowCount() == 5 &&
            again.columnShown(MonitorTableModel::kColModule) && again.filterBar()->moreShown(),
        QStringLiteral("过滤条件或显示的列没有沿用上次的"));
}

/* 窄窗口：端口树收起，解析与原文上下排。 */
void checkNarrow(ProtoMonitorPage *page, Checks *checks) {
    const QSize wide = page->size();
    const QFontMetrics fm = page->fontMetrics();
    const int charWidth = qMin(fm.averageCharWidth(), fm.horizontalAdvance(QLatin1Char('0')));
    page->resize(charWidth * 100, wide.height());
    settle();
    QSplitter *split = page->findChild<QSplitter *>(QStringLiteral("MonitorDetailSplit"));
    checks->expect(!page->portTree()->isVisible() && split->orientation() == Qt::Vertical,
                   QStringLiteral("窄窗口时端口树没有收起，或解析与原文没有上下排"));
    page->resize(wide);
    settle();
    checks->expect(page->portTree()->isVisible() && split->orientation() == Qt::Horizontal,
                   QStringLiteral("放宽后端口树没有回来"));
}

/*
 * 组态里的端口接实时：前置报了状态的照常；连着前置而没报的灰显写「前置未报」，前置断开后不知道，
 * 不再灰显；没挂通讯口的 61850 装置（前置编的端口号 -(UNITID + 1)，装置 7 是 -8）挂在节点下，报文表
 * 写装置名，能单独看。
 */
void checkLiveConfigured(Checks *checks) {
    const QString name = QStringLiteral("arp_monitor_page_configured_%1_%2")
                             .arg(QCoreApplication::applicationPid())
                             .arg(QRandomGenerator::global()->generate());
    arp::proto_debug::MonitorPublisher publisher;
    QString error;
    if (!publisher.listen(name, &error)) {
        checks->expect(false, QStringLiteral("监视通道开不了：") + error);
        return;
    }
    std::unique_ptr<arp::proto_page::PortTable> ports(new arp::proto_page::PortTable);
    arp::proto_page::PortInfo eth;
    eth.name = QStringLiteral("ETH1");
    eth.protocolName = QStringLiteral("IEC 104");
    eth.usage = QStringLiteral("采集");
    eth.node = 2;
    eth.nodeName = QStringLiteral("远动机");
    eth.board = 5;
    eth.boardName = QStringLiteral("网口板");
    eth.order = 1;
    ports->setPort(1, eth);
    eth.name = QStringLiteral("ETH2");
    eth.order = 2;
    ports->setPort(5, eth);
    arp::proto_page::PortInfo unit;
    unit.name = QStringLiteral("合成装置");
    unit.protocolName = QStringLiteral("IEC 61850");
    unit.node = 2;
    unit.nodeName = QStringLiteral("远动机");
    unit.order = 7;
    ports->setPort(-8, unit);
    ProtoMonitorPage page;
    page.setAttribute(Qt::WA_DontShowOnScreen, true);
    page.resize(1440, 810);
    page.show();
    page.setPortDirectory(std::unique_ptr<arp::proto_page::PortDirectory>(ports.release()));
    arp::proto_page::MonitorPortTree *tree = page.portTree();
    const QStringList unitPath = QStringList()
                                 << QStringLiteral("前置规约") << QStringLiteral("远动机");
    checks->expect(tree->ports() == (QList<qint64>() << -8 << 1 << 5) &&
                       tree->portPath(-8) == unitPath && !tree->portIdle(5),
                   QStringLiteral("没接前置时组态里的口没有全部列出，或 61850 装置没挂在节点下"));
    page.attachLive(name);
    if (!waitFor([&]() { return page.liveConnected() && publisher.clientCount() == 1; })) {
        checks->expect(false, QStringLiteral("页面没有连上监视通道"));
        return;
    }
    arp::proto_debug::PortStatus up;
    up.portId = 1;
    up.link = arp::proto_debug::kPortLinkUp;
    publisher.publishPortStatus(up);
    up.portId = -8;
    publisher.publishPortStatus(up);
    MonitorRecord fromUnit = liveRecord(0);
    fromUnit.endpoint.portId = -8;
    publisher.publish(fromUnit);
    MonitorTableModel *model = page.tableModel();
    const bool shown = waitFor([&]() {
        return model->rowCount() == 1 && tree->portLink(-8) == arp::proto_page::PortLink::Up;
    });
    const QModelIndex port = model->index(0, MonitorTableModel::kColPort);
    checks->expect(
        shown && tree->portIdle(5) && tree->portStatusText(5) == QStringLiteral("前置未报") &&
            !tree->portIdle(1) && tree->portLink(1) == arp::proto_page::PortLink::Up,
        QStringLiteral("连着前置时没报的口没有灰显写「前置未报」：") + tree->portStatusText(5));
    checks->expect(
        port.data().toString() == QStringLiteral("合成装置 · IEC 61850") &&
            port.data(Qt::ToolTipRole).toString() == QStringLiteral("远动机\n合成装置 · IEC 61850"),
        QStringLiteral("61850 装置的报文端口列没写装置名：") + port.data().toString());
    tree->selectPorts(QList<qint64>() << -8);
    publisher.publish(liveRecord(0));
    waitFor([&]() { return tree->totals().sent == 2; });
    checks->expect(model->rowCount() == 1, QStringLiteral("只看 61850 装置时别的口的报文也进了表"));
    clickTreeItem(&page, treeItem(&page, QStringLiteral("远动机")));
    checks->expect(
        tree->selectedPorts() == (QSet<qint64>() << -8 << 1 << 5) && model->rowCount() == 2,
        QStringLiteral("单击节点后不是它下面的全部端口"));
    publisher.close();
    checks->expect(
        waitFor([&]() { return !page.liveConnected(); }) && !tree->portIdle(5) &&
            tree->portStatusText(5) == QStringLiteral("收 0  发 0"),
        QStringLiteral("前置断开后没报的口还写「前置未报」：") + tree->portStatusText(5));
}

/* 实时接入：页面订阅一个本地的监视通道（名字每次运行唯一），发布方推来的报文追加到表尾，
 * 端口树随端口增加，选中端口后新报文只在匹配时进表；发布方关掉后来源显示未连上。 */
void checkLive(Checks *checks) {
    const QString name = QStringLiteral("arp_monitor_page_check_%1_%2")
                             .arg(QCoreApplication::applicationPid())
                             .arg(QRandomGenerator::global()->generate());
    arp::proto_debug::MonitorPublisher publisher;
    QString error;
    if (!publisher.listen(name, &error)) {
        checks->expect(false, QStringLiteral("监视通道开不了：") + error);
        return;
    }
    ProtoMonitorPage page;
    page.setAttribute(Qt::WA_DontShowOnScreen, true);
    page.resize(1440, 810);
    page.show();
    page.attachLive(name);
    QLabel *source = page.findChild<QLabel *>(QStringLiteral("MonitorSourceLabel"));
    QLabel *count = page.findChild<QLabel *>(QStringLiteral("MonitorCountLabel"));
    if (!waitFor([&]() { return page.liveConnected() && publisher.clientCount() == 1; })) {
        checks->expect(false, QStringLiteral("页面没有连上监视通道"));
        return;
    }
    checks->expect(source->isVisible() && source->text() == QStringLiteral("已连上前置进程"),
                   QStringLiteral("连上后来源没有写「已连上前置进程」"));
    for (int i = 0; i < 5; ++i) {
        publisher.publish(liveRecord(i));
    }
    MonitorTableModel *model = page.tableModel();
    if (!waitFor([&]() { return model->rowCount() == 5; })) {
        checks->expect(false, QStringLiteral("推来的 5 条报文没有全部进表"));
        return;
    }
    checks->expect(model->index(0, MonitorTableModel::kColPort).data().toString() ==
                           QStringLiteral("端口 1") &&
                       model->index(0, MonitorTableModel::kColParse).data().toString() ==
                           QStringLiteral("104 U STARTDT act"),
                   QStringLiteral("没有端口名时端口列不是「端口 1」，或解析列不对"));
    checks->expect(page.portTree()->ports() == (QList<qint64>() << 1 << 2),
                   QStringLiteral("端口树没有随报文加上 1、2 号口"));

    // 端口状态（前置报来的通断、断开起始和累计收发）：1 号口断开 65 秒，9 号口通、还没有报文。
    arp::proto_page::MonitorPortTree *tree = page.portTree();
    arp::proto_debug::PortStatus down;
    down.portId = 1;
    down.link = arp::proto_debug::kPortLinkDown;
    down.downSince = QDateTime::currentDateTime().addSecs(-65);
    down.receivedTotal = 1234;
    down.sentTotal = 56;
    arp::proto_debug::PortStatus up;
    up.portId = 9;
    up.link = arp::proto_debug::kPortLinkUp;
    up.receivedTotal = 7;
    up.sentTotal = 8;
    publisher.publishPortStatus(down);
    publisher.publishPortStatus(up);
    const bool statusShown = waitFor([&]() {
        return tree->ports().contains(9) &&
               tree->portStatusText(1).startsWith(QStringLiteral("断开 00:01:0"));
    });
    checks->expect(statusShown && tree->portLink(1) == arp::proto_page::PortLink::Down &&
                       tree->portLink(9) == arp::proto_page::PortLink::Up &&
                       tree->portStatusText(9) == QStringLiteral("收 7  发 8"),
                   QStringLiteral("端口状态没有画上（断开时长、状态灯、没有报文的端口）：") +
                       tree->portStatusText(1));
    down.link = arp::proto_debug::kPortLinkUp;
    down.downSince = QDateTime();
    publisher.publishPortStatus(down);
    checks->expect(
        waitFor([&]() { return tree->portStatusText(1) == QStringLiteral("收 1234  发 56"); }) &&
            tree->portLink(1) == arp::proto_page::PortLink::Up,
        QStringLiteral("恢复后端口没有写前置给的累计收发：") + tree->portStatusText(1));
    page.portTree()->selectPorts(QList<qint64>() << 2);
    publisher.publish(liveRecord(0));
    waitFor([&]() { return count->text() == QStringLiteral("显示 2 / 6 条"); });
    checks->expect(model->rowCount() == 2, QStringLiteral("只看 2 号口时 1 号口的新报文也进了表"));
    page.portTree()->selectPorts(QList<qint64>());
    checks->expect(model->rowCount() == 6, QStringLiteral("端口不选后不是 6 条"));
    publisher.close();
    checks->expect(waitFor([&]() { return !page.liveConnected(); }) &&
                       source->text() == QStringLiteral("前置进程未连上，每秒重试"),
                   QStringLiteral("前置进程退出后来源没有写未连上"));
    checks->expect(
        waitFor([&]() { return tree->portLink(1) == arp::proto_page::PortLink::Unknown; }),
        QStringLiteral("前置进程退出后端口的状态灯没有改为不知道"));

    ProtoMonitorPage offline;
    offline.attachLive(QString());
    QLabel *none = offline.findChild<QLabel *>(QStringLiteral("MonitorSourceLabel"));
    checks->expect(none->text() == QStringLiteral("未接入实时库，没有报文来源"),
                   QStringLiteral("没给实例名时来源没有写明没有报文来源"));
}

int runCheck() {
    Checks checks;
    ProtoMonitorPage page;
    preparePage(&page, QSize(1920, 1080));
    checkFilters(&page, &checks);
    checkTable(&page, &checks);
    checkPortTree(&page, &checks);
    checks.add(arp::ui::LayoutAudit::findProblems(&page, QSize(1920, 1080)));
    checkPauseAndScroll(&page, &checks);
    checkFind(&page, &checks);
    checkDetail(&page, &checks);
    checkFiles(&page, &checks);
    checkNarrow(&page, &checks);
    page.clearRecords();
    checks.expect(page.tableModel()->rowCount() == 0 && page.portTree()->totals().received == 0,
                  QStringLiteral("清空后表里或统计里还有报文"));
    checkSettings(&checks);
    checkLive(&checks);
    checkLiveConfigured(&checks);
    for (int i = 0; i < checks.problems().size(); ++i) {
        printError(checks.problems().at(i));
    }
    if (!checks.problems().isEmpty()) {
        return 1;
    }
    printLine(
        stdout,
        QStringLiteral("%1: %2 项核对通过").arg(QString::fromLatin1(kProgram)).arg(checks.count()));
    return 0;
}

int runLayoutCheck(const QSize &screen) {
    ProtoMonitorPage page;
    preparePage(&page, screen);
    page.findChild<QTableView *>(QStringLiteral("MonitorTableView"))->selectRow(3);
    settle();
    const qreal ratio = qApp->devicePixelRatio();
    const QSize logical(qRound(screen.width() / ratio), qRound(screen.height() / ratio));
    const QStringList problems = arp::ui::LayoutAudit::findProblems(&page, logical);
    const QString where =
        QStringLiteral("%1x%2 缩放 %3").arg(screen.width()).arg(screen.height()).arg(ratio);
    for (int i = 0; i < problems.size(); ++i) {
        printError(where + QStringLiteral("：") + problems.at(i));
    }
    if (!problems.isEmpty()) {
        return 1;
    }
    printLine(stdout, QStringLiteral("%1: 版面检查通过（%2）").arg(QString::fromLatin1(kProgram), where));
    return 0;
}

bool saveShot(QWidget *widget, const QString &dir, const char *name) {
    const QString file = QDir(dir).filePath(QLatin1String(name));
    if (!widget->grab().save(file)) {
        printError(QStringLiteral("截图保存失败：") + file);
        return false;
    }
    return true;
}

/* 截图：选中一条 104 I 帧（下方解析与原文）；展开更多条件、只看 1 号口并暂停；窄窗口；单条小窗。 */
int runSnap(const QString &dir, const QSize &screen) {
    if (!QDir().mkpath(dir)) {
        printError(QStringLiteral("建不了截图目录：") + dir);
        return 1;
    }
    ProtoMonitorPage page;
    preparePage(&page, screen);
    QTableView *table = page.findChild<QTableView *>(QStringLiteral("MonitorTableView"));
    table->selectRow(3);
    QTreeWidget *fields =
        page.detail()->findChild<QTreeWidget *>(QStringLiteral("MonitorParseTree"));
    for (QTreeWidgetItemIterator it(fields); *it != nullptr; ++it) {
        if ((*it)->text(0) == QStringLiteral("ASDU")) {
            page.detail()->selectField((*it)->data(0, Qt::UserRole + 1).toInt());
            break;
        }
    }
    settle();
    bool ok = saveShot(&page, dir, "protocol-monitor.png");

    page.filterBar()->setMoreShown(true);
    page.setColumnShown(MonitorTableModel::kColBoundNet, true);
    page.portTree()->selectPorts(QList<qint64>() << 1);
    table->clearSelection();
    page.setPaused(true);
    page.appendRecords(liveRecords(3));
    settle();
    ok = saveShot(&page, dir, "protocol-monitor-filter.png") && ok;
    page.setPaused(false);
    page.portTree()->selectPorts(QList<qint64>());
    page.filterBar()->setMoreShown(false);
    page.setColumnShown(MonitorTableModel::kColBoundNet, false);

    QWidget *window = page.openRecordWindow(3);
    settle();
    ok = window != nullptr && saveShot(window, dir, "protocol-monitor-record.png") && ok;
    if (window != nullptr) {
        window->close();
    }
    page.resize(page.fontMetrics().averageCharWidth() * 100, page.height());
    table->selectRow(3);
    settle();
    ok = saveShot(&page, dir, "protocol-monitor-narrow.png") && ok;
    return ok ? 0 : 1;
}

void printHelp() {
    printLine(
        stdout,
        QStringLiteral(
            "用法：arp_proto_page_check [选项]\n"
            "报文监视窗口的自检：装入演示记录，核对过滤、端口树、报文表、暂停、自动滚动、\n"
            "查找、解析与原文、保存与打开、本机记住的条件和版面，再接一个本地监视通道看实时报文。\n"
            "\n"
            "选项：\n"
            "  --check                自检（缺省），通过返回 0\n"
            "  --layout-check <宽x高> 按该屏幕物理像素摆好页面（不上屏），找出文字放不下的控件；\n"
            "                         缩放由 QT_SCALE_FACTOR 决定\n"
            "  --snap <目录>          后台静默截图（不上屏），存几张 PNG 到该目录\n"
            "  --snap-size <宽x高>    与 --snap 同用，屏幕物理像素，缺省 1920x1080\n"
            "  --help                 显示本帮助并退出\n"
            "  --version              显示版本并退出"));
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::ui::Metrics::prepareHighDpi();
    QApplication app(argc, argv);
    arp::ui::Palette::applyPaper(&app);

    QString snapDir;
    QSize snapSize(1920, 1080);
    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args.at(i);
        if (arg == QLatin1String("--help")) {
            printHelp();
            return 0;
        }
        if (arg == QLatin1String("--version")) {
            printLine(stdout, QString::fromLatin1(kProgram) + QLatin1Char(' ') +
                                  QString::fromLatin1(kVersion));
            return 0;
        }
        if (arg == QLatin1String("--check")) {
            continue;
        }
        if (arg == QLatin1String("--layout-check") || arg == QLatin1String("--snap-size")) {
            QSize size;
            if (i + 1 >= args.size() || !parseSize(args.at(i + 1), &size)) {
                printError(arg + QStringLiteral(" 需要「宽x高」，例如 1920x1080"));
                return 2;
            }
            ++i;
            if (arg == QLatin1String("--layout-check")) {
                return runLayoutCheck(size);
            }
            snapSize = size;
            continue;
        }
        if (arg == QLatin1String("--snap")) {
            if (i + 1 >= args.size()) {
                printError(QStringLiteral("--snap 需要输出目录"));
                return 2;
            }
            snapDir = args.at(++i);
            continue;
        }
        printError(QStringLiteral("未知选项：") + arg + QStringLiteral("（用 --help 查看用法）"));
        return 2;
    }
    if (!snapDir.isEmpty()) {
        return runSnap(snapDir, snapSize);
    }
    return runCheck();
}
