#ifndef ARP_REALTIME_TABLE_MODEL_H
#define ARP_REALTIME_TABLE_MODEL_H

#include "arp/realtime/export.h"

#include "arp/realtime/column_spec.h"

#include <QAbstractTableModel>
#include <QHash>

namespace arp {
namespace realtime {

class MemoryStore;

class ARP_REALTIME_EXPORT TableModel : public QAbstractTableModel {
    Q_OBJECT

public:
    // 遥信行的变位未确认标志（bool），取自断面；其余表、其余行给假。
    static const int kUnackedRole = Qt::UserRole + 1;

    TableModel(MemoryStore *store, TableKind kind, QObject *parent = 0);

    int rowCount(const QModelIndex &parent = QModelIndex()) const;
    int columnCount(const QModelIndex &parent = QModelIndex()) const;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const;
    Qt::ItemFlags flags(const QModelIndex &index) const;

    // 人工状态表（点号到 ManualState），由页面持有；为空时品质只看断面。
    void setManualStates(const QHash<qint64, int> *states);
    // 人工状态变了，整表重画。
    void refreshManual();

public slots:
    void onRowUpdated(int tableKind, int row);
    void onTableAboutToReset(int tableKind);
    void onTableReset(int tableKind);

private:
    qint64 qualityOf(int row) const;

    enum class AlarmTone {
        None = 0,
        High,
        Low
    };

    // 遥测的越限状态：正常、越上限、越上上限、越下限、越下下限。
    enum class LimitState { Normal = 0, High, HighHigh, Low, LowLow, Change };

    QString displayText(int row, int column) const;
    QString monitorReal(int row, const ColumnSpec &field, const QVariant &value) const;
    bool monitorInteger(int row, const char *name, qint64 number, QString *text) const;
    QVariant monitorColor(int row, int column, int role) const;
    bool hoverLimitCell(int column) const;
    QString headerText(const ColumnSpec &field) const;

    AlarmTone alarmTone(int row) const;
    LimitState limitState(int row) const;
    QString limitLabel(LimitState state) const;
    QString limitTooltip(int row) const;
    QString qualityLabel(qint64 bits) const;
    QString signalTypeText(qint64 type) const;
    QString unitText(int row) const;
    QString monitorUnit(int row) const;
    QString withAlarmMark(const QString &text, AlarmTone tone) const;

    MemoryStore *store_;
    TableKind kind_;
    const QHash<qint64, int> *m_manual;
};

} // namespace realtime
} // namespace arp

#endif
