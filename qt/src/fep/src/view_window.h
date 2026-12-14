#ifndef ARP_FEP_VIEW_WINDOW_H
#define ARP_FEP_VIEW_WINDOW_H

#include "arp/fep/link_status.h"
#include "arp/front/fep_bundle.h"
#include "arp/realtime/live_data_source.h"
#include "arp/realtime/point_catalog_data.h"

#include <QtCore/QString>
#include <QtWidgets/QMainWindow>

class QLabel;
class QPushButton;
class QSettings;
class QTabWidget;
class QTableWidget;
class QTimer;

namespace arp {

namespace realtime {
class Page;
}

namespace proto_page {
class ProtoMonitorPage;
}  // namespace proto_page

namespace fep {

// 将 .arpfep 配置包中的点表目录转换为 realtime::Page 无数据库目录结构。
realtime::PointCatalogData catalogDataFromBundle(const front::FepBundle& bundle);

// 分离前置机本地轻量监视窗口（arp_fep_view）：
//   - 完全无数据库、无 SQLite，仅凭本机 .arpfep 配置包 + 本机实时库 + 本机报文监视通道 + 控制审计 JSONL 运行；
//   - 包含三个页签：实时数据（realtime::Page）、报文监视（ProtoMonitorPage）、前置状态与审计；
//   - 监听本机实时库 configStamp().generation，中心显式下发或回滚配置包后自动无重启热重载目录。
class ViewWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit ViewWindow(QWidget* parent = nullptr, QSettings* settings = nullptr);
    ~ViewWindow() override;

    // 装入 .arpfep 配置包并刷新全部三个页签。
    bool loadBundleFile(const QString& bundlePath, QString* error);
    void applyBundle(const front::FepBundle& bundle, const QString& bundlePath = QString());

    // 附着本机实时库与本机报文监视通道（可选；自检模式可用 setLiveSource 注入内存数据源）。
    bool attachInstance(const QString& instanceName, QString* error);
    void setLiveSource(realtime::LiveDataSource* live);
    void setAuditLogDir(const QString& dir);
    // 手动注入或覆盖中心双网桥接快照（自检使用；联机时由 LinkStatusWatcher 异步自动刷新）。
    void setLinkStatusSnapshot(const LinkStatusSnapshot& snapshot);

    realtime::Page* realtimePage() const;
    proto_page::ProtoMonitorPage* protoPage() const;
    QTabWidget* tabs() const;
    QTableWidget* auditTable() const;
    QTableWidget* linkTable() const;
    const front::FepBundle& bundle() const;
    int auditRowCount() const;
    int linkRowCount() const;

public slots:
    void reloadBundle();
    void refreshStatusAndAudit();

private slots:
    void onPollTick();
    void onLinkStatusUpdated(const arp::fep::LinkStatusSnapshot& snapshot);
    void onLinkStatusUnavailable(const QString& reason);

private:
    QWidget* buildStatusTab();
    void updateStatusLabels();
    void updateLinkTable();
    void updateAuditTable();

    QString m_bundlePath;
    QString m_instanceName;
    QString m_auditDir;
    front::FepBundle m_bundle;
    bool m_hasBundle;
    quint32 m_lastConfigGen;
    LinkStatusSnapshot m_linkStatus;
    bool m_hasLinkStatus;
    QString m_linkUnavailableReason;
    LinkStatusWatcher* m_linkWatcher;

    realtime::RtdbLiveDataSource m_rtdbLive;
    realtime::LiveDataSource* m_activeLive;

    QTabWidget* m_tabs;
    realtime::Page* m_realtimePage;
    proto_page::ProtoMonitorPage* m_protoPage;

    QLabel* m_nodeLabel;
    QLabel* m_bundleLabel;
    QLabel* m_rtdbLabel;
    QLabel* m_linkSummaryLabel;
    QLabel* m_countsLabel;
    QLabel* m_auditDirLabel;
    QPushButton* m_refreshBtn;
    QPushButton* m_reloadBtn;
    QTableWidget* m_linkTable;
    QTableWidget* m_auditTable;
    QLabel* m_statusSummary;
    QTimer* m_pollTimer;
};

}  // namespace fep
}  // namespace arp

#endif  // ARP_FEP_VIEW_WINDOW_H
