#ifndef ARP_CANVAS_MODEL_COPY_SERVICE_H
#define ARP_CANVAS_MODEL_COPY_SERVICE_H

#include "arp/canvas/export.h"

#include "scene_data.h"
#include "element_decision.h"
#include "equip_point_catalog.h"

#include <QList>
#include <QPointF>
#include <QString>

namespace arp {
namespace canvas {

class Document;

struct ModelTemplateElement {
    QString sourceElementId;
    QString kind;
    QString label;
    qint64 graId = 0;
    qreal relX = 0.0;
    qreal relY = 0.0;
    PointBinding binding;
    ElementDecisionConfig decision;
    bool hasDecision = false;
};

struct ModelWireTemplate {
    QString fromSourceId;
    int fromPort = 0;
    QString toSourceId;
    int toPort = 0;
};

// In-memory copy template; not persisted as a separate DB table.
struct ModelTemplate {
    qint64 sourceEquipId = 0;
    EquipModelKey modelKey;
    QString model;
    QPointF anchor;
    QList<ModelTemplateElement> elements;
    QList<ModelWireTemplate> wires;
};

struct ModelRemapRow {
    QString elementLabel;
    QString tableName;
    qint64 sourceSignalId = 0;
    qint64 sourcePointId = 0;
    qint64 targetSignalId = 0;
    qint64 targetPointId = 0;
    qint64 targetEquipId = 0;
    QString targetSignalName;
    bool ok = false;
    QString errorText;
};

/* 映射缺失的行数。大于零时粘贴被阻止，预览和确认都用它判断。 */
inline int countMissingRemapRows(const QList<ModelRemapRow> &rows)
{
    int missing = 0;
    for (int i = 0; i < rows.size(); ++i) {
        if (!rows.at(i).ok) {
            ++missing;
        }
    }
    return missing;
}

class ARP_CANVAS_EXPORT ModelCopyService {
public:
    ModelCopyService();
    explicit ModelCopyService(const EquipPointCatalog *catalog);

    bool buildTemplate(const Document &document,
                       qint64 sourceEquipId,
                       const QStringList &onlyElementIds,
                       ModelTemplate *out,
                       QString *error) const;

    bool previewRemap(const Document &document,
                      const ModelTemplate &tpl,
                      qint64 targetEquipId,
                      QList<ModelRemapRow> *rows,
                      QString *error) const;

    bool applyCopy(Document *document,
                   const ModelTemplate &tpl,
                   qint64 targetEquipId,
                   const QList<ModelRemapRow> &rows,
                   const QPointF &pasteOffset,
                   QString *error) const;

    /* 原位替换（用户 2026-11-17「10 个同型号装置画一张图信号点一致，替换不同装置点位不变化」）：
     * 模板里的图元不复制、不挪位置，绑点、决策信号、隐藏关联换成目标设备上同一点号的点，图元的设备
     * 换成目标设备，名称是源设备名的换成目标设备名。rows 是 previewRemap 对这个目标的结果，有缺点时不改。 */
    bool applyRebind(Document *document,
                     const ModelTemplate &tpl,
                     qint64 targetEquipId,
                     const QList<ModelRemapRow> &rows,
                     QString *error) const;

    QList<qint64> sourceEquipIdsOnDiagram(const Document &document) const;

    QList<CfgEquipRow> targetEquipsSameModel(const ModelTemplate &tpl) const;

private:
    const EquipPointCatalog *catalog_;
};

} // namespace canvas
} // namespace arp

#endif
