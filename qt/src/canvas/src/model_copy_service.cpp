#include "arp/canvas/model_copy_service.h"

#include "arp/canvas/document.h"
#include "arp/canvas/i18n.h"
#include "arp/canvas/chart_style.h"

#include <QHash>
#include <QMap>
#include <QSet>
#include <QtGlobal>

namespace arp {
namespace canvas {

namespace {

bool elementInList(const QString &id, const QStringList &only)
{
    if (only.isEmpty()) {
        return true;
    }
    return only.contains(id);
}

bool isChartOnly(const Element &element)
{
    return chartKindOf(element) != ChartElementKind::None;
}

bool bindingBelongsToEquip(const PointBinding *binding, qint64 equipId, const EquipPointCatalog *catalog)
{
    if (binding == 0 || binding->signalId <= 0) {
        return false;
    }
    if (binding->equipId == equipId) {
        return true;
    }
    qint64 metaEquip = 0;
    if (catalog != 0
        && catalog->lookupBindingMeta(binding->tableKind, binding->signalId, &metaEquip, 0, 0, 0)) {
        return metaEquip == equipId;
    }
    return false;
}

bool decisionBelongsToEquip(const ElementDecisionConfig &decision,
                            qint64 equipId,
                            const EquipPointCatalog *catalog)
{
    if (decision.signalId <= 0 || catalog == 0) {
        return false;
    }
    qint64 metaEquip = 0;
    if (!catalog->lookupBindingMeta(decision.signalKind, decision.signalId, &metaEquip, 0, 0, 0)) {
        return false;
    }
    return metaEquip == equipId;
}

bool diagramHasPoint(const Document &document,
                     qint64 equipId,
                     PointTableKind kind,
                     qint64 pointId)
{
    const QList<PointBinding> &bindings = document.sceneData().bindings();
    for (int i = 0; i < bindings.size(); ++i) {
        const PointBinding &b = bindings.at(i);
        if (b.equipId != equipId || b.tableKind != kind) {
            continue;
        }
        const qint64 key = remapPointKeyForBinding(b);
        if (key == pointId || (kind == PointTableKind::RtControl && b.signalId == pointId)) {
            return true;
        }
    }
    return false;
}

bool tryRemapRow(const Document &document,
                 const EquipPointCatalog *catalog,
                 qint64 targetEquipId,
                 PointTableKind kind,
                 qint64 sourceSignalId,
                 qint64 sourcePointKey,
                 const QString &label,
                 ModelRemapRow *row)
{
    if (row == 0 || catalog == 0) {
        return false;
    }
    row->elementLabel = label;
    row->tableName = pointTableName(kind);
    row->sourceSignalId = sourceSignalId;
    row->sourcePointId = sourcePointKey;
    row->targetPointId = sourcePointKey;

    if (kind == PointTableKind::RtDigital || kind == PointTableKind::RtAnalog
        || kind == PointTableKind::RtPower || kind == PointTableKind::ArpSet) {
        if (sourcePointKey > 0
            && diagramHasPoint(document, targetEquipId, kind, sourcePointKey)) {
            row->ok = false;
            row->errorText = canvasTr("目标装置该点已有绑点");
            return true;
        }
    }

    qint64 newSignalId = 0;
    QString newName;
    if (kind == PointTableKind::RtControl && sourcePointKey > 0) {
        if (!catalog->lookupSignalByPoint(kind, targetEquipId, sourcePointKey, &newSignalId, &newName)) {
            row->ok = false;
            row->errorText = canvasTr("目标上缺少对应点");
            return true;
        }
    } else if (kind == PointTableKind::RtControl) {
        if (!catalog->lookupBindingMeta(kind, sourceSignalId, 0, 0, 0, 0)) {
            row->ok = false;
            row->errorText = canvasTr("目标上缺少对应点");
            return true;
        }
        qint64 closePoint = 0;
        catalog->lookupBindingMeta(kind, sourceSignalId, 0, &closePoint, 0, 0);
        if (!catalog->lookupSignalByPoint(kind, targetEquipId, closePoint, &newSignalId, &newName)) {
            row->ok = false;
            row->errorText = canvasTr("目标上缺少对应点");
            return true;
        }
        row->targetPointId = closePoint;
    } else if (!catalog->lookupSignalByPoint(kind, targetEquipId, sourcePointKey, &newSignalId, &newName)) {
        row->ok = false;
        row->errorText = canvasTr("目标上缺少对应点");
        return true;
    }

    if (newSignalId <= 0 || newSignalId == sourceSignalId) {
        row->ok = false;
        row->errorText = canvasTr("目标上缺少对应点");
        return true;
    }
    qint64 mappedEquip = 0;
    if (!catalog->lookupBindingMeta(kind, newSignalId, &mappedEquip, 0, 0, 0) || mappedEquip != targetEquipId) {
        row->ok = false;
        row->errorText = canvasTr("目标上缺少对应点");
        return true;
    }
    row->targetSignalId = newSignalId;
    row->targetSignalName = newName;
    row->targetEquipId = targetEquipId;
    row->ok = true;
    return true;
}

} // namespace

ModelCopyService::ModelCopyService() : catalog_(0) {}

ModelCopyService::ModelCopyService(const EquipPointCatalog *catalog) : catalog_(catalog) {}

QList<qint64> ModelCopyService::sourceEquipIdsOnDiagram(const Document &document) const
{
    QList<qint64> ids;
    const QList<PointBinding> &bindings = document.sceneData().bindings();
    for (int i = 0; i < bindings.size(); ++i) {
        const qint64 equipId = bindings.at(i).equipId;
        if (equipId > 0 && !ids.contains(equipId)) {
            ids.append(equipId);
        }
    }
    const QList<Element> &elements = document.sceneData().elements();
    for (int e = 0; e < elements.size(); ++e) {
        if (elements.at(e).equipId > 0 && !ids.contains(elements.at(e).equipId)) {
            ids.append(elements.at(e).equipId);
        }
        if (catalog_ != 0 && elements.at(e).decision.signalId > 0) {
            qint64 equipId = 0;
            if (catalog_->lookupBindingMeta(elements.at(e).decision.signalKind, elements.at(e).decision.signalId,
                                            &equipId, 0, 0, 0)
                && equipId > 0 && !ids.contains(equipId)) {
                ids.append(equipId);
            }
        }
    }
    return ids;
}

QList<CfgEquipRow> ModelCopyService::targetEquipsSameModel(const ModelTemplate &tpl) const
{
    QList<CfgEquipRow> result;
    if (catalog_ == 0) {
        return result;
    }
    const QList<CfgEquipRow> all = catalog_->equipRows();
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).EQUIPID == tpl.sourceEquipId) {
            continue;
        }
        EquipModelKey key;
        if (!catalog_->resolveEquipModelKey(all.at(i).EQUIPID, &key)) {
            continue;
        }
        if (key.unitModelId == tpl.modelKey.unitModelId && key.equipType == tpl.modelKey.equipType) {
            result.append(all.at(i));
        }
    }
    return result;
}

bool ModelCopyService::buildTemplate(const Document &document,
                                           qint64 sourceEquipId,
                                           const QStringList &onlyElementIds,
                                           ModelTemplate *out,
                                           QString *error) const
{
    if (out == 0 || catalog_ == 0) {
        if (error != 0) {
            *error = canvasTr("文档为空");
        }
        return false;
    }
    out->elements.clear();
    out->wires.clear();
    out->sourceEquipId = sourceEquipId;

    if (!catalog_->findEquip(sourceEquipId, 0)) {
        if (error != 0) {
            *error = canvasTr("未找到源装置");
        }
        return false;
    }
    if (!catalog_->resolveEquipModelKey(sourceEquipId, &out->modelKey)) {
        if (error != 0) {
            *error = canvasTr("无法解析装置型号");
        }
        return false;
    }
    catalog_->resolveEquipModel(sourceEquipId, 0, &out->model);

    QSet<QString> included;
    qreal minX = 0.0;
    qreal minY = 0.0;
    bool haveMin = false;

    const QList<Element> &elements = document.sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        const Element &element = elements.at(i);
        if (isChartOnly(element)) {
            continue;
        }
        const PointBinding *binding = document.sceneData().bindingForElement(element.id);
        const bool boundToSource = bindingBelongsToEquip(binding, sourceEquipId, catalog_);
        const bool decisionOnSource = decisionBelongsToEquip(element.decision, sourceEquipId, catalog_);
        if (!boundToSource && !decisionOnSource) {
            continue;
        }
        if (!elementInList(element.id, onlyElementIds)) {
            continue;
        }
        if (!haveMin) {
            minX = element.x;
            minY = element.y;
            haveMin = true;
        } else {
            minX = qMin(minX, element.x);
            minY = qMin(minY, element.y);
        }
        included.insert(element.id);

        ModelTemplateElement te;
        te.sourceElementId = element.id;
        te.kind = element.kind;
        te.label = element.label;
        te.graId = element.graId;
        te.relX = element.x;
        te.relY = element.y;
        if (boundToSource) {
            te.binding = *binding;
        }
        if (decisionOnSource) {
            te.decision = element.decision;
            te.hasDecision = true;
        }
        out->elements.append(te);
    }

    if (out->elements.isEmpty()) {
        if (error != nullptr) {
            *error = canvasTr("该装置没有已绑图元");
        }
        return false;
    }

    for (int i = 0; i < out->elements.size(); ++i) {
        out->elements[i].relX -= minX;
        out->elements[i].relY -= minY;
    }
    out->anchor = QPointF(minX, minY);

    const QList<Wire> &wires = document.sceneData().wires();
    for (int w = 0; w < wires.size(); ++w) {
        const Wire &wire = wires.at(w);
        if (included.contains(wire.fromElementId) && included.contains(wire.toElementId)) {
            ModelWireTemplate wt;
            wt.fromSourceId = wire.fromElementId;
            wt.fromPort = wire.fromPort;
            wt.toSourceId = wire.toElementId;
            wt.toPort = wire.toPort;
            out->wires.append(wt);
        }
    }
    return true;
}

bool ModelCopyService::previewRemap(const Document &document,
                                        const ModelTemplate &tpl,
                                        qint64 targetEquipId,
                                        QList<ModelRemapRow> *rows,
                                        QString *error) const
{
    if (rows == 0 || catalog_ == 0) {
        if (error != 0) {
            *error = canvasTr("文档为空");
        }
        return false;
    }
    rows->clear();

    EquipModelKey targetKey;
    if (!catalog_->resolveEquipModelKey(targetEquipId, &targetKey)) {
        if (error != 0) {
            *error = canvasTr("未找到目标装置");
        }
        return false;
    }
    if (targetKey.unitModelId != tpl.modelKey.unitModelId || targetKey.equipType != tpl.modelKey.equipType) {
        if (error != 0) {
            *error = canvasTr("目标装置类型或单元型号不一致");
        }
        return false;
    }

    for (int i = 0; i < tpl.elements.size(); ++i) {
        const ModelTemplateElement &te = tpl.elements.at(i);
        if (te.binding.signalId > 0) {
            ModelRemapRow row;
            const qint64 pointKey = remapPointKeyForBinding(te.binding);
            tryRemapRow(document, catalog_, targetEquipId, te.binding.tableKind, te.binding.signalId, pointKey,
                        te.label, &row);
            rows->append(row);
        }
        if (te.hasDecision && te.decision.signalId > 0) {
            ModelRemapRow row;
            qint64 pointKey = 0;
            catalog_->lookupBindingMeta(te.decision.signalKind, te.decision.signalId, 0, &pointKey, 0, 0);
            if (pointKey <= 0) {
                pointKey = te.decision.signalId;
            }
            tryRemapRow(document, catalog_, targetEquipId, te.decision.signalKind, te.decision.signalId, pointKey,
                        te.label + canvasTr("（决策）"), &row);
            rows->append(row);
        }
    }
    return true;
}

bool ModelCopyService::applyRebind(Document *document,
                                       const ModelTemplate &tpl,
                                       qint64 targetEquipId,
                                       const QList<ModelRemapRow> &rows,
                                       QString *error) const
{
    if (document == nullptr || catalog_ == nullptr) {
        if (error != nullptr) {
            *error = canvasTr("文档为空");
        }
        return false;
    }
    bool previewedForTarget = !rows.isEmpty();
    for (int r = 0; r < rows.size(); ++r) {
        if (rows.at(r).targetEquipId != targetEquipId || rows.at(r).targetEquipId <= 0) {
            previewedForTarget = false;
            break;
        }
    }
    if (!previewedForTarget) {
        if (error != nullptr) {
            *error = canvasTr("确认前请先刷新该目标的重映射预览。");
        }
        return false;
    }
    if (countMissingRemapRows(rows) > 0) {
        if (error != nullptr) {
            *error = canvasTr("无法替换：请先处理预览中缺失的点");
        }
        return false;
    }
    // 源点（表名 + 信号号）→ 目标点。
    QHash<QString, ModelRemapRow> byPoint;
    for (int r = 0; r < rows.size(); ++r) {
        if (rows.at(r).targetEquipId == targetEquipId) {
            byPoint.insert(rows.at(r).tableName + QLatin1Char(':') + QString::number(rows.at(r).sourceSignalId),
                           rows.at(r));
        }
    }
    const auto find = [&byPoint](PointTableKind kind, qint64 signalId, ModelRemapRow *row) {
        const QString key = pointTableName(kind) + QLatin1Char(':') + QString::number(signalId);
        if (!byPoint.contains(key)) {
            return false;
        }
        *row = byPoint.value(key);
        return true;
    };
    CfgEquipRow source;
    CfgEquipRow target;
    catalog_->findEquip(tpl.sourceEquipId, &source);
    catalog_->findEquip(targetEquipId, &target);
    SceneData &data = document->sceneData();
    int changed = 0;
    for (int i = 0; i < tpl.elements.size(); ++i) {
        const QString id = tpl.elements.at(i).sourceElementId;
        for (int e = 0; e < data.elements().size(); ++e) {
            Element &element = data.elements()[e];
            if (element.id != id) {
                continue;
            }
            ModelRemapRow row;
            if (element.decision.signalId > 0 && find(element.decision.signalKind, element.decision.signalId, &row)) {
                element.decision.signalId = row.targetSignalId;
                ++changed;
            }
            if (element.hideLink.signalId > 0 && find(element.hideLink.tableKind, element.hideLink.signalId, &row)) {
                element.hideLink.signalId = row.targetSignalId;
                element.hideLink.signalName = row.targetSignalName;
                ++changed;
            }
            if (element.equipId == tpl.sourceEquipId) {
                element.equipId = targetEquipId;
                if (!source.EQUIPNAME.isEmpty() && element.label == source.EQUIPNAME) {
                    element.label = target.EQUIPNAME;
                }
                ++changed;
            }
            PointBinding *binding = data.bindingForElement(id);
            if (binding != 0 && binding->signalId > 0 && find(binding->tableKind, binding->signalId, &row)) {
                binding->signalId = row.targetSignalId;
                binding->signalName = row.targetSignalName;
                binding->pointId = row.targetPointId;
                binding->equipId = targetEquipId;
                qint64 unitId = 0;
                qint64 unitModelId = 0;
                if (catalog_->lookupBindingMeta(binding->tableKind, row.targetSignalId, 0, 0, &unitId, &unitModelId)) {
                    binding->unitId = unitId;
                    binding->unitModelId = unitModelId;
                }
                ++changed;
            }
        }
    }
    if (changed == 0 && error != 0) {
        *error = canvasTr("选中的图元没有可替换的关联");
    }
    return changed > 0;
}

bool ModelCopyService::applyCopy(Document *document,
                                     const ModelTemplate &tpl,
                                     qint64 targetEquipId,
                                     const QList<ModelRemapRow> &rows,
                                     const QPointF &pasteOffset,
                                     QString *error) const
{
    if (document == 0 || catalog_ == 0) {
        if (error != 0) {
            *error = canvasTr("文档为空");
        }
        return false;
    }

    bool previewedForTarget = !rows.isEmpty();
    for (int r = 0; r < rows.size(); ++r) {
        if (rows.at(r).targetEquipId != targetEquipId || rows.at(r).targetEquipId <= 0) {
            previewedForTarget = false;
        }
        if (!rows.at(r).ok) {
            if (error != nullptr) {
                *error = canvasTr("无法粘贴：请先处理预览中缺失的点");
            }
            return false;
        }
    }
    if (!previewedForTarget) {
        if (error != nullptr) {
            *error = canvasTr("确认前请先刷新该目标的重映射预览。");
        }
        return false;
    }

    QMap<QString, QString> idMap;
    SceneData &data = document->sceneData();
    int counter = 0;
    const auto advanceCounter = [&counter](const QString &id) {
        const int dash = id.lastIndexOf(QLatin1Char('-'));
        if (dash >= 0 && dash + 1 < id.size()) {
            bool ok = false;
            const int n = id.mid(dash + 1).toInt(&ok);
            if (ok && n > counter) {
                counter = n;
            }
        }
    };
    for (int i = 0; i < data.elements().size(); ++i) {
        advanceCounter(data.elements().at(i).id);
    }
    for (int i = 0; i < data.wires().size(); ++i) {
        advanceCounter(data.wires().at(i).id);
    }
    data.ensureDefaultLayers();
    const QString layerId = data.layers().first().id;

    for (int i = 0; i < tpl.elements.size(); ++i) {
        const ModelTemplateElement &te = tpl.elements.at(i);
        ModelRemapRow bindRow;
        bool bindOk = false;
        if (te.binding.signalId > 0) {
            const qint64 pointKey = remapPointKeyForBinding(te.binding);
            for (int r = 0; r < rows.size(); ++r) {
                if (rows.at(r).targetEquipId == targetEquipId
                    && rows.at(r).sourceSignalId == te.binding.signalId
                    && rows.at(r).targetSignalId != te.binding.signalId
                    && rows.at(r).tableName == pointTableName(te.binding.tableKind)
                    && rows.at(r).sourcePointId == pointKey) {
                    bindRow = rows.at(r);
                    bindOk = bindRow.ok;
                    break;
                }
            }
        } else if (te.hasDecision) {
            bindOk = true;
        }
        if (!bindOk && te.binding.signalId > 0) {
            continue;
        }

        Element element;
        element.id = QString::fromLatin1("el-copy-%1").arg(++counter);
        element.layerId = layerId;
        element.kind = te.kind;
        element.label = te.label;
        element.graId = te.graId;
        element.x = tpl.anchor.x() + te.relX + pasteOffset.x();
        element.y = tpl.anchor.y() + te.relY + pasteOffset.y();
        element.equipId = targetEquipId;
        if (te.hasDecision && te.decision.signalId > 0) {
            ElementDecisionConfig decision = te.decision;
            decision.signalId = 0;
            for (int r = 0; r < rows.size(); ++r) {
                const ModelRemapRow &row = rows.at(r);
                if (!row.ok || row.targetEquipId != targetEquipId) {
                    continue;
                }
                if (row.sourceSignalId == te.decision.signalId
                    && row.targetSignalId != te.decision.signalId
                    && row.tableName == QString::fromLatin1(pointTableName(te.decision.signalKind))) {
                    decision.signalId = row.targetSignalId;
                    break;
                }
            }
            if (decision.signalId <= 0) {
                continue;
            }
            element.decision = decision;
        }
        data.elements().append(element);
        idMap.insert(te.sourceElementId, element.id);

        if (te.binding.signalId > 0 && bindRow.ok) {
            PointBinding binding;
            binding.elementId = element.id;
            binding.tableKind = te.binding.tableKind;
            binding.signalId = bindRow.targetSignalId;
            binding.signalName = bindRow.targetSignalName;
            binding.pointId = bindRow.targetPointId;
            binding.equipId = targetEquipId;
            catalog_->lookupBindingMeta(binding.tableKind, binding.signalId, 0, 0, &binding.unitId,
                                        &binding.unitModelId);
            data.setBinding(binding);
        } else if (te.hasDecision && element.decision.signalId > 0) {
            PointBinding binding;
            binding.elementId = element.id;
            binding.tableKind = element.decision.signalKind;
            binding.signalId = element.decision.signalId;
            binding.equipId = targetEquipId;
            catalog_->lookupBindingMeta(binding.tableKind, binding.signalId, &binding.equipId, &binding.pointId,
                                        &binding.unitId, &binding.unitModelId);
            data.setBinding(binding);
        }
    }

    for (int w = 0; w < tpl.wires.size(); ++w) {
        const ModelWireTemplate &wt = tpl.wires.at(w);
        if (!idMap.contains(wt.fromSourceId) || !idMap.contains(wt.toSourceId)) {
            continue;
        }
        Wire wire;
        wire.id = QString::fromLatin1("wire-copy-%1").arg(++counter);
        wire.layerId = layerId;
        wire.fromElementId = idMap.value(wt.fromSourceId);
        wire.fromPort = wt.fromPort;
        wire.toElementId = idMap.value(wt.toSourceId);
        wire.toPort = wt.toPort;
        data.wires().append(wire);
    }

    // 吸附在端子上的直线、折线：跟着一起复制的图元换成新号，没一起复制的去掉这一端的吸附。
    QSet<QString> copied;
    for (QMap<QString, QString>::const_iterator it = idMap.constBegin(); it != idMap.constEnd();
         ++it) {
        copied.insert(it.value());
    }
    for (int i = 0; i < data.elements().size(); ++i) {
        Element &copy = data.elements()[i];
        if (copied.contains(copy.id)) {
            copy.startElementId = idMap.value(copy.startElementId);
            copy.endElementId = idMap.value(copy.endElementId);
        }
    }

    if (idMap.isEmpty()) {
        if (error != 0) {
            *error = canvasTr("未粘贴图元；被跳过的行见预览");
        }
        return false;
    }
    return true;
}

} // namespace canvas
} // namespace arp
