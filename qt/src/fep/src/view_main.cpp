// arp_fep_view：分离前置机本地无数据库轻量监视界面。
// 仅依赖本机 .arpfep 配置包、本机共享实时库、本机报文监视通道与控制审计 JSONL 目录。
// 支持 --check 离屏自检、--layout-check <宽x高> 版面检查、--help、--version。

#include "view_window.h"

#include "arp/core/build_info.h"
#include "arp/front/control_audit_log.h"
#include "arp/front/fep_bundle.h"
#include "arp/realtime/live_data_source.h"
#include "arp/ui/icons.h"
#include "arp/ui/layout_audit.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/qt_translation.h"
#include "arp/realtime/realtime_page.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QSettings>
#include <QtCore/QSize>
#include <QtCore/QStringList>
#include <QtCore/QTemporaryDir>
#include <QtCore/QTextStream>
#include <QtWidgets/QApplication>
#include <QtWidgets/QTabWidget>

#include <cstdio>

namespace {

void printUtf8(FILE* stream, const QString& text)
{
    QTextStream out(stream);
    out.setCodec("UTF-8");
    out << text;
    out.flush();
}

void printError(const QString& text)
{
    printUtf8(stderr, QStringLiteral("arp_fep_view: ") + text + QStringLiteral("\n"));
}

void printHelp()
{
    printUtf8(stdout,
              QStringLiteral(
                  "用法：arp_fep_view [选项]\n"
                  "分离前置机无数据库轻量监视界面：读取本机 .arpfep 配置包与本机实时库，提供实时数据、\n"
                  "报文监视与控制原始报文审计视图。\n"
                  "\n"
                  "选项：\n"
                  "  --fep-bundle <文件>    本机 .arpfep 配置包路径（例如 conf/fep/active.arpfep）\n"
                  "  --instance <实例名>    本机实时库实例名（同时订阅本机报文监视通道）\n"
                  "  --audit-log-dir <目录> 控制原始报文审计目录（未给时读环境变量 ARP_LOG_DIR）\n"
                  "  --check                离屏功能自检，通过返回 0\n"
                  "  --layout-check <宽x高> 版面检查，按指定分辨率检查无截断/越界，通过返回 0\n"
                  "  --help                 显示本帮助并退出\n"
                  "  -v, --version          显示版本并退出\n"));
}

void printVersion()
{
    printUtf8(stdout, QString::fromStdString(arp::core::versionText("arp_fep_view")));
}

bool parseScreenSize(const QString& value, QSize* size)
{
    const QStringList wh = value.split(QLatin1Char('x'));
    const int w = wh.size() == 2 ? wh.at(0).toInt() : 0;
    const int h = wh.size() == 2 ? wh.at(1).toInt() : 0;
    if (w < 320 || h < 240) {
        return false;
    }
    *size = QSize(w, h);
    return true;
}

arp::front::FepBundle buildCheckBundle()
{
    arp::front::FepBundle b;
    b.meta.bundleId = QStringLiteral("check-bundle-001");
    b.meta.nodeAliaId = 101;
    b.meta.nodeName = QStringLiteral("前置机1号");
    b.meta.dbConfigVersion = 12;
    b.meta.publishedAtUtc = QStringLiteral("2026-12-02T08:00:00Z");
    b.meta.publisher = QStringLiteral("ops");
    b.meta.note = QStringLiteral("自检样例配置包");

    b.catalog.sites.insert(1, QStringLiteral("测试变电站"));
    b.catalog.bays.insert(10, QStringLiteral("110kV间隔"));
    b.catalog.valueUnits.insert(1, QStringLiteral("MW"));
    arp::front::FepCatalogUnit u;
    u.unitId = 100;
    u.unitName = QStringLiteral("1号逆变器测控");
    u.siteId = 1;
    b.catalog.units.append(u);

    arp::front::FepCatalogPort p;
    p.portId = 1;
    p.name = QStringLiteral("ETH1 逆变器采集");
    p.protocolName = QStringLiteral("Modbus TCP");
    p.usage = QStringLiteral("采集");
    p.node = 101;
    p.nodeName = QStringLiteral("前置机1号");
    p.opened = true;
    b.catalog.ports.append(p);

    arp::front::FepCatalogAnalog yc;
    yc.signalId = 2001;
    yc.signalName = QStringLiteral("1号逆变器有功功率");
    yc.siteId = 1;
    yc.bayId = 10;
    yc.unitId = 100;
    yc.pointId = 1;
    yc.valUnitId = 1;
    yc.alarmTop = 50.0;
    yc.alarmBottom = 0.0;
    b.catalog.analogs.append(yc);

    arp::front::FepCatalogDigital yx;
    yx.signalId = 3001;
    yx.signalName = QStringLiteral("1号断路器位置");
    yx.siteId = 1;
    yx.bayId = 10;
    yx.unitId = 100;
    yx.pointId = 1;
    b.catalog.digitals.append(yx);

    arp::front::FepCatalogControl ctrl;
    ctrl.signalId = 4001;
    ctrl.signalName = QStringLiteral("1号有功设点");
    ctrl.siteId = 1;
    ctrl.bayId = 10;
    ctrl.unitId = 100;
    ctrl.closePointId = 1;
    ctrl.controlType = 6;
    b.catalog.controls.append(ctrl);

    QString sha;
    b.encode(&sha);
    b.meta.sha256 = sha;
    return b;
}

int runSelfCheck(bool layoutMode, const QSize& screenSize)
{
    QTemporaryDir tmpDir;
    if (!tmpDir.isValid()) {
        printError(QStringLiteral("无法创建自检临时目录"));
        return 1;
    }

    const QString bundlePath = tmpDir.filePath(QStringLiteral("active.arpfep"));
    const arp::front::FepBundle sample = buildCheckBundle();
    QString err;
    if (!sample.saveToFile(bundlePath, &err)) {
        printError(QStringLiteral("写出自检配置包失败：") + err);
        return 1;
    }

    const QString auditDir = tmpDir.filePath(QStringLiteral("audit"));
    arp::front::ControlAuditLog audit(auditDir);
    arp::front::ControlAuditRecord rec;
    rec.utcMs = QDateTime::currentMSecsSinceEpoch();
    rec.event = QStringLiteral("device_tx");
    rec.lane = QStringLiteral("A");
    rec.portId = 1;
    rec.signalId = 4001;
    rec.controlStep = 2;
    rec.value = 18.5;
    rec.resultCode = 0;
    rec.peerEndpoint = QStringLiteral("127.0.0.1:502");
    rec.rawFrame = QByteArray::fromHex("0001000000060106000100b9");
    if (!audit.record(rec)) {
        printError(QStringLiteral("写入自检审计记录失败"));
        return 1;
    }

    QSettings settings(tmpDir.filePath(QStringLiteral("view.ini")), QSettings::IniFormat);
    arp::fep::ViewWindow window(nullptr, &settings);
    if (!window.loadBundleFile(bundlePath, &err)) {
        printError(QStringLiteral("装入自检配置包失败：") + err);
        return 1;
    }
    arp::realtime::MemoryLiveDataSource live;
    arp::realtime::LivePoint ycVal;
    ycVal.value = 32.75;
    ycVal.status = 0;
    ycVal.timeTag = QDateTime::currentMSecsSinceEpoch();
    live.setAnalog(2001, ycVal);
    arp::realtime::LivePoint yxVal;
    yxVal.value = 1.0;
    yxVal.status = 0;
    yxVal.timeTag = ycVal.timeTag;
    live.setDigital(3001, yxVal);
    window.setLiveSource(&live);
    window.setAuditLogDir(auditDir);

    arp::fep::LinkStatusSnapshot linkSnap;
    linkSnap.instanceName = QStringLiteral("fep_check");
    linkSnap.nodeAliaId = 101;
    linkSnap.nodeName = QStringLiteral("前置机1号");
    linkSnap.dbConfigVersion = 12;
    linkSnap.hasPreviousBundle = true;
    linkSnap.pendingSoeCount = 0;
    linkSnap.lastDeploySummary = QStringLiteral("显式下发成功（v12）");
    arp::fep::LinkHubStatus hubItem;
    hubItem.hostA = QStringLiteral("127.0.0.1");
    hubItem.portA = 29100;
    hubItem.planeAUp = true;
    hubItem.hostB = QStringLiteral("127.0.0.1");
    hubItem.portB = 29101;
    hubItem.planeBUp = true;
    hubItem.serverRole = arp::rtdb::NodeRoleMaster;
    hubItem.roleEpoch = 1;
    hubItem.isActive = true;
    hubItem.lastRxUtcMs = ycVal.timeTag;
    hubItem.rxFrames = 12;
    hubItem.txFrames = 24;
    hubItem.dedupDrops = 5;
    linkSnap.hubs.append(hubItem);
    window.setLinkStatusSnapshot(linkSnap);
    window.refreshStatusAndAudit();

    if (window.realtimePage()->sourceRowCount(0) != 1 ||
        window.realtimePage()->sourceRowCount(1) != 1 || window.auditRowCount() != 1 ||
        window.linkRowCount() != 1) {
        printError(
            QStringLiteral("自检断言失败：无库点表、链路表或审计记录条数不符（yc=%1 yx=%2 link=%3 audit=%4）")
                .arg(window.realtimePage()->sourceRowCount(0))
                .arg(window.realtimePage()->sourceRowCount(1))
                .arg(window.linkRowCount())
                .arg(window.auditRowCount()));
        return 1;
    }

    if (layoutMode) {
        window.setAttribute(Qt::WA_DontShowOnScreen, true);
        const QSize targetSize(qMin(screenSize.width(), 1280), qMin(screenSize.height(), 800));
        window.resize(targetSize);
        window.show();
        QCoreApplication::processEvents();
        QStringList problems;
        for (int t = 0; t < window.tabs()->count(); ++t) {
            window.tabs()->setCurrentIndex(t);
            QCoreApplication::processEvents();
            problems.append(arp::ui::LayoutAudit::findProblems(&window, screenSize));
        }
        window.hide();
        if (!problems.isEmpty()) {
            for (int i = 0; i < problems.size(); ++i) {
                printError(problems.at(i));
            }
            return 1;
        }
        printUtf8(stdout, QStringLiteral("fep_view_layout: PASS (%1x%2)\n")
                              .arg(screenSize.width())
                              .arg(screenSize.height()));
        return 0;
    }

    printUtf8(stdout, QStringLiteral("fep_view: PASS (yc=1, yx=1, audit=1, zero-db)\n"));
    return 0;
}

}  // namespace

int main(int argc, char** argv)
{
    arp::ui::Metrics::prepareHighDpi();
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("arp_fep_view"));
    QApplication::setWindowIcon(arp::ui::Icons::appIcon(arp::ui::AppIcon::FepView));
    arp::ui::Palette::applyPaper(&app);
    arp::ui::QtTranslation::install(&app);

    QString bundlePath;
    QString instanceName;
    QString auditDir = qEnvironmentVariable("ARP_LOG_DIR");
    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args.at(i);
        if (arg == QLatin1String("--help")) {
            printHelp();
            return 0;
        }
        if (arg == QLatin1String("--version") || arg == QLatin1String("-v")) {
            printVersion();
            return 0;
        }
        if (arg == QLatin1String("--check")) {
            return runSelfCheck(false, QSize(1280, 800));
        }
        if (arg == QLatin1String("--layout-check")) {
            if (i + 1 >= args.size()) {
                printError(QStringLiteral("--layout-check 需要「宽x高」，例如 1920x1080"));
                return 2;
            }
            QSize screen;
            if (!parseScreenSize(args.at(++i), &screen)) {
                printError(QStringLiteral("--layout-check 需要「宽x高」，例如 1920x1080"));
                return 2;
            }
            return runSelfCheck(true, screen);
        }
        if (arg == QLatin1String("--fep-bundle")) {
            if (i + 1 >= args.size()) {
                printError(QStringLiteral("--fep-bundle 需要文件路径"));
                return 2;
            }
            bundlePath = args.at(++i);
            continue;
        }
        if (arg == QLatin1String("--instance")) {
            if (i + 1 >= args.size()) {
                printError(QStringLiteral("--instance 需要实时库实例名"));
                return 2;
            }
            instanceName = args.at(++i);
            continue;
        }
        if (arg == QLatin1String("--audit-log-dir")) {
            if (i + 1 >= args.size()) {
                printError(QStringLiteral("--audit-log-dir 需要目录路径"));
                return 2;
            }
            auditDir = args.at(++i);
            continue;
        }
        printError(QStringLiteral("未知选项：") + arg + QStringLiteral("（用 --help 查看用法）"));
        return 2;
    }

    arp::fep::ViewWindow window;
    QString err;
    if (!bundlePath.isEmpty() && !window.loadBundleFile(bundlePath, &err)) {
        printError(QStringLiteral("装入前置配置包失败：") + err);
        return 1;
    }
    if (!instanceName.isEmpty() && !window.attachInstance(instanceName, &err)) {
        printError(QStringLiteral("附着本机实时库失败：") + err);
        return 1;
    }
    if (!auditDir.isEmpty()) {
        window.setAuditLogDir(auditDir);
    }
    window.show();
    printUtf8(stdout, QStringLiteral("ARP_READY\n"));
    return app.exec();
}
