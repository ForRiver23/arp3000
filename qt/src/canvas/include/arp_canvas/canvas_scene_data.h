#ifndef ARP_CANVAS_CANVAS_SCENE_DATA_H
#define ARP_CANVAS_CANVAS_SCENE_DATA_H

#include "chart_schema_records.h"
#include "element_decision.h"
#include "point_binding.h"

#include <QList>
#include <QString>
#include <QByteArray>
#include <QtGlobal>

namespace arp {
namespace canvas {

struct CanvasLayer {
    QString id;
    QString name;
    bool visible = true;
    bool locked = false;
    int zOrder = 0;
};

struct CanvasElement {
    QString id;
    QString layerId;
    QString kind;
    QString label;
    qreal x = 0.0;
    qreal y = 0.0;
    qint64 equipId = 0;
    qint64 graId = 0;
    ChartElementConfig chart;
    ElementDecisionConfig decision;
};

struct CanvasWire {
    QString id;
    QString layerId;
    QString fromElementId;
    int fromPort = 0;
    QString toElementId;
    int toPort = 0;
};

class CanvasSceneData {
public:
    CanvasSceneData();

    const QList<CanvasLayer> &layers() const { return layers_; }
    QList<CanvasLayer> &layers() { return layers_; }

    const QList<CanvasElement> &elements() const { return elements_; }
    QList<CanvasElement> &elements() { return elements_; }

    const QList<CanvasWire> &wires() const { return wires_; }
    QList<CanvasWire> &wires() { return wires_; }

    const QList<PointBinding> &bindings() const { return bindings_; }
    QList<PointBinding> &bindings() { return bindings_; }

    PointBinding *bindingForElement(const QString &elementId);
    const PointBinding *bindingForElement(const QString &elementId) const;

    void setBinding(const PointBinding &binding);
    void removeBinding(const QString &elementId);

    bool loadFromQtContent(const QByteArray &qtContent, QString *errorMessage);
    QByteArray toQtContent() const;

    void ensureDefaultLayers();

private:
    QList<CanvasLayer> layers_;
    QList<CanvasElement> elements_;
    QList<CanvasWire> wires_;
    QList<PointBinding> bindings_;

    static const quint32 kFormatMagic;
    static const quint32 kFormatVersion;
    static const quint32 kFormatVersionLegacy;
};

} // namespace canvas
} // namespace arp

#endif
