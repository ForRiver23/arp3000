#ifndef ARP_CANVAS_LAYER_LIST_MODEL_H
#define ARP_CANVAS_LAYER_LIST_MODEL_H

#include "arp/canvas/export.h"

#include "canvas_scene_data.h"

#include <QAbstractListModel>

namespace arp {
namespace canvas {

class CanvasDocument;

class ARP_CANVAS_EXPORT LayerListModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum LayerRoles {
        LayerIdRole = Qt::UserRole + 1,
        LayerNameRole,
        LayerVisibleRole,
        LayerLockedRole,
        LayerZOrderRole
    };

    explicit LayerListModel(QObject *parent = 0);

    void setDocument(CanvasDocument *document);
    CanvasDocument *document() const { return document_; }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    bool setData(const QModelIndex &index, const QVariant &value, int role = Qt::EditRole) override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;

    void refresh();

public slots:
    void addLayer();
    void removeSelectedLayer(int row);

private:
    CanvasDocument *document_;
};

} // namespace canvas
} // namespace arp

#endif
