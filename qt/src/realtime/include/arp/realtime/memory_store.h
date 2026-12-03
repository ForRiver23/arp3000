#ifndef ARP_REALTIME_MEMORY_STORE_H
#define ARP_REALTIME_MEMORY_STORE_H

#include "arp/realtime/export.h"

#include "arp/realtime/column_spec.h"

#include <QDateTime>
#include <QHash>
#include <QMap>
#include <QObject>
#include <QPair>
#include <QString>
#include <QVariant>
#include <QVector>

namespace arp {

// 内存队列，不是库表。字段沿用实时点上已有列，语义对应遥测、遥信、SOE 三个队列。
// 实时数据只看不控，这里没有命令队列。队列有上限。满了就丢掉新项，不无限增长。

struct YcQueueItem {
    qint64 YCSIGNALID;
    double REALVALUE;
    qint64 STATUS;
    qint64 BREAKLIMIT;
    QDateTime CURRENTTIMETAG;
};

struct YxQueueItem {
    qint64 YXSIGNALID;
    qint64 REALVALUE;
    qint64 STATUS;
    QDateTime CURRENTTIMETAG;
};

struct SoeQueueItem {
    qint64 YXSIGNALID;
    qint64 REALVALUE;
    qint64 STATUS;
    QDateTime CURRENTTIMETAG;
    int msec;
};

struct QueueStats {
    int ycDepth;
    int yxDepth;
    int soeDepth;
    int cap;
    int ycDropped;
    int yxDropped;
    int soeDropped;
    bool hasLastSoe;
    qint64 lastSoeId;
    qint64 lastSoeValue;
    int lastSoeMsec;
};

// 一张表的全部行。每行的列序同 column_spec 里该表的显示顺序。
typedef QVector<QVector<QVariant> > TableRows;

// 一行里要换的列：列号（显示顺序）和新值。
typedef QVector<QPair<int, QVariant> > CellChanges;

// 按标识查名称的字典。实时库只有标识，名称来自配置库（或样例）。
struct StoreNames {
    QMap<qint64, QString> sites;       // 厂站：CFGSITE.SITEID -> SITENAME
    QMap<qint64, QString> bays;        // 间隔：CFGBAY.BAYID -> BAYNAME
    QMap<qint64, QString> units;       // 量纲：STDVALUNIT.VALUNITID -> VALUNITNAME
    QMap<qint64, QString> devices;     // 装置：RTUNITINFO.UNITID -> UNITNAME
    QMap<qint64, qint64> deviceSites;  // 装置所属厂站：RTUNITINFO.UNITID -> SITEID
};

struct SignalBinding {
    QString tableName;
    QString idColumn;
    QString nameColumn;
    qint64 signalId;
    QString signalName;
    qint64 calcId;
};

class ARP_REALTIME_EXPORT MemoryStore : public QObject {
    Q_OBJECT

public:
    static const int kQueueCap = 64;

    explicit MemoryStore(QObject *parent = 0);

    // 一行的缺省值：整数取规格里的缺省，实数 0，文本空串，时间无效，二进制空。
    static QVector<QVariant> blankRow(TableKind kind);

    QString loadError() const;

    int rowCount(TableKind kind) const;
    QVariant cell(TableKind kind, int row, int column) const;
    QVariant cellByName(TableKind kind, int row, const char *name) const;
    int rowOf(TableKind kind, const char *name, qint64 id) const;
    // 间隔名称、量纲名称按标识查。实时库只有标识，名称由配置装入；取不到返回空串，界面上留空。
    QString bayName(qint64 bayId) const;
    QString unitName(qint64 unitId) const;
    // 装置名称（RTUNITINFO.UNITNAME）和厂站名称，同样取不到返回空串。
    QString deviceName(qint64 unitId) const;
    QString siteName(qint64 siteId) const;
    const StoreNames &names() const;

    // 换掉名称字典。不发信号：随后换表时的整表重置会让界面重读名称，所以先调它再调 replaceTable。
    void setNames(const StoreNames &names);
    // 整表换掉（配置库装入的点表、越限记录换掉样例行）。换之前发 tableAboutToReset，换完发 tableReset。
    void replaceTable(TableKind kind, const TableRows &rows);
    const TableRows &table(TableKind kind) const;
    // 一行里换几列；有变化才发 rowUpdated。返回是否有变化。
    bool updateCells(TableKind kind, int row, const CellChanges &changes);
    // 遥信变位未确认：断面里的标志，不是库表列。返回是否有变化（有变化时发该行的 rowUpdated）。
    bool setUnacked(qint64 yxSignalId, bool unacked);
    bool isUnacked(qint64 yxSignalId) const;

    bool enqueueYc(const YcQueueItem &item);
    void pump();

    QueueStats stats() const;

signals:
    void rowUpdated(int tableKind, int row);
    void queuesChanged();
    void tableAboutToReset(int tableKind);
    void tableReset(int tableKind);

private:
    void put(QVector<QVariant> &row, TableKind kind, const char *name, const QVariant &value);
    void rebuildRowIndex(TableKind kind);
    void loadSamples();
    void applyYc(const YcQueueItem &item);
    void applyYx(const YxQueueItem &item);
    void applySoe(const SoeQueueItem &item);
    void topUp();
    YcQueueItem nextYc();
    YxQueueItem nextYx();
    SoeQueueItem nextSoe();

    TableRows rows_[6];
    int idColumn_[6];
    QHash<qint64, int> rowIndex_[6];
    StoreNames names_;
    QHash<qint64, bool> unacked_;
    QVector<YcQueueItem> yc_;
    QVector<YxQueueItem> yx_;
    QVector<SoeQueueItem> soe_;
    QString loadError_;
    int ycDropped_;
    int yxDropped_;
    int soeDropped_;
    int ycCursor_;
    int yxCursor_;
    int soeCursor_;
    bool hasLastSoe_;
    qint64 lastSoeId_;
    qint64 lastSoeValue_;
    int lastSoeMsec_;
};

ARP_REALTIME_EXPORT QVector<SignalBinding> signalBindings(const MemoryStore *store);

} // namespace arp

#endif
