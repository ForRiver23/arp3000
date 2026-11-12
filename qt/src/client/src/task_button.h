#ifndef ARP_CLIENT_TASK_BUTTON_H
#define ARP_CLIENT_TASK_BUTTON_H

#include <QBasicTimer>
#include <QColor>
#include <QToolButton>

namespace arp {
namespace client {

/*
 * 任务栏上的按钮（docs/ui/runtime-shell.md 第 2 节），整块自绘，不用样式表：
 * - Start：「系统」开始按钮，强调色底，文字加粗；
 * - Window：窗口按钮，窗口打开时底部画一条强调色指示线；
 * - Plain：普通扁平按钮（登录、告警）。
 * 底色只在悬停、按下、窗口打开或 setFilled(true) 时画；填充色取 QPalette::Button，字色取 QPalette::ButtonText，
 * 所以告警时只要改调色板就能上色。文字左侧可画一个图形或一盏状态灯，灯可按 1 Hz 闪烁。
 */
class TaskButton : public QToolButton {
public:
    enum class Kind { Start, Window, Plain };
    enum class Glyph { None, Menu, Diagram, Table };

    TaskButton(Kind kind, const QString &text, QWidget *parent = nullptr);

    Kind kind() const;
    void setGlyph(Glyph glyph);
    // 窗口按钮：对应的窗口是否已打开。
    void setActive(bool active);
    bool isActive() const;
    // 常驻填充（取 QPalette::Button），用于登录前的「登录」和有未确认告警时的「告警」。
    void setFilled(bool filled);
    bool isFilled() const;
    void setLamp(const QColor &color, bool blinking);
    void clearLamp();
    bool hasLamp() const;
    bool lampBlinking() const;
    // 窄屏时只画图形或灯，文字移到提示里。
    void setTextShown(bool shown);
    bool textShown() const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void timerEvent(QTimerEvent *event) override;

private:
    int padding() const;
    int glyphSize() const;
    void paintGlyph(QPainter *painter, const QRectF &box, const QColor &color) const;

    Kind m_kind;
    Glyph m_glyph;
    bool m_active;
    bool m_filled;
    bool m_hasLamp;
    bool m_lampBlinking;
    bool m_lampLit;
    bool m_textShown;
    QColor m_lampColor;
    QBasicTimer m_blink;
};

} // namespace client
} // namespace arp

#endif
