#ifndef ARP_UI_WIDGETS_H
#define ARP_UI_WIDGETS_H

#include "arp/ui/status_tone.h"

#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QTableView>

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

/* 带标题的面板：标题在上，内容放进 bodyLayout()。 */
class Panel : public QFrame {
public:
    explicit Panel(const QString &caption, QWidget *parent = nullptr);
    QVBoxLayout *bodyLayout() const;

private:
    QVBoxLayout *m_body;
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
