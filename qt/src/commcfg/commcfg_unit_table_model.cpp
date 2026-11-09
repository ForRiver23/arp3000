#include "commcfg_unit_table_model.h"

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
                return tr("占位");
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
    if (role != Qt::DisplayRole && role != Qt::ToolTipRole) {
        return QVariant();
    }
    switch (section) {
    case ColUnitName:
        return tr("UNITNAME");
    case ColDoubleNet:
        return tr("DOUBLENET");
    case ColIpA:
        return tr("IPA");
    case ColIpB:
        return tr("IPB");
    case ColPortA:
        return tr("PORTA");
    case ColPortB:
        return tr("PORTB");
    case ColMainPortInSectId:
        return tr("MAINPORTINSECTID");
    case ColSlavePortInSectId:
        return tr("SLAVEPORTINSECTID");
    case ColAChannelUsingYxId:
        return tr("ACHANNELUSINGYXID");
    case ColBChannelUsingYxId:
        return tr("BCHANNELUSINGYXID");
    case ColAYxId:
        return tr("AYXID");
    case ColBYxId:
        return tr("BYXID");
    case ColAYxStatus:
        return tr("AYXSTATUS");
    case ColBYxStauts:
        return tr("BYXSTAUTS");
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
