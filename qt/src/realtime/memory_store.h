#ifndef ARP_REALTIME_MEMORY_STORE_H
#define ARP_REALTIME_MEMORY_STORE_H

#include "column_spec.h"

#include <QDateTime>
#include <QObject>
#include <QString>
#include <QVariant>
#include <QVector>

namespace arp {

// 内存队列，不是库表。字段沿用实时点上已有列，语义对应遥测、遥信、SOE、命令四队列。
// 队列有上限。满了就丢掉新项，不无限增长。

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

enum class CommandStep {
    Select = 1,
    Execute = 2,
    Cancel = 3
};

struct CommandQueueItem {
    qint64 CTRLSIGNALID;
    QString CTRLSIGNALNAME;
    QString actionText;
    CommandStep step;
    QDateTime CURRENTTIMETAG;
    qint64 token;
};

struct CommandTraceRow {
    qint64 CTRLSIGNALID;
    QString CTRLSIGNALNAME;
    QString actionText;
    CommandStep step;
    QDateTime CURRENTTIMETAG;
    bool inQueue;
    qint64 token;
};

struct QueueStats {
    int ycDepth;
    int yxDepth;
    int soeDepth;
    int commandDepth;
    int cap;
    int ycDropped;
    int yxDropped;
    int soeDropped;
    int commandDropped;
    bool hasLastSoe;
    qint64 lastSoeId;
    qint64 lastSoeValue;
    int lastSoeMsec;
};

struct SignalBinding {
    QString tableName;
    QString idColumn;
    QString nameColumn;
    qint64 signalId;
    QString signalName;
    qint64 calcId;
};

class MemoryStore : public QObject {
    Q_OBJECT

public:
    static const int kQueueCap = 64;

    explicit MemoryStore(QObject *parent = 0);

    QString loadError() const;

    int rowCount(TableKind kind) const;
    QVariant cell(TableKind kind, int row, int column) const;
    QVariant cellByName(TableKind kind, int row, const char *name) const;
    int rowOf(TableKind kind, const char *name, qint64 id) const;

    bool enqueueYc(const YcQueueItem &item);
    void pump();

    // 只入命令队列。不改 RTCONTROL，不写库，不代替 scada 执行。
    bool submitCommand(int controlRow, CommandStep step, const QString &actionText);

    int commandTraceCount() const;
    CommandTraceRow commandTraceAt(int index) const;
    QueueStats stats() const;

signals:
    void rowUpdated(int tableKind, int row);
    void commandTraceChanged();
    void queuesChanged();

private:
    QVector<QVariant> makeRow(TableKind kind) const;
    void put(QVector<QVariant> &row, TableKind kind, const char *name, const QVariant &value);
    void loadSamples();
    void applyYc(const YcQueueItem &item);
    void applyYx(const YxQueueItem &item);
    void applySoe(const SoeQueueItem &item);
    void topUp();
    YcQueueItem nextYc();
    YxQueueItem nextYx();
    SoeQueueItem nextSoe();

    QVector<QVector<QVariant> > rows_[6];
    QVector<YcQueueItem> yc_;
    QVector<YxQueueItem> yx_;
    QVector<SoeQueueItem> soe_;
    QVector<CommandQueueItem> command_;
    QVector<CommandTraceRow> trace_;
    QString loadError_;
    int ycDropped_;
    int yxDropped_;
    int soeDropped_;
    int commandDropped_;
    int ycCursor_;
    int yxCursor_;
    int soeCursor_;
    qint64 nextToken_;
    bool hasLastSoe_;
    qint64 lastSoeId_;
    qint64 lastSoeValue_;
    int lastSoeMsec_;
};

QVector<SignalBinding> signalBindings(const MemoryStore *store);

} // namespace arp

#endif
