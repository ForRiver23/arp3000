#include "arp_canvas/layer_list_model.h"

#include "arp_canvas/canvas_document.h"

#include <QUuid>

namespace arp {
namespace canvas {

LayerListModel::LayerListModel(QObject *parent) : QAbstractListModel(parent), document_(0) {}

void LayerListModel::setDocument(CanvasDocument *document)
{
    beginResetModel();
    document_ = document;
    endResetModel();
}

int LayerListModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid() || document_ == 0) {
        return 0;
    }
    return document_->sceneData().layers().size();
}

QVariant LayerListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || document_ == 0) {
        return QVariant();
    }
    const QList<CanvasLayer> &layers = document_->sceneData().layers();
    if (index.row() < 0 || index.row() >= layers.size()) {
        return QVariant();
    }
    const CanvasLayer &layer = layers.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
    case LayerNameRole:
        return layer.name;
    case LayerIdRole:
        return layer.id;
    case LayerVisibleRole:
        return layer.visible;
    case LayerLockedRole:
        return layer.locked;
    case LayerZOrderRole:
        return layer.zOrder;
    default:
        break;
    }
    return QVariant();
}

bool LayerListModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (!index.isValid() || document_ == 0) {
        return false;
    }
    QList<CanvasLayer> &layers = document_->sceneData().layers();
    if (index.row() < 0 || index.row() >= layers.size()) {
        return false;
    }
    CanvasLayer &layer = layers[index.row()];
    if (role == LayerVisibleRole) {
        layer.visible = value.toBool();
        emit dataChanged(index, index);
        return true;
    }
    if (role == LayerNameRole || role == Qt::EditRole) {
        layer.name = value.toString();
        emit dataChanged(index, index);
        return true;
    }
    return false;
}

Qt::ItemFlags LayerListModel::flags(const QModelIndex &index) const
{
    Qt::ItemFlags f = QAbstractListModel::flags(index);
    if (index.isValid()) {
        f |= Qt::ItemIsEditable;
    }
    return f;
}

void LayerListModel::refresh()
{
    beginResetModel();
    endResetModel();
}

void LayerListModel::addLayer()
{
    if (document_ == 0) {
        return;
    }
    CanvasLayer layer;
    layer.id = QUuid::createUuid().toString();
    layer.name = tr("New Layer");
    layer.visible = true;
    layer.locked = false;
    layer.zOrder = document_->sceneData().layers().size();
    const int row = document_->sceneData().layers().size();
    beginInsertRows(QModelIndex(), row, row);
    document_->sceneData().layers().append(layer);
    endInsertRows();
}

void LayerListModel::removeSelectedLayer(int row)
{
    if (document_ == 0) {
        return;
    }
    QList<CanvasLayer> &layers = document_->sceneData().layers();
    if (row < 0 || row >= layers.size() || layers.size() <= 1) {
        return;
    }
    beginRemoveRows(QModelIndex(), row, row);
    layers.removeAt(row);
    endRemoveRows();
}

} // namespace canvas
} // namespace arp
