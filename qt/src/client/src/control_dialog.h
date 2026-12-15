#ifndef ARP_CLIENT_CONTROL_DIALOG_H
#define ARP_CLIENT_CONTROL_DIALOG_H

#include "arp/wf/operation.h"
#include "arp/wf/control_sink.h"

#include <QDialog>
#include <QString>
#include <QTimer>
#include <QtGlobal>

class QButtonGroup;
class QLabel;
class QPushButton;

namespace arp {
namespace ui {
class StatusLabel;
class WrapLabel;
}  // namespace ui

namespace client {

class DutyPeopleBox;
class WfService;

/* 要遥控的对象：遥控号，以及（可为 0，由五防配置补齐的）设备、状态遥信。名称用于显示。 */
struct ControlTarget {
    qint64 CTRLSIGNALID = 0;
    qint64 EQUIPID = 0;
    qint64 YXID = 0;
    QString deviceName;
};

/*
 * 遥控确认对话框（docs/ui/wf-client.md 第 2 节）。选了分闸或合闸就经五防入口校验（一体化或独立装置，
 * 按配置），照实显示入口给的提示，颜色和图标按允许下发的缘由（不查、通过、按设置允许、闭锁退出、
 * 不允许）；不允许下发时「选择」不能点。核对操作人、监护人后「选择」：再校验一次，允许才下发选择；
 * 返校成功后「执行分闸 / 执行合闸」。命令里照实带五防结果、违反的规则、人名（闭锁退出时下发的不通过
 * 遥控带不通过和规则号）。读不回遥控结果时不能遥控（与操作票一致）。
 * 不留悬空的选择：等返校超时、结论读丢、等返校或返校后关窗，都补发撤销；等返校、等执行结果时关窗先确认。
 * 「当前位置」每秒和每次换阶段刷新，置数、封锁时注明并用提醒色。
 */
class ControlDialog : public QDialog {
    Q_OBJECT

public:
    enum class Stage { Choose, Checking, Blocked, Ready, Selecting, Selected, Executing, Done };

    ControlDialog(WfService *service, const ControlTarget &target, QWidget *parent = nullptr);
    ~ControlDialog() override;

    /* 分闸 kOperTypeOpen、合闸 kOperTypeClose；选了就开始校验。 */
    void setOperType(qint64 OPERTYPE);
    qint64 operType() const;
    Stage stage() const;
    const wf::CheckResult &lastCheck() const;
    /* 最近一次下发的命令（自检核对字段）。 */
    const wf::ControlOrder &lastOrder() const;
    QString wfText() const;
    QString statusText() const;
    bool canSelect() const;
    bool canExecute() const;
    bool canCancel() const;
    DutyPeopleBox *people() const;
    void setResultTimeoutMs(int ms);

    /* 「选择」「执行」「撤销」（按钮也走这里）。不能做时返回假并给出原因。 */
    bool select(QString *error);
    bool execute(QString *error);
    bool cancelControl(QString *error);
    /* 会话注销、超时或降权时由任务栏调用：作废在途校验、撤销悬空选择并立即关闭（不弹关闭确认框）。 */
    void abortForSessionChange(const QString &reason = QString());

signals:
    void stageChanged();

protected:
    void done(int result) override;
    void reject() override;

private:
    void build();
    void startCheck(bool thenSelect);
    void onChecked(const wf::CheckResult &result, bool thenSelect);
    void sendSelect();
    void poll();
    void setStage(Stage stage, const QString &status);
    void refreshButtons();
    void refreshPosition();
    void sendCancel();
    bool operatorSessionValid(QString *error) const;
    QString positionText() const;
    bool positionManual() const;
    wf::OperationRequest request() const;

    WfService *m_service;
    ControlTarget m_target;
    qint64 m_operType;
    Stage m_stage;
    quint64 m_token;
    wf::CheckResult m_check;
    wf::ControlOrder m_order;
    QString m_operatorName;
    QString m_supervisorName;
    qint64 m_waitStep;
    // 等结论的那条命令的请求编号：结论按它对上。
    qint64 m_waitRequestId;
    quint64 m_mark;
    QTimer m_poll;
    QTimer m_deadline;
    QTimer m_positionTimer;
    QButtonGroup *m_operGroup;
    ui::StatusLabel *m_position;
    QLabel *m_wfIcon;
    ui::StatusLabel *m_wfLabel;
    ui::WrapLabel *m_detail;
    DutyPeopleBox *m_people;
    ui::WrapLabel *m_status;
    QPushButton *m_select;
    QPushButton *m_execute;
    QPushButton *m_cancel;
};

}  // namespace client
}  // namespace arp

#endif
