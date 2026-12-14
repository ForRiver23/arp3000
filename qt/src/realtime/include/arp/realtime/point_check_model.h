#ifndef ARP_REALTIME_POINT_CHECK_MODEL_H
#define ARP_REALTIME_POINT_CHECK_MODEL_H

#include "arp/realtime/export.h"

#include "arp/realtime/column_spec.h"

#include <QAbstractTableModel>
#include <QHash>
#include <QList>
#include <QString>
#include <QVector>

class QSettings;

namespace arp {

class MemoryStore;
class RealtimeTableModel;

/*
 * 对点：按装置（UNITID）列出它的全部遥测、遥信、遥脉点，带最近的值、品质和时标，
 * 调试人员逐点勾「已对」、写备注。值、品质、时标与监视页同一条数据路径（同一个存储、
 * 同一套显示），不另读断面。「已对」和备注存本机设置（按点类型和信号标识），不写库。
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

    // tables 是遥测、遥信、遥脉三个监视页的模型（按这个顺序），用来取显示文字；都不归本模型所有。
    PointCheckModel(MemoryStore *store, const QList<RealtimeTableModel *> &tables,
                    QSettings *settings, QObject *parent = 0);

    // 设置里的分组：样例和现场库分开记，免得样例里勾过的点在现场库里显示成已对。
    void setSettingsGroup(const QString &group);

    // 有点的装置，按 UNITID 升序。
    QList<qint64> devices() const;
    // 装置在下拉框里的名字：装置名；有多个厂站时前面加厂站名；库里没有名字时写标识。
    QString deviceTitle(qint64 unitId) const;
    void setDevice(qint64 unitId);
    qint64 device() const;
    int checkedCount() const;
    // 取对点页指定行对应的监视表类型与源行号；行无效时返回假。
    bool rowTarget(int row, TableKind *kind, int *sourceRow) const;
    // 人工状态变化后刷新品质列显示。
    void refreshQuality();

    // 当前装置的对点表写成 CSV：UTF-8 带 BOM（Excel 认得中文），CRLF 换行，第一行是表头。
    bool exportCsv(const QString &path, QString *error) const;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role = Qt::EditRole) override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;

signals:
    // 点表换过，装置列表可能变了。
    void devicesChanged();
    // 已对的点数或总点数变了。
    void progressChanged();

private slots:
    void onRowUpdated(int tableKind, int row);
    void onTableAboutToReset(int tableKind);
    void onTableReset(int tableKind);

private:
    struct Entry {
        TableKind kind;
        int row;
        qint64 id;
        qint64 point;
    };

    void rebuild();
    QString text(int row, int column) const;
    QString kindTitle(TableKind kind) const;
    QString settingsKey(const Entry &entry, const char *name) const;
    bool isDone(const Entry &entry) const;
    RealtimeTableModel *tableOf(TableKind kind) const;

    MemoryStore *m_store;
    QList<RealtimeTableModel *> m_tables;
    QSettings *m_settings;
    QString m_group;
    qint64 m_device;
    QVector<Entry> m_entries;
    // 存储里的（表、行）到本模型行号，行刷新时只重画这一行。
    QHash<qint64, int> m_rowOf;
    int m_resetting;
};

} // namespace arp

#endif // ARP_REALTIME_POINT_CHECK_MODEL_H
