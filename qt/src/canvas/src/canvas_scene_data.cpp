#include "arp/canvas/canvas_scene_data.h"

#include "arp/canvas/canvas_i18n.h"

#include <QDataStream>
#include <QPointF>

namespace arp {
namespace canvas {

const quint32 CanvasSceneData::kFormatMagic = 0x41525043; // ARPC
const quint32 CanvasSceneData::kFormatVersion = 23;
const quint32 CanvasSceneData::kFormatVersionLegacy = 1;

namespace {

void writeStyle(QDataStream &stream, const ShapeStyle &style)
{
    stream << style.lineColor << style.lineWidth << static_cast<qint32>(style.lineStyle) << style.filled
           << style.fillColor << style.fontFamily << static_cast<qint32>(style.fontPointSize) << style.bold
           << style.italic << style.underline << static_cast<qint32>(style.textAlign) << style.valueFormat
           << style.targetPicId << style.imagePath << style.startAngle << style.spanAngle;
}

void readStyle(QDataStream &stream, ShapeStyle *style)
{
    qint32 lineStyle = 1;
    qint32 pointSize = 0;
    qint32 align = 0;
    stream >> style->lineColor >> style->lineWidth >> lineStyle >> style->filled >> style->fillColor
        >> style->fontFamily >> pointSize >> style->bold >> style->italic >> style->underline >> align
        >> style->valueFormat >> style->targetPicId >> style->imagePath >> style->startAngle >> style->spanAngle;
    style->lineStyle = lineStyle;
    style->fontPointSize = pointSize;
    style->textAlign = align;
}

// 格式版本 11 加在每个元素末尾的部分：数值量的前后缀与符号、透明度、隐藏关联、画面里改过的策略。
void writeElementV11(QDataStream &stream, const CanvasElement &element) {
    const ShapeStyle &style = element.style;
    stream << style.prefix << style.suffix << style.showPlus << style.showMinus << style.showValue
           << style.textColor;
    stream << static_cast<qint32>(element.opacity);
    stream << static_cast<qint32>(element.hideLink.tableKind) << element.hideLink.signalId
           << element.hideLink.signalName << element.hideLink.pointId << element.hideLink.equipId
           << element.hideLink.unitId << element.hideLink.unitModelId;
    stream << element.decision.remark;
}

void readElementV11(QDataStream &stream, CanvasElement *element) {
    ShapeStyle &style = element->style;
    stream >> style.prefix >> style.suffix >> style.showPlus >> style.showMinus >>
        style.showValue >> style.textColor;
    qint32 opacity = 100;
    stream >> opacity;
    element->opacity = opacity;
    qint32 kind = 0;
    stream >> kind >> element->hideLink.signalId >> element->hideLink.signalName >>
        element->hideLink.pointId >> element->hideLink.equipId >> element->hideLink.unitId >>
        element->hideLink.unitModelId;
    element->hideLink.tableKind = static_cast<PointTableKind>(kind);
    element->hideLink.elementId = element->id;
    stream >> element->decision.remark;
}

// 格式版本 12 加在每个元素末尾的部分：名称标注的位置、显隐和字体。
void writeElementV12(QDataStream &stream, const CanvasElement &element) {
    const NameLabel &label = element.nameLabel;
    stream << label.placed << label.dx << label.dy << label.hidden << label.styled
           << label.fontFamily << static_cast<qint32>(label.fontPointSize) << label.bold
           << label.italic << label.color;
}

void readElementV12(QDataStream &stream, CanvasElement *element) {
    NameLabel &label = element->nameLabel;
    qint32 pointSize = 0;
    stream >> label.placed >> label.dx >> label.dy >> label.hidden >> label.styled >>
        label.fontFamily >> pointSize >> label.bold >> label.italic >> label.color;
    label.fontPointSize = pointSize;
}

// 格式版本 13 加在每个元素末尾的部分：电压等级是自动还是手工。
void writeElementV13(QDataStream &stream, const CanvasElement &element) {
    stream << element.voltageAuto << element.lowVoltageAuto;
}

void readElementV13(QDataStream &stream, CanvasElement *element) {
    stream >> element->voltageAuto >> element->lowVoltageAuto;
}

} // namespace

QString shapeKindOf(const CanvasElement &element)
{
    const QString prefix = QString::fromLatin1(kShapeKindPrefix);
    return element.kind.startsWith(prefix) ? element.kind.mid(prefix.size()) : QString();
}

CanvasSceneData::CanvasSceneData() {}

CanvasElement *CanvasSceneData::findElement(const QString &id)
{
    for (int i = 0; i < elements_.size(); ++i) {
        if (elements_.at(i).id == id) {
            return &elements_[i];
        }
    }
    return 0;
}

const CanvasElement *CanvasSceneData::findElement(const QString &id) const
{
    for (int i = 0; i < elements_.size(); ++i) {
        if (elements_.at(i).id == id) {
            return &elements_.at(i);
        }
    }
    return 0;
}

PointBinding *CanvasSceneData::bindingForElement(const QString &elementId)
{
    for (int i = 0; i < bindings_.size(); ++i) {
        if (bindings_.at(i).elementId == elementId) {
            return &bindings_[i];
        }
    }
    return 0;
}

const PointBinding *CanvasSceneData::bindingForElement(const QString &elementId) const
{
    for (int i = 0; i < bindings_.size(); ++i) {
        if (bindings_.at(i).elementId == elementId) {
            return &bindings_.at(i);
        }
    }
    return 0;
}

void CanvasSceneData::setBinding(const PointBinding &binding)
{
    PointBinding *existing = bindingForElement(binding.elementId);
    if (existing != 0) {
        *existing = binding;
        return;
    }
    bindings_.append(binding);
}

void CanvasSceneData::removeBinding(const QString &elementId)
{
    for (int i = bindings_.size() - 1; i >= 0; --i) {
        if (bindings_.at(i).elementId == elementId) {
            bindings_.removeAt(i);
        }
    }
}

void CanvasSceneData::ensureDefaultLayers()
{
    if (!layers_.isEmpty()) {
        return;
    }
    CanvasLayer layer;
    layer.id = QString::fromLatin1("layer-default");
    layer.name = canvasTr("默认图层");
    layer.visible = true;
    layer.locked = false;
    layer.zOrder = 0;
    layers_.append(layer);
}

bool CanvasSceneData::loadFromQtContent(const QByteArray &qtContent, QString *errorMessage)
{
    layers_.clear();
    elements_.clear();
    wires_.clear();
    bindings_.clear();
    props_ = CanvasPictureProps();

    if (qtContent.isEmpty()) {
        ensureDefaultLayers();
        return true;
    }

    QDataStream stream(qtContent);
    stream.setVersion(QDataStream::Qt_5_0);

    quint32 magic = 0;
    quint32 version = 0;
    stream >> magic >> version;
    if (stream.status() != QDataStream::Ok || magic != kFormatMagic
        || version < kFormatVersionLegacy || version > kFormatVersion) {
        if (errorMessage != 0) {
            *errorMessage = canvasTr("QTCONTENT 格式无效");
        }
        return false;
    }

    qint32 layerCount = 0;
    stream >> layerCount;
    for (qint32 i = 0; i < layerCount; ++i) {
        CanvasLayer layer;
        stream >> layer.id >> layer.name >> layer.visible >> layer.locked >> layer.zOrder;
        layers_.append(layer);
    }

    qint32 elementCount = 0;
    stream >> elementCount;
    for (qint32 i = 0; i < elementCount; ++i) {
        CanvasElement element;
        stream >> element.id >> element.layerId >> element.kind >> element.label;
        stream >> element.x >> element.y;
        if (version >= 2) {
            stream >> element.equipId;
        }
        if (version >= 5) {
            qint32 chartKind = 0;
            stream >> chartKind >> element.chart.analogSignalId >> element.chart.storeMode
                >> element.chart.storePeriod >> element.chart.dayStoreId >> element.chart.linkId;
            element.chart.kind = static_cast<ChartElementKind>(chartKind);
        } else if (version == 4) {
            qint32 chartKind = 0;
            qint64 dummy = 0;
            stream >> chartKind >> dummy >> element.chart.linkId >> dummy >> dummy >> dummy >> dummy;
            element.chart.kind = static_cast<ChartElementKind>(chartKind);
        }
        if (version >= 6) {
            qint32 sk = 0;
            stream >> sk >> element.decision.signalId >> element.decision.GRPID
                >> element.decision.policyRowId >> element.decision.POLID >> element.decision.symbolFileId;
            element.decision.signalKind = static_cast<PointTableKind>(sk);
        }
        if (version >= 7) {
            stream >> element.graId;
        }
        if (version >= 8) {
            stream >> element.voltageKv >> element.lowVoltageKv >> element.handcart >> element.length;
        }
        if (version >= 9) {
            qint32 rotation = 0;
            stream >> element.width >> element.height >> rotation >> element.flipX >> element.flipY
                >> element.groupId >> element.locked;
            element.rotation = rotation;
        }
        if (version >= 10) {
            stream >> element.points;
            readStyle(stream, &element.style);
        }
        if (version >= 11) {
            readElementV11(stream, &element);
        } else if (shapeKindOf(element) == QLatin1String("analog")) {
            // 第 11 版之前遥测数值框的对齐不能改，一律右对齐。
            element.style.textAlign = Qt::AlignRight | Qt::AlignVCenter;
        }
        // 第 12 版之前没有名称标注的位置，读进来是自动摆放（sld-style 第 6 节）。
        if (version >= 12) {
            readElementV12(stream, &element);
        }
        // 第 13 版之前没有自动、手工之分：原来设过电压的按手工保留，没设过的交给按接线识别。
        if (version >= 13) {
            readElementV13(stream, &element);
        } else {
            element.voltageAuto = element.voltageKv == 0.0;
            element.lowVoltageAuto = element.lowVoltageKv == 0.0;
        }
        // 第 16 版加曲线元件的图表配置（标题、轴、各条曲线）；之前的按种类取缺省。
        if (version >= 16) {
            bool hasStyle = false;
            stream >> hasStyle;
            if (hasStyle) {
                readChartStyle(stream, &element.chart.style);
            }
        }
        // 第 17 版加控件的动态数据连接；之前的按钮设了跳转画面的就是画面跳转。
        if (version >= 17) {
            qint32 linkType = 0;
            qint32 systemFunction = 0;
            stream >> linkType >> systemFunction;
            element.style.linkType = linkType;
            element.style.systemFunction = systemFunction;
        } else if (element.style.targetPicId > 0) {
            element.style.linkType = 1;
        }
        // 第 18 版加变压器绕组的接线方式；之前的不画。
        if (version >= 18) {
            qint32 high = 0;
            qint32 middle = 0;
            qint32 low = 0;
            stream >> high >> middle >> low;
            element.windingHigh = high;
            element.windingMiddle = middle;
            element.windingLow = low;
        }
        // 第 19 版加双网元件的 A网、B网遥信和型号。
        if (version >= 19) {
            stream >> element.netAYxId >> element.netBYxId >> element.netModel;
        }
        // 第 20 版加新能源动态元件的辅助遥测和量程。
        if (version >= 20) {
            stream >> element.auxYcId >> element.fullScale;
        }
        // 第 21 版加直线、折线端点吸附的图元和端子号。
        if (version >= 21) {
            qint32 startPort = 0;
            qint32 endPort = 0;
            stream >> element.startElementId >> startPort >> element.endElementId >> endPort;
            element.startPort = startPort;
            element.endPort = endPort;
        }
        // 第 22 版加信号表格的配置；之前没有表格元件。
        if (version >= 22) {
            bool hasTable = false;
            stream >> hasTable;
            if (hasTable) {
                readTableStyle(stream, &element.table);
            }
        }
        // 第 23 版加图片元件导入的图片；之前只存文件名，文件不在就画占位框。
        if (version >= 23) {
            stream >> element.style.imageData;
        }
        elements_.append(element);
    }

    qint32 wireCount = 0;
    stream >> wireCount;
    for (qint32 i = 0; i < wireCount; ++i) {
        CanvasWire wire;
        stream >> wire.id >> wire.layerId >> wire.fromElementId >> wire.fromPort;
        stream >> wire.toElementId >> wire.toPort;
        if (version >= 14) {
            qint32 lineStyle = 1;
            stream >> wire.lineWidth >> lineStyle >> wire.color;
            wire.lineStyle = lineStyle;
        }
        wires_.append(wire);
    }

    qint32 bindCount = 0;
    stream >> bindCount;
    for (qint32 i = 0; i < bindCount; ++i) {
        PointBinding binding;
        qint32 kind = 0;
        stream >> binding.elementId >> kind >> binding.signalId >> binding.signalName;
        stream >> binding.pointId;
        if (version >= 2) {
            stream >> binding.equipId;
        }
        if (version >= 3) {
            stream >> binding.unitId >> binding.unitModelId;
        }
        binding.tableKind = static_cast<PointTableKind>(kind);
        bindings_.append(binding);
    }

    if (version >= 10) {
        stream >> props_.width >> props_.height >> props_.background >> props_.gridStep >> props_.gridVisible
            >> props_.snapToGrid;
    }
    if (version >= 15) {
        qint32 fitMode = 0;
        qint32 refreshMs = 500;
        stream >> props_.backgroundImageName >> props_.backgroundImage >> props_.customScale >> fitMode
            >> props_.scaleX >> props_.scaleY >> refreshMs >> props_.realtimeCurve >> props_.allowControl
            >> props_.allowSetpoint >> props_.allowGroundTest;
        props_.fitMode = fitMode;
        props_.refreshMs = refreshMs;
        qint32 layerCount = 0;
        stream >> layerCount;
        for (qint32 i = 0; i < layerCount; ++i) {
            bool monitor = true;
            bool interlock = false;
            stream >> monitor >> interlock;
            if (i < layers_.size()) {
                layers_[i].monitor = monitor;
                layers_[i].interlock = interlock;
            }
        }
    }

    if (stream.status() != QDataStream::Ok) {
        if (errorMessage != 0) {
            *errorMessage = canvasTr("读取 QTCONTENT 失败");
        }
        return false;
    }
    ensureDefaultLayers();
    return true;
}

QByteArray CanvasSceneData::toQtContent() const
{
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_5_0);

    stream << kFormatMagic << kFormatVersion;

    stream << static_cast<qint32>(layers_.size());
    for (int i = 0; i < layers_.size(); ++i) {
        const CanvasLayer &layer = layers_.at(i);
        stream << layer.id << layer.name << layer.visible << layer.locked << layer.zOrder;
    }

    stream << static_cast<qint32>(elements_.size());
    for (int i = 0; i < elements_.size(); ++i) {
        const CanvasElement &element = elements_.at(i);
        stream << element.id << element.layerId << element.kind << element.label;
        stream << element.x << element.y << element.equipId;
        stream << static_cast<qint32>(element.chart.kind) << element.chart.analogSignalId
               << element.chart.storeMode << element.chart.storePeriod << element.chart.dayStoreId
               << element.chart.linkId;
        stream << static_cast<qint32>(element.decision.signalKind) << element.decision.signalId
               << element.decision.GRPID << element.decision.policyRowId << element.decision.POLID
               << element.decision.symbolFileId;
        stream << element.graId;
        stream << element.voltageKv << element.lowVoltageKv << element.handcart << element.length;
        stream << element.width << element.height << static_cast<qint32>(element.rotation) << element.flipX
               << element.flipY << element.groupId << element.locked;
        stream << element.points;
        writeStyle(stream, element.style);
        writeElementV11(stream, element);
        writeElementV12(stream, element);
        writeElementV13(stream, element);
        const bool hasStyle = !element.chart.style.curves.isEmpty();
        stream << hasStyle;
        if (hasStyle) {
            writeChartStyle(stream, element.chart.style);
        }
        stream << static_cast<qint32>(element.style.linkType)
               << static_cast<qint32>(element.style.systemFunction);
        stream << static_cast<qint32>(element.windingHigh)
               << static_cast<qint32>(element.windingMiddle)
               << static_cast<qint32>(element.windingLow);
        stream << element.netAYxId << element.netBYxId << element.netModel;
        stream << element.auxYcId << element.fullScale;
        stream << element.startElementId << static_cast<qint32>(element.startPort)
               << element.endElementId << static_cast<qint32>(element.endPort);
        const bool hasTable = !element.table.columns.isEmpty();
        stream << hasTable;
        if (hasTable) {
            writeTableStyle(stream, element.table);
        }
        stream << element.style.imageData;
    }

    stream << static_cast<qint32>(wires_.size());
    for (int i = 0; i < wires_.size(); ++i) {
        const CanvasWire &wire = wires_.at(i);
        stream << wire.id << wire.layerId << wire.fromElementId << wire.fromPort;
        stream << wire.toElementId << wire.toPort;
        stream << wire.lineWidth << static_cast<qint32>(wire.lineStyle) << wire.color;
    }

    stream << static_cast<qint32>(bindings_.size());
    for (int i = 0; i < bindings_.size(); ++i) {
        const PointBinding &binding = bindings_.at(i);
        stream << binding.elementId << static_cast<qint32>(binding.tableKind) << binding.signalId;
        stream << binding.signalName << binding.pointId << binding.equipId << binding.unitId
               << binding.unitModelId;
    }

    stream << props_.width << props_.height << props_.background << props_.gridStep << props_.gridVisible
           << props_.snapToGrid;
    stream << props_.backgroundImageName << props_.backgroundImage << props_.customScale
           << static_cast<qint32>(props_.fitMode) << props_.scaleX << props_.scaleY
           << static_cast<qint32>(props_.refreshMs) << props_.realtimeCurve << props_.allowControl
           << props_.allowSetpoint << props_.allowGroundTest;
    stream << static_cast<qint32>(layers_.size());
    for (int i = 0; i < layers_.size(); ++i) {
        stream << layers_.at(i).monitor << layers_.at(i).interlock;
    }

    return bytes;
}

} // namespace canvas
} // namespace arp
