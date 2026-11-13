#include "arp/proto_debug/monitor_publisher.h"
#include "arp/proto_page/monitor_table_model.h"
#include "arp/proto_page/proto_monitor_page.h"
#include "arp/ui/layout_audit.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"

#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QHeaderView>
#include <QLabel>
#include <QPoint>
#include <QRandomGenerator>
#include <QSize>
#include <QStringList>
#include <QTableView>
#include <QTextStream>

#include <functional>

namespace {

const char kProgram[] = "arp_proto_page_check";
const char kVersion[] = "0.1.0";

void printLine(FILE* stream, const QString& text) {
    QTextStream out(stream);
    out.setCodec("UTF-8");
    out << text << QLatin1Char('\n');
}

void printError(const QString& text) {
    printLine(stderr, QString::fromLatin1(kProgram) + QStringLiteral(": ") + text);
}

void settle() {
    for (int i = 0; i < 6; ++i) {
        QApplication::processEvents();
    }
}

bool parseSize(const QString& value, QSize* size) {
    const QStringList parts = value.split(QLatin1Char('x'));
    const int width = parts.size() == 2 ? parts.at(0).toInt() : 0;
    const int height = parts.size() == 2 ? parts.at(1).toInt() : 0;
    if (width < 320 || height < 240) {
        return false;
    }
    *size = QSize(width, height);
    return true;
}

/* 按屏幕物理像素和当前缩放摆一页报文监视（不上屏），装入演示记录。 */
void preparePage(arp::proto_page::ProtoMonitorPage* page, const QSize& screen) {
    const qreal ratio = qApp->devicePixelRatio();
    const QSize logical(qRound(screen.width() / ratio), qRound(screen.height() / ratio));
    page->setAttribute(Qt::WA_DontShowOnScreen, true);
    page->loadDemoRecords();
    page->resize(logical.width() * 3 / 4, logical.height() * 3 / 4);
    page->show();
    settle();
}

/* 前置进程会推来的那种记录：真实的 104、Modbus TCP 帧，端口号、规约号、走的网侧都带上。 */
arp::proto_page::MonitorRecord liveRecord(int index) {
    using namespace arp::proto_debug;
    struct Sample {
        qint64 port;
        bool sent;
        MessageCategory category;
        const char* hex;
        const char* brief;
    };
    static const Sample kSamples[] = {
        {1, true, kCatCommand, "680407000000", "104 U STARTDT act"},
        {1, false, kCatCommand, "68040b000000", "104 U STARTDT con"},
        {1, false, kCatYc, "6812040002000d01030001000b0000000040c400",
         "104 I N(S)=2 N(R)=1 M_ME_NC_1 COT=3 CA=1 N=1 IOA=11"},
        {2, true, kCatYc, "000100000006010300000002", "Modbus TCP TID=1 UID=1 FC=3 REG=0 QTY=2"},
        {2, false, kCatYc, "00010000000701030400640000", "Modbus TCP TID=1 UID=1 FC=3 BYTES=4"},
    };
    const Sample& sample = kSamples[index % 5];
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

bool waitFor(const std::function<bool()>& done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 5000) {
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

/* 实时接入：页面订阅一个本地的监视通道（名字每次运行唯一），发布方推来的报文追加到表尾，
 * 端口下拉框随端口号增加，按端口筛选后新报文只在匹配时进表；发布方关掉后来源显示未连上。 */
void checkLive(QStringList* problems) {
    using arp::proto_page::MonitorTableModel;
    const QString name = QStringLiteral("arp_monitor_page_check_%1_%2")
                             .arg(QCoreApplication::applicationPid())
                             .arg(QRandomGenerator::global()->generate());
    arp::proto_debug::MonitorPublisher publisher;
    QString error;
    if (!publisher.listen(name, &error)) {
        *problems << QStringLiteral("监视通道开不了：") + error;
        return;
    }
    arp::proto_page::ProtoMonitorPage page;
    page.setAttribute(Qt::WA_DontShowOnScreen, true);
    page.resize(1440, 810);
    page.show();
    page.attachLive(name);
    QLabel* source = page.findChild<QLabel*>(QStringLiteral("MonitorSourceLabel"));
    QLabel* count = page.findChild<QLabel*>(QStringLiteral("MonitorCountLabel"));
    if (source == 0 || count == 0) {
        *problems << QStringLiteral("找不到报文来源或条数标签");
        return;
    }
    if (!waitFor([&]() { return page.liveConnected() && publisher.clientCount() == 1; })) {
        *problems << QStringLiteral("页面没有连上监视通道");
        return;
    }
    if (!source->isVisible() || source->text() != QStringLiteral("已连上前置进程")) {
        *problems << QStringLiteral("连上后来源没有写「已连上前置进程」");
    }
    for (int i = 0; i < 5; ++i) {
        publisher.publish(liveRecord(i));
    }
    MonitorTableModel* model = page.tableModel();
    if (!waitFor([&]() { return model->rowCount() == 5; })) {
        *problems << QStringLiteral("推来的 5 条报文没有全部进表，现有 %1 条").arg(model->rowCount());
        return;
    }
    if (model->index(0, MonitorTableModel::kColPort).data().toString() != QStringLiteral("1")
        || model->index(3, MonitorTableModel::kColPort).data().toString() != QStringLiteral("2")) {
        *problems << QStringLiteral("端口列不是报文的 PORTID");
    }
    if (model->index(0, MonitorTableModel::kColParse).data().toString()
        != QStringLiteral("104 U STARTDT act")) {
        *problems << QStringLiteral("解析列没有写规约助记符");
    }
    const QString boundNet = model->index(0, MonitorTableModel::kColBoundNet).data().toString();
    if (boundNet != QStringLiteral("A网")) {
        *problems << QStringLiteral("端口绑定没有写成 A网");
    }
    QComboBox* port = page.findChild<QComboBox*>(QStringLiteral("PortFilterCombo"));
    if (port == 0 || port->count() != 3 || port->itemText(2) != QStringLiteral("2")) {
        *problems << QStringLiteral("端口筛选不是 全部/1/2");
        return;
    }
    port->setCurrentIndex(2);
    settle();
    publisher.publish(liveRecord(0));
    waitFor([&]() { return count->text() == QStringLiteral("显示 2 / 6 条"); });
    if (model->rowCount() != 2 || count->text() != QStringLiteral("显示 2 / 6 条")) {
        *problems << QStringLiteral("按端口 2 筛选后，端口 1 的新报文也进了表");
    }
    port->setCurrentIndex(0);
    settle();
    if (model->rowCount() != 6) {
        *problems << QStringLiteral("筛选放开后不是 6 条");
    }
    publisher.close();
    if (!waitFor([&]() { return !page.liveConnected(); })
        || source->text() != QStringLiteral("前置进程未连上，每秒重试")) {
        *problems << QStringLiteral("前置进程退出后来源没有写未连上");
    }

    arp::proto_page::ProtoMonitorPage offline;
    offline.attachLive(QString());
    QLabel* none = offline.findChild<QLabel*>(QStringLiteral("MonitorSourceLabel"));
    if (none == 0 || none->text() != QStringLiteral("未接入实时库，没有报文来源")) {
        *problems << QStringLiteral("没给实例名时来源没有写明没有报文来源");
    }
}

int runCheck() {
    QStringList problems;
    arp::proto_page::ProtoMonitorPage page;
    preparePage(&page, QSize(1920, 1080));
    QTableView* table = page.findChild<QTableView*>(QStringLiteral("MonitorTableView"));
    if (table == 0 || table->model() == 0 || table->model()->rowCount() != 10) {
        problems << QStringLiteral("演示记录没有全部列出");
    }
    QComboBox* direction = page.findChild<QComboBox*>(QStringLiteral("DirectionFilterCombo"));
    if (direction == 0 || direction->count() != 3) {
        problems << QStringLiteral("方向筛选不是 全部/接收/发送");
    } else if (table != 0 && table->model() != 0) {
        direction->setCurrentIndex(2);
        settle();
        if (table->model()->rowCount() != 2) {
            problems << QStringLiteral("按发送筛选后不是 2 条");
        }
        direction->setCurrentIndex(0);
        settle();
    }
    QLabel* count = page.findChild<QLabel*>(QStringLiteral("MonitorCountLabel"));
    if (count == 0 || count->text() != QStringLiteral("显示 10 / 10 条")) {
        problems << QStringLiteral("条数没有写成「显示 10 / 10 条」");
    }
    if (table != 0 && table->model() != 0) {
        /* 每条一行：行高统一、不折行；双网通道各项分列，缺列写「未上报」；十六进制原文在最后、占满余下宽度。 */
        const int rowHeight = table->rowHeight(0);
        for (int row = 1; row < table->model()->rowCount(); ++row) {
            if (table->rowHeight(row) != rowHeight) {
                problems << QStringLiteral("报文表行高不一致");
                break;
            }
        }
        if (table->wordWrap()) {
            problems << QStringLiteral("报文表会折行");
        }
        const int last = table->model()->columnCount() - 1;
        const QString lastHeader = table->model()->headerData(last, Qt::Horizontal).toString();
        if (lastHeader != QStringLiteral("十六进制原文") || !table->horizontalHeader()->stretchLastSection()) {
            problems << QStringLiteral("十六进制原文不在最后一列或不随窗口伸缩");
        }
        QStringList headers;
        for (int column = 0; column < table->model()->columnCount(); ++column) {
            headers << table->model()->headerData(column, Qt::Horizontal).toString();
        }
        const QStringList dualNet = QStringList()
                                    << QStringLiteral("A/B网") << QStringLiteral("主备标志")
                                    << QStringLiteral("A网通道") << QStringLiteral("B网通道")
                                    << QStringLiteral("端口绑定") << QStringLiteral("端口打开");
        for (int i = 0; i < dualNet.size(); ++i) {
            if (!headers.contains(dualNet.at(i))) {
                problems << QStringLiteral("双网通道缺少一列：") + dualNet.at(i);
            }
        }
        const int doubleNet = headers.indexOf(QStringLiteral("A/B网"));
        bool missingShown = false;
        for (int row = 0; row < table->model()->rowCount() && !missingShown; ++row) {
            const QString text = table->model()->index(row, doubleNet).data().toString();
            missingShown = text == QStringLiteral("未上报");
        }
        if (!missingShown) {
            problems << QStringLiteral("没带双网通道的记录没有写「未上报」");
        }
    }
    /* 筛选在同一行：各下拉框上沿对齐。 */
    const QList<QComboBox*> combos = page.findChildren<QComboBox*>();
    for (int i = 1; i < combos.size(); ++i) {
        const int top = combos.at(i)->mapTo(&page, QPoint(0, 0)).y();
        if (top != combos.at(0)->mapTo(&page, QPoint(0, 0)).y()) {
            problems << QStringLiteral("筛选没有排在同一行");
            break;
        }
    }
    problems += arp::ui::LayoutAudit::findProblems(&page, QSize(1920, 1080));
    checkLive(&problems);
    for (int i = 0; i < problems.size(); ++i) {
        printError(problems.at(i));
    }
    if (!problems.isEmpty()) {
        return 1;
    }
    printLine(stdout, QStringLiteral("%1: 自检通过").arg(QString::fromLatin1(kProgram)));
    return 0;
}

int runLayoutCheck(const QSize& screen) {
    arp::proto_page::ProtoMonitorPage page;
    preparePage(&page, screen);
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

int runSnap(const QString& file, const QSize& screen) {
    arp::proto_page::ProtoMonitorPage page;
    preparePage(&page, screen);
    arp::proto_page::MonitorRecordList live;
    for (int i = 0; i < 5; ++i) {
        live.append(liveRecord(i));
    }
    page.appendRecords(live);
    settle();
    QTableView* table = page.findChild<QTableView*>(QStringLiteral("MonitorTableView"));
    if (table != 0) {
        table->selectRow(0);
        settle();
    }
    if (!page.grab().save(file)) {
        printError(QStringLiteral("截图保存失败：") + file);
        return 1;
    }
    return 0;
}

void printHelp() {
    printLine(stdout,
              QStringLiteral("用法：arp_proto_page_check [选项]\n"
                             "报文监视页的自检：装入演示记录，核对筛选、条数、报文表的列和行，以及版面。\n"
                             "\n"
                             "选项：\n"
                             "  --check                自检（缺省），通过返回 0\n"
                             "  --layout-check <宽x高> 按该屏幕物理像素摆好页面（不上屏），找出文字放不下的控件；\n"
                             "                         缩放由 QT_SCALE_FACTOR 决定\n"
                             "  --snap <文件>          后台静默截图（不上屏），选中第一条记录后存为 PNG\n"
                             "  --snap-size <宽x高>    与 --snap 同用，屏幕物理像素，缺省 1920x1080\n"
                             "  --help                 显示本帮助并退出\n"
                             "  --version              显示版本并退出"));
}

}  // namespace

int main(int argc, char* argv[]) {
    arp::ui::Metrics::prepareHighDpi();
    QApplication app(argc, argv);
    arp::ui::Palette::applyPaper(&app);

    QString snapFile;
    QSize snapSize(1920, 1080);
    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args.at(i);
        if (arg == QLatin1String("--help")) {
            printHelp();
            return 0;
        }
        if (arg == QLatin1String("--version")) {
            printLine(stdout,
                      QString::fromLatin1(kProgram) + QLatin1Char(' ') + QString::fromLatin1(kVersion));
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
                printError(QStringLiteral("--snap 需要输出文件路径"));
                return 2;
            }
            snapFile = args.at(++i);
            continue;
        }
        printError(QStringLiteral("未知选项：") + arg + QStringLiteral("（用 --help 查看用法）"));
        return 2;
    }
    if (!snapFile.isEmpty()) {
        return runSnap(snapFile, snapSize);
    }
    return runCheck();
}
