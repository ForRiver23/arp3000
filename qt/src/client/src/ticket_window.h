#ifndef ARP_CLIENT_TICKET_WINDOW_H
#define ARP_CLIENT_TICKET_WINDOW_H

#include "arp/wf/operation.h"
#include "arp/wf/ticket.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QWidget>
#include <QtGlobal>

class QAction;
class QButtonGroup;
class QLabel;
class QPushButton;
class QTabWidget;
class QTableWidget;
class QVBoxLayout;

namespace arp {
namespace ui {
class WrapLabel;
}

namespace client {

class DutyPeopleBox;
class WfService;

/*
 * 操作票窗口（docs/ui/wf-client.md 第 3 节）。左边按票的种类列清单（操作票、典型票、预存票、历史票），
 * 右边是选中的票：票项表（序号、类型、内容、结果），编辑按钮，下面是执行区（人员、方式、开始执行、
 * 下一项、确认完成、停止）和一行结论。
 *  - 编辑：新建、点图开票（主接线图右键「加入操作票」或「加操作项…」，TicketBuilder::appendOperation）、
 *    加人工、提示、检查项，删项、移项；从典型票、预存票复制为操作票；删票。每次修改立即存库，票回到
 *    已开票，要重新预演。
 *  - 预演：逐项给出通过或不通过与违反的规则；不通过的票不能执行。
 *  - 执行：核对操作人、监护人后开始；逐项方式每项点「下一项」，人工项、提示项点「确认完成」；「停止」
 *    中止并归档。完成、中止的票进历史票。
 * 要先用值班员或维护用户登录才能编辑、预演、执行；没登录时只能看。
 */
class TicketWindow : public QWidget {
    Q_OBJECT

public:
    explicit TicketWindow(WfService *service, QWidget *parent = nullptr);

    /* 重读四张清单。 */
    void refreshLists();
    bool openTicket(qint64 ticketId);
    qint64 currentTicket() const;
    const wf::Ticket &ticket() const;

    qint64 newTicket(const QString &name, QString *error);
    /* 点图开票：在当前票末尾加一次分或合（没有可编辑的当前票时先新建一张）。 */
    bool addOperation(qint64 EQUIPID, qint64 OPERTYPE, QString *error);
    bool addItem(qint64 EXECUTETYPE, const QString &text, qint64 YXID, qint64 OPERTYPE,
                 QString *error);
    bool removeItem(int index, QString *error);
    bool moveItem(int index, int delta, QString *error);
    /* 从典型票、预存票复制一张操作票并打开它。 */
    bool copyAsOperation(qint64 sourceId, const QString &name, QString *error);
    bool deleteTicket(QString *error);

    bool rehearse(QString *error);
    bool canExecute() const;
    /* 核对执行区里的人员后开始执行；executeMode 是逐项或连续（wf_convention.h）。 */
    bool execute(qint64 executeMode, QString *error);
    bool executing() const;
    void proceed();
    void confirmItem();
    void stop();
    DutyPeopleBox *people() const;

    /* 票项表结果列的文字、底部结论（自检用）。 */
    QString itemResult(int index) const;
    QString summary() const;
    QList<arp::WFHISTORYTICKET> history() const;

private:
    void build();
    void buildEditRow(QWidget *parent, QVBoxLayout *layout);
    QWidget *buildExecution(QWidget *parent);
    void connectRunner();
    void fillList(QTableWidget *table, const QList<arp::WFTICKET> &rows);
    void showTicket();
    void refreshActions();
    bool editable(QString *error) const;
    bool operatorAllowed(QString *error) const;
    bool saveItems(const QList<arp::WFTICKETITEM> &items, QString *error);
    void setSummary(const QString &text);
    void setItemResult(qint64 itemIndex, const QString &text);
    /* 执行器报来的某张票某一项的结果：正显示的票写进表格，别的票先记下。 */
    void setItemResultFor(qint64 ticketId, qint64 itemIndex, const QString &text);
    bool showing(qint64 ticketId) const;
    void pickOperation(qint64 EXECUTETYPE);
    void askItem(qint64 EXECUTETYPE);
    void onListActivated(QTableWidget *table);

    WfService *m_service;
    wf::Ticket m_ticket;
    bool m_loaded;
    // 执行器在等操作人：逐项方式的「下一项」、人工项和提示项的「确认完成」。
    bool m_waitProceed;
    bool m_waitConfirm;
    QHash<qint64, QString> m_results;  // 票项号 → 结果列文字（预演、执行时的），当前显示的票
    // 没在显示的票的结果列文字（票号 → 票项号 → 文字）：切走再切回来时照样显示执行到哪一步。
    QHash<qint64, QHash<qint64, QString> > m_otherResults;
    QHash<qint64, qint64> m_createModes;
    QTabWidget *m_lists;
    QTableWidget *m_operationList;
    QTableWidget *m_typicalList;
    QTableWidget *m_presavedList;
    QTableWidget *m_historyList;
    QLabel *m_title;
    QLabel *m_state;
    QTableWidget *m_items;
    QList<QPushButton *> m_editButtons;
    QAction *m_copyAction;
    QAction *m_deleteAction;
    QAction *m_rehearseAction;
    DutyPeopleBox *m_people;
    QButtonGroup *m_mode;
    QPushButton *m_start;
    QPushButton *m_next;
    QPushButton *m_confirm;
    QPushButton *m_stop;
    QLabel *m_current;
    ui::WrapLabel *m_summary;
};

}  // namespace client
}  // namespace arp

#endif
