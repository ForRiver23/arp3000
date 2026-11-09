#include "arp_canvas/mock_canvas_data.h"

#include "arp_canvas/canvas_i18n.h"

#include <QUuid>

namespace arp {
namespace canvas {

void MockCanvasData::fillSamplePointTables(QList<RtAnalogRow> *analog,
                                           QList<RtDigitalRow> *digital,
                                           QList<RtControlRow> *control,
                                           QList<RtPowerRow> *power,
                                           QList<ArpSetRow> *set)
{
    if (analog != 0) {
        analog->clear();
        RtAnalogRow row;
        row.YCSIGNALID = 10001;
        row.YCSIGNALNAME = canvasTr("Sample analog A");
        row.SITEID = 1;
        row.BAYID = 10;
        row.EQUIPID = 100;
        row.POINTID = 1;
        analog->append(row);
        row.YCSIGNALID = 10002;
        row.YCSIGNALNAME = canvasTr("Sample analog B");
        row.POINTID = 2;
        analog->append(row);
    }
    if (digital != 0) {
        digital->clear();
        RtDigitalRow row;
        row.YXSIGNALID = 20001;
        row.YXSIGNALNAME = canvasTr("Sample digital closed");
        row.SITEID = 1;
        row.BAYID = 10;
        row.EQUIPID = 100;
        row.POINTID = 1;
        digital->append(row);
    }
    if (control != 0) {
        control->clear();
        RtControlRow row;
        row.CTRLSIGNALID = 30001;
        row.CTRLSIGNALNAME = canvasTr("Sample control trip");
        row.SITEID = 1;
        row.BAYID = 10;
        row.EQUIPID = 100;
        control->append(row);
    }
    if (power != 0) {
        power->clear();
        RtPowerRow row;
        row.YMSIGNALID = 40001;
        row.YMSIGNALNAME = canvasTr("Sample accumulator energy");
        row.SITEID = 1;
        row.BAYID = 10;
        row.EQUIPID = 100;
        row.POINTID = 1;
        power->append(row);
    }
    if (set != 0) {
        set->clear();
        ArpSetRow row;
        row.YSSIGNALID = 50001;
        row.YSSIGNALNAME = canvasTr("Sample setpoint");
        row.SITEID = 1;
        row.BAYID = 10;
        row.EQUIPID = 100;
        row.POINTID = 1;
        set->append(row);
    }
}

void MockCanvasData::fillSampleDocument(CanvasDocument *document)
{
    if (document == 0) {
        return;
    }

    PicFileInfo pic;
    pic.picId = 9001;
    pic.picFileName = QString::fromLatin1("wiring_demo.wir");
    pic.picVersionInfo = QString::fromLatin1("v1");
    pic.lastSaveTime = QDateTime::currentDateTimeUtc();
    pic.siteId = 1;
    pic.picType = 1;

    SceneFileInfo scene;
    scene.picId = pic.picId;
    scene.picName = canvasTr("Sample Main Wiring Diagram");
    scene.remark = canvasTr("Mock data");
    scene.fileId = 1;
    scene.picType = pic.picType;
    scene.siteId = pic.siteId;

    PicEngineerInfo engineer;
    engineer.picId = pic.picId;
    engineer.picFileName = pic.picFileName;
    engineer.picVersionInfo = pic.picVersionInfo;
    engineer.lastSaveTime = pic.lastSaveTime.toString(Qt::ISODate);

    CanvasSceneData &data = document->sceneData();
    data.layers().clear();
    data.elements().clear();
    data.wires().clear();
    data.bindings().clear();
    data.ensureDefaultLayers();

    const QString layerId = data.layers().first().id;

    CanvasElement breaker;
    breaker.id = QString::fromLatin1("el-breaker-1");
    breaker.layerId = layerId;
    breaker.kind = canvasTr("Circuit Breaker");
    breaker.label = QString::fromLatin1("QF1");
    breaker.x = -80.0;
    breaker.y = 0.0;
    data.elements().append(breaker);

    CanvasElement isolator;
    isolator.id = QString::fromLatin1("el-isolator-1");
    isolator.layerId = layerId;
    isolator.kind = canvasTr("Disconnector");
    isolator.label = QString::fromLatin1("QS1");
    isolator.x = 80.0;
    isolator.y = 0.0;
    data.elements().append(isolator);

    CanvasWire wire;
    wire.id = QString::fromLatin1("wire-1");
    wire.layerId = layerId;
    wire.fromElementId = breaker.id;
    wire.fromPort = 1;
    wire.toElementId = isolator.id;
    wire.toPort = 3;
    data.wires().append(wire);

    PointBinding binding;
    binding.elementId = breaker.id;
    binding.tableKind = PointTableKind::RtDigital;
    binding.signalId = 20001;
    binding.signalName = canvasTr("Sample digital closed");
    binding.pointId = 1;
    binding.equipId = 100;
    binding.unitId = 1001;
    binding.unitModelId = 501;
    data.setBinding(binding);

    breaker.equipId = 100;
    isolator.equipId = 100;

    pic.qtContent = data.toQtContent();

    QString error;
    document->loadFromRecords(pic, scene, engineer, &error);
}

} // namespace canvas
} // namespace arp
