#ifndef ARP_CANVAS_REMAP_PREVIEW_MODEL_H
#define ARP_CANVAS_REMAP_PREVIEW_MODEL_H

#include "arp/canvas/export.h"
#include "arp/canvas/same_model_copy_service.h"

#include <QAbstractTableModel>
#include <QList>

namespace arp {
namespace canvas {

/*
 * 按间隔复制、替换装置关联的预览表（组态工具 SameModelCopyDialog）：每行一个要换的点，
 * 列是图元、信号类型、源信号号、目标信号号、点号、状态；目标上找不到的点整行写告警红字。
 */
class ARP_CANVAS_EXPORT RemapPreviewModel : public QAbstractTableModel {
    Q_OBJECT

public:
    explicit RemapPreviewModel(QObject *parent = nullptr);

    void setRows(const QList<SameModelRemapRow> &rows);
    const QList<SameModelRemapRow> &rows() const { return m_rows; }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

private:
    QList<SameModelRemapRow> m_rows;
};

}  // namespace canvas
}  // namespace arp

#endif
