#include "commcfg_unit_table_model.h"
#include "commcfg_field_names.h"

namespace arp {
namespace commcfg {

enum UnitColumn {
    ColUnitName = 0,
    ColDoubleNet,
    ColIpA,
    ColIpB,
    ColPortA,
    ColPortB,
    ColMainPortInSectId,
    ColSlavePortInSectId,
    ColAChannelUsingYxId,
    ColBChannelUsingYxId,
    ColAYxId,
    ColBYxId,
    ColAYxStatus,
    ColBYxStauts,
    ColCount
};

CommCfgUnitTableModel::CommCfgUnitTableModel(QObject *parent)
    : QAbstractTableModel(parent),
      m_snapshot(0)
{
}

void CommCfgUnitTableModel::setSnapshot(const CommCfgSnapshot *snapshot)
{
    beginResetModel();
    m_snapshot = snapshot;
    m_rows.clear();
    if (m_snapshot) {
        m_rows = m_snapshot->units;
    }
    endResetModel();
}

int CommCfgUnitTableModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return m_rows.size();
}

int CommCfgUnitTableModel::columnCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return ColCount;
}

QVariant CommCfgUnitTableModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size()) {
        return QVariant();
    }
    const RtUnitInfoRow &row = m_rows.at(index.row());

    if (role == Qt::DisplayRole || role == Qt::EditRole) {
        switch (index.column()) {
        case ColUnitName:
            return row.unitName;
        case ColDoubleNet:
            if (role == Qt::DisplayRole) {
                return row.doubleNet != 0 ? tr("双网") : tr("单网");
            }
            return row.doubleNet;
        case ColIpA:
        case ColIpB:
            if (role == Qt::DisplayRole) {
                return tr("未设置");
            }
            return QString();
        case ColPortA:
            return row.portA;
        case ColPortB:
            return row.portB;
        case ColMainPortInSectId:
            return row.mainPortInSectId;
        case ColSlavePortInSectId:
            return row.slavePortInSectId;
        case ColAChannelUsingYxId:
            return row.aChannelUsingYxId;
        case ColBChannelUsingYxId:
            return row.bChannelUsingYxId;
        case ColAYxId:
            return row.aYxId;
        case ColBYxId:
            return row.bYxId;
        case ColAYxStatus:
            if (role == Qt::DisplayRole) {
                return row.aYxStatus != 0 ? tr("合") : tr("分");
            }
            return row.aYxStatus;
        case ColBYxStauts:
            if (role == Qt::DisplayRole) {
                return row.bYxStauts != 0 ? tr("合") : tr("分");
            }
            return row.bYxStauts;
        default:
            break;
        }
    }
    return QVariant();
}

QVariant CommCfgUnitTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal) {
        return QVariant();
    }
    if (role == CommCfgColumnKeyRole) {
        switch (section) {
        case ColUnitName:
            return QString::fromLatin1(kRtUnitInfoUnitName);
        case ColDoubleNet:
            return QString::fromLatin1(kRtUnitInfoDoubleNet);
        case ColIpA:
            return QString::fromLatin1(kRtUnitInfoIpA);
        case ColIpB:
            return QString::fromLatin1(kRtUnitInfoIpB);
        case ColPortA:
            return QString::fromLatin1(kRtUnitInfoPortA);
        case ColPortB:
            return QString::fromLatin1(kRtUnitInfoPortB);
        case ColMainPortInSectId:
            return QString::fromLatin1(kRtUnitInfoMainPortInSectId);
        case ColSlavePortInSectId:
            return QString::fromLatin1(kRtUnitInfoSlavePortInSectId);
        case ColAChannelUsingYxId:
            return QString::fromLatin1(kRtUnitInfoAChannelUsingYxId);
        case ColBChannelUsingYxId:
            return QString::fromLatin1(kRtUnitInfoBChannelUsingYxId);
        case ColAYxId:
            return QString::fromLatin1(kRtUnitInfoAYxId);
        case ColBYxId:
            return QString::fromLatin1(kRtUnitInfoBYxId);
        case ColAYxStatus:
            return QString::fromLatin1(kRtUnitInfoAYxStatus);
        case ColBYxStauts:
            return QString::fromLatin1(kRtUnitInfoBYxStauts);
        default:
            break;
        }
        return QVariant();
    }
    if (role != Qt::DisplayRole && role != Qt::ToolTipRole) {
        return QVariant();
    }
    switch (section) {
    case ColUnitName:
        return tr("装置名");
    case ColDoubleNet:
        return tr("双网");
    case ColIpA:
        return tr("A网地址");
    case ColIpB:
        return tr("B网地址");
    case ColPortA:
        return tr("A端口");
    case ColPortB:
        return tr("B端口");
    case ColMainPortInSectId:
        return tr("主区段");
    case ColSlavePortInSectId:
        return tr("备区段");
    case ColAChannelUsingYxId:
        return tr("A通道遥信");
    case ColBChannelUsingYxId:
        return tr("B通道遥信");
    case ColAYxId:
        return tr("A遥信");
    case ColBYxId:
        return tr("B遥信");
    case ColAYxStatus:
        return tr("A状态");
    case ColBYxStauts:
        return tr("B状态");
    default:
        break;
    }
    return QVariant();
}

Qt::ItemFlags CommCfgUnitTableModel::flags(const QModelIndex &index) const
{
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    Qt::ItemFlags f = Qt::ItemIsSelectable | Qt::ItemIsEnabled;
    const int col = index.column();
    if (col == ColUnitName || col == ColIpA || col == ColIpB) {
        return f;
    }
    f |= Qt::ItemIsEditable;
    return f;
}

bool CommCfgUnitTableModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (!index.isValid() || role != Qt::EditRole || index.row() >= m_rows.size()) {
        return false;
    }

    RtUnitInfoRow &row = m_rows[index.row()];
    switch (index.column()) {
    case ColDoubleNet:
        row.doubleNet = value.toInt();
        break;
    case ColPortA:
        row.portA = value.toInt();
        break;
    case ColPortB:
        row.portB = value.toInt();
        break;
    case ColMainPortInSectId:
        row.mainPortInSectId = value.toInt();
        break;
    case ColSlavePortInSectId:
        row.slavePortInSectId = value.toInt();
        break;
    case ColAChannelUsingYxId:
        row.aChannelUsingYxId = value.toInt();
        break;
    case ColBChannelUsingYxId:
        row.bChannelUsingYxId = value.toInt();
        break;
    case ColAYxId:
        row.aYxId = value.toInt();
        break;
    case ColBYxId:
        row.bYxId = value.toInt();
        break;
    case ColAYxStatus:
        row.aYxStatus = value.toInt();
        break;
    case ColBYxStauts:
        row.bYxStauts = value.toInt();
        break;
    default:
        return false;
    }

    emit dataChanged(index, index);
    return true;
}

} // namespace commcfg
} // namespace arp
