#include "arp/realtime/point_check_model.h"

#include "arp/ui/csv_text.h"

#include "arp/realtime/memory_store.h"
#include "arp/realtime/realtime_table_model.h"

#include <QFile>
#include <QSet>
#include <QSettings>
#include <QStringList>

#include <algorithm>

namespace arp {

namespace {

// 对点只看三类监视点。点类型的数值同人工操作的点表类型：遥测 1、遥信 2、遥脉 3。
const TableKind kCheckKinds[] = {TableKind::Analog, TableKind::Digital, TableKind::Power};

int pointTypeOf(TableKind kind)
{
    return kind == TableKind::Analog ? 1 : (kind == TableKind::Digital ? 2 : 3);
}

const char *idColumnOf(TableKind kind)
{
    if (kind == TableKind::Analog) {
        return "YCSIGNALID";
    }
    return kind == TableKind::Digital ? "YXSIGNALID" : "YMSIGNALID";
}

const char *nameColumnOf(TableKind kind)
{
    if (kind == TableKind::Analog) {
        return "YCSIGNALNAME";
    }
    return kind == TableKind::Digital ? "YXSIGNALNAME" : "YMSIGNALNAME";
}

bool isCheckKind(int tableKind)
{
    return tableKind == static_cast<int>(TableKind::Analog)
           || tableKind == static_cast<int>(TableKind::Digital)
           || tableKind == static_cast<int>(TableKind::Power);
}

qint64 rowKey(int tableKind, int row)
{
    return (static_cast<qint64>(tableKind) << 32) | static_cast<quint32>(row);
}

} // namespace

PointCheckModel::PointCheckModel(MemoryStore *store, const QList<RealtimeTableModel *> &tables,
                                 QSettings *settings, QObject *parent)
    : QAbstractTableModel(parent),
      m_store(store),
      m_tables(tables),
      m_settings(settings),
      m_group(QStringLiteral("pointCheck")),
      m_device(0),
      m_resetting(0)
{
    connect(m_store, &MemoryStore::rowUpdated, this, &PointCheckModel::onRowUpdated);
    connect(m_store, &MemoryStore::tableAboutToReset, this, &PointCheckModel::onTableAboutToReset);
    connect(m_store, &MemoryStore::tableReset, this, &PointCheckModel::onTableReset);
    const QList<qint64> units = devices();
    m_device = units.isEmpty() ? 0 : units.first();
    rebuild();
}

void PointCheckModel::setSettingsGroup(const QString &group)
{
    beginResetModel();
    m_group = group;
    endResetModel();
    emit progressChanged();
}

QList<qint64> PointCheckModel::devices() const
{
    QSet<qint64> units;
    for (int k = 0; k < 3; ++k) {
        const TableKind kind = kCheckKinds[k];
        const int column = columnIndex(kind, "UNITID");
        const TableRows &rows = m_store->table(kind);
        for (int row = 0; row < rows.size(); ++row) {
            units.insert(rows.at(row).at(column).toLongLong());
        }
    }
    QList<qint64> sorted;
    for (QSet<qint64>::const_iterator it = units.constBegin(); it != units.constEnd(); ++it) {
        sorted.append(*it);
    }
    std::sort(sorted.begin(), sorted.end());
    return sorted;
}

QString PointCheckModel::deviceTitle(qint64 unitId) const
{
    QString name = m_store->deviceName(unitId);
    if (name.isEmpty()) {
        name = tr("装置 %1").arg(unitId);
    }
    const StoreNames &names = m_store->names();
    if (names.sites.size() > 1 && names.deviceSites.contains(unitId)) {
        const QString site = m_store->siteName(names.deviceSites.value(unitId));
        if (!site.isEmpty()) {
            return tr("%1 %2").arg(site, name);
        }
    }
    return name;
}

void PointCheckModel::setDevice(qint64 unitId)
{
    if (unitId == m_device) {
        return;
    }
    beginResetModel();
    m_device = unitId;
    rebuild();
    endResetModel();
    emit progressChanged();
}

qint64 PointCheckModel::device() const
{
    return m_device;
}

int PointCheckModel::checkedCount() const
{
    int count = 0;
    for (int i = 0; i < m_entries.size(); ++i) {
        count += isDone(m_entries.at(i)) ? 1 : 0;
    }
    return count;
}

bool PointCheckModel::rowTarget(int row, TableKind *kind, int *sourceRow) const
{
    if (row < 0 || row >= m_entries.size()) {
        return false;
    }
    if (kind != 0) {
        *kind = m_entries.at(row).kind;
    }
    if (sourceRow != 0) {
        *sourceRow = m_entries.at(row).row;
    }
    return true;
}

void PointCheckModel::refreshQuality()
{
    if (!m_entries.isEmpty()) {
        emit dataChanged(index(0, ColumnQuality), index(m_entries.size() - 1, ColumnQuality));
    }
}

// 一个装置的点：遥测、遥信、遥脉依次排，每类里按点号。
void PointCheckModel::rebuild()
{
    m_entries.clear();
    m_rowOf.clear();
    for (int k = 0; k < 3; ++k) {
        const TableKind kind = kCheckKinds[k];
        const int unitColumn = columnIndex(kind, "UNITID");
        const int idColumn = columnIndex(kind, idColumnOf(kind));
        const int pointColumn = columnIndex(kind, "POINTID");
        const TableRows &rows = m_store->table(kind);
        QVector<Entry> part;
        for (int row = 0; row < rows.size(); ++row) {
            if (rows.at(row).at(unitColumn).toLongLong() != m_device) {
                continue;
            }
            Entry entry;
            entry.kind = kind;
            entry.row = row;
            entry.id = rows.at(row).at(idColumn).toLongLong();
            entry.point = rows.at(row).at(pointColumn).toLongLong();
            part.append(entry);
        }
        std::stable_sort(part.begin(), part.end(), [](const Entry &a, const Entry &b) {
            return a.point < b.point;
        });
        m_entries += part;
    }
    for (int i = 0; i < m_entries.size(); ++i) {
        m_rowOf.insert(rowKey(static_cast<int>(m_entries.at(i).kind), m_entries.at(i).row), i);
    }
}

int PointCheckModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_entries.size();
}

int PointCheckModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant PointCheckModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_entries.size()) {
        return QVariant();
    }
    const Entry &entry = m_entries.at(index.row());
    if (index.column() == ColumnDone) {
        if (role == Qt::CheckStateRole) {
            return static_cast<int>(isDone(entry) ? Qt::Checked : Qt::Unchecked);
        }
        if (role == Qt::UserRole) {
            return isDone(entry);
        }
        return QVariant();
    }
    if (role == Qt::UserRole && index.column() == ColumnPoint) {
        return entry.point;
    }
    if (role == Qt::DisplayRole || role == Qt::ToolTipRole || role == Qt::UserRole
        || (role == Qt::EditRole && index.column() == ColumnNote)) {
        return text(index.row(), index.column());
    }
    if (role == Qt::TextAlignmentRole) {
        const bool number = index.column() == ColumnPoint || index.column() == ColumnValue;
        return int((number ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    }
    return QVariant();
}

QString PointCheckModel::text(int row, int column) const
{
    const Entry &entry = m_entries.at(row);
    RealtimeTableModel *table = tableOf(entry.kind);
    const auto shown = [table, &entry](const char *name) {
        return table->data(table->index(entry.row, columnIndex(entry.kind, name)), Qt::DisplayRole)
            .toString();
    };
    switch (column) {
    case ColumnKind:
        return kindTitle(entry.kind);
    case ColumnPoint:
        return QString::number(entry.point);
    case ColumnName:
        return shown(nameColumnOf(entry.kind));
    case ColumnValue:
        return shown("REALVALUE");
    case ColumnQuality:
        return shown("STATUS");
    case ColumnTime:
        return shown("CURRENTTIMETAG");
    case ColumnNote:
        return m_settings->value(settingsKey(entry, "note")).toString();
    default:
        break;
    }
    return QString();
}

bool PointCheckModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (!index.isValid() || index.row() >= m_entries.size()) {
        return false;
    }
    const Entry &entry = m_entries.at(index.row());
    if (index.column() == ColumnDone && role == Qt::CheckStateRole) {
        m_settings->setValue(settingsKey(entry, "done"), value.toInt() == Qt::Checked);
    } else if (index.column() == ColumnNote && role == Qt::EditRole) {
        const QString note = value.toString().trimmed();
        if (note.isEmpty()) {
            m_settings->remove(settingsKey(entry, "note"));
        } else {
            m_settings->setValue(settingsKey(entry, "note"), note);
        }
    } else {
        return false;
    }
    emit dataChanged(index, index);
    emit progressChanged();
    return true;
}

QVariant PointCheckModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation == Qt::Vertical) {
        return role == Qt::DisplayRole ? QVariant(section + 1) : QVariant();
    }
    if (role != Qt::DisplayRole && role != Qt::ToolTipRole) {
        return QVariant();
    }
    switch (section) {
    case ColumnKind:
        return tr("类别");
    case ColumnPoint:
        return tr("点号");
    case ColumnName:
        return tr("信号名称");
    case ColumnValue:
        return tr("最近值");
    case ColumnQuality:
        return tr("品质");
    case ColumnTime:
        return tr("最近时标");
    case ColumnDone:
        return tr("已对");
    case ColumnNote:
        return tr("备注");
    default:
        break;
    }
    return QVariant();
}

Qt::ItemFlags PointCheckModel::flags(const QModelIndex &index) const
{
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    if (index.column() == ColumnDone) {
        flags |= Qt::ItemIsUserCheckable;
    } else if (index.column() == ColumnNote) {
        flags |= Qt::ItemIsEditable;
    }
    return flags;
}

bool PointCheckModel::exportCsv(const QString &path, QString *error) const
{
    QStringList lines;
    QStringList header;
    header << tr("装置");
    for (int column = 0; column < ColumnCount; ++column) {
        header << headerData(column, Qt::Horizontal).toString();
    }
    lines << header.join(QLatin1Char(','));
    const QString device = deviceTitle(m_device);
    for (int row = 0; row < m_entries.size(); ++row) {
        QStringList fields;
        fields << arp::ui::csvField(device);
        for (int column = 0; column < ColumnCount; ++column) {
            if (column == ColumnDone) {
                fields << (isDone(m_entries.at(row)) ? tr("是") : tr("否"));
            } else {
                fields << arp::ui::csvField(text(row, column));
            }
        }
        lines << fields.join(QLatin1Char(','));
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = tr("文件写不进去：%1").arg(file.errorString());
        return false;
    }
    const QByteArray bytes =
        QByteArray("\xEF\xBB\xBF") + (lines.join(QStringLiteral("\r\n")) + QStringLiteral("\r\n")).toUtf8();
    if (file.write(bytes) != bytes.size()) {
        *error = tr("文件没有写完：%1").arg(file.errorString());
        return false;
    }
    return true;
}

void PointCheckModel::onRowUpdated(int tableKind, int row)
{
    const QHash<qint64, int>::const_iterator it = m_rowOf.constFind(rowKey(tableKind, row));
    if (it == m_rowOf.constEnd()) {
        return;
    }
    emit dataChanged(index(it.value(), ColumnName), index(it.value(), ColumnTime));
}

void PointCheckModel::onTableAboutToReset(int tableKind)
{
    if (!isCheckKind(tableKind)) {
        return;
    }
    if (m_resetting++ == 0) {
        beginResetModel();
    }
}

// 点表换过：装置还在就留在这个装置，不在了就换到第一个装置。
void PointCheckModel::onTableReset(int tableKind)
{
    if (!isCheckKind(tableKind) || m_resetting == 0 || --m_resetting != 0) {
        return;
    }
    const QList<qint64> units = devices();
    if (!units.contains(m_device)) {
        m_device = units.isEmpty() ? 0 : units.first();
    }
    rebuild();
    endResetModel();
    emit devicesChanged();
    emit progressChanged();
}

QString PointCheckModel::kindTitle(TableKind kind) const
{
    if (kind == TableKind::Analog) {
        return tr("遥测");
    }
    return kind == TableKind::Digital ? tr("遥信") : tr("遥脉");
}

QString PointCheckModel::settingsKey(const Entry &entry, const char *name) const
{
    return QStringLiteral("%1/%2/%3/%4")
        .arg(m_group)
        .arg(pointTypeOf(entry.kind))
        .arg(entry.id)
        .arg(QString::fromLatin1(name));
}

bool PointCheckModel::isDone(const Entry &entry) const
{
    return m_settings->value(settingsKey(entry, "done"), false).toBool();
}

RealtimeTableModel *PointCheckModel::tableOf(TableKind kind) const
{
    return m_tables.at(kind == TableKind::Analog ? 0 : (kind == TableKind::Digital ? 1 : 2));
}

} // namespace arp
