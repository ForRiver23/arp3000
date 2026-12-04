#ifndef ARP_UI_WIDGETS_H
#define ARP_UI_WIDGETS_H

#include "arp/ui/export.h"

#include "arp/ui/status_tone.h"

#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QTableView>

class QFontComboBox;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace arp {
namespace ui {

/* 统一行高、选择色和只读方式的表格。行高由 Metrics::rowHeight 决定。 */
class ARP_UI_EXPORT DataTable : public QTableView {
public:
    explicit DataTable(QWidget *parent = nullptr);

    /* 列宽按内容（用户 2026-11-17「列宽应该按需展开，多余部分允许空白」）：可拖动的列各按表头和
     * 看得见的行量宽，限在 minChars 到 maxChars 个平均字宽之间；最后一列不拉满，表格右边多出来的
     * 宽度留空。自动按内容的列（ResizeToContents）由表头自己量，不动；隐藏列不动。内容变了再调一次。
     * 表头字两边留空；表里没有行、或这一列各行都还空着（如还没填的 IP）时，这一列至少
     * kEmptyColumnChars 个字宽（不超过 maxChars），填的时候放得下
     * （用户 2026-11-25「优化表格列宽显示」）。 */
    static void fitColumns(QTableView *view, int minChars = 4, int maxChars = 40);

    static const int kEmptyColumnChars = 12;
    /* 判断一列是不是各行都空着时最多看的行数。 */
    static const int kBlankScanRows = 200;
};

/* 命令按钮的三种角色：主操作、次要操作、撤销。用底色、字色和字重区分，不用 QSS。
 * 纸面上主操作是白底黑字粗体（与灰底的普通按钮分开），次要操作粗体，撤销是普通字重。 */
enum class CommandRole {
    Primary,
    Secondary,
    Cancel
};

class ARP_UI_EXPORT CommandButton : public QPushButton {
public:
    CommandButton(const QString &text, CommandRole role, QWidget *parent = nullptr);
    CommandRole commandRole() const;

    /* 已有的按钮（如 .ui 或旧代码里建的 QPushButton）按角色着色，角色可以随状态切换。 */
    static void applyRole(QPushButton *button, CommandRole role);

private:
    CommandRole m_role;
};

/* 按状态类别着色的文字标签。 */
class ARP_UI_EXPORT StatusLabel : public QLabel {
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
class ARP_UI_EXPORT WrapLabel : public QLabel {
public:
    explicit WrapLabel(const QString &text = QString(), QWidget *parent = nullptr);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void fitHeight();
};

/* 带标题的面板：标题在上，内容放进 bodyLayout()。 */
class ARP_UI_EXPORT Panel : public QFrame {
public:
    explicit Panel(const QString &caption, QWidget *parent = nullptr);
    QVBoxLayout *bodyLayout() const;

private:
    QVBoxLayout *m_body;
};

/* 统一的提示框，替代各处零散的 QMessageBox 调用。 */
class ARP_UI_EXPORT Notice {
public:
    static void warning(QWidget *parent, const QString &title, const QString &text);
    static void information(QWidget *parent, const QString &title, const QString &text);
    /* 「确定 / 取消」二选一，缺省按钮是取消。按了确定返回 true。 */
    static bool confirm(QWidget *parent, const QString &title, const QString &text);
    /* 删除、导入、切换库这类改了就收不回的操作：警告图标，动作按钮写动作本身（「删除」「导入」），
     * 缺省按钮是取消，回车不会误执行。按了动作按钮返回 true。 */
    static bool confirmAction(QWidget *parent, const QString &title, const QString &text,
                              const QString &action);
};

/* 字体下拉框：弹出列表和别的下拉框一样只写字体名。Qt 自带的条目画法在每个字体前画一个彩色「TT」
 * 小图标、后面一段示例字，和单色细线的界面图标割裂（用户 2026-11-26「图标统一风格」）；它在
 * QFontComboBox 自己的构造里装上，样式的 polish 赶不上，所以界面上的字体下拉框都从这里建。 */
class ARP_UI_EXPORT FontBox {
public:
    static QFontComboBox *create(QWidget *parent);
};

/* 选择窗里的树按搜索框筛选：只看叶子的文字（不分大小写），找到的叶子连同上层留着，其余藏起来；
 * 搜索字非空时全部展开。选点窗、选设备窗共用（原先各写一份）。 */
class ARP_UI_EXPORT TreeFilter {
public:
    static void apply(QTreeWidget *tree, const QString &needle);

private:
    static bool filterItem(QTreeWidgetItem *item, const QString &needle);
};

} // namespace ui
} // namespace arp

#endif
