#ifndef ARP_CLIENT_TICKET_WINDOW_H
#define ARP_CLIENT_TICKET_WINDOW_H

#include "arp/operate/sign_types.h"
#include "arp/wf/device_link.h"
#include "arp/wf/operation.h"
#include "arp/wf/ticket.h"
#include "arp/wf/ticket_formatter.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QWidget>
#include <QtGlobal>

#include <functional>

class QAction;
class QButtonGroup;
class QCloseEvent;
class QComboBox;
class QDialog;
class QFormLayout;
class QHBoxLayout;
class QHideEvent;
class QLabel;
class QPushButton;
class QTabWidget;
class QTableWidget;
class QTimer;
class QVBoxLayout;

namespace arp {
namespace ui {
class StatusLabel;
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
 *    加人工、提示、检查项，加挂牌、摘牌项（TicketBuilder::appendPlaceSign、appendRemoveSign），删项、
 *    移项；从典型票、预存票复制为操作票；删票。每次修改立即存库，票回到已开票，要重新预演和审核。
 *  - 审核：系统参数要求审核（CFGWFSYSPARAM.ISNEEDCHECKAFTERTICKET）时「提交审核」→ 另一位值班员
 *    或值长核对口令后「审核批准」，有问题「退回修改」；没批准的票不能执行。
 *  - 预演：逐项给出通过或不通过与违反的规则；不通过的票不能执行。预演时发出模拟遥信覆盖信号，主接线图
 *    叠加模拟位置和「模拟预演态」提示条（任务栏把本窗口收起，让出主接线图；「在主接线图上查看」
 *    也能再让一次）。预演完终态留 setSimulationHoldMs 给的时长（缺省 30 秒）、值班员点「恢复实时
 *    断面」、开始执行或关窗时恢复实时断面；最小化不算关窗。不通过时发 rehearsalFailedAt 让主接线图
 *    框出出错那一项的设备。
 *  - 打印 / 导出票面：按打印模板分页（TicketFormatter），预览、导出 HTML 或文本、打印。
 *  - 执行：核对操作人、监护人后开始；逐项方式每项点「下一项」，人工项、提示项点「确认完成」；「停止」
 *    中止并归档。完成、中止的票进历史票。
 * 要先用值班员或维护用户登录才能编辑、预演、执行；没登录时只能看。
 */
class TicketWindow : public QWidget {
    Q_OBJECT

public:
    explicit TicketWindow(WfService *service, QWidget *parent = nullptr);
    /* 关窗时还在模拟预演态的，先让主接线图恢复实时断面。 */
    ~TicketWindow() override;

    /* 重读四张清单。 */
    void refreshLists();
    bool openTicket(qint64 ticketId);
    qint64 currentTicket() const;
    const wf::Ticket &ticket() const;

    qint64 newTicket(const QString &name, QString *error);
    /* 点图开票：在当前票末尾加一次分或合（没有可编辑的当前票时先新建一张）。 */
    bool addOperation(qint64 EQUIPID, qint64 OPERTYPE, QString *error);
    bool insertOperationAt(int index, qint64 EQUIPID, qint64 OPERTYPE, QString *error);
    bool addItem(qint64 EXECUTETYPE, const QString &text, qint64 YXID, qint64 OPERTYPE,
                 QString *error);
    bool insertItemAt(int index, qint64 EXECUTETYPE, const QString &text, qint64 YXID,
                      qint64 OPERTYPE, QString *error);
    /* 加挂牌项（kExecuteTypePlaceSign）或摘牌项（kExecuteTypeRemoveSign，MODELID 0 为摘全部）。 */
    bool addSignItem(qint64 EXECUTETYPE, qint64 EQUIPID, qint64 MODELID, QString *error);
    bool insertSignItemAt(int index, qint64 EXECUTETYPE, qint64 EQUIPID, qint64 MODELID,
                          QString *error);
    /* 修改既有人工项、提示项或检查项的文字（字节上限 50）。 */
    bool editItemText(int index, const QString &text, QString *error);
    bool removeItem(int index, QString *error);
    bool moveItem(int index, int delta, QString *error);
    /* 从典型票、预存票复制一张操作票并打开它。 */
    bool copyAsOperation(qint64 sourceId, const QString &name, QString *error);
    /* 将当前票另存为预存票（kTicketTypePresaved，值班员及以上）或典型票（kTicketTypeTypical，维护角色）。 */
    bool saveAsTemplate(qint64 ticketType, const QString &name, qint64 *outId, QString *error);
    bool deleteTicket(QString *error);

    bool rehearse(QString *error);
    /* 审核流转（TicketStore::submitForReview、approve、rejectReview）。审核人要另一位值班员或值长，
     * 口令经用户目录核对，不能是本机提交审核的人。 */
    bool submitForReview(QString *error);
    bool approve(const QString &reviewer, const QString &password, QString *error);
    bool rejectReview(QString *error);
    /* 审核一栏的提示（自检用）。 */
    QString reviewText() const;
    /* 当前票的票面（按打印模板分页，TicketFormatter）。 */
    QString ticketHtml() const;
    QString ticketText() const;
    /* 模拟预演结束后主接线图上的模拟位置再留多久（毫秒）才恢复实时断面，缺省 30 秒；0 马上恢复
     * （自检用），小于 0 一直留到值班员点「恢复实时断面」。 */
    void setSimulationHoldMs(int ms);
    int simulationHoldMs() const { return m_holdMs; }
    bool simulating() const { return m_simulating; }
    /* 马上结束模拟预演，主接线图恢复实时断面（提示条上的「恢复实时断面」）。 */
    void endSimulation();
    /* 加挂牌项、加摘牌项对话框里设备的缺省选择：当前选中的票项对应的设备，没有时取票所属间隔的
     * 第一台设备；都没有时为 0。 */
    qint64 defaultEquip() const;
    /* 加摘牌项时可选的牌：设备上实际在挂的每一块（牌名、挂牌人、时间，值是 MODELID），最后一项是
     * 「全部在挂牌」（值 0），它绝不作缺省。 */
    static void fillRemovableSigns(const WfService *service, qint64 EQUIPID, QComboBox *models);
    bool canExecute() const;
    /* 核对执行区里的人员后开始执行；executeMode 是逐项或连续（wf_convention.h）。 */
    bool execute(qint64 executeMode, QString *error);
    bool executing() const;
    void proceed();
    void confirmItem();
    void stop();
    /* 会话变化（登录/切用户）时刷新操作人列表与按钮权限。 */
    void refreshSession();
    /* 会话注销、超时或降权为非操作员时中止在途执行与模拟预演、刷新按钮并清口令。 */
    void abortForSessionChange(const QString &reason = QString());
    /* 中止进程重启后遗留的「执行中」操作票并归档到历史票（需核对当班人员）。 */
    bool abortInterrupted(QString *error);
    /* 电脑钥匙传票与回传（CFGWFKEYCOMMPARAM 非空时工具栏显示入口）。 */
    bool sendTicketToKey(QString *error);
    bool returnTicketFromKey(QString *error);
    void setKeyTransportFactory(
        const std::function<front::ByteTransport *(const wf::KeyLink &, QObject *)> &factory);
    DutyPeopleBox *people() const;

    /* 票项表结果列的文字、底部结论（自检用）。 */
    QString itemResult(int index) const;
    QString summary() const;
    QList<arp::WFHISTORYTICKET> history() const;

signals:
    /* 模拟预演开始：主接线图进入模拟预演态（docs/ui/sld-runtime.md 第 8.4 节）。 */
    void rehearsalSimulationStarted(qint64 ticketId, const QString &name);
    /* 预演推进：这一项通过后，模拟断面上状态遥信 YXID 到了目标位置。 */
    void rehearsalPositionSimulated(qint64 YXID, bool closed);
    /* 预演推进：挂牌项或摘牌项通过后，模拟断面上的安全标示牌列表。 */
    void rehearsalSignsSimulated(const QList<arp::HISSIGNDATA> &signs);
    /* 模拟预演结束（预演完再留一会儿、开始执行、关窗）：主接线图恢复实时断面。 */
    void rehearsalSimulationFinished(qint64 ticketId);
    /* 预演跑完、终态在主接线图上保留：holdMs 同 setSimulationHoldMs，result 是预演结论。 */
    void rehearsalSimulationHolding(qint64 ticketId, int holdMs, const QString &result);
    /* 预演不通过：出错那一项的状态遥信（主接线图框出它的设备闪两下）。 */
    void rehearsalFailedAt(qint64 YXID);
    /* 预演不通过且该项无状态遥信（挂摘牌项或无遥信人工设备）：按设备 ID 定位。 */
    void rehearsalFailedAtEquip(qint64 EQUIPID);
    /* 值班员要在主接线图上看预演（本窗口让出主接线图）。 */
    void diagramViewRequested();

protected:
    void hideEvent(QHideEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    void build();
    void buildEditRow(QWidget *parent, QVBoxLayout *layout);
    void buildReviewRow(QWidget *parent, QHBoxLayout *row);
    QWidget *buildExecution(QWidget *parent);
    void connectRunner();
    void fillList(QTableWidget *table, const QList<arp::WFTICKET> &rows);
    void showTicket();
    void refreshActions();
    bool editable(QString *error) const;
    bool itemsEditable(QString *error) const;
    bool deletable(QString *error) const;
    bool rehearsable(QString *error) const;
    bool operatorAllowed(QString *error) const;
    bool saveItems(const QList<arp::WFTICKETITEM> &items, QString *error);
    int rowOfItemIndex(qint64 itemIndex) const;
    int resolveInsertIndex(int modeData) const;
    QComboBox *insertPosPicker(QDialog *dialog) const;
    bool askOperTermDialog(const QString &title, const QString &initial, bool showInsertPos,
                           QString *outText, int *outPosMode);
    void askEditItem(int index);
    void setSummary(const QString &text);
    void setItemResult(qint64 itemIndex, const QString &text);
    /* 执行器报来的某张票某一项的结果：正显示的票写进表格，别的票先记下。 */
    void setItemResultFor(qint64 ticketId, qint64 itemIndex, const QString &text);
    bool showing(qint64 ticketId) const;
    void pickOperation(qint64 EXECUTETYPE);
    void pickSign(qint64 EXECUTETYPE);
    void askApprove();
    void openPrint();
    bool reviewAllowed(QString *error) const;
    void refreshReview();
    /* 票面抬头：执行中取执行票，已结束取历史票，没执行过的按票头和执行区的人员。 */
    wf::TicketPrintMeta printMeta() const;
    void startSimulation();
    void finishSimulation();
    void askItem(qint64 EXECUTETYPE);
    void onListActivated(QTableWidget *table);
    /* 设备下拉：可输字检索（包含即匹配），缺省选 equip。 */
    QComboBox *equipPicker(QDialog *dialog, bool withStateOnly, qint64 equip) const;
    /* 对话框底部的「确定」「取消」（同其余对话框的命令按钮）；返回「确定」。 */
    static QPushButton *addDialogButtons(QDialog *dialog, QFormLayout *form);
    /* 左边清单跟着右边的票：已归档的票切到「历史票」并选中它；清单里找不到时清空右边。 */
    void syncListToTicket();
    /* 打开一张票，不动左边清单（清单选中行触发时用）。 */
    bool openTicketOnly(qint64 ticketId);
    void refreshStateTone();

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
    ui::StatusLabel *m_state;
    QTableWidget *m_items;
    QList<QPushButton *> m_editButtons;
    QAction *m_copyAction;
    QAction *m_savePresavedAction;
    QAction *m_saveTypicalAction;
    QAction *m_deleteAction;
    QAction *m_rehearseAction;
    QAction *m_keySeparator;
    QAction *m_sendKeyAction;
    QAction *m_returnKeyAction;
    QAction *m_printAction;
    ui::WrapLabel *m_reviewHint;
    QPushButton *m_submit;
    QPushButton *m_approve;
    QPushButton *m_reject;
    // 本机提交审核的人（票号 → 用户名）：审核人不能是他。同步记在 WfService，关窗再开也不丢。
    QHash<qint64, QString> m_submitters;
    // 模拟预演：正在预演的票、它预演开始时的票项（按项号找状态遥信）、模拟挂牌与停留定时器。
    bool m_simulating;
    qint64 m_simTicket;
    QList<arp::WFTICKETITEM> m_simItems;
    QList<arp::HISSIGNDATA> m_simSigns;
    QTimer *m_simHold;
    int m_holdMs;
    QPushButton *m_viewOnDiagram;
    DutyPeopleBox *m_people;
    QButtonGroup *m_mode;
    QPushButton *m_start;
    QPushButton *m_next;
    QPushButton *m_confirm;
    QPushButton *m_stop;
    QLabel *m_current;
    ui::WrapLabel *m_summary;
    std::function<front::ByteTransport *(const wf::KeyLink &, QObject *)> m_keyTransportFactory;
};

}  // namespace client
}  // namespace arp

#endif
