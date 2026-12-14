#ifndef ARP_REALTIME_POINT_CHECK_MODEL_H
#define ARP_REALTIME_POINT_CHECK_MODEL_H

#include "arp/realtime/export.h"

#include "arp/realtime/column_spec.h"

#include <QAbstractTableModel>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QPair>
#include <QString>
#include <QVector>

class QSettings;

namespace arp {
namespace realtime {

class MemoryStore;
class TableModel;

/*
 * 调试对点模型：支持「按装置」「按调度转发通道」「全站汇总」三种视角，
 * 完整覆盖遥测、遥信、遥脉、遥控（RTCONTROL）、遥调（RTCONTROL 设点/步调节 + ARPSET 遥设）全四遥信号，
 * 支持按类别与核对状态筛选、多选批量标记/取消已对、回显遥控/遥调试发令结论与导出 CSV。
 * 「已对」和备注存本机设置（装置侧与调度转发侧分开记），不改数据库表结构。
 */
class ARP_REALTIME_EXPORT PointCheckModel : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column {
        ColumnKind = 0,
        ColumnPoint,
        ColumnName,
        ColumnValue,
        ColumnQuality,
        ColumnTime,
        ColumnDone,
        ColumnNote,
        ColumnCount
    };

    enum ScopeMode {
        ScopeDevice = 0,
        ScopeDispatch = 1,
        ScopeAllDevices = 2
    };

    enum CategoryFilter {
        CategoryAll = 0,
        CategoryAnalog = 1,
        CategoryDigital = 2,
        CategoryPower = 3,
        CategoryControl = 4,
        CategoryRegulate = 5
    };

    enum DoneFilter {
        DoneAll = 0,
        DoneUnchecked = 1,
        DoneChecked = 2
    };

    struct ControlEntryInfo {
        int targetKind;       // 0: RTCONTROL, 1: ARPSET
        qint64 signalId;      // CTRLSIGNALID 或 YSSIGNALID
        qint64 controlType;   // scada::control_type（ARPSET 取 6 浮点设点）
        bool isRegulate;      // true: 遥调，false: 遥控
        bool allowStop;       // 允许急停
        double defaultValue;  // 缺省设定值或当前关联遥测值
        QString signalName;
        QString closeDesc;
        QString tripDesc;

        ControlEntryInfo()
            : targetKind(0)
            , signalId(0)
            , controlType(0)
            , isRegulate(false)
            , allowStop(false)
            , defaultValue(0.0)
            , signalName()
            , closeDesc()
            , tripDesc()
        {
        }
    };

    // tables 是遥测、遥信、遥脉三个监视页的模型（按这个顺序），用来取显示文字；都不归本模型所有。
    PointCheckModel(MemoryStore *store, const QList<TableModel *> &tables,
                    QSettings *settings, QObject *parent = 0);

    // 设置里的分组：样例和现场库分开记，免得样例里勾过的点在现场库里显示成已对。
    void setSettingsGroup(const QString &group);

    void setScopeMode(ScopeMode mode);
    ScopeMode scopeMode() const;

    void setCategoryFilter(CategoryFilter filter);
    CategoryFilter categoryFilter() const;

    void setDoneFilter(DoneFilter filter);
    DoneFilter doneFilter() const;

    // 有点的装置：物理装置（UNITID > 0）按升序排在前，站内公共/计算点（UNITID <= 0）排在末尾。
    QList<qint64> devices() const;
    QString deviceTitle(qint64 unitId) const;
    void setDevice(qint64 unitId);
    qint64 device() const;

    // 调度转发通道（按 DDNO 升序）。
    QList<qint64> dispatchChannels() const;
    QString dispatchChannelTitle(qint64 ddNo) const;
    void setDispatchChannel(qint64 ddNo);
    qint64 dispatchChannel() const;

    int checkedCount() const;
    bool isRowChecked(int row) const;
    // 多选批量标记或取消「已对」（rows 为本模型源行号列表）。
    int setRowsChecked(const QList<int> &rows, bool checked);

    // 取对点页指定行对应的监视表类型（遥测/遥信/遥脉）与源行号；遥控/遥调或行无效时返回假。
    bool rowTarget(int row, TableKind *kind, int *sourceRow) const;
    // 取对点页指定行对应的遥控/遥调目标信息；非遥控/遥调行返回假。
    bool rowControlInfo(int row, ControlEntryInfo *info) const;
    // 更新遥控/遥调试发令的实时阶段与结论回显。
    void setControlFeedback(int targetKind, qint64 signalId, const QString &statusText,
                            const QDateTime &when = QDateTime::currentDateTime());
    // 人工状态变化后刷新品质列显示。
    void refreshQuality();

    // 当前视图的对点表写成 CSV：UTF-8 带 BOM（Excel 认得中文），CRLF 换行，第一行是表头。
    bool exportCsv(const QString &path, QString *error) const;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role = Qt::EditRole) override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;

signals:
    // 点表或转发通道换过，装置/通道列表可能变了。
    void devicesChanged();
    // 已对的点数或总点数变了。
    void progressChanged();

private slots:
    void onRowUpdated(int tableKind, int row);
    void onTableAboutToReset(int tableKind);
    void onTableReset(int tableKind);
    void onCommissioningReset();

private:
    enum EntryType {
        EntryAnalog = 1,
        EntryDigital = 2,
        EntryPower = 3,
        EntryControl = 4,
        EntryRegulateCtrl = 5,
        EntryRegulateSet = 6
    };

    struct Entry {
        EntryType type;
        int sourceRow;       // TableKind 源行号，或 ARPSET 索引
        qint64 unitId;
        qint64 id;           // 信号主键
        qint64 point;        // 点号（或调度 DDSEQID）
        qint64 secondaryPt;  // 遥控分闸点号（>0 且异于合闸点号时展示 合/分）
        qint64 ddNo;         // 调度通道号（ScopeDispatch 下 >0）
        QString customName;  // 调度转发点名称（ScopeDispatch 下优先拼接展示）
        int linkedKind;      // 0 无、1 关联遥测源行、2 关联遥信源行
        int linkedRow;
    };

    struct ControlFeedback {
        QString text;
        QDateTime when;
    };

    void rebuild();
    bool matchesCategory(EntryType type) const;
    QString text(int row, int column) const;
    QString kindTitle(EntryType type) const;
    QString controlQualityTitle(const Entry &entry) const;
    QString controlValueText(const Entry &entry) const;
    QString controlTimeText(const Entry &entry) const;
    QString settingsKey(const Entry &entry, const char *name) const;
    bool isDone(const Entry &entry) const;
    TableModel *tableOf(TableKind kind) const;

    MemoryStore *m_store;
    QList<TableModel *> m_tables;
    QSettings *m_settings;
    QString m_group;
    ScopeMode m_scopeMode;
    CategoryFilter m_categoryFilter;
    DoneFilter m_doneFilter;
    qint64 m_device;
    qint64 m_dispatchChannel;
    QVector<Entry> m_entries;
    // 存储里的（表、行）到本模型行号列表（关联反馈与转发点可能多行引用同一源行）。
    QHash<qint64, QVector<int> > m_rowsBySource;
    QHash<QPair<int, qint64>, ControlFeedback> m_controlFeedback;
    int m_resetting;
};

} // namespace realtime
} // namespace arp

#endif // ARP_REALTIME_POINT_CHECK_MODEL_H
