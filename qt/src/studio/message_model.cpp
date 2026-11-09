#include "message_model.h"

#include "store.h"
#include "textutil.h"

MessageModel::MessageModel(StudioStore* store, QObject* parent)
    : QAbstractTableModel(parent),
      m_store(store) {}

void MessageModel::refresh() {
    beginResetModel();
    endResetModel();
}

int MessageModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid() || m_store == nullptr) {
        return 0;
    }
    return m_store->messages().size();
}

int MessageModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return 6;
}

QVariant MessageModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || role != Qt::DisplayRole || m_store == nullptr) {
        return QVariant();
    }
    const QVector<MessageRecord>& rows = m_store->messages();
    if (index.row() < 0 || index.row() >= rows.size()) {
        return QVariant();
    }
    const MessageRecord& message = rows.at(index.row());
    if (index.column() == 0) {
        return message.timeText;
    }
    if (index.column() == 1) {
        return message.direction;
    }
    if (index.column() == 2) {
        return message.moduleName;
    }
    if (index.column() == 3) {
        return message.netName;
    }
    if (index.column() == 4) {
        return message.category;
    }
    if (index.column() == 5) {
        return message.hexText;
    }
    return QVariant();
}

QVariant MessageModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (role != Qt::DisplayRole || orientation != Qt::Horizontal) {
        return QVariant();
    }
    if (section == 0) {
        return zh("时间");
    }
    if (section == 1) {
        return zh("方向");
    }
    if (section == 2) {
        return zh("模块");
    }
    if (section == 3) {
        return zh("A/B 网");
    }
    if (section == 4) {
        return zh("报文类别");
    }
    if (section == 5) {
        return zh("十六进制原文");
    }
    return QVariant();
}

Qt::ItemFlags MessageModel::flags(const QModelIndex& index) const {
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
}
