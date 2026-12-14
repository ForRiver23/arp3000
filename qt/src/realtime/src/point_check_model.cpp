#include "arp/realtime/point_check_model.h"

#include "arp/ui/csv_text.h"

#include "arp/realtime/memory_store.h"
#include "arp/realtime/realtime_table_model.h"

#include <QBrush>
#include <QFile>
#include <QSet>
#include <QSettings>
#include <QStringList>

#include <algorithm>

namespace arp {

namespace {

bool isRegulatingControlType(qint64 controlType)
{
    return controlType >= 4 && controlType <= 7;
}

bool isTrackedTableKind(int tableKind)
{
    return tableKind == static_cast<int>(TableKind::Analog)
           || tableKind == static_cast<int>(TableKind::Digital)
           || tableKind == static_cast<int>(TableKind::Power)
           || tableKind == static_cast<int>(TableKind::Control);
}

qint64 rowKey(int tableKind, int row)
{
    return (static_cast<qint64>(tableKind) << 32) | static_cast<quint32>(row);
}

int categoryRank(int entryType)
{
    switch (entryType) {
    case 1:
        return 1;  // 遥测
    case 2:
        return 2;  // 遥信
    case 3:
        return 3;  // 遥脉
    case 4:
        return 4;  // 遥控
    default:
        return 5;  // 遥调
    }
}

QList<qint64> sortDevicesPhysicalFirst(const QSet<qint64> &units)
{
    QList<qint64> physical;
    QList<qint64> virtualOrPublic;
    for (QSet<qint64>::const_iterator it = units.constBegin(); it != units.constEnd(); ++it) {
        if (*it > 0) {
            physical.append(*it);
        } else {
            virtualOrPublic.append(*it);
        }
    }
    std::sort(physical.begin(), physical.end());
    std::sort(virtualOrPublic.begin(), virtualOrPublic.end());
    return physical + virtualOrPublic;
}

} // namespace

PointCheckModel::PointCheckModel(MemoryStore *store, const QList<RealtimeTableModel *> &tables,
                                 QSettings *settings, QObject *parent)
    : QAbstractTableModel(parent),
      m_store(store),
      m_tables(tables),
      m_settings(settings),
      m_group(QStringLiteral("pointCheck")),
      m_scopeMode(ScopeDevice),
      m_categoryFilter(CategoryAll),
      m_doneFilter(DoneAll),
      m_device(0),
      m_dispatchChannel(0),
      m_resetting(0)
{
    connect(m_store, &MemoryStore::rowUpdated, this, &PointCheckModel::onRowUpdated);
    connect(m_store, &MemoryStore::tableAboutToReset, this, &PointCheckModel::onTableAboutToReset);
    connect(m_store, &MemoryStore::tableReset, this, &PointCheckModel::onTableReset);
    connect(m_store, &MemoryStore::commissioningReset, this, &PointCheckModel::onCommissioningReset);
    const QList<qint64> units = devices();
    m_device = units.isEmpty() ? 0 : units.first();
    const QList<qint64> channels = dispatchChannels();
    m_dispatchChannel = channels.isEmpty() ? 0 : channels.first();
    rebuild();
}

void PointCheckModel::setSettingsGroup(const QString &group)
{
    beginResetModel();
    m_group = group;
    rebuild();
    endResetModel();
    emit progressChanged();
}

void PointCheckModel::setScopeMode(ScopeMode mode)
{
    if (m_scopeMode == mode) {
        return;
    }
    beginResetModel();
    m_scopeMode = mode;
    if (m_scopeMode == ScopeDispatch) {
        const QList<qint64> channels = dispatchChannels();
        if (!channels.contains(m_dispatchChannel)) {
            m_dispatchChannel = channels.isEmpty() ? 0 : channels.first();
        }
    } else if (m_scopeMode == ScopeDevice) {
        const QList<qint64> units = devices();
        if (!units.contains(m_device)) {
            m_device = units.isEmpty() ? 0 : units.first();
        }
    }
    rebuild();
    endResetModel();
    emit devicesChanged();
    emit progressChanged();
}

PointCheckModel::ScopeMode PointCheckModel::scopeMode() const
{
    return m_scopeMode;
}

void PointCheckModel::setCategoryFilter(CategoryFilter filter)
{
    if (m_categoryFilter == filter) {
        return;
    }
    beginResetModel();
    m_categoryFilter = filter;
    rebuild();
    endResetModel();
    emit progressChanged();
}

PointCheckModel::CategoryFilter PointCheckModel::categoryFilter() const
{
    return m_categoryFilter;
}

void PointCheckModel::setDoneFilter(DoneFilter filter)
{
    if (m_doneFilter == filter) {
        return;
    }
    beginResetModel();
    m_doneFilter = filter;
    rebuild();
    endResetModel();
    emit progressChanged();
}

PointCheckModel::DoneFilter PointCheckModel::doneFilter() const
{
    return m_doneFilter;
}

QList<qint64> PointCheckModel::devices() const
{
    QSet<qint64> units;
    const TableKind kinds[] = {TableKind::Analog, TableKind::Digital, TableKind::Power,
                               TableKind::Control};
    for (int k = 0; k < 4; ++k) {
        const TableKind kind = kinds[k];
        const int column = columnIndex(kind, "UNITID");
        const TableRows &rows = m_store->table(kind);
        for (int row = 0; row < rows.size(); ++row) {
            units.insert(rows.at(row).at(column).toLongLong());
        }
    }
    const QVector<realtime::CatalogSetpoint> &setpoints =
        m_store->commissioningCatalog().setpoints;
    for (int i = 0; i < setpoints.size(); ++i) {
        units.insert(setpoints.at(i).unitId);
    }
    return sortDevicesPhysicalFirst(units);
}

QString PointCheckModel::deviceTitle(qint64 unitId) const
{
    QString name = m_store->deviceName(unitId);
    if (name.isEmpty()) {
        name = unitId <= 0 ? tr("站内公共/计算点") : tr("装置 %1").arg(unitId);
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
    if (unitId == m_device && m_scopeMode == ScopeDevice) {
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

QList<qint64> PointCheckModel::dispatchChannels() const
{
    QSet<qint64> ids;
    const realtime::CommissioningCatalog &cat = m_store->commissioningCatalog();
    for (int i = 0; i < cat.dispatchChannels.size(); ++i) {
        if (cat.dispatchChannels.at(i).ddNo > 0) {
            ids.insert(cat.dispatchChannels.at(i).ddNo);
        }
    }
    for (int i = 0; i < cat.dispatchPoints.size(); ++i) {
        if (cat.dispatchPoints.at(i).ddNo > 0) {
            ids.insert(cat.dispatchPoints.at(i).ddNo);
        }
    }
    QList<qint64> sorted = ids.values();
    std::sort(sorted.begin(), sorted.end());
    return sorted;
}

QString PointCheckModel::dispatchChannelTitle(qint64 ddNo) const
{
    const QVector<realtime::CatalogDispatchChannel> &channels =
        m_store->commissioningCatalog().dispatchChannels;
    for (int i = 0; i < channels.size(); ++i) {
        if (channels.at(i).ddNo == ddNo && !channels.at(i).title.isEmpty()) {
            return channels.at(i).title;
        }
    }
    return tr("调度通道 %1").arg(ddNo);
}

void PointCheckModel::setDispatchChannel(qint64 ddNo)
{
    if (ddNo == m_dispatchChannel && m_scopeMode == ScopeDispatch) {
        return;
    }
    beginResetModel();
    m_dispatchChannel = ddNo;
    rebuild();
    endResetModel();
    emit progressChanged();
}

qint64 PointCheckModel::dispatchChannel() const
{
    return m_dispatchChannel;
}

int PointCheckModel::checkedCount() const
{
    int count = 0;
    for (int i = 0; i < m_entries.size(); ++i) {
        count += isDone(m_entries.at(i)) ? 1 : 0;
    }
    return count;
}

bool PointCheckModel::isRowChecked(int row) const
{
    if (row < 0 || row >= m_entries.size()) {
        return false;
    }
    return isDone(m_entries.at(row));
}

int PointCheckModel::setRowsChecked(const QList<int> &rows, bool checked)
{
    if (rows.isEmpty()) {
        return 0;
    }
    int changed = 0;
    int minRow = m_entries.size();
    int maxRow = -1;
    for (int i = 0; i < rows.size(); ++i) {
        const int r = rows.at(i);
        if (r < 0 || r >= m_entries.size()) {
            continue;
        }
        const Entry &entry = m_entries.at(r);
        if (isDone(entry) == checked) {
            continue;
        }
        m_settings->setValue(settingsKey(entry, "done"), checked);
        ++changed;
        if (r < minRow) {
            minRow = r;
        }
        if (r > maxRow) {
            maxRow = r;
        }
    }
    if (changed <= 0) {
        return 0;
    }
    m_settings->sync();
    if (m_doneFilter != DoneAll) {
        beginResetModel();
        rebuild();
        endResetModel();
    } else if (minRow <= maxRow) {
        emit dataChanged(index(minRow, ColumnDone), index(maxRow, ColumnDone));
    }
    emit progressChanged();
    return changed;
}

bool PointCheckModel::rowTarget(int row, TableKind *kind, int *sourceRow) const
{
    if (row < 0 || row >= m_entries.size()) {
        return false;
    }
    const Entry &entry = m_entries.at(row);
    TableKind mapped = TableKind::Analog;
    if (entry.type == EntryAnalog) {
        mapped = TableKind::Analog;
    } else if (entry.type == EntryDigital) {
        mapped = TableKind::Digital;
    } else if (entry.type == EntryPower) {
        mapped = TableKind::Power;
    } else {
        return false;
    }
    if (kind != 0) {
        *kind = mapped;
    }
    if (sourceRow != 0) {
        *sourceRow = entry.sourceRow;
    }
    return true;
}

bool PointCheckModel::rowControlInfo(int row, ControlEntryInfo *info) const
{
    if (row < 0 || row >= m_entries.size()) {
        return false;
    }
    const Entry &entry = m_entries.at(row);
    if (entry.type == EntryControl || entry.type == EntryRegulateCtrl) {
        const TableRows &controls = m_store->table(TableKind::Control);
        if (entry.sourceRow < 0 || entry.sourceRow >= controls.size()) {
            return false;
        }
        if (info != 0) {
            ControlEntryInfo out;
            out.targetKind = 0;
            out.signalId = entry.id;
            out.controlType =
                m_store->cellByName(TableKind::Control, entry.sourceRow, "CONTROLTYPE").toLongLong();
            out.isRegulate = (entry.type == EntryRegulateCtrl);
            const qint64 allowStop =
                m_store->cellByName(TableKind::Control, entry.sourceRow, "YKALLOWSTOP").toLongLong();
            const qint64 stopPt =
                m_store->cellByName(TableKind::Control, entry.sourceRow, "STOPPOINTID").toLongLong();
            out.allowStop = (allowStop != 0 || stopPt > 0);
            out.defaultValue =
                m_store->cellByName(TableKind::Control, entry.sourceRow, "SETTINGVALUE").toDouble();
            if (entry.linkedKind == 1 && entry.linkedRow >= 0) {
                out.defaultValue =
                    m_store->cellByName(TableKind::Analog, entry.linkedRow, "REALVALUE").toDouble();
            }
            out.signalName =
                m_store->cellByName(TableKind::Control, entry.sourceRow, "CTRLSIGNALNAME")
                    .toString();
            out.closeDesc =
                m_store->cellByName(TableKind::Control, entry.sourceRow, "CLOSEDESCRIPTION")
                    .toString()
                    .trimmed();
            out.tripDesc =
                m_store->cellByName(TableKind::Control, entry.sourceRow, "TRIPDESCRIPTION")
                    .toString()
                    .trimmed();
            *info = out;
        }
        return true;
    }
    if (entry.type == EntryRegulateSet) {
        const QVector<realtime::CatalogSetpoint> &sps = m_store->commissioningCatalog().setpoints;
        if (entry.sourceRow < 0 || entry.sourceRow >= sps.size()) {
            return false;
        }
        if (info != 0) {
            const realtime::CatalogSetpoint &sp = sps.at(entry.sourceRow);
            ControlEntryInfo out;
            out.targetKind = 1;
            out.signalId = sp.signalId;
            out.controlType = 6;  // SetpointFloat
            out.isRegulate = true;
            out.allowStop = false;
            out.defaultValue =
                (entry.linkedKind == 1 && entry.linkedRow >= 0)
                    ? m_store->cellByName(TableKind::Analog, entry.linkedRow, "REALVALUE").toDouble()
                    : 0.0;
            out.signalName = sp.signalName;
            *info = out;
        }
        return true;
    }
    return false;
}

void PointCheckModel::setControlFeedback(int targetKind, qint64 signalId, const QString &statusText,
                                         const QDateTime &when)
{
    ControlFeedback fb;
    fb.text = statusText;
    fb.when = when;
    m_controlFeedback.insert(qMakePair(targetKind, signalId), fb);
    for (int i = 0; i < m_entries.size(); ++i) {
        const Entry &e = m_entries.at(i);
        const bool matchCtrl =
            (targetKind == 0 && (e.type == EntryControl || e.type == EntryRegulateCtrl)
             && e.id == signalId);
        const bool matchSet =
            (targetKind == 1 && e.type == EntryRegulateSet && e.id == signalId);
        if (matchCtrl || matchSet) {
            emit dataChanged(index(i, ColumnValue), index(i, ColumnTime));
        }
    }
}

void PointCheckModel::refreshQuality()
{
    if (!m_entries.isEmpty()) {
        emit dataChanged(index(0, ColumnValue), index(m_entries.size() - 1, ColumnQuality));
    }
}

bool PointCheckModel::matchesCategory(EntryType type) const
{
    switch (m_categoryFilter) {
    case CategoryAll:
        return true;
    case CategoryAnalog:
        return type == EntryAnalog;
    case CategoryDigital:
        return type == EntryDigital;
    case CategoryPower:
        return type == EntryPower;
    case CategoryControl:
        return type == EntryControl;
    case CategoryRegulate:
        return type == EntryRegulateCtrl || type == EntryRegulateSet;
    }
    return true;
}

void PointCheckModel::rebuild()
{
    m_entries.clear();
    m_rowsBySource.clear();

    // 建立遥控/遥调关联反馈索引：CTRLSIGNALID -> 遥信源行 / 遥测源行，YSSIGNALID -> 遥测源行。
    QHash<qint64, int> yxByCtrlId;
    QHash<qint64, int> yxByEquipId;
    {
        const TableRows &digitals = m_store->table(TableKind::Digital);
        const int linkCtrlCol = columnIndex(TableKind::Digital, "LINKCTRLID");
        const int equipCol = columnIndex(TableKind::Digital, "EQUIPID");
        for (int row = 0; row < digitals.size(); ++row) {
            const qint64 ctrlId =
                linkCtrlCol >= 0 ? digitals.at(row).at(linkCtrlCol).toLongLong() : 0;
            if (ctrlId > 0 && !yxByCtrlId.contains(ctrlId)) {
                yxByCtrlId.insert(ctrlId, row);
            }
            const qint64 equipId = equipCol >= 0 ? digitals.at(row).at(equipCol).toLongLong() : 0;
            if (equipId > 0 && !yxByEquipId.contains(equipId)) {
                yxByEquipId.insert(equipId, row);
            }
        }
    }
    QHash<qint64, int> ycByCtrlId;
    QHash<qint64, int> ycByYsId;
    {
        const TableRows &analogs = m_store->table(TableKind::Analog);
        const int linkCtrlCol = columnIndex(TableKind::Analog, "LINKCTRLID");
        const int linkYsCol = columnIndex(TableKind::Analog, "LINKYSID");
        for (int row = 0; row < analogs.size(); ++row) {
            const qint64 ctrlId =
                linkCtrlCol >= 0 ? analogs.at(row).at(linkCtrlCol).toLongLong() : 0;
            if (ctrlId > 0 && !ycByCtrlId.contains(ctrlId)) {
                ycByCtrlId.insert(ctrlId, row);
            }
            const qint64 ysId = linkYsCol >= 0 ? analogs.at(row).at(linkYsCol).toLongLong() : 0;
            if (ysId > 0 && !ycByYsId.contains(ysId)) {
                ycByYsId.insert(ysId, row);
            }
        }
    }

    QVector<Entry> candidates;
    if (m_scopeMode == ScopeDispatch) {
        const realtime::CommissioningCatalog &cat = m_store->commissioningCatalog();
        QHash<qint64, int> spIndexById;
        for (int i = 0; i < cat.setpoints.size(); ++i) {
            spIndexById.insert(cat.setpoints.at(i).signalId, i);
        }
        const int ctrlTypeCol = columnIndex(TableKind::Control, "CONTROLTYPE");
        const int ctrlEquipCol = columnIndex(TableKind::Control, "EQUIPID");
        const int ctrlUnitCol = columnIndex(TableKind::Control, "UNITID");
        for (int i = 0; i < cat.dispatchPoints.size(); ++i) {
            const realtime::CatalogDispatchPoint &dp = cat.dispatchPoints.at(i);
            if (dp.ddNo != m_dispatchChannel) {
                continue;
            }
            Entry entry;
            entry.type = EntryAnalog;
            entry.sourceRow = -1;
            entry.unitId = 0;
            entry.id = dp.targetSignalId;
            entry.point = dp.ddSeqId;
            entry.secondaryPt = 0;
            entry.ddNo = dp.ddNo;
            entry.customName = dp.channelName;
            entry.linkedKind = 0;
            entry.linkedRow = -1;

            if (dp.targetKind == 1) {
                entry.type = EntryAnalog;
                entry.sourceRow = m_store->rowOf(TableKind::Analog, "YCSIGNALID", dp.targetSignalId);
                if (entry.sourceRow >= 0) {
                    entry.unitId = m_store->cellByName(TableKind::Analog, entry.sourceRow, "UNITID")
                                       .toLongLong();
                }
            } else if (dp.targetKind == 2) {
                entry.type = EntryDigital;
                entry.sourceRow = m_store->rowOf(TableKind::Digital, "YXSIGNALID", dp.targetSignalId);
                if (entry.sourceRow >= 0) {
                    entry.unitId =
                        m_store->cellByName(TableKind::Digital, entry.sourceRow, "UNITID")
                            .toLongLong();
                }
            } else if (dp.targetKind == 3) {
                entry.type = EntryPower;
                entry.sourceRow = m_store->rowOf(TableKind::Power, "YMSIGNALID", dp.targetSignalId);
                if (entry.sourceRow >= 0) {
                    entry.unitId =
                        m_store->cellByName(TableKind::Power, entry.sourceRow, "UNITID")
                            .toLongLong();
                }
            } else if (dp.targetKind == 4) {
                entry.sourceRow =
                    m_store->rowOf(TableKind::Control, "CTRLSIGNALID", dp.targetSignalId);
                if (entry.sourceRow >= 0) {
                    const TableRows &ctrlRows = m_store->table(TableKind::Control);
                    const qint64 ctype =
                        ctrlTypeCol >= 0 ? ctrlRows.at(entry.sourceRow).at(ctrlTypeCol).toLongLong()
                                         : 0;
                    const qint64 equipId =
                        ctrlEquipCol >= 0
                            ? ctrlRows.at(entry.sourceRow).at(ctrlEquipCol).toLongLong()
                            : 0;
                    entry.unitId =
                        ctrlUnitCol >= 0 ? ctrlRows.at(entry.sourceRow).at(ctrlUnitCol).toLongLong()
                                         : 0;
                    entry.type = isRegulatingControlType(ctype) ? EntryRegulateCtrl : EntryControl;
                    if (entry.type == EntryRegulateCtrl && ycByCtrlId.contains(entry.id)) {
                        entry.linkedKind = 1;
                        entry.linkedRow = ycByCtrlId.value(entry.id);
                    } else if (entry.type == EntryControl) {
                        if (yxByCtrlId.contains(entry.id)) {
                            entry.linkedKind = 2;
                            entry.linkedRow = yxByCtrlId.value(entry.id);
                        } else if (equipId > 0 && yxByEquipId.contains(equipId)) {
                            entry.linkedKind = 2;
                            entry.linkedRow = yxByEquipId.value(equipId);
                        }
                    }
                }
            } else if (dp.targetKind == 5) {
                entry.type = EntryRegulateSet;
                entry.sourceRow = spIndexById.value(dp.targetSignalId, -1);
                if (entry.sourceRow >= 0) {
                    const realtime::CatalogSetpoint &sp = cat.setpoints.at(entry.sourceRow);
                    entry.unitId = sp.unitId;
                    const qint64 ycId = sp.linkedYcId > 0 ? sp.linkedYcId : ycByYsId.value(sp.signalId, 0);
                    if (ycId > 0) {
                        const int ycRow = m_store->rowOf(TableKind::Analog, "YCSIGNALID", ycId);
                        if (ycRow >= 0) {
                            entry.linkedKind = 1;
                            entry.linkedRow = ycRow;
                        }
                    }
                }
            }
            if (entry.sourceRow >= 0) {
                candidates.append(entry);
            }
        }
        std::stable_sort(candidates.begin(), candidates.end(), [](const Entry &a, const Entry &b) {
            const int ra = categoryRank(static_cast<int>(a.type));
            const int rb = categoryRank(static_cast<int>(b.type));
            if (ra != rb) {
                return ra < rb;
            }
            return a.point < b.point;
        });
    } else {
        const QList<qint64> targetUnits =
            m_scopeMode == ScopeAllDevices ? devices() : (QList<qint64>() << m_device);
        const TableKind monKinds[] = {TableKind::Analog, TableKind::Digital, TableKind::Power};
        const EntryType monTypes[] = {EntryAnalog, EntryDigital, EntryPower};
        const char *monIds[] = {"YCSIGNALID", "YXSIGNALID", "YMSIGNALID"};

        for (int u = 0; u < targetUnits.size(); ++u) {
            const qint64 targetUnit = targetUnits.at(u);
            for (int k = 0; k < 3; ++k) {
                const TableKind kind = monKinds[k];
                const int unitCol = columnIndex(kind, "UNITID");
                const int idCol = columnIndex(kind, monIds[k]);
                const int ptCol = columnIndex(kind, "POINTID");
                const TableRows &rows = m_store->table(kind);
                QVector<Entry> part;
                for (int row = 0; row < rows.size(); ++row) {
                    if (rows.at(row).at(unitCol).toLongLong() != targetUnit) {
                        continue;
                    }
                    Entry entry;
                    entry.type = monTypes[k];
                    entry.sourceRow = row;
                    entry.unitId = targetUnit;
                    entry.id = rows.at(row).at(idCol).toLongLong();
                    entry.point = rows.at(row).at(ptCol).toLongLong();
                    entry.secondaryPt = 0;
                    entry.ddNo = 0;
                    entry.linkedKind = 0;
                    entry.linkedRow = -1;
                    part.append(entry);
                }
                std::stable_sort(part.begin(), part.end(), [](const Entry &a, const Entry &b) {
                    return a.point < b.point;
                });
                candidates += part;
            }

            // 遥控（EntryControl）与 RTCONTROL 中的设点/步调节遥调（EntryRegulateCtrl）
            QVector<Entry> ctrlPart;
            QVector<Entry> regPart;
            {
                const TableRows &ctrlRows = m_store->table(TableKind::Control);
                const int unitCol = columnIndex(TableKind::Control, "UNITID");
                const int idCol = columnIndex(TableKind::Control, "CTRLSIGNALID");
                const int closePtCol = columnIndex(TableKind::Control, "CLOSEPOINTID");
                const int tripPtCol = columnIndex(TableKind::Control, "TRIPPOINTID");
                const int typeCol = columnIndex(TableKind::Control, "CONTROLTYPE");
                const int equipCol = columnIndex(TableKind::Control, "EQUIPID");
                for (int row = 0; row < ctrlRows.size(); ++row) {
                    if (ctrlRows.at(row).at(unitCol).toLongLong() != targetUnit) {
                        continue;
                    }
                    const qint64 ctype = ctrlRows.at(row).at(typeCol).toLongLong();
                    const qint64 equipId =
                        equipCol >= 0 ? ctrlRows.at(row).at(equipCol).toLongLong() : 0;
                    Entry entry;
                    entry.type = isRegulatingControlType(ctype) ? EntryRegulateCtrl : EntryControl;
                    entry.sourceRow = row;
                    entry.unitId = targetUnit;
                    entry.id = ctrlRows.at(row).at(idCol).toLongLong();
                    entry.point = ctrlRows.at(row).at(closePtCol).toLongLong();
                    entry.secondaryPt =
                        tripPtCol >= 0 ? ctrlRows.at(row).at(tripPtCol).toLongLong() : 0;
                    entry.ddNo = 0;
                    entry.linkedKind = 0;
                    entry.linkedRow = -1;
                    if (entry.type == EntryRegulateCtrl) {
                        if (ycByCtrlId.contains(entry.id)) {
                            entry.linkedKind = 1;
                            entry.linkedRow = ycByCtrlId.value(entry.id);
                        }
                        regPart.append(entry);
                    } else {
                        if (yxByCtrlId.contains(entry.id)) {
                            entry.linkedKind = 2;
                            entry.linkedRow = yxByCtrlId.value(entry.id);
                        } else if (equipId > 0 && yxByEquipId.contains(equipId)) {
                            entry.linkedKind = 2;
                            entry.linkedRow = yxByEquipId.value(equipId);
                        }
                        ctrlPart.append(entry);
                    }
                }
            }
            // ARPSET 遥设点并入遥调分类
            {
                const QVector<realtime::CatalogSetpoint> &sps =
                    m_store->commissioningCatalog().setpoints;
                for (int i = 0; i < sps.size(); ++i) {
                    const realtime::CatalogSetpoint &sp = sps.at(i);
                    if (sp.unitId != targetUnit) {
                        continue;
                    }
                    Entry entry;
                    entry.type = EntryRegulateSet;
                    entry.sourceRow = i;
                    entry.unitId = targetUnit;
                    entry.id = sp.signalId;
                    entry.point = sp.pointId > 0 ? sp.pointId : sp.seqInNode;
                    entry.secondaryPt = 0;
                    entry.ddNo = 0;
                    entry.linkedKind = 0;
                    entry.linkedRow = -1;
                    const qint64 ycId =
                        sp.linkedYcId > 0 ? sp.linkedYcId : ycByYsId.value(sp.signalId, 0);
                    if (ycId > 0) {
                        const int ycRow = m_store->rowOf(TableKind::Analog, "YCSIGNALID", ycId);
                        if (ycRow >= 0) {
                            entry.linkedKind = 1;
                            entry.linkedRow = ycRow;
                        }
                    }
                    regPart.append(entry);
                }
            }
            std::stable_sort(ctrlPart.begin(), ctrlPart.end(), [](const Entry &a, const Entry &b) {
                return a.point < b.point;
            });
            std::stable_sort(regPart.begin(), regPart.end(), [](const Entry &a, const Entry &b) {
                return a.point < b.point;
            });
            candidates += ctrlPart;
            candidates += regPart;
        }
    }

    for (int i = 0; i < candidates.size(); ++i) {
        const Entry &entry = candidates.at(i);
        if (!matchesCategory(entry.type)) {
            continue;
        }
        if (m_doneFilter == DoneUnchecked && isDone(entry)) {
            continue;
        }
        if (m_doneFilter == DoneChecked && !isDone(entry)) {
            continue;
        }
        const int idx = m_entries.size();
        m_entries.append(entry);
        if (entry.type == EntryAnalog) {
            m_rowsBySource[rowKey(static_cast<int>(TableKind::Analog), entry.sourceRow)].append(idx);
        } else if (entry.type == EntryDigital) {
            m_rowsBySource[rowKey(static_cast<int>(TableKind::Digital), entry.sourceRow)].append(idx);
        } else if (entry.type == EntryPower) {
            m_rowsBySource[rowKey(static_cast<int>(TableKind::Power), entry.sourceRow)].append(idx);
        } else if (entry.linkedKind == 1 && entry.linkedRow >= 0) {
            m_rowsBySource[rowKey(static_cast<int>(TableKind::Analog), entry.linkedRow)].append(idx);
        } else if (entry.linkedKind == 2 && entry.linkedRow >= 0) {
            m_rowsBySource[rowKey(static_cast<int>(TableKind::Digital), entry.linkedRow)].append(idx);
        }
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
        if (role == Qt::DisplayRole || role == Qt::ToolTipRole) {
            return isDone(entry) ? tr("已对") : tr("未对");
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
    if ((role == Qt::ForegroundRole || role == Qt::BackgroundRole)
        && (index.column() == ColumnValue || index.column() == ColumnQuality)) {
        TableKind monKind = TableKind::Analog;
        int srcRow = -1;
        if (rowTarget(index.row(), &monKind, &srcRow)) {
            RealtimeTableModel *table = tableOf(monKind);
            const char *colName = index.column() == ColumnValue ? "REALVALUE" : "STATUS";
            return table->data(table->index(srcRow, columnIndex(monKind, colName)), role);
        }
    }
    if (role == Qt::TextAlignmentRole) {
        const bool right = index.column() == ColumnPoint || index.column() == ColumnValue;
        return int((right ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    }
    return QVariant();
}

QString PointCheckModel::text(int row, int column) const
{
    const Entry &entry = m_entries.at(row);
    switch (column) {
    case ColumnKind:
        return kindTitle(entry.type);
    case ColumnPoint:
        if (m_scopeMode != ScopeDispatch && entry.type == EntryControl && entry.secondaryPt > 0
            && entry.secondaryPt != entry.point) {
            return QStringLiteral("%1/%2").arg(entry.point).arg(entry.secondaryPt);
        }
        return QString::number(entry.point);
    case ColumnName: {
        QString baseName;
        if (entry.type == EntryAnalog) {
            baseName = m_store->cellByName(TableKind::Analog, entry.sourceRow, "YCSIGNALNAME")
                           .toString();
        } else if (entry.type == EntryDigital) {
            baseName = m_store->cellByName(TableKind::Digital, entry.sourceRow, "YXSIGNALNAME")
                           .toString();
        } else if (entry.type == EntryPower) {
            baseName =
                m_store->cellByName(TableKind::Power, entry.sourceRow, "YMSIGNALNAME").toString();
        } else if (entry.type == EntryControl || entry.type == EntryRegulateCtrl) {
            baseName =
                m_store->cellByName(TableKind::Control, entry.sourceRow, "CTRLSIGNALNAME")
                    .toString();
        } else if (entry.type == EntryRegulateSet) {
            const QVector<realtime::CatalogSetpoint> &sps =
                m_store->commissioningCatalog().setpoints;
            if (entry.sourceRow >= 0 && entry.sourceRow < sps.size()) {
                baseName = sps.at(entry.sourceRow).signalName;
            }
        }
        if (m_scopeMode == ScopeDispatch && !entry.customName.isEmpty()
            && entry.customName != baseName) {
            return baseName.isEmpty() ? entry.customName
                                      : tr("%1（%2）").arg(entry.customName, baseName);
        }
        if (m_scopeMode == ScopeAllDevices) {
            return tr("[%1] %2").arg(deviceTitle(entry.unitId), baseName);
        }
        return baseName;
    }
    case ColumnValue: {
        TableKind monKind = TableKind::Analog;
        int srcRow = -1;
        if (rowTarget(row, &monKind, &srcRow)) {
            RealtimeTableModel *table = tableOf(monKind);
            return table->data(table->index(srcRow, columnIndex(monKind, "REALVALUE")),
                               Qt::DisplayRole)
                .toString();
        }
        return controlValueText(entry);
    }
    case ColumnQuality: {
        TableKind monKind = TableKind::Analog;
        int srcRow = -1;
        if (rowTarget(row, &monKind, &srcRow)) {
            RealtimeTableModel *table = tableOf(monKind);
            return table->data(table->index(srcRow, columnIndex(monKind, "STATUS")),
                               Qt::DisplayRole)
                .toString();
        }
        return controlQualityTitle(entry);
    }
    case ColumnTime: {
        TableKind monKind = TableKind::Analog;
        int srcRow = -1;
        if (rowTarget(row, &monKind, &srcRow)) {
            RealtimeTableModel *table = tableOf(monKind);
            return table->data(table->index(srcRow, columnIndex(monKind, "CURRENTTIMETAG")),
                               Qt::DisplayRole)
                .toString();
        }
        return controlTimeText(entry);
    }
    case ColumnNote:
        return m_settings->value(settingsKey(entry, "note")).toString();
    default:
        break;
    }
    return QString();
}

QString PointCheckModel::controlQualityTitle(const Entry &entry) const
{
    if (entry.type == EntryRegulateSet) {
        return tr("遥设设定");
    }
    const qint64 ctype =
        m_store->cellByName(TableKind::Control, entry.sourceRow, "CONTROLTYPE").toLongLong();
    switch (ctype) {
    case 0:
        return tr("单点遥控");
    case 1:
        return tr("双点遥控");
    case 2:
        return tr("线圈遥控");
    case 3:
        return tr("寄存器控制");
    case 4:
        return tr("归一化设点");
    case 5:
        return tr("标度化设点");
    case 6:
        return tr("浮点设点");
    case 7:
        return tr("升降步调");
    default:
        return tr("控制类型 %1").arg(ctype);
    }
}

QString PointCheckModel::controlValueText(const Entry &entry) const
{
    const int targetKind = (entry.type == EntryRegulateSet) ? 1 : 0;
    const QPair<int, qint64> fbKey(targetKind, entry.id);
    const QString fbText = m_controlFeedback.value(fbKey).text;

    QString liveRef;
    if (entry.linkedKind == 2 && entry.linkedRow >= 0) {
        RealtimeTableModel *yxTable = tableOf(TableKind::Digital);
        const QString pos =
            yxTable->data(yxTable->index(entry.linkedRow, columnIndex(TableKind::Digital, "REALVALUE")),
                          Qt::DisplayRole)
                .toString();
        if (!pos.isEmpty()) {
            liveRef = tr("位置：%1").arg(pos);
        }
    } else if (entry.linkedKind == 1 && entry.linkedRow >= 0) {
        RealtimeTableModel *ycTable = tableOf(TableKind::Analog);
        const QString val =
            ycTable->data(ycTable->index(entry.linkedRow, columnIndex(TableKind::Analog, "REALVALUE")),
                          Qt::DisplayRole)
                .toString();
        if (!val.isEmpty()) {
            liveRef = tr("反馈：%1").arg(val);
        }
    } else if (entry.type == EntryRegulateCtrl) {
        const double sv =
            m_store->cellByName(TableKind::Control, entry.sourceRow, "SETTINGVALUE").toDouble();
        if (sv != 0.0) {
            liveRef = tr("设定：%1").arg(sv);
        }
    }

    if (!fbText.isEmpty() && !liveRef.isEmpty()) {
        return tr("%1（%2）").arg(fbText, liveRef);
    }
    if (!fbText.isEmpty()) {
        return fbText;
    }
    if (!liveRef.isEmpty()) {
        return liveRef;
    }
    return entry.type == EntryControl ? tr("待试控") : tr("待试调");
}

QString PointCheckModel::controlTimeText(const Entry &entry) const
{
    const int targetKind = (entry.type == EntryRegulateSet) ? 1 : 0;
    const ControlFeedback fb = m_controlFeedback.value(qMakePair(targetKind, entry.id));
    if (fb.when.isValid()) {
        return fb.when.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    }
    if (entry.linkedKind == 2 && entry.linkedRow >= 0) {
        RealtimeTableModel *yxTable = tableOf(TableKind::Digital);
        return yxTable
            ->data(yxTable->index(entry.linkedRow,
                                  columnIndex(TableKind::Digital, "CURRENTTIMETAG")),
                   Qt::DisplayRole)
            .toString();
    }
    if (entry.linkedKind == 1 && entry.linkedRow >= 0) {
        RealtimeTableModel *ycTable = tableOf(TableKind::Analog);
        return ycTable
            ->data(ycTable->index(entry.linkedRow,
                                  columnIndex(TableKind::Analog, "CURRENTTIMETAG")),
                   Qt::DisplayRole)
            .toString();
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
        m_settings->sync();
        if (m_doneFilter != DoneAll) {
            beginResetModel();
            rebuild();
            endResetModel();
            emit progressChanged();
            return true;
        }
    } else if (index.column() == ColumnNote && role == Qt::EditRole) {
        const QString note = value.toString().trimmed();
        if (note.isEmpty()) {
            m_settings->remove(settingsKey(entry, "note"));
        } else {
            m_settings->setValue(settingsKey(entry, "note"), note);
        }
        m_settings->sync();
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
    if (role == Qt::UserRole) {
        return section == ColumnQuality ? QVariant(QStringLiteral("STATUS")) : QVariant();
    }
    if (role != Qt::DisplayRole && role != Qt::ToolTipRole) {
        return QVariant();
    }
    switch (section) {
    case ColumnKind:
        return tr("类别");
    case ColumnPoint:
        return m_scopeMode == ScopeDispatch ? tr("转发点号") : tr("点号");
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
    header << (m_scopeMode == ScopeDispatch ? tr("调度通道") : tr("装置"));
    for (int column = 0; column < ColumnCount; ++column) {
        if (column == ColumnPoint && m_scopeMode != ScopeDispatch) {
            header << tr("点号");
        } else {
            header << headerData(column, Qt::Horizontal).toString();
        }
    }
    lines << header.join(QLatin1Char(','));
    for (int row = 0; row < m_entries.size(); ++row) {
        const Entry &entry = m_entries.at(row);
        const QString owner = m_scopeMode == ScopeDispatch ? dispatchChannelTitle(entry.ddNo)
                                                           : deviceTitle(entry.unitId);
        QStringList fields;
        fields << arp::ui::csvField(owner);
        for (int column = 0; column < ColumnCount; ++column) {
            if (column == ColumnDone) {
                fields << (isDone(entry) ? tr("是") : tr("否"));
            } else {
                fields << arp::ui::csvField(text(row, column));
            }
        }
        lines << fields.join(QLatin1Char(','));
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error != 0) {
            *error = tr("文件写不进去：%1").arg(file.errorString());
        }
        return false;
    }
    const QByteArray bytes =
        QByteArray("\xEF\xBB\xBF")
        + (lines.join(QStringLiteral("\r\n")) + QStringLiteral("\r\n")).toUtf8();
    if (file.write(bytes) != bytes.size()) {
        if (error != 0) {
            *error = tr("文件没有写完：%1").arg(file.errorString());
        }
        return false;
    }
    return true;
}

void PointCheckModel::onRowUpdated(int tableKind, int row)
{
    const QHash<qint64, QVector<int> >::const_iterator it =
        m_rowsBySource.constFind(rowKey(tableKind, row));
    if (it == m_rowsBySource.constEnd()) {
        return;
    }
    const QVector<int> &rows = it.value();
    for (int i = 0; i < rows.size(); ++i) {
        emit dataChanged(index(rows.at(i), ColumnName), index(rows.at(i), ColumnTime));
    }
}

void PointCheckModel::onTableAboutToReset(int tableKind)
{
    if (!isTrackedTableKind(tableKind)) {
        return;
    }
    if (m_resetting++ == 0) {
        beginResetModel();
    }
}

void PointCheckModel::onTableReset(int tableKind)
{
    if (!isTrackedTableKind(tableKind) || m_resetting == 0 || --m_resetting != 0) {
        return;
    }
    const QList<qint64> units = devices();
    if (!units.contains(m_device) || (m_device <= 0 && !units.isEmpty() && units.first() > 0)) {
        m_device = units.isEmpty() ? 0 : units.first();
    }
    const QList<qint64> channels = dispatchChannels();
    if (!channels.contains(m_dispatchChannel)) {
        m_dispatchChannel = channels.isEmpty() ? 0 : channels.first();
    }
    rebuild();
    endResetModel();
    emit devicesChanged();
    emit progressChanged();
}

void PointCheckModel::onCommissioningReset()
{
    if (m_resetting > 0) {
        return;
    }
    beginResetModel();
    const QList<qint64> units = devices();
    if (!units.contains(m_device)) {
        m_device = units.isEmpty() ? 0 : units.first();
    }
    const QList<qint64> channels = dispatchChannels();
    if (!channels.contains(m_dispatchChannel)) {
        m_dispatchChannel = channels.isEmpty() ? 0 : channels.first();
    }
    rebuild();
    endResetModel();
    emit devicesChanged();
    emit progressChanged();
}

QString PointCheckModel::kindTitle(EntryType type) const
{
    switch (type) {
    case EntryAnalog:
        return tr("遥测");
    case EntryDigital:
        return tr("遥信");
    case EntryPower:
        return tr("遥脉");
    case EntryControl:
        return tr("遥控");
    case EntryRegulateCtrl:
    case EntryRegulateSet:
        return tr("遥调");
    }
    return QString();
}

QString PointCheckModel::settingsKey(const Entry &entry, const char *name) const
{
    if (m_scopeMode == ScopeDispatch && entry.ddNo > 0) {
        return QStringLiteral("%1_dispatch/%2/%3_%4/%5")
            .arg(m_group)
            .arg(entry.ddNo)
            .arg(static_cast<int>(entry.type))
            .arg(entry.point)
            .arg(QString::fromLatin1(name));
    }
    return QStringLiteral("%1/%2/%3/%4")
        .arg(m_group)
        .arg(static_cast<int>(entry.type))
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
