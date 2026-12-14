#ifndef ARP_CLIENT_REMOVE_SIGN_DIALOG_H
#define ARP_CLIENT_REMOVE_SIGN_DIALOG_H

#include "arp/operate/sign_types.h"

#include <QDialog>
#include <QList>
#include <QString>
#include <QtGlobal>

class QPushButton;
class QTableWidget;

namespace arp {
namespace ui {
class StatusLabel;
class WrapLabel;
}  // namespace ui

namespace client {

class DutyPeopleBox;
class WfService;

/*
 * 主接线图右键「摘牌…」（docs/ui/wf-client.md 第 4 节）：列出设备上全部在挂牌（名称、闭锁、挂牌人、
 * 挂牌时间到秒、HISSIGNDATA.ID），一块一块地摘。防误：
 *  - 打开和每摘完一块都不自动选行，没选中时「摘牌」不能点；缺省按钮是「关闭」，回车不会摘牌；
 *  - 点「摘牌」先按牌名、闭锁、挂牌人和时间确认一次，缺省取消；
 *  - 谁挂谁摘：本人挂的提示类牌直接摘；本人挂的闭锁类牌摘牌人再输一遍口令；不是本人挂的，摘牌人
 *    输口令、另选一位值班员或值长监护并输口令（经用户目录核对，监护人不能是本人），核对通过才按
 *    RemoveSignRequest 提交（requireSamePersonOrSupervisor 为真）。
 * 「摘牌确认」一栏始终在，用不到的行置灰，对话框高度不跳。每摘一块写明设备还剩几块。
 * 要值班员或维护登录。
 */
class RemoveSignDialog : public QDialog {
    Q_OBJECT

public:
    RemoveSignDialog(WfService *service, qint64 EQUIPID, QWidget *parent = nullptr);

    /* 设备现在的在挂牌块数（表里的行数）。 */
    int signCount() const;
    /* 选中一块（HISSIGNDATA.ID）；没有这一块时返回假。 */
    bool selectSign(qint64 signHistoryId);
    qint64 selectedSign() const;
    /* 选中的牌不是当前用户挂的，要监护人代摘确认。 */
    bool needsSupervisor() const;
    /* 选中的牌要摘牌人输口令：代摘，或本人摘闭锁类牌。 */
    bool needsPassword() const;
    /* 表里第 row 行那一块的 HISSIGNDATA.ID；没有这一行时为 0。 */
    qint64 signIdAt(int row) const;
    /* 「摘牌」前的确认文字（牌名、闭锁、挂牌人、时间），没选中时为空。 */
    QString confirmText() const;
    QPushButton *removeButton() const { return m_remove; }
    QPushButton *closeButton() const { return m_close; }
    DutyPeopleBox *people() const { return m_people; }
    /* 摘下选中的一块；成功时 remaining 是设备还剩的在挂牌块数。 */
    bool removeSelected(QString *error);
    int remaining() const { return m_remaining; }
    QString message() const;

signals:
    /* 摘牌已落库，挂牌快照已刷新。 */
    void signRemoved(qint64 EQUIPID, qint64 signHistoryId, int remaining);

private:
    void build();
    void reload();
    void refreshActions();
    bool allowed(QString *error) const;
    const arp::HISSIGNDATA *selectedRow() const;
    void setMessage(const QString &text, bool failed);

    WfService *m_service;
    qint64 m_equip;
    QList<arp::HISSIGNDATA> m_signs;
    int m_remaining;
    ui::WrapLabel *m_count;
    QTableWidget *m_table;
    ui::WrapLabel *m_proxyHint;
    DutyPeopleBox *m_people;
    ui::StatusLabel *m_status;
    QPushButton *m_remove;
    QPushButton *m_close;
};

}  // namespace client
}  // namespace arp

#endif
