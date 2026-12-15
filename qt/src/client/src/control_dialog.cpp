#include "control_dialog.h"

#include "control_channel.h"
#include "duty_people.h"
#include "wf_service.h"

#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/role.h"
#include "arp/ui/session.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/text_role.h"
#include "arp/ui/widgets.h"
#include "arp/wf/checker.h"
#include "arp/wf/state_view.h"
#include "arp/scada/quality.h"
#include "arp/wf/wf_convention.h"

#include <QButtonGroup>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

namespace arp {
namespace client {

namespace {

const qint64 kNoOperType = -1;

}  // namespace

ControlDialog::ControlDialog(WfService *service, const ControlTarget &target, QWidget *parent)
    : QDialog(parent),
      m_service(service),
      m_target(target),
      m_operType(kNoOperType),
      m_stage(Stage::Choose),
      m_token(0),
      m_waitStep(0),
      m_waitRequestId(0),
      m_mark(0),
      m_operGroup(nullptr),
      m_position(nullptr),
      m_wfIcon(nullptr),
      m_wfLabel(nullptr),
      m_detail(nullptr),
      m_people(nullptr),
      m_status(nullptr),
      m_select(nullptr),
      m_execute(nullptr),
      m_cancel(nullptr) {
    setObjectName(QStringLiteral("control.dialog"));
    setWindowTitle(tr("遥控"));
    setWindowModality(Qt::WindowModal);
    // 按 scada 的兜底时限等结果；等不到按超时。
    m_deadline.setSingleShot(true);
    m_deadline.setInterval(wf::kControlResultTimeoutMs);
    connect(&m_deadline, &QTimer::timeout, this, [this]() {
        m_poll.stop();
        if (m_waitStep == controlStepSelect()) {
            // 返校晚到也可能已经选上：补发撤销，免得装置端一直挂着这次选择、别人操作同一设备被拒。
            sendCancel();
            setStage(Stage::Ready, tr("等返校超时，已撤销这次选择"));
        } else {
            setStage(Stage::Done, tr("等执行结果超时，到告警窗的操作记录里查看"));
        }
    });
    m_positionTimer.setInterval(1000);
    connect(&m_positionTimer, &QTimer::timeout, this, [this]() { refreshPosition(); });
    m_poll.setInterval(100);
    connect(&m_poll, &QTimer::timeout, this, [this]() { poll(); });
    // 只给了遥控号时按五防配置补齐设备和状态遥信（显示位置、缺省操作要用）。
    wf::OperationRequest filled;
    filled.CTRLSIGNALID = m_target.CTRLSIGNALID;
    filled.EQUIPID = m_target.EQUIPID;
    filled.YXID = m_target.YXID;
    wf::completeRequest(m_service->config(), &filled);
    m_target.EQUIPID = filled.EQUIPID;
    m_target.YXID = filled.YXID;
    build();
    // 缺省选与当前位置相反的操作；位置不明时由操作人自己选。
    wf::PointState state;
    const qint64 yx = m_target.YXID;
    if (yx > 0 && m_service->liveView().readDigital(yx, &state) && state.usable) {
        setOperType(state.value > 0.5 ? wf::kOperTypeOpen : wf::kOperTypeClose);
    } else {
        setStage(Stage::Choose, tr("请选择分闸或合闸"));
    }
    m_positionTimer.start();
}

ControlDialog::~ControlDialog() {
    // 作废还没回来的五防校验回调。
    ++m_token;
}

void ControlDialog::build() {
    const int gap = ui::Metrics::gap();
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(gap * 3, gap * 3, gap * 3, gap * 3);
    root->setSpacing(gap * 2);

    QFormLayout *head = new QFormLayout();
    head->setHorizontalSpacing(gap * 3);
    head->setVerticalSpacing(gap + gap / 2);
    const QString device = m_target.deviceName.isEmpty() ? m_service->equipName(m_target.EQUIPID)
                                                         : m_target.deviceName;
    QLabel *deviceLabel = new QLabel(device, this);
    deviceLabel->setObjectName(QStringLiteral("control.device"));
    ui::TextRoles::apply(deviceLabel, ui::TextRole::Title);
    head->addRow(tr("设备："), deviceLabel);
    head->addRow(tr("遥控："), new QLabel(m_service->controlName(m_target.CTRLSIGNALID), this));
    m_position = new ui::StatusLabel(QString(), this);
    m_position->setObjectName(QStringLiteral("control.position"));
    m_position->setContentsMargins(gap, 1, gap, 1);
    head->addRow(tr("当前位置："), m_position);
    refreshPosition();
    QWidget *operRow = new QWidget(this);
    QHBoxLayout *operLayout = new QHBoxLayout(operRow);
    operLayout->setContentsMargins(0, 0, 0, 0);
    operLayout->setSpacing(gap * 3);
    m_operGroup = new QButtonGroup(this);
    QRadioButton *open = new QRadioButton(tr("分闸"), operRow);
    open->setObjectName(QStringLiteral("control.open"));
    QRadioButton *close = new QRadioButton(tr("合闸"), operRow);
    close->setObjectName(QStringLiteral("control.close"));
    m_operGroup->addButton(open, int(wf::kOperTypeOpen));
    m_operGroup->addButton(close, int(wf::kOperTypeClose));
    operLayout->addWidget(open);
    operLayout->addWidget(close);
    operLayout->addStretch(1);
    connect(m_operGroup,
            static_cast<void (QButtonGroup::*)(QAbstractButton *)>(&QButtonGroup::buttonClicked),
            this, [this](QAbstractButton *button) { setOperType(m_operGroup->id(button)); });
    head->addRow(tr("操作："), operRow);
    root->addLayout(head);

    QGroupBox *wfBox = new QGroupBox(tr("五防"), this);
    QVBoxLayout *wfLayout = new QVBoxLayout(wfBox);
    wfLayout->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    wfLayout->setSpacing(gap);
    QHBoxLayout *wfRow = new QHBoxLayout();
    wfRow->setSpacing(gap * 2);
    m_wfIcon = new QLabel(wfBox);
    m_wfIcon->setObjectName(QStringLiteral("control.wfIcon"));
    m_wfLabel = new ui::StatusLabel(QString(), wfBox);
    m_wfLabel->setObjectName(QStringLiteral("control.wf"));
    m_wfLabel->setContentsMargins(gap * 2, gap, gap * 2, gap);
    m_wfLabel->setWordWrap(true);
    wfRow->addWidget(m_wfIcon, 0, Qt::AlignVCenter);
    wfRow->addWidget(m_wfLabel, 1);
    m_detail = new ui::WrapLabel(QString(), wfBox);
    m_detail->setObjectName(QStringLiteral("control.wfDetail"));
    ui::TextRoles::apply(m_detail, ui::TextRole::Hint);
    m_detail->hide();
    wfLayout->addLayout(wfRow);
    wfLayout->addWidget(m_detail);
    root->addWidget(wfBox);

    m_people = new DutyPeopleBox(m_service->session(), m_service->directory(), false, this);
    root->addWidget(m_people);

    m_status = new ui::WrapLabel(QString(), this);
    m_status->setObjectName(QStringLiteral("control.status"));
    root->addWidget(m_status);

    QDialogButtonBox *buttons = new QDialogButtonBox(this);
    m_select = new ui::CommandButton(tr("选择"), ui::CommandRole::Primary, this);
    m_select->setObjectName(QStringLiteral("control.select"));
    m_execute = new ui::CommandButton(tr("执行"), ui::CommandRole::Primary, this);
    m_execute->setObjectName(QStringLiteral("control.execute"));
    m_cancel = new ui::CommandButton(tr("撤销"), ui::CommandRole::Cancel, this);
    m_cancel->setObjectName(QStringLiteral("control.cancel"));
    QPushButton *closeButton = new QPushButton(tr("关闭"), this);
    closeButton->setObjectName(QStringLiteral("control.closeDialog"));
    buttons->addButton(m_select, QDialogButtonBox::ActionRole);
    buttons->addButton(m_execute, QDialogButtonBox::ActionRole);
    buttons->addButton(m_cancel, QDialogButtonBox::ActionRole);
    buttons->addButton(closeButton, QDialogButtonBox::RejectRole);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    const auto report = [this](bool ok, const QString &error) {
        if (!ok) {
            m_status->setText(error);
        }
    };
    connect(m_select, &QPushButton::clicked, this, [this, report]() {
        QString error;
        report(select(&error), error);
    });
    connect(m_execute, &QPushButton::clicked, this, [this, report]() {
        QString error;
        report(execute(&error), error);
    });
    connect(m_cancel, &QPushButton::clicked, this, [this, report]() {
        QString error;
        report(cancelControl(&error), error);
    });
    root->addWidget(buttons);

    const QFontMetrics metrics(font());
    resize(metrics.averageCharWidth() * 56, sizeHint().height());
}

QString ControlDialog::positionText() const {
    wf::PointState state;
    if (m_target.YXID <= 0 || !m_service->liveView().readDigital(m_target.YXID, &state)) {
        return tr("不明");
    }
    const QString where = state.value > 0.5 ? tr("合") : tr("分");
    if ((state.quality & arp::scada::quality::Blocked) != 0) {
        return tr("%1（已封锁）").arg(where);
    }
    if (!state.usable) {
        return tr("不明（品质不可用）");
    }
    return (state.quality & arp::scada::quality::Substituted) != 0 ? tr("%1（人工置数）").arg(where) : where;
}

/* 位置来自人工置数或封锁：不是现场的真实位置，提醒操作人核对。 */
bool ControlDialog::positionManual() const {
    wf::PointState state;
    return m_target.YXID > 0 && m_service->liveView().readDigital(m_target.YXID, &state) &&
           (state.quality & (arp::scada::quality::Blocked | arp::scada::quality::Substituted)) != 0;
}

void ControlDialog::refreshPosition() {
    if (m_position == nullptr) {
        return;
    }
    m_position->setText(positionText());
    m_position->setTone(positionManual() ? ui::StatusTone::LowAlarm : ui::StatusTone::Normal);
}

/* 撤销这次选择（关窗、超时、结论读丢、会话失效时补发）。还没下发过选择时不发。 */
void ControlDialog::sendCancel() {
    if (m_service->writer() == nullptr || m_order.CTRLSIGNALID <= 0) {
        return;
    }
    QString error;
    qint64 requestId = 0;
    m_service->writer()->write(m_order, controlStepCancel(), &requestId, &error);
}

bool ControlDialog::operatorSessionValid(QString *error) const {
    const ui::Session *session = m_service != nullptr ? m_service->session() : nullptr;
    if (session == nullptr || !session->isLoggedIn()) {
        if (error != nullptr) {
            *error = tr("当前会话已注销，请重新用值班员或维护用户登录后再遥控");
        }
        return false;
    }
    if (!session->allows(ui::Role::Operator)) {
        if (error != nullptr) {
            *error = tr("当前登录用户没有遥控权限，操作已中止");
        }
        return false;
    }
    return true;
}

void ControlDialog::abortForSessionChange(const QString &reason) {
    // 作废尚未返回的五防异步校验回调，避免在会话失效后继续发起选择。
    ++m_token;
    if (!reason.isEmpty() && m_status != nullptr) {
        m_status->setText(reason);
    }
    // 直接走 done(Rejected) 绕过 reject() 的人工关闭确认框，同时撤销在途 SBO 选择并停表。
    done(QDialog::Rejected);
}

wf::OperationRequest ControlDialog::request() const {
    wf::OperationRequest request;
    request.EQUIPID = m_target.EQUIPID;
    request.YXID = m_target.YXID;
    request.CTRLSIGNALID = m_target.CTRLSIGNALID;
    request.OPERTYPE = m_operType;
    request.operatorName = m_operatorName;
    request.supervisorName = m_supervisorName;
    return request;
}

void ControlDialog::setOperType(qint64 OPERTYPE) {
    if (m_stage == Stage::Selecting || m_stage == Stage::Selected || m_stage == Stage::Executing) {
        return;
    }
    m_operType = OPERTYPE;
    QAbstractButton *button = m_operGroup->button(int(OPERTYPE));
    if (button != nullptr) {
        button->setChecked(true);
    }
    startCheck(false);
}

void ControlDialog::startCheck(bool thenSelect) {
    if (m_operType == kNoOperType) {
        return;
    }
    const quint64 token = ++m_token;
    setStage(Stage::Checking, thenSelect ? tr("正在五防校验，通过后下发选择…") : QString());
    m_wfLabel->setTone(ui::StatusTone::Normal);
    m_wfLabel->setText(tr("正在五防校验…"));
    m_wfIcon->clear();
    m_detail->hide();
    QPointer<ControlDialog> self(this);
    m_service->gate()->check(request(), m_service->liveView(),
                             [self, token, thenSelect](const wf::CheckResult &result) {
                                 if (self.isNull() || self->m_token != token) {
                                     return;
                                 }
                                 self->onChecked(result, thenSelect);
                             });
}

void ControlDialog::onChecked(const wf::CheckResult &result, bool thenSelect) {
    m_check = result;
    // 提示照入口给的写（docs/ui/wf-client.md 第 2 节）：颜色、图标按允许下发的缘由。按设置允许和闭锁
    // 退出时允许下发，但五防没通过，用提醒色；不允许用告警色，五防不可用时用通讯中断色。
    ui::StatusTone tone = ui::StatusTone::Normal;
    ui::IconKind icon = ui::IconKind::Check;
    switch (result.permit) {
        case wf::Permit::NotChecked:
        case wf::Permit::Passed:
            break;
        case wf::Permit::BySetting:
        case wf::Permit::LockReleased:
            tone = ui::StatusTone::LowAlarm;
            icon = ui::IconKind::Alarm;
            break;
        case wf::Permit::Refused:
            tone = result.wfResult == wf::WfResultUnavailable ? ui::StatusTone::CommBreak
                                                              : ui::StatusTone::Alarm;
            icon = ui::IconKind::Alarm;
            break;
    }
    m_wfLabel->setTone(tone);
    m_wfLabel->setText(result.message);
    const int side = fontMetrics().height();
    m_wfIcon->setPixmap(ui::Icons::icon(icon).pixmap(side, side));
    // 规则写错之类的原因只给维护人员看。
    const ui::Session *session = m_service->session();
    const bool maintainer = session != nullptr && session->allows(ui::Role::Maintenance);
    m_detail->setText(tr("维护信息：%1").arg(result.detail));
    m_detail->setVisible(maintainer && !result.detail.isEmpty());
    if (!result.allowed) {
        setStage(Stage::Blocked, tr("不允许下发"));
        return;
    }
    if (m_service->results() == nullptr) {
        // 读不回遥控结论就不知道返校成没成：不下发（与操作票的遥控项一致，docs/ui/wf-client.md 第 2 节）。
        setStage(Stage::Ready, tr("读不到遥控结论，不能遥控（检查实时库连接）"));
        return;
    }
    if (thenSelect) {
        sendSelect();
        return;
    }
    setStage(Stage::Ready, tr("核对操作人、监护人后点「选择」"));
}

bool ControlDialog::select(QString *error) {
    if (!operatorSessionValid(error)) {
        return false;
    }
    if (m_stage != Stage::Ready) {
        if (error != nullptr) {
            *error = m_stage == Stage::Blocked ? tr("五防不允许下发") : tr("现在不能选择");
        }
        return false;
    }
    if (m_service->writer() == nullptr) {
        if (error != nullptr) {
            *error = tr("实时库未连接，不能遥控");
        }
        return false;
    }
    if (m_service->results() == nullptr) {
        if (error != nullptr) {
            *error = tr("读不到遥控结论，不能遥控（检查实时库连接）");
        }
        return false;
    }
    QString peopleError;
    if (!m_people->verify(&peopleError)) {
        if (error != nullptr) {
            *error = peopleError;
        }
        return false;
    }
    m_operatorName = m_people->operatorName();
    m_supervisorName = m_people->supervisorName();
    // 断面可能已经变了：下发前按核对过的人员再校验一次。
    startCheck(true);
    return true;
}

void ControlDialog::sendSelect() {
    QString sessionError;
    if (!operatorSessionValid(&sessionError)) {
        setStage(Stage::Ready, sessionError);
        return;
    }
    ControlResultSource *results = m_service->results();
    if (results == nullptr) {
        setStage(Stage::Ready, tr("读不到遥控结论，不能遥控（检查实时库连接）"));
        return;
    }
    m_order = wf::controlOrderOf(request(), m_check);
    m_mark = results->mark();
    QString error;
    if (!m_service->writer()->write(m_order, controlStepSelect(), &m_waitRequestId, &error)) {
        setStage(Stage::Ready, tr("选择没有下发：%1").arg(error));
        return;
    }
    m_waitStep = controlStepSelect();
    setStage(Stage::Selecting, tr("选择已下发，等待返校…"));
    m_poll.start();
    m_deadline.start();
}

bool ControlDialog::execute(QString *error) {
    if (m_stage != Stage::Selected) {
        if (error != nullptr) {
            *error = tr("先选择，返校成功后再执行");
        }
        return false;
    }
    QString sessionError;
    if (!operatorSessionValid(&sessionError)) {
        // 已预置选择但会话已失效或降权：立即补发撤销避免悬空选择，并拒绝下发执行。
        sendCancel();
        m_poll.stop();
        m_deadline.stop();
        setStage(Stage::Ready, sessionError);
        if (error != nullptr) {
            *error = sessionError;
        }
        return false;
    }
    ControlResultSource *results = m_service->results();
    if (results == nullptr) {
        if (error != nullptr) {
            *error = tr("读不到遥控结论，不能遥控（检查实时库连接）");
        }
        return false;
    }
    m_mark = results->mark();
    QString writeError;
    if (!m_service->writer()->write(m_order, controlStepExecute(), &m_waitRequestId, &writeError)) {
        if (error != nullptr) {
            *error = writeError;
        }
        return false;
    }
    m_waitStep = controlStepExecute();
    setStage(Stage::Executing, tr("执行已下发，等待结果…"));
    m_poll.start();
    m_deadline.start();
    return true;
}

bool ControlDialog::cancelControl(QString *error) {
    if (m_stage != Stage::Selected) {
        if (error != nullptr) {
            *error = tr("没有选择，不用撤销");
        }
        return false;
    }
    qint64 requestId = 0;
    QString writeError;
    if (!m_service->writer()->write(m_order, controlStepCancel(), &requestId, &writeError)) {
        if (error != nullptr) {
            *error = writeError;
        }
        return false;
    }
    setStage(Stage::Ready, tr("已撤销选择"));
    return true;
}

void ControlDialog::poll() {
    ControlResultSource *results = m_service->results();
    if (results == nullptr) {
        m_poll.stop();
        return;
    }
    bool lost = false;
    const QList<ControlOutcome> outcomes = results->since(&m_mark, &lost);
    for (int i = 0; i < outcomes.size(); ++i) {
        const ControlOutcome &outcome = outcomes.at(i);
        // 按这条命令的请求编号对上：同一遥控同时有别的请求（另一个客户端、调度）时，别人的结论不算。
        if (outcome.requestId == 0 || outcome.requestId != m_waitRequestId ||
            outcome.CTRLSIGNALID != m_order.CTRLSIGNALID || outcome.controlStep != m_waitStep) {
            continue;
        }
        m_poll.stop();
        m_deadline.stop();
        const QString text = controlOutcomeText(outcome);
        if (m_waitStep == controlStepSelect()) {
            setStage(controlSucceeded(outcome) ? Stage::Selected : Stage::Ready,
                     controlSucceeded(outcome) ? tr("返校成功，可以执行") : text);
        } else {
            setStage(Stage::Done, controlSucceeded(outcome) ? tr("遥控成功") : text);
        }
        return;
    }
    if (lost) {
        m_poll.stop();
        m_deadline.stop();
        if (m_waitStep == controlStepSelect()) {
            sendCancel();
            setStage(Stage::Ready, tr("返校结论没有读到，已撤销这次选择，到告警窗的操作记录里查看"));
        } else {
            setStage(Stage::Done, tr("遥控结论没有读到，按超时处理，到告警窗的操作记录里查看"));
        }
        return;
    }
    refreshPosition();
}

void ControlDialog::done(int result) {
    // 选择了没有执行就关窗，或者等返校时关窗：撤销选择，不留悬空的选择；同时切换阶段防重复发撤销。
    if (m_stage == Stage::Selected || m_stage == Stage::Selecting) {
        sendCancel();
        m_stage = Stage::Choose;
    }
    m_poll.stop();
    m_deadline.stop();
    m_positionTimer.stop();
    QDialog::done(result);
}

/* 「关闭」、Esc、标题栏的关闭都走这里：还在等返校或等执行结果时先确认（窗口不上屏的自检里不问）。 */
void ControlDialog::reject() {
    const bool waiting = m_stage == Stage::Selecting || m_stage == Stage::Executing;
    if (waiting && isVisible() && !testAttribute(Qt::WA_DontShowOnScreen)) {
        const QString text = m_stage == Stage::Selecting
                                 ? tr("返校还没回来。关闭窗口会撤销这次选择。确定关闭？")
                                 : tr("执行结果还没回来，关闭后到告警窗的操作记录里查看结果。确定关闭？");
        if (!ui::Notice::confirmAction(this, tr("关闭遥控"), text, tr("关闭"))) {
            return;
        }
    }
    QDialog::reject();
}

void ControlDialog::setStage(Stage stage, const QString &status) {
    m_stage = stage;
    m_status->setText(status);
    refreshButtons();
    refreshPosition();
    emit stageChanged();
}

void ControlDialog::refreshButtons() {
    const bool idle = m_stage == Stage::Choose || m_stage == Stage::Ready ||
                      m_stage == Stage::Blocked || m_stage == Stage::Done;
    m_people->setEnabled(m_stage == Stage::Choose || m_stage == Stage::Ready);
    m_select->setEnabled(canSelect());
    m_execute->setEnabled(canExecute());
    // 执行按钮写明执行什么，返校后按下的是哪个动作一眼看得清。
    m_execute->setText(m_operType == wf::kOperTypeOpen    ? tr("执行分闸")
                       : m_operType == wf::kOperTypeClose ? tr("执行合闸")
                                                          : tr("执行"));
    m_cancel->setEnabled(canCancel());
    const QList<QAbstractButton *> opers = m_operGroup->buttons();
    for (int i = 0; i < opers.size(); ++i) {
        opers.at(i)->setEnabled(idle);
    }
}

void ControlDialog::setResultTimeoutMs(int ms) { m_deadline.setInterval(ms); }

qint64 ControlDialog::operType() const { return m_operType; }

ControlDialog::Stage ControlDialog::stage() const { return m_stage; }

const wf::CheckResult &ControlDialog::lastCheck() const { return m_check; }

const wf::ControlOrder &ControlDialog::lastOrder() const { return m_order; }

QString ControlDialog::wfText() const { return m_wfLabel->text(); }

QString ControlDialog::statusText() const { return m_status->text(); }

bool ControlDialog::canSelect() const {
    return m_stage == Stage::Ready && m_service->writer() != nullptr &&
           m_service->results() != nullptr && operatorSessionValid(nullptr);
}

bool ControlDialog::canExecute() const {
    return m_stage == Stage::Selected && operatorSessionValid(nullptr);
}

bool ControlDialog::canCancel() const { return m_stage == Stage::Selected; }

DutyPeopleBox *ControlDialog::people() const { return m_people; }

}  // namespace client
}  // namespace arp
