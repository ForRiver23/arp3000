#ifndef ARP_CANVAS_NAME_LABEL_ITEM_H
#define ARP_CANVAS_NAME_LABEL_ITEM_H

#include "arp/canvas/export.h"

#include "arp/canvas/canvas_scene_data.h"

#include <QColor>
#include <QFont>
#include <QGraphicsItem>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>

namespace arp {
namespace canvas {

class NodeGraphicsItem;

/* 名称标注的字体。字号按场景单位给（磅数按 96 DPI 折成像素），编辑画面和运行画面画出来一样大，
 * 不随屏幕 DPI 变。没设过字体时设备编号 14pt、母线名 16pt 粗体（sld-style 第 6 节）。 */
ARP_CANVAS_EXPORT QFont nameLabelFont(const NameLabel &label, bool bus);
/* 名称标注的颜色。没设过时黑底上白字，浅底上用墨色。 */
ARP_CANVAS_EXPORT QColor nameLabelColor(const NameLabel &label, bool onDark);
/* 名称框的大小：按字体量出的整段字（可以多行）。 */
ARP_CANVAS_EXPORT QSizeF nameLabelSize(const QString &text, const QFont &font);
/* 光字牌牌面里写字的区域（body 是牌子的外框）：去掉边框再留一点边。 */
ARP_CANVAS_EXPORT QRectF annunciatorTextRect(const QRectF &body);
/* 光字牌上的字号：从 base 往下减，直到 text 在 box 里折行后放得下，最小 9 像素。 */
ARP_CANVAS_EXPORT QFont fitAnnunciatorFont(const QString &text, const QFont &base, const QSizeF &box);
/* 最小字号也放不下时末尾省略。 */
ARP_CANVAS_EXPORT QString elideAnnunciatorText(const QString &text, const QFont &font, const QSizeF &box);
/* 运行画面上不画名称：设成隐藏的，以及没挪过位置的避雷器（与参考画面一致，免得挤在分支旁）。 */
ARP_CANVAS_EXPORT bool nameLabelHidden(const NameLabel &label, qint64 graId);

/*
 * 图元的名称标注（设备名、设备编号），图元的附属对象（docs/ui/sld-style.md 第 6 节）。
 * 不是图元的子项：图元旋转、缩放时字不跟着转。存了偏移的摆在图元原点加偏移处，没存的按规范摆在
 * 图形旁边；图元移动时跟着走。编辑画面里可以单独选中、拖动（拖动后记下偏移）、双击改字体；
 * 运行画面只读，遥测值写在名称下方一行，点名称等于点图元。
 * 光字牌的字和牌子是一体的（用户 2026-11-25「光字牌元件拖动信号关联应该将文字与元件合并避免后期
 * 移动导致的错位」）：字总写在牌面里，不能单独选中、拖开，点在字上就是点在牌子上。
 */
class ARP_CANVAS_EXPORT NameLabelItem : public QGraphicsItem {
public:
    NameLabelItem(NodeGraphicsItem *node, const QString &text, const NameLabel &label);
    ~NameLabelItem() override;

    NodeGraphicsItem *node() const { return m_node; }
    QString elementId() const;
    QString text() const { return m_text; }
    const NameLabel &label() const { return m_label; }
    /* 名称框（不含遥测值），本项坐标，左上角是原点。 */
    QRectF nameRect() const;
    /* 名称画不画：全局名称开关关掉、没有字时不画；运行画面上不画 nameLabelHidden 的。 */
    bool nameShown() const;
    /* 运行画面上不画的名称，编辑画面上淡淡地画，还能双击改回来。只在选中（标注或图元）、鼠标停在
     * 上面，或画面的「显示隐藏文字」开着时画，免得叠在别的名称上糊成一片。 */
    bool nameFaded() const;
    /* 隐藏的名称现在画不画（nameFaded 的才有意义）。 */
    bool fadedVisible() const;
    /* 字和图元是一体的（光字牌）：不能单独拖动、选中，鼠标点到的是图元。 */
    bool mergedWithSymbol() const;

    void setRuntime(bool runtime);
    /* 全局的名称开关（WiringScene::setSymbolNamesVisible）。 */
    void setNamesOn(bool on);
    /* 按图元现在的位置和外形重新摆。 */
    void follow();
    /* 名称、遥测值或决策预览的标记变了：重新量尺寸、重画。 */
    void refresh();

    QRectF boundingRect() const override;
    QPainterPath shape() const override;
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;

protected:
    QVariant itemChange(GraphicsItemChange change, const QVariant &value) override;
    void hoverEnterEvent(QGraphicsSceneHoverEvent *event) override;
    void hoverLeaveEvent(QGraphicsSceneHoverEvent *event) override;

private:
    friend class NodeGraphicsItem;

    NameLabelItem(const NameLabelItem &) = delete;
    NameLabelItem &operator=(const NameLabelItem &) = delete;

    bool isBus() const;
    bool onTile() const;
    QString shownText() const;
    QFont shownFont() const;
    QRectF valueRect() const;
    QPointF autoPosition() const;
    void measure();
    void paintValue(QPainter *painter);

    NodeGraphicsItem *m_node;
    QString m_text;
    NameLabel m_label;
    bool m_runtime;
    bool m_namesOn;
    bool m_following;
    // 鼠标停在标注上（编辑画面）：隐藏的名称这时才淡淡画出来。
    bool m_hovered;
    QSizeF m_nameSize;
    QRectF m_valueRect;
};

}  // namespace canvas
}  // namespace arp

#endif
