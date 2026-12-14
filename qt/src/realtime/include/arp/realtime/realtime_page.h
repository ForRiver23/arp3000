#ifndef ARP_REALTIME_PAGE_H
#define ARP_REALTIME_PAGE_H

#include "arp/realtime/export.h"

#include "arp/realtime/column_spec.h"
#include "arp/realtime/debug_control_port.h"
#include "arp/realtime/manual_port.h"
#include "arp/realtime/memory_store.h"

#include <QHash>
#include <QList>
#include <QMainWindow>
#include <QWidget>

class QComboBox;
class QEvent;
class QHideEvent;
class QLabel;
class QMenu;
class QModelIndex;
class QSettings;
class QShowEvent;
class QSortFilterProxyModel;
class QTableView;
class QTabWidget;
class QTimer;

namespace arp {

namespace db {
class Database;
}

namespace realtime {
class LiveDataSource;
struct PointCatalogData;
}

class PointCheckModel;
class RealtimeTableModel;

// 实时数据与调试对点页：前六页为运行监视表（遥测、遥信、遥脉、遥控、计算量、越限告警），
// 正常运行态下只保留封锁与解除封锁；调试工具入口启用 setPointCheckVisible(true) 与
// setManualSetEnabled(true) 后开放第七页「对点」（支持按装置/按调度转发通道双视角、
// 遥测/遥信/遥脉/遥控/遥调全四遥筛选、多选批量标记已对、遥测遥信快捷置数翻转与遥控遥调试发令）。
class ARP_REALTIME_EXPORT RealtimePage : public QWidget {
    Q_OBJECT

public:
    // settings 为空时用缺省的 QSettings（组织 arp3000，应用 realtime）；自检传入临时文件。
    explicit RealtimePage(QWidget *parent = 0, QSettings *settings = 0);

    // 全部页数：默认六张运行表；调试阶段开启 setPointCheckVisible(true) 后在末尾显示第七页「对点」。
    int tabCount() const;
    int tableTabCount() const;
    bool pointCheckVisible() const;
    void setPointCheckVisible(bool visible);
    PointCheckModel *pointCheck() const;
    void setCurrentTab(int index);
    int currentTab() const;
    QString tabTitle(int index) const;
    QString tableName(int index) const;
    int columnCount(int index) const;
    QString columnName(int index, int column) const;
    QString columnHeader(int index, int column) const;
    bool columnVisible(int index, int column) const;
    void setColumnVisible(int index, int column, bool visible);
    void setFilter(int index, const QString &text);
    int visibleRowCount(int index) const;
    int sourceRowCount(int index) const;
    void setPumpEnabled(bool enabled);
    MemoryStore *store() const;
    QTableView *tableView(int index) const;

    // 点表目录从配置库装入，换掉样例行；之后「重载」重读。db 由宿主持有，页面只借用，
    // 要在页面之后析构。失败时各页清空，数据来源写明没有装入，返回假，error 给出原因。
    bool loadCatalog(db::Database *db, QString *error);
    // 无数据库模式：直接从内存目录（例如前置 .arpfep 配置包）装入四遥点表与名称表，不连配置库、不查越限库表。
    bool loadCatalogData(const realtime::PointCatalogData &data,
                         const QString &sourceLabel = QString());
    // 实时值的来源，页面不拥有。为空时不读断面（只有配置库里的值）。
    void setLiveSource(realtime::LiveDataSource *live);
    // 读一次断面，再读新的越限记录。定时器每秒调用，自检也直接调。
    void refreshLive();
    // 重载：接了配置库时重读点表并读一次断面；没接时推进一次样例队列。
    void reload();
    // 状态栏上的数据来源说明。
    QString sourceText() const;

    // 人工操作出口，由宿主设置，页面不拥有。为空时右键菜单只说明未接入实时库。
    void setManualPort(realtime::ManualPort *port);
    // 调试控制出口（遥控/遥调试发令），由调试对点宿主设置，页面不拥有。
    void setDebugControlPort(realtime::DebugControlPort *port);
    // 人工置数与调试试控入口：默认关闭（正常运行态仅保留封锁/解除封锁）；调试对点窗口开启。
    bool manualSetEnabled() const;
    void setManualSetEnabled(bool enabled);
    // 仅看已封锁的点（开启人工置数入口时同时包含已置数的点）：监视页的其余行不显示。
    void setManualOnly(bool on);
    // 一行的右键菜单，调用方负责删除。菜单项的 data 是 ManualAction 的取值，无操作时为 0。
    QMenu *makeRowMenu(int index, int row);
    // 对点页一行的右键菜单（覆盖批量标记已对、遥测遥信快捷置数/封锁、遥控遥调试发令，调用方负责删除）。
    QMenu *makeCheckRowMenu(int checkRow);
    // 下发一条人工操作，不弹对话框。结果由 pollManualResults 读回。
    void runManual(int index, int row, int action, double value);
    // 对点页指定源行下发一条调试遥控/遥调命令（stepMode: 0 预置并自动执行、1 仅预置选择、2 仅执行、3 撤销）。
    bool runDebugControl(int checkRow, qint64 operType, double settingValue, int stepMode = 0);
    // 将对点页当前选中的多行批量设为「已对」或「未对」，返回变更行数。
    int markSelectedPointsChecked(bool checked);
    // 读回未完成的人工操作与调试遥控结果，发出 operationFinished。定时器调用，自检也直接调。
    void pollManualResults();
    void pollDebugControlResults();
    // 重新自适应当前全部表格或对点表的列宽。
    void fitAllTableColumns();
    void fitPointCheckColumns();

signals:
    // 操作结果（人工操作、调试遥控/遥调结论或对点表导出路径），给状态栏显示。
    void operationFinished(const QString &text);
    // 数据来源说明变了（接库、实时库连上或中断）。
    void sourceChanged(const QString &text);
    // 人工置数入口开关变化（供宿主窗口同步工具栏筛选文案）。
    void manualSetEnabledChanged(bool enabled);

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void fitAfterShow();
    void refreshManual();
    void tick();
    void fillDevices();
    void showCheckProgress();
    void exportPointCheck();

private:
    struct Tab {
        TableKind kind;
        RealtimeTableModel *model;
        QSortFilterProxyModel *proxy;
        QTableView *view;
    };

    struct PendingOperation {
        qint64 mark;
        int action;
        int pointType;
        qint64 pointId;
        QString name;
        qint64 started;
    };

    struct PendingDebugControl {
        qint64 requestId;
        int targetKind;
        qint64 signalId;
        qint64 controlType;
        qint64 operType;
        double settingValue;
        int controlStep;
        bool autoExecute;
        QString name;
        QString actionLabel;
        qint64 started;
    };

    QWidget *makePlainTab(int index);
    QWidget *makeCalculationTab(int index);
    QWidget *makeCheckTab();
    void applyRowHeight(QTableView *view);
    void applyColumnVisibility(int index);
    void showColumnMenu(int index, const QPoint &pos);
    void showRowMenu(int index, const QPoint &pos);
    void showControlTabMenu(const QPoint &pos);
    void showCheckRowMenu(const QPoint &pos);
    int tabIndexOf(TableKind kind) const;
    QList<int> selectedCheckSourceRows() const;
    void performManual(int index, int row, int action);
    void performBatchManual(const QList<QPair<int, int> > &targets, int action);
    void promptSetpointAndSend(int checkRow);
    bool sendControlTableRowCommand(int controlSourceRow, qint64 operType, double settingValue,
                                    int stepMode);
    bool dispatchDebugControlRequest(int targetKind, qint64 signalId, qint64 controlType,
                                     const QString &signalName, qint64 operType,
                                     double settingValue, int stepMode);
    void tightenStrip(QTableView *view, int maxRows, int minRows);
    void resortTab(int index);
    void pollBreakLimits();
    void updateSource();

    MemoryStore *store_;
    QTabWidget *tabs_;
    QTimer *timer_;
    QVector<Tab> tab_;
    QTableView *bindingView_;
    QSortFilterProxyModel *bindingProxy_;
    bool pumpEnabled_;
    bool columnsFitted_;
    bool liveColumnsFitted_;
    int fitTries_;
    QSettings *settings_;
    realtime::ManualPort *manualPort_;
    realtime::DebugControlPort *debugControlPort_;
    quint64 debugControlMark_;
    bool debugMarkInitialized_;
    bool manualSetEnabled_;
    QHash<qint64, int> manual_[4];
    QTimer *pollTimer_;
    QList<PendingOperation> pending_;
    QList<PendingDebugControl> pendingControls_;
    db::Database *db_;
    realtime::LiveDataSource *live_;
    // 点表来自配置库（不再推进样例队列）；装入失败时为真且 catalogFailed_ 也为真。
    bool fromDb_;
    bool fromCatalogData_;
    QString catalogSourceLabel_;
    bool catalogFailed_;
    // 已读到的越限记录的最大 LOCALID。
    qint64 lastBreakLimitId_;
    QString source_;
    QWidget *checkPage_;
    bool pointCheckVisible_;
    PointCheckModel *check_;
    QSortFilterProxyModel *checkProxy_;
    QTableView *checkView_;
    QComboBox *scopeBox_;
    QLabel *targetLabel_;
    QComboBox *deviceBox_;
    QComboBox *categoryBox_;
    QComboBox *doneFilterBox_;
    QLabel *checkProgress_;
};

class ARP_REALTIME_EXPORT RealtimeWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit RealtimeWindow(QWidget *parent = 0, QSettings *settings = 0);

    RealtimePage *page() const;

private:
    RealtimePage *page_;
};

} // namespace arp

#endif
