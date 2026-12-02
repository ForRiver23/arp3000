#include "view_window.h"

#include "arp/front/control_audit_log.h"
#include "arp/proto_debug/monitor_channel.h"
#include "arp/proto_page/port_directory.h"
#include "arp/proto_page/proto_monitor_page.h"
#include "arp/rtdb/rtdb_mng.h"
#include "realtime_page.h"

#include <QtCore/QDateTime>
#include <QtCore/QFileInfo>
#include <QtCore/QTimer>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QGroupBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStatusBar>
#include <QtWidgets/QTabWidget>
#include <QtWidgets/QTableWidget>
#include <QtWidgets/QTableWidgetItem>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

#include <memory>

namespace arp {
namespace fep {

realtime::PointCatalogData catalogDataFromBundle(const front::FepBundle& bundle)
{
    realtime::PointCatalogData out;
    out.names.sites = bundle.catalog.sites;
    out.names.bays = bundle.catalog.bays;
    out.names.units = bundle.catalog.valueUnits;
    for (int i = 0; i < bundle.catalog.units.size(); ++i) {
        const front::FepCatalogUnit& u = bundle.catalog.units.at(i);
        out.names.devices.insert(u.unitId, u.unitName);
        if (u.siteId > 0) {
            out.names.deviceSites.insert(u.unitId, u.siteId);
        }
    }
    for (int i = 0; i < bundle.catalog.analogs.size(); ++i) {
        const front::FepCatalogAnalog& src = bundle.catalog.analogs.at(i);
        realtime::CatalogAnalog dst;
        dst.signalId = src.signalId;
        dst.signalName = src.signalName;
        dst.siteId = src.siteId;
        dst.bayId = src.bayId;
        dst.unitId = src.unitId;
        dst.pointId = src.pointId;
        dst.valUnitId = src.valUnitId;
        dst.alarmTop = src.alarmTop;
        dst.alarmBottom = src.alarmBottom;
        dst.scale = src.scale;
        dst.scope = src.scope;
        out.analogs.append(dst);
    }
    for (int i = 0; i < bundle.catalog.digitals.size(); ++i) {
        const front::FepCatalogDigital& src = bundle.catalog.digitals.at(i);
        realtime::CatalogDigital dst;
        dst.signalId = src.signalId;
        dst.signalName = src.signalName;
        dst.siteId = src.siteId;
        dst.bayId = src.bayId;
        dst.unitId = src.unitId;
        dst.pointId = src.pointId;
        out.digitals.append(dst);
    }
    for (int i = 0; i < bundle.catalog.powers.size(); ++i) {
        const front::FepCatalogPower& src = bundle.catalog.powers.at(i);
        realtime::CatalogPower dst;
        dst.signalId = src.signalId;
        dst.signalName = src.signalName;
        dst.siteId = src.siteId;
        dst.bayId = src.bayId;
        dst.unitId = src.unitId;
        dst.pointId = src.pointId;
        out.powers.append(dst);
    }
    for (int i = 0; i < bundle.catalog.controls.size(); ++i) {
        const front::FepCatalogControl& src = bundle.catalog.controls.at(i);
        realtime::CatalogControl dst;
        dst.signalId = src.signalId;
        dst.signalName = src.signalName;
        dst.siteId = src.siteId;
        dst.bayId = src.bayId;
        dst.unitId = src.unitId;
        dst.closePointId = src.closePointId;
        dst.controlType = src.controlType;
        out.controls.append(dst);
    }
    return out;
}

ViewWindow::ViewWindow(QWidget* parent, QSettings* settings)
    : QMainWindow(parent)
    , m_bundlePath()
    , m_instanceName()
    , m_auditDir()
    , m_bundle()
    , m_hasBundle(false)
    , m_lastConfigGen(0)
    , m_rtdbLive()
    , m_activeLive(nullptr)
    , m_tabs(new QTabWidget(this))
    , m_realtimePage(new RealtimePage(m_tabs, settings))
    , m_protoPage(new proto_page::ProtoMonitorPage(m_tabs))
    , m_nodeLabel(nullptr)
    , m_bundleLabel(nullptr)
    , m_rtdbLabel(nullptr)
    , m_countsLabel(nullptr)
    , m_auditDirLabel(nullptr)
    , m_refreshBtn(nullptr)
    , m_reloadBtn(nullptr)
    , m_auditTable(nullptr)
    , m_statusSummary(new QLabel(this))
    , m_pollTimer(new QTimer(this))
{
    setWindowTitle(tr("arp3000 前置监视"));
    resize(1280, 800);

    m_realtimePage->setPumpEnabled(false);
    m_protoPage->setSettings(settings);

    m_tabs->addTab(m_realtimePage, tr("实时数据"));
    m_tabs->addTab(m_protoPage, tr("报文监视"));
    m_tabs->addTab(buildStatusTab(), tr("前置状态与审计"));
    setCentralWidget(m_tabs);

    statusBar()->addWidget(m_statusSummary, 1);

    connect(m_pollTimer, &QTimer::timeout, this, &ViewWindow::onPollTick);
    m_pollTimer->start(1000);
    updateStatusLabels();
}

ViewWindow::~ViewWindow()
{
    m_pollTimer->stop();
}

QWidget* ViewWindow::buildStatusTab()
{
    QWidget* page = new QWidget(m_tabs);
    QVBoxLayout* root = new QVBoxLayout(page);

    QGroupBox* infoBox = new QGroupBox(tr("本机前置运行摘要（无数据库模式）"), page);
    QFormLayout* form = new QFormLayout(infoBox);
    m_nodeLabel = new QLabel(tr("未装入配置包"), infoBox);
    m_bundleLabel = new QLabel(tr("—"), infoBox);
    m_rtdbLabel = new QLabel(tr("未附着本机实时库"), infoBox);
    m_countsLabel = new QLabel(tr("—"), infoBox);
    m_auditDirLabel = new QLabel(tr("未配置控制审计目录"), infoBox);
    m_nodeLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_bundleLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_rtdbLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_countsLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_auditDirLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);

    form->addRow(tr("逻辑节点："), m_nodeLabel);
    form->addRow(tr("生效配置包："), m_bundleLabel);
    form->addRow(tr("本机实时库："), m_rtdbLabel);
    form->addRow(tr("管辖规模："), m_countsLabel);
    form->addRow(tr("控制审计目录："), m_auditDirLabel);
    root->addWidget(infoBox);

    QHBoxLayout* actions = new QHBoxLayout;
    m_refreshBtn = new QPushButton(tr("刷新状态与审计"), page);
    m_reloadBtn = new QPushButton(tr("重新装入配置包"), page);
    connect(m_refreshBtn, &QPushButton::clicked, this, &ViewWindow::refreshStatusAndAudit);
    connect(m_reloadBtn, &QPushButton::clicked, this, &ViewWindow::reloadBundle);
    actions->addWidget(m_refreshBtn);
    actions->addWidget(m_reloadBtn);
    actions->addStretch(1);
    root->addLayout(actions);

    QGroupBox* auditBox = new QGroupBox(tr("控制与遥调原始报文审计（最近 200 条）"), page);
    QVBoxLayout* auditLayout = new QVBoxLayout(auditBox);
    m_auditTable = new QTableWidget(0, 9, auditBox);
    m_auditTable->setHorizontalHeaderLabels(
        QStringList() << tr("时间") << tr("事件") << tr("通道") << tr("端口") << tr("对端地址")
                      << tr("信号ID") << tr("阶段/值") << tr("结果") << tr("原始报文(HEX)"));
    m_auditTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_auditTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_auditTable->setAlternatingRowColors(true);
    m_auditTable->verticalHeader()->setVisible(false);
    m_auditTable->horizontalHeader()->setStretchLastSection(true);
    auditLayout->addWidget(m_auditTable);
    root->addWidget(auditBox, 1);

    return page;
}

bool ViewWindow::loadBundleFile(const QString& bundlePath, QString* error)
{
    front::FepBundle loaded;
    if (!front::FepBundle::loadFromFile(bundlePath, &loaded, error)) {
        return false;
    }
    applyBundle(loaded, bundlePath);
    return true;
}

void ViewWindow::applyBundle(const front::FepBundle& bundle, const QString& bundlePath)
{
    m_bundle = bundle;
    if (!bundlePath.isEmpty()) {
        m_bundlePath = bundlePath;
    }
    m_hasBundle = true;

    const QString nodeTitle =
        m_bundle.meta.nodeName.isEmpty()
            ? tr("节点 %1").arg(m_bundle.meta.nodeAliaId)
            : tr("%1（NODEALIAID=%2）").arg(m_bundle.meta.nodeName).arg(m_bundle.meta.nodeAliaId);
    setWindowTitle(tr("arp3000 前置监视 — %1").arg(nodeTitle));

    const QString sourceLabel =
        tr("前置配置包 %1（v%2）")
            .arg(m_bundle.meta.nodeName.isEmpty() ? QString::number(m_bundle.meta.nodeAliaId)
                                                  : m_bundle.meta.nodeName)
            .arg(m_bundle.meta.dbConfigVersion);
    m_realtimePage->loadCatalogData(catalogDataFromBundle(m_bundle), sourceLabel);
    if (m_activeLive != nullptr) {
        m_realtimePage->refreshLive();
    }

    std::unique_ptr<proto_page::PortTable> portTable(new proto_page::PortTable);
    for (int i = 0; i < m_bundle.catalog.ports.size(); ++i) {
        const front::FepCatalogPort& src = m_bundle.catalog.ports.at(i);
        proto_page::PortInfo info;
        info.name = src.name;
        info.protocolName = src.protocolName;
        info.usage = src.usage;
        info.node = src.node;
        info.nodeName = src.nodeName;
        info.board = src.board;
        info.boardName = src.boardName;
        info.boardOrder = src.boardOrder;
        info.order = src.order;
        info.opened = src.opened;
        portTable->setPort(src.portId, info);
    }
    m_protoPage->setPortDirectory(std::unique_ptr<proto_page::PortDirectory>(portTable.release()));

    updateStatusLabels();
}

bool ViewWindow::attachInstance(const QString& instanceName, QString* error)
{
    m_instanceName = instanceName;
    if (instanceName.isEmpty()) {
        return true;
    }
    if (!m_rtdbLive.attach(instanceName, error)) {
        updateStatusLabels();
        return false;
    }
    setLiveSource(&m_rtdbLive);
    m_protoPage->attachLive(proto_debug::monitorChannelName(instanceName));
    if (rtdb::RtdbMng::instance().isOpen()) {
        m_lastConfigGen = rtdb::RtdbMng::instance().configStamp().generation;
    }
    updateStatusLabels();
    return true;
}

void ViewWindow::setLiveSource(realtime::LiveDataSource* live)
{
    m_activeLive = live;
    m_realtimePage->setLiveSource(live);
    if (live != nullptr) {
        m_realtimePage->refreshLive();
    }
    updateStatusLabels();
}

void ViewWindow::setAuditLogDir(const QString& dir)
{
    m_auditDir = dir;
    updateAuditTable();
    updateStatusLabels();
}

RealtimePage* ViewWindow::realtimePage() const
{
    return m_realtimePage;
}

proto_page::ProtoMonitorPage* ViewWindow::protoPage() const
{
    return m_protoPage;
}

QTabWidget* ViewWindow::tabs() const
{
    return m_tabs;
}

QTableWidget* ViewWindow::auditTable() const
{
    return m_auditTable;
}

const front::FepBundle& ViewWindow::bundle() const
{
    return m_bundle;
}

int ViewWindow::auditRowCount() const
{
    return m_auditTable != nullptr ? m_auditTable->rowCount() : 0;
}

void ViewWindow::reloadBundle()
{
    if (m_bundlePath.isEmpty()) {
        return;
    }
    QString err;
    if (!loadBundleFile(m_bundlePath, &err)) {
        statusBar()->showMessage(tr("重新装入配置包失败：%1").arg(err), 5000);
        return;
    }
    statusBar()->showMessage(tr("已重新装入前置配置包（版本 %1）").arg(m_bundle.meta.dbConfigVersion),
                             4000);
}

void ViewWindow::refreshStatusAndAudit()
{
    if (m_activeLive != nullptr) {
        m_realtimePage->refreshLive();
    }
    updateStatusLabels();
    updateAuditTable();
}

void ViewWindow::onPollTick()
{
    if (!m_instanceName.isEmpty() && rtdb::RtdbMng::instance().isOpen()) {
        const quint32 gen = rtdb::RtdbMng::instance().configStamp().generation;
        if (gen != 0u && gen != m_lastConfigGen) {
            m_lastConfigGen = gen;
            if (!m_bundlePath.isEmpty()) {
                reloadBundle();
            }
        }
    }
    updateStatusLabels();
    if (m_tabs->currentIndex() == 2) {
        updateAuditTable();
    }
}

void ViewWindow::updateStatusLabels()
{
    if (m_hasBundle) {
        m_nodeLabel->setText(tr("NODEALIAID=%1  名称=%2")
                                 .arg(m_bundle.meta.nodeAliaId)
                                 .arg(m_bundle.meta.nodeName.isEmpty() ? tr("未命名")
                                                                       : m_bundle.meta.nodeName));
        m_bundleLabel->setText(tr("版本=%1  SHA256=%2  发布人=%3  时间=%4")
                                   .arg(m_bundle.meta.dbConfigVersion)
                                   .arg(m_bundle.meta.sha256.left(16))
                                   .arg(m_bundle.meta.publisher.isEmpty() ? tr("未标注")
                                                                          : m_bundle.meta.publisher,
                                        m_bundle.meta.publishedAtUtc));
        m_countsLabel->setText(tr("采集口 %1  调度转发 %2  遥测 %3  遥信 %4  遥脉 %5  遥控 %6")
                                   .arg(m_bundle.ports.size())
                                   .arg(m_bundle.forwards.size())
                                   .arg(m_bundle.catalog.analogs.size())
                                   .arg(m_bundle.catalog.digitals.size())
                                   .arg(m_bundle.catalog.powers.size())
                                   .arg(m_bundle.catalog.controls.size()));
    } else {
        m_nodeLabel->setText(tr("未装入配置包"));
        m_bundleLabel->setText(tr("—"));
        m_countsLabel->setText(tr("—"));
    }

    if (!m_instanceName.isEmpty() && rtdb::RtdbMng::instance().isOpen()) {
        const rtdb::ConfigStamp st = rtdb::RtdbMng::instance().configStamp();
        const qint64 beatMs = rtdb::RtdbMng::instance().dataBeatMs();
        const QString beatText =
            beatMs > 0 ? QDateTime::fromMSecsSinceEpoch(beatMs).toString(QStringLiteral("HH:mm:ss"))
                       : tr("尚无心跳");
        m_rtdbLabel->setText(tr("实例 %1（已附着，配置代次 %2，数据心跳 %3）")
                                 .arg(m_instanceName)
                                 .arg(st.generation)
                                 .arg(beatText));
    } else if (m_activeLive != nullptr && m_activeLive->connected()) {
        m_rtdbLabel->setText(tr("已接入实时数据源"));
    } else if (!m_instanceName.isEmpty()) {
        m_rtdbLabel->setText(tr("实例 %1（未连接）").arg(m_instanceName));
    } else {
        m_rtdbLabel->setText(tr("离线查看模式（未指定 --instance）"));
    }

    m_auditDirLabel->setText(m_auditDir.isEmpty() ? tr("未配置控制审计目录") : m_auditDir);

    const QString summary =
        m_hasBundle
            ? tr("无库前置模式 | 节点 %1 | 配置版本 %2 | 端口 %3 | 报文通道 %4")
                  .arg(m_bundle.meta.nodeAliaId)
                  .arg(m_bundle.meta.dbConfigVersion)
                  .arg(m_bundle.catalog.ports.size())
                  .arg(m_protoPage->liveConnected() ? tr("已连") : tr("未连"))
            : tr("无库前置模式 | 未装入配置包");
    m_statusSummary->setText(summary);
}

void ViewWindow::updateAuditTable()
{
    if (m_auditTable == nullptr) {
        return;
    }
    m_auditTable->setRowCount(0);
    if (m_auditDir.isEmpty()) {
        return;
    }
    const QVector<front::ControlAuditRecord> recs = front::ControlAuditLog::readRecent(m_auditDir, 200);
    m_auditTable->setRowCount(recs.size());
    for (int i = 0; i < recs.size(); ++i) {
        // 表格按最新在上排列。
        const front::ControlAuditRecord& r = recs.at(recs.size() - 1 - i);
        const QString ts =
            r.utcMs > 0
                ? QDateTime::fromMSecsSinceEpoch(r.utcMs).toString(QStringLiteral("MM-dd HH:mm:ss.zzz"))
                : QStringLiteral("-");
        const QString stageVal =
            (r.controlStep >= 0) ? QStringLiteral("step=%1 val=%2").arg(r.controlStep).arg(r.value)
                                 : QString::number(r.value);
        const QString resStr = (r.resultCode >= 0) ? QString::number(r.resultCode) : QStringLiteral("-");
        const QString hexStr = front::formatAuditHex(r.rawFrame);

        const QStringList cols = QStringList()
                                 << ts << r.event << r.lane << QString::number(r.portId)
                                 << (r.peerEndpoint.isEmpty() ? r.sourceName : r.peerEndpoint)
                                 << QString::number(r.signalId) << stageVal << resStr << hexStr;
        for (int c = 0; c < cols.size(); ++c) {
            QTableWidgetItem* item = new QTableWidgetItem(cols.at(c));
            item->setToolTip(cols.at(c));
            m_auditTable->setItem(i, c, item);
        }
    }
    m_auditTable->resizeColumnsToContents();
}

}  // namespace fep
}  // namespace arp
