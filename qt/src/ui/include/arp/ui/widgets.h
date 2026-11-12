#ifndef ARP_UI_WIDGETS_H
#define ARP_UI_WIDGETS_H

#include "arp/ui/status_tone.h"

#include <QBasicTimer>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QTableView>

class QPainter;
class QRectF;
class QVBoxLayout;

namespace arp {
namespace ui {

/* 统一行高、选择色和只读方式的表格。行高由 Metrics::rowHeight 决定。 */
class DataTable : public QTableView {
public:
    explicit DataTable(QWidget *parent = nullptr);
};

/* 命令按钮的三种角色：主操作、次要操作、撤销。用底色和字色区分，不用 QSS。 */
enum class CommandRole {
    Primary,
    Secondary,
    Cancel
};

class CommandButton : public QPushButton {
public:
    CommandButton(const QString &text, CommandRole role, QWidget *parent = nullptr);
    CommandRole commandRole() const;

private:
    CommandRole m_role;
};

/* 按状态类别着色的文字标签。 */
class StatusLabel : public QLabel {
public:
    explicit StatusLabel(const QString &text = QString(), QWidget *parent = nullptr);
    void setTone(StatusTone tone, bool unrestored = true);
    StatusTone tone() const;

private:
    StatusTone m_tone;
};

/*
 * 自动换行的说明文字。宽度变化时把最小高度设成换行后需要的高度，
 * 所以放进滚动区或窄侧栏也不会被截掉（QScrollArea 不按 heightForWidth 分配高度）。
 */
class WrapLabel : public QLabel {
public:
    explicit WrapLabel(const QString &text = QString(), QWidget *parent = nullptr);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void fitHeight();
};

/* 带标题的面板：标题在上，内容放进 bodyLayout()。 */
class Panel : public QFrame {
public:
    explicit Panel(const QString &caption, QWidget *parent = nullptr);
    QVBoxLayout *bodyLayout() const;

private:
    QVBoxLayout *m_body;
};

/*
 * 圆形状态灯。灯色取 StatusColors::lamp；闪烁按 1 Hz（亮、暗各 500 ms），
 * 用于未确认的告警，与主接线图的闪烁频率一致。直径按字高量出，不写死像素。
 */
class StatusLamp : public QWidget {
public:
    explicit StatusLamp(QWidget *parent = nullptr);

    void setTone(StatusTone tone, bool unrestored = true);
    StatusTone tone() const;
    QColor color() const;
    void setBlinking(bool blinking);
    bool isBlinking() const;
    // 闪烁时当前相位是否亮；不闪时总是亮。
    bool isLit() const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    // 别的控件（任务栏按钮、页签）画同一种灯时用这里，保证外观一致。
    static void paintLamp(QPainter *painter, const QRectF &rect, const QColor &color, bool lit);
    static int diameterFor(const QFontMetrics &metrics);

protected:
    void paintEvent(QPaintEvent *event) override;
    void timerEvent(QTimerEvent *event) override;

private:
    StatusTone m_tone;
    bool m_unrestored;
    bool m_blinking;
    bool m_lit;
    QBasicTimer m_timer;
};

/* 统一的提示框，替代各处零散的 QMessageBox 调用。 */
class Notice {
public:
    static void warning(QWidget *parent, const QString &title, const QString &text);
    static void information(QWidget *parent, const QString &title, const QString &text);
};

} // namespace ui
} // namespace arp

#endif
