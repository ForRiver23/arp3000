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
    // 显示属性（格式版本 8 起）。电压等级决定运行画面的着色（docs/ui/sld-style.md 第 3 节）；
    // lowVoltageKv 只给变压器低压侧；handcart 为手车开关；length 为母线等可伸长图元的长度，0 取缺省。
    double voltageKv = 0.0;
    double lowVoltageKv = 0.0;
    bool handcart = false;
    qreal length = 0.0;
    // 编辑属性（格式版本 9 起）。width、height 为 0 时取缺省尺寸；rotation 为 0、90、180、270；
    // groupId 为空即不在组内；locked 为真时编辑命令不改动该图元。
    qreal width = 0.0;
    qreal height = 0.0;
    int rotation = 0;
    bool flipX = false;
    bool flipY = false;
    QString groupId;
    bool locked = false;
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
