#include "ticket_window.h"

#include "duty_people.h"
#include "sign_names.h"
#include "ticket_print_dialog.h"
#include "wf_service.h"

#include "arp/front/byte_transport.h"
#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/role.h"
#include "arp/ui/session.h"
#include "arp/ui/text_role.h"
#include "arp/ui/tool_bar.h"
#include "arp/ui/user_directory.h"
#include "arp/ui/widgets.h"
#include "arp/wf/key_transfer.h"
#include "arp/wf/ticket_builder.h"
#include "arp/wf/ticket_runner.h"
#include "arp/wf/ticket_store.h"
#include "arp/wf/wf_convention.h"

#include <QAction>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QComboBox>
#include <QCompleter>
#include <QDialog>
#include <QEventLoop>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <functional>
#include <memory>

namespace arp {
namespace client {

namespace {

const int kIdRole = Qt::UserRole + 1;
// 模拟预演结束后主接线图上的模拟位置留多久再恢复实时断面：让值班员看清预演走到的终态。
const int kSimulationHoldMs = 30000;
// 结果列约 18 个汉字宽，其余宽度留给内容列。
const int kResultColumnChars = 18;
const int kInsertAppend = -1;
const int kInsertBefore = 1;
const int kInsertAfter = 2;
const int kKeyTransferTimeoutMs = 3000;

QString stateText(wf::TicketState state) {
    switch (state) {
        case wf::TicketState::Draft:
            return TicketWindow::tr("已开票，未预演");
        case wf::TicketState::Rehearsed:
            return TicketWindow::tr("预演通过");
        case wf::TicketState::Executing:
            return TicketWindow::tr("执行中");
        case wf::TicketState::Completed:
            return TicketWindow::tr("已完成");
        case wf::TicketState::Aborted:
            return TicketWindow::tr("已中止");
        case wf::TicketState::PendingReview:
            return TicketWindow::tr("待审核");
        case wf::TicketState::Approved:
            return TicketWindow::tr("已审核");
        case wf::TicketState::ReadyToExecute:
            return TicketWindow::tr("已审核且预演通过");
    }
    return QString();
}

QString itemTypeText(qint64 EXECUTETYPE) {
    switch (EXECUTETYPE) {
        case wf::kExecuteTypeControl:
            return TicketWindow::tr("遥控");
        case wf::kExecuteTypeManual:
            return TicketWindow::tr("人工");
        case wf::kExecuteTypePrompt:
            return TicketWindow::tr("提示");
        case wf::kExecuteTypeCheck:
            return TicketWindow::tr("检查");
        case wf::kExecuteTypePlaceSign:
            return TicketWindow::tr("挂牌");
        case wf::kExecuteTypeRemoveSign:
            return TicketWindow::tr("摘牌");
        default:
            break;
    }
    return QString();
}

QString itemResultText(qint64 OPERRESULT) {
    switch (OPERRESULT) {
        case wf::kItemResultDone:
            return TicketWindow::tr("已执行");
        case wf::kItemResultFailed:
            return TicketWindow::tr("失败");
        default:
            break;
    }
    return QString();
}

/* 预演一项的结论：按是否允许下发；按设置允许、闭锁退出时把入口的提示照实写上，不允许时提示本身
 * 就写明了五防不通过或不可用。 */
QString rehearsalText(const wf::CheckResult &result) {
    if (!result.allowed) {
        return result.message;
    }
    if (result.permit == wf::Permit::BySetting || result.permit == wf::Permit::LockReleased) {
        return TicketWindow::tr("预演通过：%1").arg(result.message);
    }
    return TicketWindow::tr("预演通过");
}

QString timeText(const QDateTime &time) {
    return time.isValid() ? time.toString(QStringLiteral("yyyy-MM-dd hh:mm")) : QString();
}

/* 票所属的厂站、电压等级与间隔：从第一条关联设备的票项提取，缺省退回厂站首行。 */
void fillPlaceOfItems(const wf::WfConfig &config, const QList<arp::WFTICKETITEM> &items,
                      qint64 *siteId, qint64 *voltageId, qint64 *bayId) {
    qint64 site = 0;
    qint64 voltage = 0;
    qint64 bay = 0;
    for (int i = 0; i < items.size(); ++i) {
        const arp::CFGEQUIP *row = config.findEquip(config.equipOfDigital(items.at(i).YXID));
        if (row != nullptr) {
            bay = row->BAYID;
            voltage = row->VOLTID;
            if (bay != 0) {
                const arp::CFGBAY *bayRow = config.findBay(bay);
                if (bayRow != nullptr) {
                    site = bayRow->SITEID;
                }
            }
            if (bay != 0 || site != 0 || voltage != 0) {
                break;
            }
        }
    }
    if (site == 0 && !config.tables().sites.isEmpty()) {
        site = config.tables().sites.first().SITEID;
    }
    if (siteId != nullptr) {
        *siteId = site;
    }
    if (voltageId != nullptr) {
        *voltageId = voltage;
    }
    if (bayId != nullptr) {
        *bayId = bay;
    }
}

qint64 bayOfItems(const wf::WfConfig &config, const QList<arp::WFTICKETITEM> &items) {
    qint64 bay = 0;
    fillPlaceOfItems(config, items, nullptr, nullptr, &bay);
    return bay;
}

QString siteNameOf(const wf::WfConfig &config, qint64 SITEID) {
    const arp::CFGSITE *site = config.findSite(SITEID);
    if (site != nullptr && !site->SITENAME.isEmpty()) {
        return site->SITENAME;
    }
    if (!config.tables().sites.isEmpty()) {
        return config.tables().sites.first().SITENAME;
    }
    return QString();
}

QString bayNameOf(const wf::WfConfig &config, qint64 BAYID) {
    const arp::CFGBAY *bay = config.findBay(BAYID);
    return bay != nullptr ? bay->BAYNAME : QString();
}

QTableWidget *listTable(const QStringList &headers, const QString &name, QWidget *parent) {
    QTableWidget *table = new QTableWidget(0, headers.size(), parent);
    table->setObjectName(name);
    table->setHorizontalHeaderLabels(headers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setStretchLastSection(true);
    return table;
}

}  // namespace

TicketWindow::TicketWindow(WfService *service, QWidget *parent)
    : QWidget(parent),
      m_service(service),
      m_loaded(false),
      m_waitProceed(false),
      m_waitConfirm(false),
      m_lists(nullptr),
      m_operationList(nullptr),
      m_typicalList(nullptr),
      m_presavedList(nullptr),
      m_historyList(nullptr),
      m_title(nullptr),
      m_state(nullptr),
      m_items(nullptr),
      m_copyAction(nullptr),
      m_savePresavedAction(nullptr),
      m_saveTypicalAction(nullptr),
      m_deleteAction(nullptr),
      m_rehearseAction(nullptr),
      m_keySeparator(nullptr),
      m_sendKeyAction(nullptr),
      m_returnKeyAction(nullptr),
      m_printAction(nullptr),
      m_reviewHint(nullptr),
      m_submit(nullptr),
      m_approve(nullptr),
      m_reject(nullptr),
      m_simulating(false),
      m_simTicket(0),
      m_simHold(new QTimer(this)),
      m_holdMs(kSimulationHoldMs),
      m_viewOnDiagram(nullptr),
      m_people(nullptr),
      m_mode(nullptr),
      m_start(nullptr),
      m_next(nullptr),
      m_confirm(nullptr),
      m_stop(nullptr),
      m_current(nullptr),
      m_summary(nullptr) {
    setObjectName(QStringLiteral("ticket.window"));
    m_simHold->setSingleShot(true);
    m_simHold->setInterval(kSimulationHoldMs);
    connect(m_simHold, &QTimer::timeout, this, [this]() { finishSimulation(); });
    build();
    connectRunner();
    connect(m_service, &WfService::runnerChanged, this, [this]() {
        if (m_service->runner() == nullptr) {
            m_waitProceed = false;
            m_waitConfirm = false;
            m_simHold->stop();
            finishSimulation();
        }
        connectRunner();
        refreshLists();
        refreshActions();
    });
    connect(m_service, &WfService::configChanged, this, [this]() { refreshLists(); });
    refreshLists();
    showTicket();
}

TicketWindow::~TicketWindow() {
    m_simHold->stop();
    finishSimulation();
}

void TicketWindow::hideEvent(QHideEvent *event) {
    // 关窗后没人看着预演了，主接线图马上回到实时断面。最小化（让出主接线图看预演）不算：
    // 那是窗口系统发来的隐藏，窗口还在任务栏上。
    if (!event->spontaneous() && !isMinimized()) {
        m_simHold->stop();
        finishSimulation();
    }
    QWidget::hideEvent(event);
}

void TicketWindow::closeEvent(QCloseEvent *event) {
    m_simHold->stop();
    finishSimulation();
    QWidget::closeEvent(event);
}

void TicketWindow::build() {
    const int gap = ui::Metrics::gap();
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    ui::ToolBar *bar = new ui::ToolBar(tr("操作票"), QStringLiteral("ticket.toolbar"), this);
    // 图标旁带字：「预演」的三角图标单看容易读成「执行」。
    bar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    QAction *create = bar->addCommand(tr("新建"), ui::IconKind::New);
    connect(create, &QAction::triggered, this, [this]() {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("新建操作票"), tr("票名："),
                                                   QLineEdit::Normal, tr("新操作票"), &ok);
        QString error;
        if (ok && newTicket(name, &error) == 0) {
            setSummary(error);
        }
    });
    m_copyAction = bar->addCommand(tr("复制为操作票"), ui::IconKind::CopyRow);
    connect(m_copyAction, &QAction::triggered, this, [this]() {
        bool ok = false;
        const QString name =
            QInputDialog::getText(this, tr("复制为操作票"), tr("新操作票任务名称："),
                                  QLineEdit::Normal, m_ticket.head.NAME, &ok);
        if (!ok) {
            return;
        }
        QString error;
        if (!copyAsOperation(m_ticket.head.ID, name, &error)) {
            setSummary(error);
        }
    });
    m_savePresavedAction = bar->addCommand(tr("存为预存票…"), ui::IconKind::Save);
    m_savePresavedAction->setObjectName(QStringLiteral("ticket.saveAsPresaved"));
    connect(m_savePresavedAction, &QAction::triggered, this, [this]() {
        bool ok = false;
        const QString name =
            QInputDialog::getText(this, tr("存为预存票"), tr("预存票名称："),
                                  QLineEdit::Normal, m_ticket.head.NAME, &ok);
        QString error;
        if (ok && !saveAsTemplate(wf::kTicketTypePresaved, name, nullptr, &error)) {
            setSummary(error);
        }
    });
    m_saveTypicalAction = bar->addCommand(tr("存为典型票…"), ui::IconKind::Save);
    m_saveTypicalAction->setObjectName(QStringLiteral("ticket.saveAsTypical"));
    connect(m_saveTypicalAction, &QAction::triggered, this, [this]() {
        bool ok = false;
        const QString name =
            QInputDialog::getText(this, tr("存为典型票"), tr("典型票名称："),
                                  QLineEdit::Normal, m_ticket.head.NAME, &ok);
        QString error;
        if (ok && !saveAsTemplate(wf::kTicketTypeTypical, name, nullptr, &error)) {
            setSummary(error);
        }
    });
    m_deleteAction = bar->addCommand(tr("删除"), ui::IconKind::Delete);
    connect(m_deleteAction, &QAction::triggered, this, [this]() {
        if (!ui::Notice::confirm(this, tr("删除操作票"),
                                 tr("删除「%1」？").arg(m_ticket.head.NAME))) {
            return;
        }
        QString error;
        if (!deleteTicket(&error)) {
            setSummary(error);
        }
    });
    bar->addSeparator();
    m_rehearseAction = bar->addCommand(tr("预演"), ui::IconKind::Preview);
    connect(m_rehearseAction, &QAction::triggered, this, [this]() {
        QString error;
        if (!rehearse(&error)) {
            setSummary(error);
        }
    });
    m_keySeparator = bar->addSeparator();
    m_sendKeyAction = bar->addCommand(tr("传票至钥匙"), ui::IconKind::Export);
    m_sendKeyAction->setObjectName(QStringLiteral("ticket.sendToKey"));
    connect(m_sendKeyAction, &QAction::triggered, this, [this]() {
        QString error;
        if (!sendTicketToKey(&error)) {
            setSummary(error);
        }
    });
    m_returnKeyAction = bar->addCommand(tr("钥匙回传"), ui::IconKind::Import);
    m_returnKeyAction->setObjectName(QStringLiteral("ticket.returnFromKey"));
    connect(m_returnKeyAction, &QAction::triggered, this, [this]() {
        QString error;
        if (!returnTicketFromKey(&error)) {
            setSummary(error);
        }
    });
    bar->addSeparator();
    m_printAction = bar->addCommand(tr("打印 / 导出票面…"), ui::IconKind::Print);
    m_printAction->setObjectName(QStringLiteral("ticket.printAction"));
    connect(m_printAction, &QAction::triggered, this, [this]() { openPrint(); });
    bar->addSeparator();
    QAction *reload = bar->addCommand(tr("刷新"), ui::IconKind::Reload);
    connect(reload, &QAction::triggered, this, [this]() { refreshLists(); });
    root->addWidget(bar);

    QSplitter *split = new QSplitter(Qt::Horizontal, this);
    split->setObjectName(QStringLiteral("ticket.split"));
    m_lists = new QTabWidget(split);
    m_lists->setObjectName(QStringLiteral("ticket.lists"));
    const QStringList ticketHeaders = QStringList() << tr("名称") << tr("状态");
    m_operationList = listTable(ticketHeaders, QStringLiteral("ticket.list.operation"), m_lists);
    m_typicalList = listTable(ticketHeaders, QStringLiteral("ticket.list.typical"), m_lists);
    m_presavedList = listTable(ticketHeaders, QStringLiteral("ticket.list.presaved"), m_lists);
    m_historyList = listTable(QStringList() << tr("票号") << tr("名称") << tr("结束") << tr("结果"),
                              QStringLiteral("ticket.list.history"), m_lists);
    m_lists->addTab(m_operationList, tr("操作票"));
    m_lists->addTab(m_typicalList, tr("典型票"));
    m_lists->addTab(m_presavedList, tr("预存票"));
    m_lists->addTab(m_historyList, tr("历史票"));
    QTableWidget *tables[] = {m_operationList, m_typicalList, m_presavedList, m_historyList};
    for (QTableWidget *table : tables) {
        connect(table, &QTableWidget::itemSelectionChanged, this,
                [this, table]() { onListActivated(table); });
    }

    QWidget *right = new QWidget(split);
    QVBoxLayout *detail = new QVBoxLayout(right);
    detail->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    detail->setSpacing(gap * 2);
    QHBoxLayout *head = new QHBoxLayout();
    m_title = new QLabel(right);
    m_title->setObjectName(QStringLiteral("ticket.title"));
    ui::TextRoles::apply(m_title, ui::TextRole::Title);
    m_state = new ui::StatusLabel(QString(), right);
    m_state->setObjectName(QStringLiteral("ticket.state"));
    head->addWidget(m_title, 1);
    head->addWidget(m_state);
    detail->addLayout(head);
    m_items = new QTableWidget(0, 4, right);
    m_items->setObjectName(QStringLiteral("ticket.items"));
    m_items->setHorizontalHeaderLabels(QStringList()
                                       << tr("序号") << tr("类型") << tr("内容") << tr("结果"));
    m_items->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_items->setSelectionMode(QAbstractItemView::SingleSelection);
    m_items->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_items->verticalHeader()->hide();
    m_items->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_items->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_items->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    // 结果列可拖宽，缺省约 18 个汉字：多数结论一行放得下，主要宽度留给内容列。
    m_items->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Interactive);
    m_items->horizontalHeader()->setStretchLastSection(false);
    m_items->setColumnWidth(
        3, QFontMetrics(font()).horizontalAdvance(QStringLiteral("中")) * kResultColumnChars);
    connect(m_items, &QTableWidget::itemSelectionChanged, this, [this]() { refreshActions(); });
    detail->addWidget(m_items, 1);
    buildEditRow(right, detail);
    detail->addWidget(buildExecution(right));
    m_summary = new ui::WrapLabel(QString(), right);
    m_summary->setObjectName(QStringLiteral("ticket.summary"));
    // 预演期间醒目的「在主接线图上查看」：本窗口让开，值班员在主接线图上核对模拟位置。
    m_viewOnDiagram =
        new ui::CommandButton(tr("在主接线图上查看"), ui::CommandRole::Primary, right);
    m_viewOnDiagram->setObjectName(QStringLiteral("ticket.viewOnDiagram"));
    m_viewOnDiagram->setAutoDefault(false);
    m_viewOnDiagram->hide();
    connect(m_viewOnDiagram, &QPushButton::clicked, this,
            [this]() { emit diagramViewRequested(); });
    QHBoxLayout *summaryRow = new QHBoxLayout();
    summaryRow->addWidget(m_summary, 1);
    summaryRow->addWidget(m_viewOnDiagram, 0, Qt::AlignTop);
    detail->addLayout(summaryRow);
    split->addWidget(m_lists);
    split->addWidget(right);
    split->setStretchFactor(1, 1);
    // 清单栏的宽度按字量：四个页签都放得下；初始窗口控制在 1280x720 逻辑屏幕以内。
    const QFontMetrics metrics(font());
    m_lists->setMinimumWidth(m_lists->tabBar()->sizeHint().width() + gap * 2);
    split->setSizes(QList<int>() << metrics.averageCharWidth() * 34
                                 << metrics.averageCharWidth() * 80);
    root->addWidget(split, 1);
    resize(qBound(960, metrics.averageCharWidth() * 114, 1180),
           qBound(580, metrics.height() * 26, 650));
}

/* 票项编辑分两行：上一行加各类票项，下一行删项、移项，右边是审核。 */
void TicketWindow::buildEditRow(QWidget *parent, QVBoxLayout *layout) {
    QHBoxLayout *addRow = new QHBoxLayout();
    QHBoxLayout *row = addRow;
    const auto button = [this, parent, &row](const QString &text, const char *name) {
        QPushButton *b = new QPushButton(text, parent);
        b->setObjectName(QLatin1String(name));
        row->addWidget(b);
        m_editButtons.append(b);
        return b;
    };
    connect(button(tr("加操作项…"), "ticket.addOperation"), &QPushButton::clicked, this,
            [this]() { pickOperation(wf::kExecuteTypeControl); });
    connect(button(tr("加人工项…"), "ticket.addManual"), &QPushButton::clicked, this,
            [this]() { askItem(wf::kExecuteTypeManual); });
    connect(button(tr("加提示项…"), "ticket.addPrompt"), &QPushButton::clicked, this,
            [this]() { askItem(wf::kExecuteTypePrompt); });
    connect(button(tr("加检查项…"), "ticket.addCheck"), &QPushButton::clicked, this,
            [this]() { pickOperation(wf::kExecuteTypeCheck); });
    connect(button(tr("加挂牌项…"), "ticket.addPlaceSign"), &QPushButton::clicked, this,
            [this]() { pickSign(wf::kExecuteTypePlaceSign); });
    connect(button(tr("加摘牌项…"), "ticket.addRemoveSign"), &QPushButton::clicked, this,
            [this]() { pickSign(wf::kExecuteTypeRemoveSign); });
    addRow->addStretch(1);
    layout->addLayout(addRow);
    QHBoxLayout *editRow = new QHBoxLayout();
    row = editRow;
    const auto onItem = [this](const std::function<bool(int, QString *)> &edit) {
        QString error;
        const int index = m_items->currentRow();
        if (index < 0 || !edit(index, &error)) {
            setSummary(index < 0 ? tr("先选一项") : error);
        }
    };
    connect(button(tr("修改内容…"), "ticket.editItem"), &QPushButton::clicked, this, [this]() {
        const int index = m_items->currentRow();
        if (index < 0 || index >= m_ticket.items.size()) {
            setSummary(tr("先选一项"));
            return;
        }
        askEditItem(index);
    });
    connect(button(tr("删除项"), "ticket.removeItem"), &QPushButton::clicked, this,
            [this, onItem]() {
                onItem([this](int index, QString *error) {
                    // 删了立即存库、不能撤销：先按项的内容确认，缺省取消。
                    if (index >= 0 && index < m_ticket.items.size() &&
                        !ui::Notice::confirmAction(this, tr("删除票项"),
                                                   tr("删除第 %1 项「%2」？删除后要重新预演。")
                                                       .arg(index + 1)
                                                       .arg(m_ticket.items.at(index).OPERTERM),
                                                   tr("删除"))) {
                        return true;
                    }
                    return removeItem(index, error);
                });
            });
    connect(button(tr("上移"), "ticket.moveUp"), &QPushButton::clicked, this, [this, onItem]() {
        onItem([this](int index, QString *error) { return moveItem(index, -1, error); });
    });
    connect(button(tr("下移"), "ticket.moveDown"), &QPushButton::clicked, this, [this, onItem]() {
        onItem([this](int index, QString *error) { return moveItem(index, 1, error); });
    });
    editRow->addSpacing(ui::Metrics::gap() * 4);
    buildReviewRow(parent, editRow);
    layout->addLayout(editRow);
}

void TicketWindow::buildReviewRow(QWidget *parent, QHBoxLayout *row) {
    m_reviewHint = new ui::WrapLabel(QString(), parent);
    m_reviewHint->setObjectName(QStringLiteral("ticket.reviewHint"));
    ui::TextRoles::apply(m_reviewHint, ui::TextRole::Hint);
    row->addWidget(m_reviewHint, 1);
    m_submit = new QPushButton(tr("提交审核"), parent);
    m_submit->setObjectName(QStringLiteral("ticket.submitReview"));
    m_approve = new QPushButton(tr("审核批准…"), parent);
    m_approve->setObjectName(QStringLiteral("ticket.approve"));
    m_reject = new QPushButton(tr("退回修改"), parent);
    m_reject->setObjectName(QStringLiteral("ticket.rejectReview"));
    row->addWidget(m_submit);
    row->addWidget(m_approve);
    row->addWidget(m_reject);
    connect(m_submit, &QPushButton::clicked, this, [this]() {
        QString error;
        if (!submitForReview(&error)) {
            setSummary(error);
        }
    });
    connect(m_approve, &QPushButton::clicked, this, [this]() { askApprove(); });
    connect(m_reject, &QPushButton::clicked, this, [this]() {
        if (!ui::Notice::confirm(this, tr("退回修改"),
                                 tr("把「%1」退回修改？退回后票回到已开票，改好要重新提交审核。")
                                     .arg(m_ticket.head.NAME))) {
            return;
        }
        QString error;
        if (!rejectReview(&error)) {
            setSummary(error);
        }
    });
}

QWidget *TicketWindow::buildExecution(QWidget *parent) {
    QGroupBox *box = new QGroupBox(tr("执行"), parent);
    box->setObjectName(QStringLiteral("ticket.execution"));
    QHBoxLayout *layout = new QHBoxLayout(box);
    m_people = new DutyPeopleBox(m_service->session(), m_service->directory(), true, box);
    layout->addWidget(m_people, 1);
    QVBoxLayout *side = new QVBoxLayout();
    QGroupBox *modeBox = new QGroupBox(tr("方式"), box);
    QVBoxLayout *modeLayout = new QVBoxLayout(modeBox);
    m_mode = new QButtonGroup(this);
    QRadioButton *step = new QRadioButton(tr("逐项"), modeBox);
    QRadioButton *continuous = new QRadioButton(tr("连续"), modeBox);
    step->setChecked(true);
    m_mode->addButton(step, int(wf::kExecuteModeStep));
    m_mode->addButton(continuous, int(wf::kExecuteModeContinuous));
    modeLayout->addWidget(step);
    modeLayout->addWidget(continuous);
    side->addWidget(modeBox);
    m_current = new QLabel(box);
    m_current->setObjectName(QStringLiteral("ticket.current"));
    m_current->setWordWrap(true);
    side->addWidget(m_current);
    m_start = new ui::CommandButton(tr("开始执行"), ui::CommandRole::Primary, box);
    m_start->setObjectName(QStringLiteral("ticket.start"));
    m_next = new ui::CommandButton(tr("下一项"), ui::CommandRole::Primary, box);
    m_next->setObjectName(QStringLiteral("ticket.next"));
    m_confirm = new ui::CommandButton(tr("确认完成"), ui::CommandRole::Primary, box);
    m_confirm->setObjectName(QStringLiteral("ticket.confirm"));
    m_stop = new ui::CommandButton(tr("停止"), ui::CommandRole::Cancel, box);
    m_stop->setObjectName(QStringLiteral("ticket.stop"));
    connect(m_start, &QPushButton::clicked, this, [this]() {
        QString error;
        if (!execute(m_mode->checkedId(), &error)) {
            setSummary(error);
        }
    });
    connect(m_next, &QPushButton::clicked, this, [this]() { proceed(); });
    connect(m_confirm, &QPushButton::clicked, this, [this]() { confirmItem(); });
    connect(m_stop, &QPushButton::clicked, this, [this]() {
        if (executing()) {
            if (ui::Notice::confirm(this, tr("停止执行"),
                                    tr("停止后这张票中止并归档，不能再接着执行。"
                                       "确定停止？"))) {
                stop();
            }
            return;
        }
        if (m_loaded && m_ticket.state() == wf::TicketState::Executing) {
            if (ui::Notice::confirm(this, tr("中止遗留执行票"),
                                    tr("这张票处于上次中断的执行中状态，中止后归档到历史票。"
                                       "确定中止归档？"))) {
                QString error;
                if (!abortInterrupted(&error)) {
                    setSummary(error);
                }
            }
        }
    });
    side->addWidget(m_start);
    side->addWidget(m_next);
    side->addWidget(m_confirm);
    side->addWidget(m_stop);
    side->addStretch(1);
    layout->addLayout(side);
    return box;
}

void TicketWindow::connectRunner() {
    wf::TicketRunner *runner = m_service->runner();
    if (runner == nullptr) {
        return;
    }
    connect(runner, &wf::TicketRunner::rehearsalItemChecked, this,
            [this](qint64 ticketId, qint64 item, const wf::CheckResult &result) {
                if (ticketId == m_ticket.head.ID) {
                    setItemResult(item, rehearsalText(result));
                }
                // 模拟断面推进：这一项通过后状态遥信到目标位置（同 TicketRunner 的模拟断面）。
                if (!m_simulating || ticketId != m_simTicket || !result.allowed) {
                    return;
                }
                for (int i = 0; i < m_simItems.size(); ++i) {
                    const arp::WFTICKETITEM &row = m_simItems.at(i);
                    if (row.ITEMINDEX != item) {
                        continue;
                    }
                    double target = 0.0;
                    if (row.YXID > 0 &&
                        (row.EXECUTETYPE == wf::kExecuteTypeControl ||
                         row.EXECUTETYPE == wf::kExecuteTypeManual) &&
                        wf::targetPositionOf(row.OPERTYPE, &target)) {
                        emit rehearsalPositionSimulated(row.YXID, target > 0.5);
                    } else if (row.EXECUTETYPE == wf::kExecuteTypePlaceSign) {
                        const qint64 equipId = m_service->config().equipOfDigital(row.YXID);
                        if (equipId > 0) {
                            arp::HISSIGNDATA sim;
                            sim.EQUIPID = equipId;
                            sim.MODELID = row.OPERTYPE;
                            sim.SIGNONLINE = 1;
                            m_simSigns.append(sim);
                            emit rehearsalSignsSimulated(m_simSigns);
                        }
                    } else if (row.EXECUTETYPE == wf::kExecuteTypeRemoveSign) {
                        const qint64 equipId = m_service->config().equipOfDigital(row.YXID);
                        if (equipId > 0) {
                            for (int s = m_simSigns.size() - 1; s >= 0; --s) {
                                if (m_simSigns.at(s).EQUIPID == equipId &&
                                    (row.OPERTYPE <= 0 ||
                                     m_simSigns.at(s).MODELID == row.OPERTYPE)) {
                                    m_simSigns.removeAt(s);
                                }
                            }
                            emit rehearsalSignsSimulated(m_simSigns);
                        }
                    }
                }
            });
    connect(runner, &wf::TicketRunner::rehearsalFinished, this,
            [this](qint64 ticketId, bool passed, qint64 failedItem, const QString &message) {
                // 每张票的结果列各自记着（m_results 与 m_otherResults），重读票时照样带回来。
                openTicket(ticketId);
                const QString result =
                    passed ? tr("预演通过，可以执行")
                           : tr("预演不通过：第 %1 项，%2。这张票不能执行，改好后重新预演")
                                 .arg(failedItem)
                                 .arg(message);
                setSummary(result);
                if (!passed) {
                    // 主接线图框出出错那一项的设备（无状态遥信的挂摘牌项或手工设备按设备 ID 定位）。
                    for (int i = 0; i < m_ticket.items.size(); ++i) {
                        const arp::WFTICKETITEM &failed = m_ticket.items.at(i);
                        if (failed.ITEMINDEX != failedItem) {
                            continue;
                        }
                        if (failed.YXID > 0) {
                            emit rehearsalFailedAt(failed.YXID);
                        } else {
                            const qint64 equipId =
                                m_service->config().equipOfDigital(failed.YXID);
                            if (equipId > 0) {
                                emit rehearsalFailedAtEquip(equipId);
                            }
                        }
                    }
                }
                if (m_simulating && ticketId == m_simTicket) {
                    emit rehearsalSimulationHolding(
                        ticketId, m_holdMs,
                        passed ? tr("预演通过") : tr("预演不通过：第 %1 项").arg(failedItem));
                    if (m_holdMs >= 0) {
                        m_simHold->start();
                    }
                }
            });
    // 执行器的进度按票号对上：只有正显示的那张票改表格和「第 n 项」的提示，别的票只记下结果，
    // 不会拿别的票的项文字去提示人工操作。
    connect(runner, &wf::TicketRunner::itemReady, this, [this](qint64 ticketId, qint64 item) {
        m_waitProceed = true;
        if (showing(ticketId)) {
            m_current->setText(tr("第 %1 项待执行，点「下一项」").arg(item));
        }
        refreshActions();
    });
    connect(runner, &wf::TicketRunner::itemStarted, this, [this](qint64 ticketId, qint64 item) {
        m_waitProceed = false;
        setItemResultFor(ticketId, item, tr("执行中"));
        if (showing(ticketId)) {
            m_current->setText(tr("正在执行第 %1 项").arg(item));
            const int row = rowOfItemIndex(item);
            if (row >= 0) {
                m_items->selectRow(row);
            }
        }
        refreshActions();
    });
    connect(runner, &wf::TicketRunner::itemAwaitingConfirmation, this, [this](qint64 ticketId, qint64 item) {
        m_waitConfirm = true;
        setItemResultFor(ticketId, item, tr("等待确认"));
        if (showing(ticketId)) {
            const int index = rowOfItemIndex(item);
            const QString term = index >= 0 && index < m_ticket.items.size()
                                     ? m_ticket.items.at(index).OPERTERM
                                     : QString();
            m_current->setText(tr("第 %1 项：%2。做完后点「确认完成」").arg(item).arg(term));
        }
        refreshActions();
    });
    connect(runner, &wf::TicketRunner::itemFinished, this,
            [this](qint64 ticketId, qint64 item, bool succeeded, const QString &message) {
                m_waitConfirm = false;
                setItemResultFor(ticketId, item, succeeded ? tr("已执行") : tr("失败：%1").arg(message));
                refreshActions();
            });
    connect(
        runner, &wf::TicketRunner::executionFinished, this,
        [this](qint64 ticketId, bool completed, qint64 stoppedItem, const QString &message) {
            m_waitProceed = false;
            m_waitConfirm = false;
            refreshLists();
            openTicket(ticketId);
            m_current->clear();
            setSummary(
                completed
                    ? tr("执行完成，已归档到历史票")
                    : tr("执行中止：第 %1 项，%2。已归档到历史票").arg(stoppedItem).arg(message));
            syncListToTicket();
        });
}

/* 右边显示的票与左边的清单对得上：已结束的票归在「历史票」，切过去并选中它（不触发重读）；
 * 哪张清单里都没有这张票（删了、归档后历史被清理）时清空右边，不留一张对不上的票。 */
void TicketWindow::syncListToTicket() {
    if (!m_loaded || executing()) {
        return;
    }
    QTableWidget *table = nullptr;
    if (wf::ticketFinished(m_ticket.state())) {
        table = m_historyList;
    } else if (m_ticket.head.TICKETTYPE == wf::kTicketTypeOperation) {
        table = m_operationList;
    } else if (m_ticket.head.TICKETTYPE == wf::kTicketTypeTypical) {
        table = m_typicalList;
    } else if (m_ticket.head.TICKETTYPE == wf::kTicketTypePresaved) {
        table = m_presavedList;
    }
    if (table == nullptr) {
        return;
    }
    int found = -1;
    for (int i = 0; i < table->rowCount() && found < 0; ++i) {
        const QTableWidgetItem *item = table->item(i, 0);
        if (item != nullptr && item->data(kIdRole).toLongLong() == m_ticket.head.ID) {
            found = i;
        }
    }
    if (found < 0) {
        if (wf::ticketFinished(m_ticket.state())) {
            m_loaded = false;
            m_ticket = wf::Ticket();
            m_results.clear();
            showTicket();
        }
        return;
    }
    const QSignalBlocker block(table);
    m_lists->setCurrentWidget(table);
    table->selectRow(found);
}

void TicketWindow::refreshLists() {
    wf::TicketStore *store = m_service->store();
    QString error;
    struct Kind {
        QTableWidget *table;
        qint64 type;
    };
    const Kind kinds[] = {{m_operationList, wf::kTicketTypeOperation},
                          {m_typicalList, wf::kTicketTypeTypical},
                          {m_presavedList, wf::kTicketTypePresaved}};
    for (const Kind &kind : kinds) {
        QList<arp::WFTICKET> rows;
        if (store != nullptr) {
            store->list(kind.type, &rows, &error);
        }
        // 操作票清单只列没结束的；结束的在历史票里。
        QList<arp::WFTICKET> shown;
        for (int i = 0; i < rows.size(); ++i) {
            if (kind.type != wf::kTicketTypeOperation ||
                !wf::ticketFinished(wf::ticketStateOf(rows.at(i).OPERRESULT))) {
                shown.append(rows.at(i));
            }
        }
        fillList(kind.table, shown);
    }
    arp::CFGWFTICKETTEMPLATEPARA para;
    bool hasPara = false;
    if (store != nullptr) {
        store->loadTicketTemplatePara(&para, &hasPara, &error);
    }
    const arp::CFGWFTICKETTEMPLATEPARA *numbering = hasPara ? &para : nullptr;
    const QList<arp::WFHISTORYTICKET> rows = history();
    const QSignalBlocker block(m_historyList);
    m_historyList->setRowCount(rows.size());
    for (int i = 0; i < rows.size(); ++i) {
        const arp::WFHISTORYTICKET &row = rows.at(i);
        const QDateTime when = row.STARTTIME.isValid() ? row.STARTTIME : row.ENDTIME;
        const QString formattedNo = wf::TicketStore::formatTicketNo(numbering, row.TICKETNO, when);
        QTableWidgetItem *number = new QTableWidgetItem(
            formattedNo.isEmpty() ? QString::number(row.TICKETNO) : formattedNo);
        number->setData(kIdRole, row.ID);
        m_historyList->setItem(i, 0, number);
        m_historyList->setItem(i, 1, new QTableWidgetItem(row.WFHISTORYTICKETNAME));
        m_historyList->setItem(i, 2, new QTableWidgetItem(timeText(row.ENDTIME)));
        m_historyList->setItem(
            i, 3,
            new QTableWidgetItem(row.EXECUTERESULT == wf::kExecuteResultCompleted ? tr("完成")
                                                                                  : tr("中止")));
    }
    if (store == nullptr) {
        setSummary(tr("没有连接配置库，操作票不能用"));
    }
    refreshActions();
}

void TicketWindow::fillList(QTableWidget *table, const QList<arp::WFTICKET> &rows) {
    const QSignalBlocker block(table);
    table->setRowCount(rows.size());
    for (int i = 0; i < rows.size(); ++i) {
        QTableWidgetItem *name = new QTableWidgetItem(rows.at(i).NAME);
        name->setData(kIdRole, rows.at(i).ID);
        table->setItem(i, 0, name);
        table->setItem(i, 1,
                       new QTableWidgetItem(stateText(wf::ticketStateOf(rows.at(i).OPERRESULT))));
    }
}

QList<arp::WFHISTORYTICKET> TicketWindow::history() const {
    QList<arp::WFHISTORYTICKET> rows;
    QString error;
    if (m_service->store() != nullptr) {
        m_service->store()->listHistory(&rows, &error);
    }
    return rows;
}

void TicketWindow::onListActivated(QTableWidget *table) {
    const QList<QTableWidgetItem *> selected = table->selectedItems();
    if (selected.isEmpty()) {
        return;
    }
    const QTableWidgetItem *first = table->item(selected.first()->row(), 0);
    if (first != nullptr && first->data(kIdRole).toLongLong() != m_ticket.head.ID) {
        openTicket(first->data(kIdRole).toLongLong());
    }
}

bool TicketWindow::openTicket(qint64 ticketId) {
    if (!openTicketOnly(ticketId)) {
        return false;
    }
    syncListToTicket();
    return true;
}

bool TicketWindow::openTicketOnly(qint64 ticketId) {
    // 正在执行的票显示着时不切到别的票：人工项的提示、「下一项」「确认完成」都对着这张票。
    if (executing() && ticketId != m_ticket.head.ID) {
        setSummary(tr("「%1」正在执行，执行完或停止后再看别的票").arg(m_ticket.head.NAME));
        return false;
    }
    wf::TicketStore *store = m_service->store();
    QString error;
    wf::Ticket ticket;
    if (store == nullptr || !store->load(ticketId, &ticket, &error)) {
        setSummary(error);
        return false;
    }
    if (m_loaded) {
        m_otherResults.insert(m_ticket.head.ID, m_results);
    }
    m_ticket = ticket;
    m_loaded = true;
    m_results = m_otherResults.take(ticketId);
    showTicket();
    return true;
}

bool TicketWindow::showing(qint64 ticketId) const {
    return m_loaded && m_ticket.head.ID == ticketId;
}

void TicketWindow::setItemResultFor(qint64 ticketId, qint64 itemIndex, const QString &text) {
    if (showing(ticketId)) {
        setItemResult(itemIndex, text);
    } else {
        m_otherResults[ticketId].insert(itemIndex, text);
    }
}

qint64 TicketWindow::currentTicket() const { return m_loaded ? m_ticket.head.ID : 0; }

const wf::Ticket &TicketWindow::ticket() const { return m_ticket; }

void TicketWindow::showTicket() {
    m_title->setText(m_loaded ? m_ticket.head.NAME : tr("没有选中操作票"));
    m_state->setText(m_loaded ? stateText(m_ticket.state()) : QString());
    refreshStateTone();
    m_items->setRowCount(m_loaded ? m_ticket.items.size() : 0);
    for (int i = 0; m_loaded && i < m_ticket.items.size(); ++i) {
        const arp::WFTICKETITEM &item = m_ticket.items.at(i);
        m_items->setItem(i, 0, new QTableWidgetItem(QString::number(item.ITEMINDEX)));
        m_items->setItem(i, 1, new QTableWidgetItem(itemTypeText(item.EXECUTETYPE)));
        m_items->setItem(i, 2, new QTableWidgetItem(item.OPERTERM));
        const QString result = m_results.contains(item.ITEMINDEX) ? m_results.value(item.ITEMINDEX)
                                                                  : itemResultText(item.OPERRESULT);
        m_items->setItem(i, 3, new QTableWidgetItem(result));
    }
    refreshActions();
}

/* 票的状态字着语义色：完成、预演通过、已审核为深绿粗体，中止为告警色块，待审核、未预演为提醒
 * 色块。 */
void TicketWindow::refreshStateTone() {
    QFont font = m_state->font();
    font.setBold(m_loaded);
    m_state->setFont(font);
    m_state->setContentsMargins(ui::Metrics::gap(), 1, ui::Metrics::gap(), 1);
    if (!m_loaded) {
        m_state->setTone(ui::StatusTone::Normal);
        return;
    }
    switch (m_ticket.state()) {
        case wf::TicketState::Completed:
        case wf::TicketState::Rehearsed:
        case wf::TicketState::Approved:
        case wf::TicketState::ReadyToExecute:
        case wf::TicketState::Executing: {
            m_state->setTone(ui::StatusTone::Normal);
            QPalette palette = m_state->palette();
            palette.setColor(QPalette::WindowText, ui::Palette::paperSuccess());
            m_state->setPalette(palette);
            break;
        }
        case wf::TicketState::Aborted:
            m_state->setTone(ui::StatusTone::Alarm);
            break;
        case wf::TicketState::Draft:
        case wf::TicketState::PendingReview:
            m_state->setTone(ui::StatusTone::LowAlarm);
            break;
    }
}

int TicketWindow::rowOfItemIndex(qint64 itemIndex) const {
    for (int i = 0; i < m_ticket.items.size(); ++i) {
        if (m_ticket.items.at(i).ITEMINDEX == itemIndex) {
            return i;
        }
    }
    const int fallback = int(itemIndex) - 1;
    return (fallback >= 0 && fallback < m_items->rowCount()) ? fallback : -1;
}

void TicketWindow::setItemResult(qint64 itemIndex, const QString &text) {
    m_results.insert(itemIndex, text);
    const int row = rowOfItemIndex(itemIndex);
    if (row >= 0 && row < m_items->rowCount()) {
        m_items->setItem(row, 3, new QTableWidgetItem(text));
    }
}

QString TicketWindow::itemResult(int index) const {
    const QTableWidgetItem *item = m_items->item(index, 3);
    return item != nullptr ? item->text() : QString();
}

void TicketWindow::setSummary(const QString &text) { m_summary->setText(text); }

QString TicketWindow::summary() const { return m_summary->text(); }

bool TicketWindow::operatorAllowed(QString *error) const {
    const ui::Session *session = m_service->session();
    if (session == nullptr || !session->allows(ui::Role::Operator)) {
        *error = tr("请先用值班员或维护用户登录");
        return false;
    }
    if (m_service->store() == nullptr) {
        *error = tr("没有连接配置库，操作票不能用");
        return false;
    }
    return true;
}

bool TicketWindow::editable(QString *error) const {
    if (!operatorAllowed(error)) {
        return false;
    }
    if (!m_loaded) {
        *error = tr("先新建或选一张票");
        return false;
    }
    const wf::TicketState state = m_ticket.state();
    if (state == wf::TicketState::Executing || wf::ticketFinished(state) || executing()) {
        *error = tr("执行中和已结束的票不能修改");
        return false;
    }
    return true;
}

bool TicketWindow::itemsEditable(QString *error) const {
    if (!editable(error)) {
        return false;
    }
    if (m_ticket.head.TICKETTYPE == wf::kTicketTypeTypical) {
        const ui::Session *session = m_service->session();
        if (session == nullptr || !session->allows(ui::Role::Maintenance)) {
            *error = tr("维护典型票需要维护权限");
            return false;
        }
    }
    if (m_ticket.head.TICKETTYPE == wf::kTicketTypeOperation) {
        const wf::TicketState state = m_ticket.state();
        if (state == wf::TicketState::PendingReview || state == wf::TicketState::Approved ||
            state == wf::TicketState::ReadyToExecute) {
            *error = tr("待审核或已审核的票不能直接修改票项，请先「退回修改」");
            return false;
        }
    }
    return true;
}

bool TicketWindow::deletable(QString *error) const {
    if (!editable(error)) {
        return false;
    }
    if (m_ticket.head.TICKETTYPE == wf::kTicketTypeTypical) {
        const ui::Session *session = m_service->session();
        if (session == nullptr || !session->allows(ui::Role::Maintenance)) {
            *error = tr("删除典型票需要维护权限");
            return false;
        }
    }
    return true;
}

bool TicketWindow::rehearsable(QString *error) const {
    if (!editable(error)) {
        return false;
    }
    if (m_ticket.head.TICKETTYPE != wf::kTicketTypeOperation) {
        *error = tr("典型票、预存票先复制为操作票再预演");
        return false;
    }
    if (m_ticket.state() == wf::TicketState::PendingReview) {
        *error = tr("待审核的票请先审核批准或退回修改后再预演");
        return false;
    }
    if (m_ticket.items.isEmpty()) {
        *error = tr("票里还没有票项，不能预演");
        return false;
    }
    return true;
}

void TicketWindow::refreshActions() {
    QString why;
    const bool canEditItems = itemsEditable(&why);
    for (int i = 0; i < m_editButtons.size(); ++i) {
        m_editButtons.at(i)->setEnabled(canEditItems);
    }
    const bool operation = m_loaded && m_ticket.head.TICKETTYPE == wf::kTicketTypeOperation;
    const bool templ = m_loaded && (m_ticket.head.TICKETTYPE == wf::kTicketTypeTypical ||
                                    m_ticket.head.TICKETTYPE == wf::kTicketTypePresaved);
    QString who;
    const bool allowed = operatorAllowed(&who);
    const ui::Session *session = m_service->session();
    const bool maint =
        allowed && session != nullptr && session->allows(ui::Role::Maintenance);
    const bool hasItems = m_loaded && !m_ticket.items.isEmpty();
    m_copyAction->setEnabled(allowed && templ);
    m_savePresavedAction->setEnabled(allowed && hasItems);
    m_saveTypicalAction->setEnabled(maint && hasItems);
    m_deleteAction->setEnabled(deletable(&why));
    m_rehearseAction->setEnabled(rehearsable(&why));

    const bool hasKey = !m_service->config().tables().keyCommParams.isEmpty();
    m_keySeparator->setVisible(hasKey);
    m_sendKeyAction->setVisible(hasKey);
    m_returnKeyAction->setVisible(hasKey);
    const bool running = executing();
    const bool orphanedExecuting =
        m_loaded && !running && operation && m_ticket.state() == wf::TicketState::Executing;
    m_sendKeyAction->setEnabled(hasKey && allowed && operation && !running &&
                                (canExecute() || m_ticket.state() == wf::TicketState::Executing));
    m_returnKeyAction->setEnabled(hasKey && allowed && orphanedExecuting);

    m_start->setEnabled(canExecute());
    m_next->setEnabled(running && m_waitProceed);
    m_confirm->setEnabled(running && m_waitConfirm);
    m_stop->setEnabled(running || (allowed && orphanedExecuting));
    // 执行中不能在清单里切到别的票（openTicket 也会拒绝），清单灰掉一眼看得出。
    m_lists->setEnabled(!running);
    m_printAction->setEnabled(m_loaded);
    refreshReview();
}

qint64 TicketWindow::newTicket(const QString &name, QString *error) {
    if (!operatorAllowed(error)) {
        return 0;
    }
    wf::Ticket ticket;
    ticket.head.TICKETTYPE = wf::kTicketTypeOperation;
    ticket.head.NAME = name.trimmed().isEmpty() ? tr("新操作票") : name.trimmed();
    if (!m_service->store()->create(&ticket, error)) {
        return 0;
    }
    m_createModes.insert(ticket.head.ID, wf::kCreateModeManual);
    refreshLists();
    openTicket(ticket.head.ID);
    setSummary(tr("已新建「%1」").arg(ticket.head.NAME));
    return ticket.head.ID;
}

bool TicketWindow::saveItems(const QList<arp::WFTICKETITEM> &items, QString *error) {
    QList<arp::WFTICKETITEM> numbered = items;
    wf::renumberItems(&numbered);
    if (!m_service->store()->replaceItems(m_ticket.head.ID, numbered, error)) {
        return false;
    }
    const qint64 id = m_ticket.head.ID;
    m_submitters.remove(id);
    m_service->clearReviewSubmitter(id);
    refreshLists();
    openTicket(id);
    setSummary(tr("已保存，改过的票要重新预演"));
    return true;
}

bool TicketWindow::addOperation(qint64 EQUIPID, qint64 OPERTYPE, QString *error) {
    if (!operatorAllowed(error)) {
        return false;
    }
    QString why;
    const bool usable = itemsEditable(&why) && m_ticket.head.TICKETTYPE == wf::kTicketTypeOperation;
    if (!usable && newTicket(tr("新操作票"), error) == 0) {
        return false;
    }
    if (!usable) {
        m_createModes.insert(m_ticket.head.ID, wf::kCreateModeDiagram);
    }
    return insertOperationAt(-1, EQUIPID, OPERTYPE, error);
}

bool TicketWindow::insertOperationAt(int index, qint64 EQUIPID, qint64 OPERTYPE, QString *error) {
    if (!itemsEditable(error)) {
        return false;
    }
    QList<arp::WFTICKETITEM> generated;
    if (!wf::TicketBuilder(&m_service->config())
             .appendOperation(EQUIPID, OPERTYPE, &generated, error)) {
        return false;
    }
    QList<arp::WFTICKETITEM> items = m_ticket.items;
    const int pos = (index < 0 || index > items.size()) ? items.size() : index;
    for (int i = 0; i < generated.size(); ++i) {
        items.insert(pos + i, generated.at(i));
    }
    return saveItems(items, error);
}

bool TicketWindow::addItem(qint64 EXECUTETYPE, const QString &text, qint64 YXID, qint64 OPERTYPE,
                           QString *error) {
    return insertItemAt(-1, EXECUTETYPE, text, YXID, OPERTYPE, error);
}

bool TicketWindow::insertItemAt(int index, qint64 EXECUTETYPE, const QString &text, qint64 YXID,
                                qint64 OPERTYPE, QString *error) {
    if (!itemsEditable(error)) {
        return false;
    }
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        *error = tr("内容不能为空");
        return false;
    }
    QList<arp::WFTICKETITEM> generated;
    wf::TicketBuilder(&m_service->config())
        .appendItem(EXECUTETYPE, trimmed, YXID, OPERTYPE, &generated);
    QList<arp::WFTICKETITEM> items = m_ticket.items;
    const int pos = (index < 0 || index > items.size()) ? items.size() : index;
    for (int i = 0; i < generated.size(); ++i) {
        items.insert(pos + i, generated.at(i));
    }
    return saveItems(items, error);
}

bool TicketWindow::editItemText(int index, const QString &text, QString *error) {
    if (!itemsEditable(error)) {
        return false;
    }
    if (index < 0 || index >= m_ticket.items.size()) {
        *error = tr("先选一项");
        return false;
    }
    const arp::WFTICKETITEM &current = m_ticket.items.at(index);
    if (current.EXECUTETYPE != wf::kExecuteTypeManual &&
        current.EXECUTETYPE != wf::kExecuteTypePrompt &&
        current.EXECUTETYPE != wf::kExecuteTypeCheck) {
        *error = tr("只有人工项、提示项、检查项可以直接改文字");
        return false;
    }
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        *error = tr("内容不能为空");
        return false;
    }
    const int bytes = trimmed.toUtf8().size();
    if (bytes > wf::kOperTermBytes) {
        *error = tr("内容不能超过 %1 字节（当前 %2 字节）").arg(wf::kOperTermBytes).arg(bytes);
        return false;
    }
    QList<arp::WFTICKETITEM> items = m_ticket.items;
    items[index].OPERTERM = trimmed;
    if (!saveItems(items, error)) {
        return false;
    }
    m_items->selectRow(index);
    return true;
}

bool TicketWindow::removeItem(int index, QString *error) {
    if (!itemsEditable(error)) {
        return false;
    }
    if (index < 0 || index >= m_ticket.items.size()) {
        *error = tr("先选一项");
        return false;
    }
    QList<arp::WFTICKETITEM> items = m_ticket.items;
    items.removeAt(index);
    return saveItems(items, error);
}

bool TicketWindow::moveItem(int index, int delta, QString *error) {
    if (!itemsEditable(error)) {
        return false;
    }
    const int target = index + delta;
    if (index < 0 || index >= m_ticket.items.size() || target < 0 ||
        target >= m_ticket.items.size()) {
        *error = tr("已经到头了");
        return false;
    }
    QList<arp::WFTICKETITEM> items = m_ticket.items;
    items.move(index, target);
    if (!saveItems(items, error)) {
        return false;
    }
    m_items->selectRow(target);
    return true;
}

bool TicketWindow::copyAsOperation(qint64 sourceId, const QString &name, QString *error) {
    if (!operatorAllowed(error)) {
        return false;
    }
    wf::Ticket source;
    qint64 sourceType = m_ticket.head.TICKETTYPE;
    if (m_service->store()->load(sourceId, &source, error)) {
        sourceType = source.head.TICKETTYPE;
    }
    wf::Ticket copy;
    const QString targetName = name.trimmed().isEmpty() ? source.head.NAME : name.trimmed();
    if (!m_service->store()->copyTicket(sourceId, wf::kTicketTypeOperation, targetName, &copy,
                                        error)) {
        return false;
    }
    m_createModes.insert(copy.head.ID, sourceType == wf::kTicketTypePresaved
                                           ? wf::kCreateModePresaved
                                           : wf::kCreateModeTypical);
    refreshLists();
    m_lists->setCurrentWidget(m_operationList);
    openTicket(copy.head.ID);
    setSummary(tr("已复制为操作票「%1」").arg(copy.head.NAME));
    return true;
}

bool TicketWindow::saveAsTemplate(qint64 ticketType, const QString &name, qint64 *outId,
                                  QString *error) {
    if (outId != nullptr) {
        *outId = 0;
    }
    if (!operatorAllowed(error)) {
        return false;
    }
    if (ticketType != wf::kTicketTypePresaved && ticketType != wf::kTicketTypeTypical) {
        *error = tr("只能另存为预存票或典型票");
        return false;
    }
    if (ticketType == wf::kTicketTypeTypical) {
        const ui::Session *session = m_service->session();
        if (session == nullptr || !session->allows(ui::Role::Maintenance)) {
            *error = tr("保存典型票需要维护权限");
            return false;
        }
    }
    if (!m_loaded || m_ticket.items.isEmpty()) {
        *error = tr("先选一张非空操作票");
        return false;
    }
    const QString trimmed = name.trimmed().isEmpty() ? m_ticket.head.NAME : name.trimmed();
    wf::Ticket copy;
    if (!m_service->store()->copyTicket(m_ticket.head.ID, ticketType, trimmed, &copy, error)) {
        return false;
    }
    if (outId != nullptr) {
        *outId = copy.head.ID;
    }
    refreshLists();
    setSummary(ticketType == wf::kTicketTypeTypical
                   ? tr("已存为典型票「%1」").arg(copy.head.NAME)
                   : tr("已存为预存票「%1」").arg(copy.head.NAME));
    return true;
}

bool TicketWindow::deleteTicket(QString *error) {
    if (!deletable(error)) {
        return false;
    }
    const qint64 id = m_ticket.head.ID;
    if (!m_service->store()->remove(id, error)) {
        return false;
    }
    m_submitters.remove(id);
    m_service->clearReviewSubmitter(id);
    m_loaded = false;
    m_ticket = wf::Ticket();
    m_results.clear();
    refreshLists();
    showTicket();
    setSummary(tr("已删除"));
    return true;
}

bool TicketWindow::rehearse(QString *error) {
    if (!rehearsable(error)) {
        return false;
    }
    wf::TicketRunner *runner = m_service->runner();
    if (runner == nullptr || !runner->rehearse(m_ticket.head.ID, error)) {
        return false;
    }
    m_results.clear();
    showTicket();
    setSummary(tr("正在预演…"));
    startSimulation();
    return true;
}

bool TicketWindow::canExecute() const {
    QString why;
    if (!m_loaded || executing() || !operatorAllowed(&why) ||
        m_ticket.head.TICKETTYPE != wf::kTicketTypeOperation || m_ticket.items.isEmpty()) {
        return false;
    }
    const wf::TicketState state = m_ticket.state();
    if (state == wf::TicketState::Executing) {
        return true;
    }
    if (m_service->config().reviewRequired()) {
        if (m_service->config().rehearsalRequired()) {
            return state == wf::TicketState::ReadyToExecute;
        }
        return state == wf::TicketState::Approved || state == wf::TicketState::ReadyToExecute;
    }
    if (state == wf::TicketState::Rehearsed || state == wf::TicketState::ReadyToExecute) {
        return true;
    }
    return state == wf::TicketState::Draft && !m_service->config().rehearsalRequired();
}

bool TicketWindow::execute(qint64 executeMode, QString *error) {
    if (!canExecute()) {
        *error = m_loaded && m_ticket.state() == wf::TicketState::Draft
                     ? tr("这张票还没有预演通过，不能执行")
                     : tr("现在不能执行这张票");
        return false;
    }
    if (!m_people->verify(error)) {
        return false;
    }
    // 真执行前主接线图必须回到实时断面，不能让模拟位置盖住真实位置。
    m_simHold->stop();
    finishSimulation();
    arp::WFEXECUTETICKET who;
    who.OPERATOR = m_people->operatorName();
    who.SUPERVISOR = m_people->supervisorName();
    who.WATCH = m_people->watchName();
    who.EXECUTEMODE = executeMode;
    who.CREATETICKETMODE = m_createModes.value(m_ticket.head.ID, wf::kCreateModeManual);
    fillPlaceOfItems(m_service->config(), m_ticket.items, &who.SITEID, &who.VOLTAGEID, &who.BAYID);
    if (!m_service->runner()->execute(m_ticket.head.ID, who, error)) {
        return false;
    }
    m_results.clear();
    showTicket();
    setSummary(tr("开始执行"));
    refreshActions();
    return true;
}

bool TicketWindow::executing() const {
    wf::TicketRunner *runner = m_service->runner();
    return m_loaded && runner != nullptr && runner->busy() &&
           runner->currentTicket() == m_ticket.head.ID;
}

void TicketWindow::proceed() {
    QString why;
    if (!operatorAllowed(&why)) {
        setSummary(why);
        refreshActions();
        return;
    }
    if (m_service->runner() != nullptr && m_waitProceed) {
        m_waitProceed = false;
        m_service->runner()->proceed();
        refreshActions();
    }
}

void TicketWindow::confirmItem() {
    QString why;
    if (!operatorAllowed(&why)) {
        setSummary(why);
        refreshActions();
        return;
    }
    if (m_service->runner() != nullptr && m_waitConfirm) {
        m_waitConfirm = false;
        m_service->runner()->confirmItem();
        refreshActions();
    }
}

void TicketWindow::stop() {
    if (m_service->runner() != nullptr) {
        m_service->runner()->abort(tr("操作人停止"));
    }
}

void TicketWindow::refreshSession() {
    if (m_people != nullptr) {
        m_people->refreshUsers();
    }
    refreshActions();
}

void TicketWindow::abortForSessionChange(const QString &reason) {
    const QString why =
        reason.trimmed().isEmpty() ? tr("会话已注销或权限不足，操作票执行已中止") : reason;
    if (m_service->runner() != nullptr && m_service->runner()->busy()) {
        m_service->runner()->abort(why);
    }
    m_waitProceed = false;
    m_waitConfirm = false;
    endSimulation();
    if (m_people != nullptr) {
        m_people->refreshUsers();
    }
    setSummary(why);
    refreshActions();
}

bool TicketWindow::abortInterrupted(QString *error) {
    if (!operatorAllowed(error)) {
        return false;
    }
    if (!m_loaded || m_ticket.head.TICKETTYPE != wf::kTicketTypeOperation ||
        m_ticket.state() != wf::TicketState::Executing) {
        *error = tr("当前票不在执行中状态");
        return false;
    }
    if (executing()) {
        stop();
        return true;
    }
    if (!m_people->verify(error)) {
        return false;
    }
    wf::TicketStore *store = m_service->store();
    arp::WFEXECUTETICKET exec;
    bool found = false;
    if (!store->loadExecution(m_ticket.head.ID, &exec, &found, error)) {
        return false;
    }
    const QDateTime now = QDateTime::currentDateTime();
    const qint64 id = m_ticket.head.ID;
    if (!found) {
        exec.ID = id;
        exec.WFEXECUTETICKETNAME = m_ticket.head.NAME;
        exec.STARTTIME = now;
        fillPlaceOfItems(m_service->config(), m_ticket.items, &exec.SITEID, &exec.VOLTAGEID,
                         &exec.BAYID);
        exec.OPERATOR = m_people->operatorName();
        exec.SUPERVISOR = m_people->supervisorName();
        exec.WATCH = m_people->watchName();
        if (!store->beginExecution(exec, error)) {
            return false;
        }
    } else {
        exec.OPERATOR = m_people->operatorName();
        exec.SUPERVISOR = m_people->supervisorName();
        exec.WATCH = m_people->watchName();
        if (!store->updateExecutionContext(exec, error)) {
            return false;
        }
    }
    if (!store->finishExecution(id, wf::TicketState::Aborted, now, error)) {
        return false;
    }
    refreshLists();
    openTicket(id);
    syncListToTicket();
    setSummary(tr("已中止遗留执行票并归档到历史票"));
    return true;
}

void TicketWindow::setKeyTransportFactory(
    const std::function<front::ByteTransport *(const wf::KeyLink &, QObject *)> &factory) {
    m_keyTransportFactory = factory;
}

bool TicketWindow::sendTicketToKey(QString *error) {
    if (!operatorAllowed(error)) {
        return false;
    }
    if (!m_loaded || m_ticket.head.TICKETTYPE != wf::kTicketTypeOperation) {
        *error = tr("先选一张操作票");
        return false;
    }
    if (executing()) {
        *error = tr("操作票正在在线执行中，不能传票至电脑钥匙");
        return false;
    }
    const QList<arp::CFGWFKEYCOMMPARAM> &keys = m_service->config().tables().keyCommParams;
    if (keys.isEmpty()) {
        *error = tr("没有配置电脑钥匙通讯参数（CFGWFKEYCOMMPARAM）");
        return false;
    }
    wf::KeyLink link;
    if (!wf::keyLinkFromConfig(keys.first(), &link, error)) {
        return false;
    }
    wf::TicketStore *store = m_service->store();
    arp::WFEXECUTETICKET exec;
    const qint64 id = m_ticket.head.ID;
    const wf::TicketState previousState = m_ticket.state();
    const bool alreadyExecuting = (previousState == wf::TicketState::Executing);
    if (alreadyExecuting) {
        bool found = false;
        if (!store->loadExecution(id, &exec, &found, error) || !found) {
            if (error != nullptr && error->isEmpty()) {
                *error = tr("找不到执行票记录");
            }
            return false;
        }
    } else {
        if (!canExecute()) {
            if (error != nullptr) {
                *error = tr("这张票尚未满足执行条件（请先预演或审核批准）");
            }
            return false;
        }
        if (!m_people->verify(error)) {
            return false;
        }
    }

    std::unique_ptr<front::ByteTransport> transport(
        m_keyTransportFactory ? m_keyTransportFactory(link, nullptr)
                              : wf::createKeyTransport(link, nullptr));
    if (!transport) {
        if (error != nullptr) {
            *error = tr("创建电脑钥匙通讯通道失败");
        }
        return false;
    }
    transport->open();
    if (!transport->isOpen()) {
        if (error != nullptr) {
            *error = transport->errorText().isEmpty() ? tr("打开电脑钥匙串口失败")
                                                      : transport->errorText();
        }
        return false;
    }

    if (!alreadyExecuting) {
        m_simHold->stop();
        finishSimulation();
        exec.ID = id;
        exec.WFEXECUTETICKETNAME = m_ticket.head.NAME;
        exec.OPERATOR = m_people->operatorName();
        exec.SUPERVISOR = m_people->supervisorName();
        exec.WATCH = m_people->watchName();
        exec.EXECUTEMODE = wf::kExecuteModeKey;
        exec.CREATETICKETMODE = m_createModes.value(id, wf::kCreateModeManual);
        exec.STARTTIME = QDateTime::currentDateTime();
        fillPlaceOfItems(m_service->config(), m_ticket.items, &exec.SITEID, &exec.VOLTAGEID,
                         &exec.BAYID);
        QString displayNo;
        if (!store->allocateAndBeginExecution(&exec, &displayNo, error)) {
            transport->close();
            return false;
        }
        refreshLists();
        openTicket(id);
    }

    const auto rollbackAllocatedExecution = [this, store, id, previousState, alreadyExecuting]() {
        if (!alreadyExecuting) {
            QString rollbackErr;
            store->cancelUnstartedExecution(id, previousState, &rollbackErr);
            refreshLists();
            openTicket(id);
            refreshActions();
        }
    };

    wf::KeyTransferClient client(transport.get());
    client.setTimeoutMs(kKeyTransferTimeoutMs);
    const wf::KeyTicketPayload payload =
        wf::buildKeyTicketPayload(m_ticket, exec, m_service->config());
    QEventLoop loop;
    bool ok = false;
    QString replyMsg;
    connect(&client, &wf::KeyTransferClient::ticketSent, &loop,
            [&loop, &ok, &replyMsg](bool sentOk, const QString &msg) {
                ok = sentOk;
                replyMsg = msg;
                loop.quit();
            });
    if (!client.sendTicket(payload, error)) {
        transport->close();
        rollbackAllocatedExecution();
        return false;
    }
    loop.exec();
    transport->close();
    if (!ok) {
        if (error != nullptr) {
            *error = replyMsg.isEmpty() ? tr("传票至电脑钥匙失败") : replyMsg;
        }
        rollbackAllocatedExecution();
        return false;
    }
    setSummary(tr("已传票至电脑钥匙（共 %1 步），现场操作完成后请执行「钥匙回传」")
                   .arg(payload.steps.size()));
    refreshActions();
    return true;
}

bool TicketWindow::returnTicketFromKey(QString *error) {
    if (!operatorAllowed(error)) {
        return false;
    }
    if (!m_loaded || m_ticket.head.TICKETTYPE != wf::kTicketTypeOperation ||
        m_ticket.state() != wf::TicketState::Executing || executing()) {
        *error = tr("请先选中已传至电脑钥匙的执行中操作票");
        return false;
    }
    const QList<arp::CFGWFKEYCOMMPARAM> &keys = m_service->config().tables().keyCommParams;
    if (keys.isEmpty()) {
        *error = tr("没有配置电脑钥匙通讯参数（CFGWFKEYCOMMPARAM）");
        return false;
    }
    wf::KeyLink link;
    if (!wf::keyLinkFromConfig(keys.first(), &link, error)) {
        return false;
    }
    std::unique_ptr<front::ByteTransport> transport(
        m_keyTransportFactory ? m_keyTransportFactory(link, nullptr)
                              : wf::createKeyTransport(link, nullptr));
    if (!transport) {
        *error = tr("创建电脑钥匙通讯通道失败");
        return false;
    }
    transport->open();
    if (!transport->isOpen()) {
        *error = transport->errorText().isEmpty() ? tr("打开电脑钥匙串口失败")
                                                  : transport->errorText();
        return false;
    }
    const qint64 id = m_ticket.head.ID;
    wf::KeyTransferClient client(transport.get());
    client.setTimeoutMs(kKeyTransferTimeoutMs);
    QEventLoop loop;
    bool ok = false;
    wf::KeyReturnReport report;
    QString replyMsg;
    connect(&client, &wf::KeyTransferClient::returnReceived, &loop,
            [&loop, &ok, &report, &replyMsg](bool recvOk, const wf::KeyReturnReport &rep,
                                             const QString &msg) {
                ok = recvOk;
                report = rep;
                replyMsg = msg;
                loop.quit();
            });
    if (!client.requestReturn(id, error)) {
        transport->close();
        return false;
    }
    loop.exec();
    transport->close();
    if (!ok) {
        *error = replyMsg.isEmpty() ? tr("电脑钥匙回传失败") : replyMsg;
        return false;
    }
    if (!wf::KeyTransferClient::reconcileReturn(m_service->store(), report, error,
                                                m_service->signStore(), &m_service->config())) {
        return false;
    }
    m_service->reloadSigns();
    refreshLists();
    openTicket(id);
    syncListToTicket();
    setSummary(m_ticket.state() == wf::TicketState::Completed
                   ? tr("电脑钥匙回传完成，已归档到历史票")
                   : tr("电脑钥匙回传未全部完成，已按中止归档到历史票"));
    return true;
}

DutyPeopleBox *TicketWindow::people() const { return m_people; }

int TicketWindow::resolveInsertIndex(int modeData) const {
    const int cur = m_items->currentRow();
    if (cur < 0 || cur >= m_ticket.items.size() || m_items->selectedItems().isEmpty()) {
        return -1;
    }
    if (modeData == kInsertBefore) {
        return cur;
    }
    if (modeData == kInsertAfter) {
        return cur + 1;
    }
    return -1;
}

QComboBox *TicketWindow::insertPosPicker(QDialog *dialog) const {
    QComboBox *pos = new QComboBox(dialog);
    pos->setObjectName(QStringLiteral("ticket.pick.insertPos"));
    pos->addItem(tr("追加到票尾"), kInsertAppend);
    const int cur = m_items->currentRow();
    if (m_loaded && cur >= 0 && cur < m_ticket.items.size() &&
        !m_items->selectedItems().isEmpty()) {
        pos->addItem(tr("插在选中项（第 %1 项）之前").arg(cur + 1), kInsertBefore);
        pos->addItem(tr("插在选中项（第 %1 项）之后").arg(cur + 1), kInsertAfter);
    }
    return pos;
}

bool TicketWindow::askOperTermDialog(const QString &title, const QString &initial,
                                     bool showInsertPos, QString *outText, int *outPosMode) {
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("ticket.termDialog"));
    dialog.setWindowTitle(title);
    QFormLayout *form = new QFormLayout(&dialog);
    QLineEdit *edit = new QLineEdit(initial, &dialog);
    edit->setObjectName(QStringLiteral("ticket.termDialog.edit"));
    QLabel *counter = new QLabel(&dialog);
    counter->setObjectName(QStringLiteral("ticket.termDialog.bytes"));
    ui::TextRoles::apply(counter, ui::TextRole::Hint);
    form->addRow(tr("内容："), edit);
    form->addRow(QString(), counter);
    QComboBox *pos = showInsertPos ? insertPosPicker(&dialog) : nullptr;
    if (pos != nullptr) {
        form->addRow(tr("位置："), pos);
    }
    QPushButton *okButton = addDialogButtons(&dialog, form);
    const auto updateCounter = [edit, counter, okButton]() {
        const QString trimmed = edit->text().trimmed();
        const int bytes = trimmed.toUtf8().size();
        const bool over = bytes > wf::kOperTermBytes;
        counter->setText(over ? TicketWindow::tr("%1 / %2 字节（超出上限，请精简文字）")
                                    .arg(bytes)
                                    .arg(wf::kOperTermBytes)
                              : TicketWindow::tr("%1 / %2 字节")
                                    .arg(bytes)
                                    .arg(wf::kOperTermBytes));
        okButton->setEnabled(!trimmed.isEmpty() && !over);
    };
    connect(edit, &QLineEdit::textChanged, &dialog, [updateCounter](const QString &) {
        updateCounter();
    });
    updateCounter();
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    if (outText != nullptr) {
        *outText = edit->text().trimmed();
    }
    if (outPosMode != nullptr) {
        *outPosMode = pos != nullptr ? pos->currentData().toInt() : kInsertAppend;
    }
    return true;
}

void TicketWindow::askItem(qint64 EXECUTETYPE) {
    const QString title = EXECUTETYPE == wf::kExecuteTypePrompt ? tr("加提示项") : tr("加人工项");
    QString text;
    int posMode = kInsertAppend;
    if (!askOperTermDialog(title, QString(), true, &text, &posMode)) {
        return;
    }
    QString error;
    if (!insertItemAt(resolveInsertIndex(posMode), EXECUTETYPE, text, 0, 0, &error)) {
        setSummary(error);
    }
}

void TicketWindow::askEditItem(int index) {
    if (index < 0 || index >= m_ticket.items.size()) {
        setSummary(tr("先选一项"));
        return;
    }
    QString why;
    if (!itemsEditable(&why)) {
        setSummary(why);
        return;
    }
    const arp::WFTICKETITEM &item = m_ticket.items.at(index);
    if (item.EXECUTETYPE != wf::kExecuteTypeManual &&
        item.EXECUTETYPE != wf::kExecuteTypePrompt &&
        item.EXECUTETYPE != wf::kExecuteTypeCheck) {
        setSummary(tr("只有人工项、提示项、检查项可以直接改文字"));
        return;
    }
    QString text;
    if (!askOperTermDialog(tr("修改第 %1 项内容").arg(index + 1), item.OPERTERM, false, &text,
                           nullptr)) {
        return;
    }
    QString error;
    if (!editItemText(index, text, &error)) {
        setSummary(error);
    }
}

/* 选设备和分合：加操作项（按术语展开，含无遥信手工设备），或加检查项（核对设备在分位还是合位）。 */
void TicketWindow::pickOperation(qint64 EXECUTETYPE) {
    const bool check = EXECUTETYPE == wf::kExecuteTypeCheck;
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("ticket.pick"));
    dialog.setWindowTitle(check ? tr("加检查项") : tr("加操作项"));
    QFormLayout *form = new QFormLayout(&dialog);
    QComboBox *equips = equipPicker(&dialog, check, defaultEquip());
    QComboBox *oper = new QComboBox(&dialog);
    oper->addItem(check ? tr("在分位") : tr("拉开（分）"), wf::kOperTypeOpen);
    oper->addItem(check ? tr("在合位") : tr("合上（合）"), wf::kOperTypeClose);
    QComboBox *pos = insertPosPicker(&dialog);
    form->addRow(tr("设备："), equips);
    form->addRow(check ? tr("位置：") : tr("操作："), oper);
    form->addRow(tr("插入位置："), pos);
    if (equips->count() == 0) {
        QLabel *emptyHint = new QLabel(
            check ? tr("当前没有配置带位置遥信的设备") : tr("当前没有配置设备"), &dialog);
        emptyHint->setWordWrap(true);
        ui::TextRoles::apply(emptyHint, ui::TextRole::Hint);
        form->addRow(emptyHint);
    }
    QPushButton *okButton = addDialogButtons(&dialog, form);
    okButton->setEnabled(equips->count() > 0);
    if (dialog.exec() != QDialog::Accepted || equips->currentIndex() < 0) {
        return;
    }
    const qint64 equip = equips->currentData().toLongLong();
    const qint64 opertype = oper->currentData().toLongLong();
    const int insertAt = resolveInsertIndex(pos->currentData().toInt());
    QString error;
    bool ok = false;
    if (check) {
        const arp::CFGEQUIP *row = m_service->config().findEquip(equip);
        if (row == nullptr) {
            setSummary(tr("所选设备不存在或配置已更新"));
            return;
        }
        const QString text = opertype == wf::kOperTypeClose
                                 ? tr("检查%1确在合位").arg(row->EQUIPNAME)
                                 : tr("检查%1确在分位").arg(row->EQUIPNAME);
        ok = insertItemAt(insertAt, EXECUTETYPE, text, row->STATEYXID, opertype, &error);
    } else if (insertAt < 0) {
        ok = addOperation(equip, opertype, &error);
    } else {
        ok = insertOperationAt(insertAt, equip, opertype, &error);
    }
    if (!ok) {
        setSummary(error);
    }
}

/* 选设备和标示牌：加挂牌项（列标示牌模板），或加摘牌项（只列设备上实际在挂的牌，「全部在挂牌」
 * 放最后、不作缺省）。设备下拉可输字检索，缺省选当前票项或票所属间隔的设备。 */
void TicketWindow::pickSign(qint64 EXECUTETYPE) {
    const bool place = EXECUTETYPE == wf::kExecuteTypePlaceSign;
    const wf::WfConfig &config = m_service->config();
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("ticket.pickSign"));
    dialog.setWindowTitle(place ? tr("加挂牌项") : tr("加摘牌项"));
    QFormLayout *form = new QFormLayout(&dialog);
    QComboBox *equips = equipPicker(&dialog, false, defaultEquip());
    QComboBox *models = new QComboBox(&dialog);
    models->setObjectName(QStringLiteral("ticket.pickSign.models"));
    const QList<arp::CFGSIGNMODEL> signModels = config.tables().signModels;
    ui::WrapLabel *hint = new ui::WrapLabel(QString(), &dialog);
    hint->setObjectName(QStringLiteral("ticket.pickSign.hint"));
    ui::TextRoles::apply(hint, ui::TextRole::Hint);
    QPushButton *ok = nullptr;
    const int signModelCount = signModels.size();
    const auto refresh = [this, place, equips, models, hint, signModelCount, &ok]() {
        const qint64 equip = equips->currentIndex() >= 0 ? equips->currentData().toLongLong() : 0;
        const int count = equip > 0 ? equipSigns(m_service->config(), equip).size() : 0;
        hint->setText(equip <= 0  ? tr("输入设备名检索，从列表里选一台设备")
                      : count > 0 ? tr("该设备现在在挂 %1 块标示牌").arg(count)
                                  : tr("该设备现在没有在挂牌"));
        if (ok != nullptr) {
            ok->setEnabled(equip > 0 && models->currentIndex() >= 0 &&
                           models->currentData().isValid() && (!place || signModelCount > 0));
        }
    };
    if (place) {
        for (int i = 0; i < signModels.size(); ++i) {
            models->addItem(
                tr("%1（%2）")
                    .arg(signModels.at(i).SIGNNAME, signShortText(signModels.at(i).BANTYPE)),
                signModels.at(i).SIGNID);
        }
    }
    QComboBox *pos = insertPosPicker(&dialog);
    form->addRow(tr("设备："), equips);
    form->addRow(tr("标示牌："), models);
    form->addRow(tr("插入位置："), pos);
    form->addRow(hint);
    if (place && signModels.isEmpty()) {
        QLabel *empty = new QLabel(tr("配置库里还没有标示牌模板"), &dialog);
        empty->setWordWrap(true);
        ui::TextRoles::apply(empty, ui::TextRole::Hint);
        form->addRow(empty);
    }
    ok = addDialogButtons(&dialog, form);
    // 换了设备才重列它在挂的牌；只换牌时不重列（不把选好的牌冲掉）。
    const auto refill = [this, place, equips, models]() {
        if (!place) {
            fillRemovableSigns(m_service,
                               equips->currentIndex() >= 0 ? equips->currentData().toLongLong() : 0,
                               models);
        }
    };
    connect(equips, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), &dialog,
            [refill, refresh](int) {
                refill();
                refresh();
            });
    connect(models, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), &dialog,
            [refresh](int) { refresh(); });
    refill();
    refresh();
    if (dialog.exec() != QDialog::Accepted || equips->currentIndex() < 0 ||
        models->currentIndex() < 0) {
        return;
    }
    QString error;
    if (!insertSignItemAt(resolveInsertIndex(pos->currentData().toInt()), EXECUTETYPE,
                          equips->currentData().toLongLong(), models->currentData().toLongLong(),
                          &error)) {
        setSummary(error);
    }
}

void TicketWindow::fillRemovableSigns(const WfService *service, qint64 EQUIPID, QComboBox *models) {
    const QSignalBlocker block(models);
    models->clear();
    const QList<arp::HISSIGNDATA> signs =
        EQUIPID > 0 ? equipSigns(service->config(), EQUIPID) : QList<arp::HISSIGNDATA>();
    for (int i = 0; i < signs.size(); ++i) {
        const arp::HISSIGNDATA &sign = signs.at(i);
        const arp::CFGSIGNMODEL *model = service->config().findSignModel(sign.MODELID);
        const qint64 ban = model != nullptr ? model->BANTYPE : wf::kSignBanAll;
        models->addItem(
            tr("%1（%2）  %3  %4")
                .arg(signModelName(service->config(), sign.MODELID), signShortText(ban),
                     sign.CREATEPERSON.trimmed().isEmpty() ? tr("未记名") : sign.CREATEPERSON,
                     signTimeText(sign.CREATETIME)),
            sign.MODELID);
    }
    if (signs.size() > 1) {
        models->insertSeparator(models->count());
        models->addItem(tr("全部在挂牌（%1 块）").arg(signs.size()), qint64(0));
    }
    // 缺省选第一块实际在挂的牌，绝不缺省成「全部在挂牌」；设备上没有牌时不选。
    models->setCurrentIndex(signs.isEmpty() ? -1 : 0);
}

qint64 TicketWindow::defaultEquip() const {
    const wf::WfConfig &config = m_service->config();
    if (!m_loaded) {
        return 0;
    }
    const int row = m_items->currentRow();
    if (row >= 0 && row < m_ticket.items.size() && !m_items->selectedItems().isEmpty()) {
        const qint64 equip = config.equipOfDigital(m_ticket.items.at(row).YXID);
        if (equip > 0) {
            return equip;
        }
    }
    const qint64 bay = bayOfItems(config, m_ticket.items);
    const QList<arp::CFGEQUIP> &rows = config.tables().equips;
    for (int i = 0; bay != 0 && i < rows.size(); ++i) {
        if (rows.at(i).BAYID == bay) {
            return rows.at(i).EQUIPID;
        }
    }
    return 0;
}

QComboBox *TicketWindow::equipPicker(QDialog *dialog, bool withStateOnly, qint64 equip) const {
    QComboBox *equips = new QComboBox(dialog);
    equips->setObjectName(QStringLiteral("ticket.pick.equips"));
    const QList<arp::CFGEQUIP> &rows = m_service->config().tables().equips;
    for (int i = 0; i < rows.size(); ++i) {
        if (!withStateOnly || rows.at(i).STATEYXID > 0) {
            equips->addItem(rows.at(i).EQUIPNAME, rows.at(i).EQUIPID);
        }
    }
    // 几百台设备、「5130」「5133」这类相近的名字：可输字检索，包含即匹配，不认列表外的字。
    equips->setEditable(true);
    equips->setInsertPolicy(QComboBox::NoInsert);
    equips->completer()->setCompletionMode(QCompleter::PopupCompletion);
    equips->completer()->setFilterMode(Qt::MatchContains);
    equips->completer()->setCaseSensitivity(Qt::CaseInsensitive);
    const int at = equip > 0 ? equips->findData(equip) : -1;
    equips->setCurrentIndex(at >= 0 ? at : (equips->count() > 0 ? 0 : -1));
    return equips;
}

QPushButton *TicketWindow::addDialogButtons(QDialog *dialog, QFormLayout *form) {
    QHBoxLayout *row = new QHBoxLayout();
    row->addStretch(1);
    QPushButton *ok = new ui::CommandButton(tr("确定"), ui::CommandRole::Primary, dialog);
    ok->setObjectName(QStringLiteral("ticket.pick.ok"));
    QPushButton *cancel = new ui::CommandButton(tr("取消"), ui::CommandRole::Cancel, dialog);
    cancel->setObjectName(QStringLiteral("ticket.pick.cancel"));
    row->addWidget(ok);
    row->addWidget(cancel);
    form->addRow(row);
    connect(ok, &QPushButton::clicked, dialog, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    return ok;
}

bool TicketWindow::addSignItem(qint64 EXECUTETYPE, qint64 EQUIPID, qint64 MODELID, QString *error) {
    return insertSignItemAt(-1, EXECUTETYPE, EQUIPID, MODELID, error);
}

bool TicketWindow::insertSignItemAt(int index, qint64 EXECUTETYPE, qint64 EQUIPID, qint64 MODELID,
                                    QString *error) {
    if (!itemsEditable(error)) {
        return false;
    }
    QList<arp::WFTICKETITEM> generated;
    const wf::TicketBuilder builder(&m_service->config());
    bool ok = false;
    if (EXECUTETYPE == wf::kExecuteTypePlaceSign) {
        ok = builder.appendPlaceSign(EQUIPID, MODELID, &generated, error);
    } else if (EXECUTETYPE == wf::kExecuteTypeRemoveSign) {
        ok = builder.appendRemoveSign(EQUIPID, MODELID, &generated, error);
    } else {
        *error = tr("只能加挂牌项或摘牌项");
    }
    if (!ok) {
        return false;
    }
    QList<arp::WFTICKETITEM> items = m_ticket.items;
    const int pos = (index < 0 || index > items.size()) ? items.size() : index;
    for (int i = 0; i < generated.size(); ++i) {
        items.insert(pos + i, generated.at(i));
    }
    return saveItems(items, error);
}

bool TicketWindow::reviewAllowed(QString *error) const {
    if (!operatorAllowed(error)) {
        return false;
    }
    if (!m_loaded || m_ticket.head.TICKETTYPE != wf::kTicketTypeOperation) {
        *error = tr("先选一张操作票");
        return false;
    }
    if (executing() || m_ticket.state() == wf::TicketState::Executing ||
        wf::ticketFinished(m_ticket.state())) {
        *error = tr("执行中和已结束的票不再审核");
        return false;
    }
    return true;
}

bool TicketWindow::submitForReview(QString *error) {
    if (!reviewAllowed(error)) {
        return false;
    }
    if (m_ticket.items.isEmpty()) {
        *error = tr("票里还没有票项，不能提交审核");
        return false;
    }
    const qint64 id = m_ticket.head.ID;
    if (!m_service->store()->submitForReview(id, error)) {
        return false;
    }
    m_submitters.insert(id, m_service->session()->userName());
    m_service->setReviewSubmitter(id, m_service->session()->userName());
    refreshLists();
    openTicket(id);
    setSummary(tr("已提交审核，等值长或另一位值班员审核批准"));
    return true;
}

bool TicketWindow::approve(const QString &reviewer, const QString &password, QString *error) {
    if (!reviewAllowed(error)) {
        return false;
    }
    const qint64 id = m_ticket.head.ID;
    if (m_ticket.state() != wf::TicketState::PendingReview) {
        *error = tr("这张票不在待审核状态");
        return false;
    }
    const ui::UserDirectory *directory = m_service->directory();
    const QString name = reviewer.trimmed();
    ui::Role role = ui::Role::Anonymous;
    QString reason;
    if (directory == nullptr) {
        *error = tr("没有用户目录，不能核对审核人");
        return false;
    }
    if (name.isEmpty()) {
        *error = tr("请选择审核人");
        return false;
    }
    const QString submitter = m_submitters.contains(id) ? m_submitters.value(id)
                                                        : m_service->reviewSubmitter(id);
    if (!submitter.isEmpty() && name == submitter) {
        *error = tr("审核人不能是提交审核的本人");
        return false;
    }
    if (!directory->authenticate(name, password, &role, &reason)) {
        *error = tr("审核人口令不对：%1").arg(reason);
        return false;
    }
    if (ui::roleRank(role) < ui::roleRank(ui::Role::Operator)) {
        *error = tr("%1 没有审核权限").arg(name);
        return false;
    }
    if (!m_service->store()->approve(id, error)) {
        return false;
    }
    m_submitters.remove(id);
    m_service->clearReviewSubmitter(id);
    refreshLists();
    openTicket(id);
    setSummary(m_service->config().rehearsalRequired()
                   ? tr("%1 已审核批准；模拟预演通过后可以执行").arg(name)
                   : tr("%1 已审核批准，可以执行").arg(name));
    return true;
}

bool TicketWindow::rejectReview(QString *error) {
    if (!reviewAllowed(error)) {
        return false;
    }
    const wf::TicketState state = m_ticket.state();
    if (state != wf::TicketState::PendingReview && state != wf::TicketState::Approved &&
        state != wf::TicketState::ReadyToExecute) {
        *error = tr("这张票没有在审核中");
        return false;
    }
    const qint64 id = m_ticket.head.ID;
    if (!m_service->store()->rejectReview(id, error)) {
        return false;
    }
    m_submitters.remove(id);
    m_service->clearReviewSubmitter(id);
    refreshLists();
    openTicket(id);
    setSummary(tr("已退回修改，改好后重新提交审核"));
    return true;
}

/* 审核人：另一位值班员及以上的用户（不含本机提交审核的人），输口令。 */
void TicketWindow::askApprove() {
    const ui::UserDirectory *directory = m_service->directory();
    if (directory == nullptr) {
        setSummary(tr("没有用户目录，不能核对审核人"));
        return;
    }
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("ticket.approveDialog"));
    dialog.setWindowTitle(tr("审核批准"));
    QFormLayout *form = new QFormLayout(&dialog);
    form->addRow(tr("操作票："), new QLabel(m_ticket.head.NAME, &dialog));
    QComboBox *reviewer = new QComboBox(&dialog);
    const QString submitter = m_submitters.contains(m_ticket.head.ID)
                                  ? m_submitters.value(m_ticket.head.ID)
                                  : m_service->reviewSubmitter(m_ticket.head.ID);
    const QList<ui::UserRecord> users = directory->users();
    for (int i = 0; i < users.size(); ++i) {
        if (ui::roleRank(users.at(i).role) >= ui::roleRank(ui::Role::Operator) &&
            users.at(i).name != submitter) {
            reviewer->addItem(users.at(i).name);
        }
    }
    QLineEdit *password = new QLineEdit(&dialog);
    password->setEchoMode(QLineEdit::Password);
    form->addRow(tr("审核人："), reviewer);
    form->addRow(tr("审核人口令："), password);
    QPushButton *ok = addDialogButtons(&dialog, form);
    ok->setText(tr("批准"));
    ok->setEnabled(reviewer->count() > 0);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    QString error;
    const QString secret = password->text();
    password->clear();
    if (!approve(reviewer->currentText(), secret, &error)) {
        setSummary(error);
    }
}

QString TicketWindow::reviewText() const {
    if (!m_loaded || m_ticket.head.TICKETTYPE != wf::kTicketTypeOperation) {
        return QString();
    }
    const bool required = m_service->config().reviewRequired();
    switch (m_ticket.state()) {
        case wf::TicketState::Draft:
        case wf::TicketState::Rehearsed:
            return required ? tr("本站要求审核：拟好票后「提交审核」，批准后才能执行")
                            : tr("本站开票后不要求审核");
        case wf::TicketState::PendingReview:
            return tr("待审核：由值长或另一位值班员核对后「审核批准」，有问题「退回修改」");
        case wf::TicketState::Approved:
            return m_service->config().rehearsalRequired()
                       ? tr("已审核批准，模拟预演通过后才能执行")
                       : tr("已审核批准，可以执行");
        case wf::TicketState::ReadyToExecute:
            return tr("已审核且预演通过，可以执行");
        default:
            break;
    }
    return QString();
}

void TicketWindow::refreshReview() {
    const bool required = m_service->config().reviewRequired();
    const wf::TicketState state = m_loaded ? m_ticket.state() : wf::TicketState::Draft;
    const bool drafting = state == wf::TicketState::Draft || state == wf::TicketState::Rehearsed;
    const bool inReview = state == wf::TicketState::PendingReview ||
                          state == wf::TicketState::Approved ||
                          state == wf::TicketState::ReadyToExecute;
    QString why;
    const bool allowed = reviewAllowed(&why);
    m_submit->setEnabled(allowed && required && drafting && !m_ticket.items.isEmpty());
    m_approve->setEnabled(allowed && state == wf::TicketState::PendingReview);
    m_reject->setEnabled(allowed && inReview);
    m_reviewHint->setText(reviewText());
}

wf::TicketPrintMeta TicketWindow::printMeta() const {
    const wf::WfConfig &config = m_service->config();
    wf::TicketStore *store = m_service->store();
    arp::CFGWFTICKETTEMPLATEPARA para;
    bool found = false;
    QString error;
    const bool hasPara =
        store != nullptr && store->loadTicketTemplatePara(&para, &found, &error) && found;
    const arp::CFGWFTICKETTEMPLATEPARA *numbering = hasPara ? &para : nullptr;
    const wf::TicketState state = m_ticket.state();
    if (store != nullptr && state == wf::TicketState::Executing) {
        arp::WFEXECUTETICKET exec;
        if (store->loadExecution(m_ticket.head.ID, &exec, &found, &error) && found) {
            return wf::TicketFormatter::metaFromExecution(
                exec, wf::TicketStore::formatTicketNo(numbering, exec.TICKETNO, exec.STARTTIME),
                siteNameOf(config, exec.SITEID), bayNameOf(config, exec.BAYID));
        }
    }
    if (store != nullptr && wf::ticketFinished(state)) {
        arp::WFHISTORYTICKET history;
        if (store->loadHistory(m_ticket.head.ID, &history, &found, &error) && found) {
            return wf::TicketFormatter::metaFromHistory(
                history,
                wf::TicketStore::formatTicketNo(numbering, history.TICKETNO, history.STARTTIME),
                siteNameOf(config, history.SITEID), bayNameOf(config, history.BAYID));
        }
    }
    // 没执行过的票：票号在开始执行时才取，抬头先写执行区里选好的人员。
    wf::TicketPrintMeta meta;
    qint64 draftSiteId = 0;
    qint64 draftBayId = 0;
    fillPlaceOfItems(config, m_ticket.items, &draftSiteId, nullptr, &draftBayId);
    meta.stationName = siteNameOf(config, draftSiteId);
    meta.bayName = bayNameOf(config, draftBayId);
    meta.ticketNoDisplay = tr("（开始执行时编号）");
    meta.operatorName = m_people->operatorName();
    meta.supervisorName = m_people->supervisorName();
    meta.watchName = m_people->watchName();
    meta.executeResultText = stateText(state);
    return meta;
}

QString TicketWindow::ticketHtml() const {
    if (!m_loaded) {
        return QString();
    }
    arp::WFTICKETTEMPLATEPARA tpl;
    arp::CFGWFTICKETTEMPLATEPARA para;
    bool tplFound = false;
    bool paraFound = false;
    QString error;
    wf::TicketStore *store = m_service->store();
    if (store != nullptr) {
        store->loadPrintTemplate(&tpl, &tplFound, &error);
        store->loadTicketTemplatePara(&para, &paraFound, &error);
    }
    return wf::TicketFormatter::formatHtml(m_ticket, printMeta(), tplFound ? &tpl : nullptr,
                                           paraFound ? &para : nullptr);
}

QString TicketWindow::ticketText() const {
    if (!m_loaded) {
        return QString();
    }
    arp::WFTICKETTEMPLATEPARA tpl;
    arp::CFGWFTICKETTEMPLATEPARA para;
    bool tplFound = false;
    bool paraFound = false;
    QString error;
    wf::TicketStore *store = m_service->store();
    if (store != nullptr) {
        store->loadPrintTemplate(&tpl, &tplFound, &error);
        store->loadTicketTemplatePara(&para, &paraFound, &error);
    }
    return wf::TicketFormatter::formatText(m_ticket, printMeta(), tplFound ? &tpl : nullptr,
                                           paraFound ? &para : nullptr);
}

void TicketWindow::openPrint() {
    if (!m_loaded) {
        setSummary(tr("先选一张票"));
        return;
    }
    TicketPrintDialog dialog(m_ticket.head.NAME, ticketHtml(), ticketText(), this);
    dialog.exec();
}

void TicketWindow::setSimulationHoldMs(int ms) {
    m_holdMs = ms;
    m_simHold->setInterval(qMax(0, ms));
}

void TicketWindow::endSimulation() {
    m_simHold->stop();
    finishSimulation();
}

void TicketWindow::startSimulation() {
    m_simHold->stop();
    finishSimulation();
    m_simulating = true;
    m_simTicket = m_ticket.head.ID;
    m_simItems = m_ticket.items;
    m_simSigns = m_service->config().tables().activeSigns;
    m_viewOnDiagram->show();
    emit rehearsalSimulationStarted(m_simTicket, m_ticket.head.NAME);
    emit rehearsalSignsSimulated(m_simSigns);
}

void TicketWindow::finishSimulation() {
    if (!m_simulating) {
        return;
    }
    const qint64 id = m_simTicket;
    m_simulating = false;
    m_simTicket = 0;
    m_simItems.clear();
    m_simSigns.clear();
    m_viewOnDiagram->hide();
    emit rehearsalSimulationFinished(id);
}

}  // namespace client
}  // namespace arp
