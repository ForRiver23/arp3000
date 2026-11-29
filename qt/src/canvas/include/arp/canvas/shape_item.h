#ifndef ARP_CANVAS_SHAPE_ITEM_H
#define ARP_CANVAS_SHAPE_ITEM_H

#include "arp/canvas/export.h"

#include "arp/canvas/canvas_scene_data.h"
#include "arp/canvas/sld_decision.h"

#include <QByteArray>
#include <QFont>
#include <QGraphicsItem>
#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QVector>

namespace arp {
namespace canvas {

/* 基本图形没给宽高时的缺省尺寸（场景单位）。 */
ARP_CANVAS_EXPORT QSizeF defaultShapeSize(const QString &shape);
/* 直线、折线、多边形按顶点画，不按宽高。 */
ARP_CANVAS_EXPORT bool shapeUsesPoints(const QString &shape);
/* 折线类图形的顶点：没存顶点时按缺省尺寸给一组。 */
ARP_CANVAS_EXPORT QVector<QPointF> shapePoints(const CanvasElement &element, const QString &shape);
ARP_CANVAS_EXPORT QSizeF shapeSize(const CanvasElement &element, const QString &shape);

/*
 * 基本图形：直线、折线、矩形、圆角矩形、椭圆、圆弧、多边形、文字、图片、控件（按钮）、遥测数值框。
 * 编辑画面（组态工具）和运行画面（arp_client）共用这一个画法，两边画得一样。
 * 运行画面上不能拖、不能选；控件显示手形光标，「系统时间」控件的字由场景按时刻换（setDisplayText）。
 */
class ARP_CANVAS_EXPORT ShapeItem : public QGraphicsItem {
public:
    explicit ShapeItem(const CanvasElement &element);

    QString elementId() const { return m_element.id; }
    const CanvasElement &element() const { return m_element; }

    /* 图元占的范围：存的外框；文字比外框大时连字一起算，选中框、控制点、鼠标命中都按它，
     * 看得见的字都点得中，拖动时也不会把出框的字留在原处。 */
    QRectF body() const;
    QRectF boundingRect() const override;
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;

    void setRuntime(bool runtime);
    /* 换成新的图形数据（编辑时拖端点、线跟着端子走时就地更新，不整幅重建）。 */
    void setElement(const CanvasElement &element);
    bool isRuntime() const { return m_runtime; }
    /* 运行时代替图元文字显示的字（「系统时间」控件的当前时刻）；空串表示照图元文字。 */
    void setDisplayText(const QString &text);
    QString displayText() const { return m_displayText; }
    /* 遥测数值框（@shape:analog）的运行显示状态与闪烁相位（sld-runtime 第 5、7 节）。 */
    void setDisplayState(const DisplayState &state);
    void setFlashPhase(bool on);
    bool hasDisplayState() const { return m_hasDisplay; }
    const DisplayState &displayState() const { return m_display; }

protected:
    QVariant itemChange(GraphicsItemChange change, const QVariant &value) override;

private:
    /* 存的外框（直线类取顶点范围）。 */
    QRectF frame() const;
    /* 人工置数、封锁的小方牌（左侧、与顶边对齐）。 */
    QRectF manualBadgeRect() const;
    /* 字号按场景单位给（磅数按 96 DPI 折成像素），量出来的范围和画出来的一致，不随屏幕 DPI 变。 */
    QFont textFont() const;
    /* 要画的字、画在哪个框里、怎么对齐；不画字的图形返回空串。 */
    QString textLayout(QRectF *rect, int *align) const;
    QRectF measureText() const;
    /* 遥测数值框：外框 r，墨色 ink（图形颜色缺省）。 */
    void paintAnalogValue(QPainter *painter, const QRectF &r, const QColor &ink);
    /* 图片元件要画的图：画面内容里存的图片（解一次，字节变了再解），老画面按文件名读。 */
    const QImage &image();

    CanvasElement m_element;
    QString m_shape;
    QByteArray m_imageBytes;
    QImage m_image;
    QRectF m_textBounds;
    QString m_displayText;
    DisplayState m_display;
    bool m_hasDisplay;
    bool m_flashOn;
    bool m_runtime;
};

}  // namespace canvas
}  // namespace arp

#endif
