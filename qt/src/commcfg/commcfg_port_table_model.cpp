#include "commcfg_port_table_model.h"
#include "commcfg_field_names.h"

namespace arp {
namespace commcfg {

enum PortColumn {
    ColPortName = 0,
    ColPortType,
    ColProtocol,
    ColParaNetPort,
    ColParaNetAddr,
    ColParaNetAddrB,
    ColParaNetMask,
    ColParaNetGate,
    ColBoundNet,
    ColMainSlave,
    ColIfUseFloatIp,
    ColPortInSectId,
    ColSlavePortInSectId,
    ColIfOpened,
    ColCount
};

CommCfgPortTableModel::CommCfgPortTableModel(QObject *parent)
    : QAbstractTableModel(parent),
      m_snapshot(0)
{
}

void CommCfgPortTableModel::setSnapshot(const CommCfgSnapshot *snapshot)
{
    beginResetModel();
    m_snapshot = snapshot;
    m_rows.clear();
    if (m_snapshot) {
        m_rows = m_snapshot->commPorts;
    }
    endResetModel();
}

int CommCfgPortTableModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return m_rows.size();
}

int CommCfgPortTableModel::columnCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return ColCount;
}

QString CommCfgPortTableModel::protocolNameById(int protocolId) const
{
    if (!m_snapshot) {
        return QString();
    }
    for (int i = 0; i < m_snapshot->protocols.size(); ++i) {
        if (m_snapshot->protocols.at(i).protocolId == protocolId) {
            return m_snapshot->protocols.at(i).protocolName;
        }
    }
    for (int j = 0; j < m_snapshot->stdProtocols.size(); ++j) {
        if (m_snapshot->stdProtocols.at(j).protocolId == protocolId) {
            return m_snapshot->stdProtocols.at(j).protocolName;
        }
    }
    return QString::number(protocolId);
}

int CommCfgPortTableModel::protocolIdByName(const QString &name) const
{
    if (!m_snapshot) {
        return 0;
    }
    for (int i = 0; i < m_snapshot->protocols.size(); ++i) {
        if (m_snapshot->protocols.at(i).protocolName == name) {
            return m_snapshot->protocols.at(i).protocolId;
        }
    }
    for (int j = 0; j < m_snapshot->stdProtocols.size(); ++j) {
        if (m_snapshot->stdProtocols.at(j).protocolName == name) {
            return m_snapshot->stdProtocols.at(j).protocolId;
        }
    }
    return 0;
}

QVariant CommCfgPortTableModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size()) {
        return QVariant();
    }
    const CfgCommPortRow &row = m_rows.at(index.row());

    if (role == Qt::DisplayRole || role == Qt::EditRole) {
        switch (index.column()) {
        case ColPortName:
            return row.portName;
        case ColPortType:
            return row.portType;
        case ColProtocol:
            return protocolNameById(row.portProtocolId);
        case ColParaNetPort:
            return row.paraNetPort;
        case ColParaNetAddr:
        case ColParaNetAddrB:
        case ColParaNetMask:
        case ColParaNetGate:
            if (role == Qt::DisplayRole) {
                return tr("未设置");
            }
            return QString();
        case ColBoundNet:
            if (role == Qt::DisplayRole) {
                return row.boundNet == 0 ? tr("A网") : tr("B网");
            }
            return row.boundNet;
        case ColMainSlave:
            if (role == Qt::DisplayRole) {
                return row.mainSlave != 0 ? tr("主") : tr("备");
            }
            return row.mainSlave;
        case ColIfUseFloatIp:
            if (role == Qt::DisplayRole) {
                return row.ifUseFloatIp != 0 ? tr("是") : tr("否");
            }
            return row.ifUseFloatIp;
        case ColPortInSectId:
            return row.portInSectId;
        case ColSlavePortInSectId:
            return row.slavePortInSectId;
        case ColIfOpened:
            if (role == Qt::DisplayRole) {
                return row.ifOpened != 0 ? tr("开") : tr("关");
            }
            return row.ifOpened;
        default:
            break;
        }
    }
    return QVariant();
}

QVariant CommCfgPortTableModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal) {
        return QVariant();
    }
    if (role == CommCfgColumnKeyRole) {
        switch (section) {
        case ColPortName:
            return QString::fromLatin1(kCfgCommPortPortName);
        case ColPortType:
            return QString::fromLatin1(kCfgCommPortPortType);
        case ColProtocol:
            return QString::fromLatin1(kCfgCommPortPortProtocolId);
        case ColParaNetPort:
            return QString::fromLatin1(kCfgCommPortParaNetPort);
        case ColParaNetAddr:
            return QString::fromLatin1(kCfgCommPortParaNetAddr);
        case ColParaNetAddrB:
            return QString::fromLatin1(kCfgCommPortParaNetAddrB);
        case ColParaNetMask:
            return QString::fromLatin1(kCfgCommPortParaNetMask);
        case ColParaNetGate:
            return QString::fromLatin1(kCfgCommPortParaNetGate);
        case ColBoundNet:
            return QString::fromLatin1(kCfgCommPortBoundNet);
        case ColMainSlave:
            return QString::fromLatin1(kCfgCommPortMainSlave);
        case ColIfUseFloatIp:
            return QString::fromLatin1(kCfgCommPortIfUseFloatIp);
        case ColPortInSectId:
            return QString::fromLatin1(kCfgCommPortPortInSectId);
        case ColSlavePortInSectId:
            return QString::fromLatin1(kCfgCommPortSlavePortInSectId);
        case ColIfOpened:
            return QString::fromLatin1(kCfgCommPortIfOpened);
        default:
            break;
        }
        return QVariant();
    }
    if (role != Qt::DisplayRole && role != Qt::ToolTipRole) {
        return QVariant();
    }
    switch (section) {
    case ColPortName:
        return tr("端口名");
    case ColPortType:
        return tr("类型");
    case ColProtocol:
        return tr("规约");
    case ColParaNetPort:
        return tr("端口");
    case ColParaNetAddr:
        return tr("地址");
    case ColParaNetAddrB:
        return tr("备用地址");
    case ColParaNetMask:
        return tr("掩码");
    case ColParaNetGate:
        return tr("网关");
    case ColBoundNet:
        return tr("绑定网");
    case ColMainSlave:
        return tr("主备");
    case ColIfUseFloatIp:
        return tr("浮动地址");
    case ColPortInSectId:
        return tr("区段");
    case ColSlavePortInSectId:
        return tr("备区段");
    case ColIfOpened:
        return tr("打开");
    default:
        break;
    }
    return QVariant();
}

Qt::ItemFlags CommCfgPortTableModel::flags(const QModelIndex &index) const
{
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    Qt::ItemFlags f = Qt::ItemIsSelectable | Qt::ItemIsEnabled;
    const int col = index.column();
    if (col == ColPortName || col == ColPortType) {
        return f;
    }
    if (col == ColParaNetAddr || col == ColParaNetAddrB || col == ColParaNetMask
        || col == ColParaNetGate) {
        return f;
    }
    f |= Qt::ItemIsEditable;
    return f;
}

bool CommCfgPortTableModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (!index.isValid() || role != Qt::EditRole || index.row() >= m_rows.size()) {
        return false;
    }

    CfgCommPortRow &row = m_rows[index.row()];
    switch (index.column()) {
    case ColProtocol: {
        const int pid = protocolIdByName(value.toString());
        if (pid == 0) {
            return false;
        }
        row.portProtocolId = pid;
        break;
    }
    case ColParaNetPort:
        row.paraNetPort = value.toInt();
        break;
    case ColBoundNet:
        row.boundNet = value.toInt();
        break;
    case ColMainSlave:
        row.mainSlave = value.toInt();
        break;
    case ColIfUseFloatIp:
        row.ifUseFloatIp = value.toInt();
        break;
    case ColPortInSectId:
        row.portInSectId = value.toInt();
        break;
    case ColSlavePortInSectId:
        row.slavePortInSectId = value.toInt();
        break;
    case ColIfOpened:
        row.ifOpened = value.toInt();
        break;
    default:
        return false;
    }

    emit dataChanged(index, index);
    return true;
}

QStringList CommCfgPortTableModel::protocolOptions() const
{
    QStringList list;
    if (!m_snapshot) {
        return list;
    }
    for (int i = 0; i < m_snapshot->protocols.size(); ++i) {
        list.append(m_snapshot->protocols.at(i).protocolName);
    }
    return list;
}

QStringList CommCfgPortTableModel::portModelNameOptions() const
{
    QStringList list;
    if (!m_snapshot) {
        return list;
    }
    for (int i = 0; i < m_snapshot->portModels.size(); ++i) {
        list.append(m_snapshot->portModels.at(i).portName);
    }
    return list;
}

int CommCfgPortTableModel::protocolColumnIndex() const
{
    return ColProtocol;
}

} // namespace commcfg
} // namespace arp
