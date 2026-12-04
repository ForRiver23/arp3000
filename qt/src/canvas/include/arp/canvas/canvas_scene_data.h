#ifndef ARP_CANVAS_CANVAS_SCENE_DATA_H
#define ARP_CANVAS_CANVAS_SCENE_DATA_H

#include "arp/canvas/export.h"

#include "chart_schema_records.h"
#include "element_decision.h"
#include "point_binding.h"
#include "table_style.h"

#include <QByteArray>
#include <QColor>
#include <QList>
#include <QPointF>
#include <QString>
#include <QVector>
#include <QtGlobal>

namespace arp {
namespace canvas {

/* 基本图形的种类前缀。kind 以它开头的元素由编辑器按图形画，不走图符库（格式版本 10 起）：
 * line 直线、polyline 折线、rect 矩形、roundrect 圆角矩形、ellipse 椭圆、arc 圆弧、polygon 多边形、
 * text 文字、image 图片、button 画面跳转按钮、analog 遥测数值框。 */
const char kShapeKindPrefix[] = "@shape:";

/* 基本图形的样式。颜色无效（QColor()）表示用画面的缺省墨色。 */
struct ShapeStyle {
    QColor lineColor;
    qreal lineWidth = 1.0;
    int lineStyle = 1;  // Qt::PenStyle：1 实线、2 虚线、3 点线
    bool filled = false;
    QColor fillColor;
    QString fontFamily;
    int fontPointSize = 0;  // 0 取缺省字号
    bool bold = false;
    bool italic = false;
    bool underline = false;
    int textAlign = 0x0081;  // Qt::AlignLeft | Qt::AlignVCenter
    // 数值量（遥测数值框、GRAID 6001）的显示格式，例如 ##.###（小数点后几个 # 保留几位小数，缺省三位），见
    // analog_text.h。
    QString valueFormat;
    qint64 targetPicId = 0;  // 按钮跳转到的画面 PICID
    // 控件（按钮）的动态数据连接（格式版本 17 起，照 NS3000「动态数据连接」，用户 2026-11-17）：
    // linkType 0 不连接、1 画面跳转（targetPicId）、2 系统量（systemFunction，
    // 见 control_action.h）。
    int linkType = 0;
    int systemFunction = 0;
    QString imagePath;       // 图片文件名（只给属性窗显示）
    // 图片元件导入的图片：文件原样存在画面内容里（格式版本 23 起），换了机器、文件挪了都照样画；
    // 用户 2026-11-25「图片现有为虚假元件并非从本机导入图片到界面」。
    QByteArray imageData;
    qreal startAngle = 0.0;  // 圆弧起始角，度
    qreal spanAngle = 90.0;  // 圆弧张角，度
    // 数值量的前缀、后缀和符号（格式版本 11 起）：showPlus 正数前加「+」，showMinus 负数显示「-」
    // （不勾时显示绝对值），showValue 不勾时只显示前缀和后缀。
    QString prefix;
    QString suffix;
    bool showPlus = false;
    bool showMinus = true;
    bool showValue = true;
    // 文字颜色（格式版本 11 起），无效时用线色或画面的缺省墨色。
    QColor textColor;
};

/* 画面属性（格式版本 10 起）。宽高为 0 时按图元范围取；背景色无效时用运行画面的纯黑底。 */
struct CanvasPictureProps {
    qreal width = 0.0;
    qreal height = 0.0;
    QColor background;
    qreal gridStep = 10.0;
    bool gridVisible = true;
    bool snapToGrid = true;
    // 格式版本 15 起（用户 2026-11-17 给的 NS3000「画面属性」截图）：
    // 背景图片（导入的文件原样存在画面内容里，运行画面不再找文件；名称只给属性窗显示）；
    // 比例：自适应（fitMode 0 长与宽都铺满且不变形、1 按长铺满、2 按宽铺满）或自定义百分比；
    // 刷新间隔（毫秒）；实时曲线、遥控允许、遥调允许、接地试跳允许。
    QByteArray backgroundImage;
    QString backgroundImageName;
    bool customScale = false;
    int fitMode = 0;
    qreal scaleX = 100.0;
    qreal scaleY = 100.0;
    int refreshMs = 500;
    bool realtimeCurve = false;
    bool allowControl = true;
    bool allowSetpoint = true;
    bool allowGroundTest = false;
};

/* 图元的名称标注（设备名、设备编号）：图元的附属对象，可以单独拖动，单独设字体、字号、颜色，可以隐藏
 * （格式版本 12 起，docs/ui/sld-style.md 第 6 节）。编辑画面和运行画面画在同一个位置。 */
struct NameLabel {
    // placed 为假时按 sld-style 第 6 节自动摆放（第 12 版之前的画面、新放上来的图元）；为真时标注
    // 左上角在图元原点 (x, y) 加 (dx, dy) 处，移动图元时跟着走。场景单位。
    bool placed = false;
    qreal dx = 0.0;
    qreal dy = 0.0;
    // 隐藏后运行画面不画；编辑画面淡淡地画出来，还能双击改回来。
    bool hidden = false;
    // styled 为假时字体、字号、粗体用缺省（设备编号 14pt，母线名 16pt 粗体）。
    bool styled = false;
    QString fontFamily;
    int fontPointSize = 0;
    bool bold = false;
    bool italic = false;
    // 无效时用缺省的白字。
    QColor color;
};

struct CanvasLayer {
    QString id;
    QString name;
    bool visible = true;
    bool locked = false;
    int zOrder = 0;
    // 格式版本 15 起：监控（运行画面显示这一层）、五防（这一层的图元参与五防闭锁显示）。
    bool monitor = true;
    bool interlock = false;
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
    // 基本图形（格式版本 10 起）：points 是相对 (x, y) 的顶点（直线、折线、多边形），style 是线、填充、文字样式。
    QVector<QPointF> points;
    ShapeStyle style;
    // 格式版本 11 起：透明度 0～100（100 不透明）；隐藏关联是决定图元显隐的遥信（signalId 为 0
    // 表示没有）， 运行时该遥信为 1（合）就不显示图元。elementId 不用。
    int opacity = 100;
    PointBinding hideLink;
    // 格式版本 12 起：名称标注的位置和字体（基本图形不用）。
    NameLabel nameLabel;
    // 格式版本 13 起：电压等级是「自动（按接线）」还是手工指定（voltage_inference.h）。
    // 自动时电压值是组态工具最近一次识别的结果（没识别出来时是图元库里选的或原来的值），
    // 运行画面直接用。第 13 版之前的画面读进来：电压为 0 的按自动，非 0 的按手工。
    bool voltageAuto = true;
    bool lowVoltageAuto = true;
    // 格式版本 18 起：变压器各侧绕组的接线方式（symbols::WindingConnection：
    // 0 无、1 Y、2 YN、3 Δ），画在绕组圆里（用户 2026-11-17）。双绕组只用高压侧和低压侧。
    int windingHigh = 0;
    int windingMiddle = 0;
    int windingLow = 0;
    // 格式版本 19 起：A/B 双网元件（用户 2026-11-17）的 A网、B网遥信（RTDIGITAL.YXSIGNALID；
    // 装置取 RTUNITINFO.AYXID、BYXID，节点取 RTNODEINFO.CARD1YXID、CARD2YXID；0 表示没关联）
    // 和面板上写的型号。
    qint64 netAYxId = 0;
    qint64 netBYxId = 0;
    QString netModel;
    // 格式版本 20 起：新能源动态元件（用户 2026-11-17）的辅助遥测（RTANALOG.YCSIGNALID：
    // 储能的充放电功率、风向的风速；0 表示没关联）和量程（光伏、风机的额定容量，
    // 日照的辐照度上限，0 表示不画比例；储能的额定功率，只定充放电箭头的快慢，0 按固定速度）。
    // 主测点是图元的数据关联。
    qint64 auxYcId = 0;
    double fullScale = 0.0;
    // 格式版本 21 起：直线、折线首、末端点吸附的图元和端子号（line_attach.h，用户 2026-11-19
    // 「工具栏创建的线条…像连线一样跟元件走」）；图元为空表示这一端不吸附。
    QString startElementId;
    int startPort = 0;
    QString endElementId;
    int endPort = 0;
    // 格式版本 22 起：信号表格元件（GRAID 6004、6005，用户 2026-11-23）的列、行数和各行关联的信号
    // （table_style.h）。columns 为空表示没配过，画的时候按 GRAID 取缺省（tableStyleOf）。
    TableStyle table;
};

/* 元素是不是基本图形，是的话返回去掉前缀的种类名（line、rect……），否则返回空串。 */
ARP_CANVAS_EXPORT QString shapeKindOf(const CanvasElement &element);

struct CanvasWire {
    QString id;
    QString layerId;
    QString fromElementId;
    int fromPort = 0;
    QString toElementId;
    int toPort = 0;
    // 格式版本 14 起（用户 2026-11-17「线宽线形需要能够配置」）：线宽（场景单位，0 取缺省 2）、
    // 线型（Qt::PenStyle：1 实线、2 虚线、3 点线、4 点划线）、颜色（无效时黑底按两端的电压色、浅底用连线色）。
    qreal lineWidth = 0.0;
    int lineStyle = 1;
    QColor color;
};

class ARP_CANVAS_EXPORT CanvasSceneData {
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

    const CanvasPictureProps &props() const { return props_; }
    CanvasPictureProps &props() { return props_; }

    /* id 对应的图元；没有时返回空指针。原先编辑场景、属性窗、文字属性窗等各写一个 findElement。 */
    CanvasElement *findElement(const QString &id);
    const CanvasElement *findElement(const QString &id) const;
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
    CanvasPictureProps props_;

    static const quint32 kFormatMagic;
    static const quint32 kFormatVersion;
    static const quint32 kFormatVersionLegacy;
};

} // namespace canvas
} // namespace arp

#endif
