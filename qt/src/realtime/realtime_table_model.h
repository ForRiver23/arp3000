#ifndef ARP_REALTIME_TABLE_MODEL_H
#define ARP_REALTIME_TABLE_MODEL_H

#include "column_spec.h"

#include <QAbstractTableModel>

namespace arp {

class MemoryStore;

class RealtimeTableModel : public QAbstractTableModel {
    Q_OBJECT

public:
    RealtimeTableModel(MemoryStore *store, TableKind kind, QObject *parent = 0);

    int rowCount(const QModelIndex &parent = QModelIndex()) const;
    int columnCount(const QModelIndex &parent = QModelIndex()) const;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const;
    Qt::ItemFlags flags(const QModelIndex &index) const;

    /* 页头摘要用：越限（遥测越限或越限记录未恢复）的行数、品质异常（STATUS 非 0）的行数。 */
    int alarmRowCount() const;
    int invalidRowCount() const;
    /* 这一页有没有越限、品质的概念（遥控、计算量没有）。 */
    bool hasAlarmColumn() const;
    bool hasQualityColumn() const;

public slots:
    void onRowUpdated(int tableKind, int row);

private:
    enum class AlarmTone {
        None = 0,
        High,
        Low
    };

    QString displayText(int row, int column) const;
    AlarmTone alarmTone(int row) const;
    bool qualityBad(int row) const;
    QString unitText(int row) const;
    QString withAlarmMark(const QString &text, AlarmTone tone) const;

    MemoryStore *store_;
    TableKind kind_;
};

} // namespace arp

#endif
