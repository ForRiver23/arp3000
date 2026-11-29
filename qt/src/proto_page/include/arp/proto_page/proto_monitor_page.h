#ifndef ARP_PROTO_PAGE_PROTO_MONITOR_PAGE_H
#define ARP_PROTO_PAGE_PROTO_MONITOR_PAGE_H

#include "arp/proto_page/aligned_record.h"
#include "arp/proto_page/monitor_view_filter.h"

#include <QVector>
#include <QWidget>

#include <memory>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPoint;
class QResizeEvent;
class QSettings;
class QSplitter;
class QTableView;
class QTimer;
class QToolButton;

namespace arp {
namespace proto_debug {
class MonitorSubscriber;
struct PortStatus;
}

namespace proto_page {

class MonitorFilterBar;
class MonitorPortTree;
class MonitorRecordDetail;
class MonitorTableModel;
class PortDirectory;
class RecordFieldParser;

/*
 * 报文监视窗口（docs/ui/protocol-monitor.md）。
 *   - 工具栏：收起端口树、暂停 / 继续、清空、保存（当前显示或全部，文本或 CSV）、打开文件、查找
 *     （文字或十六进制串，上一个、下一个）、自动滚动。
 *   - 左栏：端口树和收发统计（MonitorPortTree），单击端口或模块只看它，Ctrl 多选。
 *   - 右边：过滤条（MonitorFilterBar），报文表（MonitorTableModel），选中一条时下方显示解析与原文
 *     （MonitorRecordDetail），双击一条在小窗里打开；最下一行是停在哪里、来源和条数。
 * 报文来自前置进程的监视通道（attachLive），全部接收，过滤只影响显示。接收和暂停的缓冲各最多
 * kRecordLimit 条，超出时丢最早的。窗口窄时端口树收起、解析与原文上下排。
 */
class ProtoMonitorPage : public QWidget {
    Q_OBJECT

public:
    static const int kRecordLimit = 100000;

    enum class SaveScope { Shown, All };
    enum class SaveFormat { Text, Csv };

    explicit ProtoMonitorPage(QWidget *parent = nullptr);
    ~ProtoMonitorPage() override;

    MonitorTableModel *tableModel() const;
    MonitorPortTree *portTree() const;
    MonitorFilterBar *filterBar() const;
    MonitorRecordDetail *detail() const;

    // 订阅前置进程的报文监视通道（proto_debug::monitorChannelName(实时库实例名)）。
    // 通道名为空表示没有接入实时库，来源处写明没有报文来源。
    void attachLive(const QString &channelName);
    bool liveConnected() const;

    /* 过滤条件和显示的列记在这里（本机），不拥有；为空时不记。 */
    void setSettings(QSettings *settings);
    /* 端口名、通断的来源和字段级解析的来源，页面接管。 */
    void setPortDirectory(std::unique_ptr<PortDirectory> directory);
    void setFieldParser(std::unique_ptr<RecordFieldParser> parser);

    void setReadOnlyRecords(const MonitorRecordList &records);
    void appendRecords(const MonitorRecordList &records);
    void loadDemoRecords();
    void clearRecords();
    int recordCount() const;

    void setPaused(bool paused);
    bool isPaused() const;
    int pendingCount() const;

    void setAutoScroll(bool on);
    bool autoScroll() const;
    int newSinceStop() const;
    /* 最下一行的提示：停在第几条、新来多少条，或查找没找到。 */
    QString statusText() const;

    /* 在解析和原文里找文字或十六进制串（如「68 0E」），从选中行往后或往前，找到时选中那一行。 */
    bool find(const QString &text, bool forward);

    bool saveRecords(const QString &path, SaveScope scope, SaveFormat format, QString *error);
    /* 读回自己保存的文本文件，只读查看；backToLive 回到接收，其间收到的报文接在后面。 */
    bool openFile(const QString &path, QString *error);
    void backToLive();
    bool showingFile() const;

    void setColumnShown(int column, bool shown);
    bool columnShown(int column) const;
    /* 双击一行：在新的小窗里打开这条（便于并排比较），返回小窗。 */
    QWidget *openRecordWindow(int row);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    QWidget *buildToolbar();
    QWidget *buildBody();
    void bindTable();
    void acceptRecords(const MonitorRecordList &records);
    void rebuildFilteredView();
    MonitorViewFilter currentFilter() const;
    void updateCount();
    void refreshStatus();
    void refreshPauseButton();
    void refreshDetail();
    void fitColumns();
    void scrollToBottomQuietly();
    void onUserScrolled(int value);
    void onSelectionChanged();
    void onLiveConnected(bool connected);
    void refreshSource();
    void showHeaderMenu(const QPoint &pos);
    void saveColumns() const;
    void restoreColumns();
    void chooseSave(SaveScope scope, SaveFormat format);
    void chooseOpen();
    void applyNarrow(bool narrow);
    void onPortStatus(const QVector<proto_debug::PortStatus> &statuses);
    QString recordPortLabel(const MonitorRecord &record) const;

    MonitorFilterBar *m_filterBar;
    MonitorPortTree *m_tree;
    MonitorRecordDetail *m_detail;
    MonitorTableModel *m_model;
    QTableView *m_table;
    QSplitter *m_split;
    QSplitter *m_tableSplit;
    QToolButton *m_sideToggle;
    QToolButton *m_pause;
    QToolButton *m_backToLive;
    QLineEdit *m_findEdit;
    QCheckBox *m_autoScroll;
    QToolButton *m_status;
    QLabel *m_sourceLabel;
    QLabel *m_countLabel;
    QTimer *m_linkTimer;
    proto_debug::MonitorSubscriber *m_subscriber;
    std::unique_ptr<PortDirectory> m_directory;
    std::unique_ptr<PortDirectory> m_merged;
    std::unique_ptr<RecordFieldParser> m_parser;
    QSettings *m_settings;
    MonitorRecordList m_records;
    MonitorRecordList m_pending;
    MonitorRecordList m_liveStash;
    QString m_fileName;
    QString m_findMiss;
    int m_newSinceStop;
    int m_droppedWhilePaused;
    bool m_attached;
    bool m_paused;
    bool m_fileMode;
    bool m_quiet;
    bool m_narrow;
    bool m_columnsSized;
};

}  // namespace proto_page
}  // namespace arp

#endif
