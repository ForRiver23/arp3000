#include "remove_sign_dialog.h"

#include "duty_people.h"
#include "sign_names.h"
#include "wf_service.h"

#include "arp/ui/metrics.h"
#include "arp/ui/role.h"
#include "arp/ui/session.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/text_role.h"
#include "arp/ui/widgets.h"
#include "arp/wf/sign_store.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QStringList>
#include <QTableWidget>
#include <QVBoxLayout>

namespace arp {
namespace client {

namespace {

const int kIdRole = Qt::UserRole + 1;

}  // namespace

RemoveSignDialog::RemoveSignDialog(WfService *service, qint64 EQUIPID, QWidget *parent)
    : QDialog(parent),
      m_service(service),
      m_equip(EQUIPID),
      m_remaining(0),
      m_count(nullptr),
      m_table(nullptr),
      m_proxyBox(nullptr),
      m_proxyHint(nullptr),
      m_people(nullptr),
      m_status(nullptr),
      m_remove(nullptr) {
    setObjectName(QStringLiteral("sign.remove"));
    setWindowTitle(tr("摘牌"));
    setWindowModality(Qt::WindowModal);
    build();
    reload();
}

void RemoveSignDialog::build() {
    const int gap = ui::Metrics::gap();
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(gap * 3, gap * 3, gap * 3, gap * 3);
    root->setSpacing(gap * 2);
    QFormLayout *head = new QFormLayout();
    head->setHorizontalSpacing(gap * 3);
    head->setVerticalSpacing(gap + gap / 2);
    QLabel *device = new QLabel(m_service->equipName(m_equip), this);
    device->setObjectName(QStringLiteral("sign.remove.device"));
    ui::TextRoles::apply(device, ui::TextRole::Title);
    head->addRow(tr("设备："), device);
    m_count = new ui::WrapLabel(QString(), this);
    m_count->setObjectName(QStringLiteral("sign.remove.count"));
    head->addRow(tr("在挂："), m_count);
    root->addLayout(head);

    m_table = new QTableWidget(0, 4, this);
    m_table->setObjectName(QStringLiteral("sign.remove.signs"));
    m_table->setHorizontalHeaderLabels(QStringList() << tr("标示牌") << tr("闭锁") << tr("挂牌人")
                                                     << tr("挂牌时间"));
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < 4; ++c) {
        m_table->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    }
    connect(m_table, &QTableWidget::itemSelectionChanged, this, [this]() { refreshActions(); });
    const QFontMetrics metrics(font());
    m_table->setMinimumHeight(metrics.height() * 7);
    root->addWidget(m_table, 1);

    // 代摘确认：选中的牌不是本人挂的才展开。
    m_proxyBox = new QGroupBox(tr("代摘确认"), this);
    m_proxyBox->setObjectName(QStringLiteral("sign.remove.proxy"));
    QVBoxLayout *proxy = new QVBoxLayout(m_proxyBox);
    m_proxyHint = new ui::WrapLabel(QString(), m_proxyBox);
    m_proxyHint->setObjectName(QStringLiteral("sign.remove.proxyHint"));
    proxy->addWidget(m_proxyHint);
    m_people = new DutyPeopleBox(m_service->session(), m_service->directory(), false, m_proxyBox);
    m_people->setTitle(tr("摘牌人与监护人（值长）"));
    proxy->addWidget(m_people);
    root->addWidget(m_proxyBox);

    m_status = new ui::StatusLabel(QString(), this);
    m_status->setObjectName(QStringLiteral("sign.remove.status"));
    m_status->setWordWrap(true);
    root->addWidget(m_status);
    QHBoxLayout *buttons = new QHBoxLayout();
    buttons->addStretch(1);
    m_remove = new ui::CommandButton(tr("摘牌"), ui::CommandRole::Primary, this);
    m_remove->setObjectName(QStringLiteral("sign.remove.ok"));
    QPushButton *close = new ui::CommandButton(tr("关闭"), ui::CommandRole::Cancel, this);
    close->setObjectName(QStringLiteral("sign.remove.close"));
    buttons->addWidget(m_remove);
    buttons->addWidget(close);
    root->addLayout(buttons);
    connect(m_remove, &QPushButton::clicked, this, [this]() {
        QString error;
        removeSelected(&error);
    });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    resize(qMax(sizeHint().width(), metrics.averageCharWidth() * 72), sizeHint().height());
}

/* 从库里重读这个设备的在挂牌（别的操作员站可能刚摘过），保持原来选中的那一块。 */
void RemoveSignDialog::reload() {
    const qint64 keep = selectedSign();
    m_signs.clear();
    QString error;
    if (m_service->signStore() == nullptr ||
        !m_service->signStore()->listActiveSignsForEquip(m_equip, &m_signs, &error)) {
        m_signs = equipSigns(m_service->config(), m_equip);
    }
    m_remaining = m_signs.size();
    m_table->setRowCount(m_signs.size());
    for (int i = 0; i < m_signs.size(); ++i) {
        const arp::HISSIGNDATA &sign = m_signs.at(i);
        const arp::CFGSIGNMODEL *model = m_service->config().findSignModel(sign.MODELID);
        QTableWidgetItem *name =
            new QTableWidgetItem(signModelName(m_service->config(), sign.MODELID));
        name->setData(kIdRole, sign.ID);
        m_table->setItem(i, 0, name);
        const qint64 ban = model != nullptr ? model->BANTYPE : wf::kSignBanAll;
        QTableWidgetItem *banItem = new QTableWidgetItem(signShortText(ban));
        banItem->setForeground(ui::StatusColors::paperForeground(
            signBlocking(ban) ? ui::StatusTone::Alarm : ui::StatusTone::LowAlarm, true));
        m_table->setItem(i, 1, banItem);
        m_table->setItem(i, 2, new QTableWidgetItem(sign.CREATEPERSON));
        m_table->setItem(i, 3, new QTableWidgetItem(signTimeText(sign.CREATETIME)));
    }
    m_count->setText(m_signs.isEmpty() ? tr("无在挂牌") : tr("%1 块").arg(m_signs.size()));
    if (!m_signs.isEmpty() && !selectSign(keep)) {
        m_table->selectRow(0);
    }
    refreshActions();
}

int RemoveSignDialog::signCount() const { return m_signs.size(); }

bool RemoveSignDialog::selectSign(qint64 signHistoryId) {
    for (int i = 0; i < m_table->rowCount(); ++i) {
        if (signHistoryId > 0 && m_table->item(i, 0)->data(kIdRole).toLongLong() == signHistoryId) {
            m_table->selectRow(i);
            return true;
        }
    }
    return false;
}

qint64 RemoveSignDialog::selectedSign() const {
    const arp::HISSIGNDATA *row = selectedRow();
    return row != nullptr ? row->ID : 0;
}

const arp::HISSIGNDATA *RemoveSignDialog::selectedRow() const {
    if (m_table == nullptr || m_table->selectedItems().isEmpty()) {
        return nullptr;
    }
    const int row = m_table->currentRow();
    return row >= 0 && row < m_signs.size() ? &m_signs.at(row) : nullptr;
}

bool RemoveSignDialog::needsSupervisor() const {
    const arp::HISSIGNDATA *row = selectedRow();
    const ui::Session *session = m_service->session();
    if (row == nullptr || session == nullptr) {
        return false;
    }
    // 原挂牌人没记名时同 SignStore 的口径：任何值班员都可以摘。
    const QString creator = row->CREATEPERSON.trimmed();
    return !creator.isEmpty() && creator != session->userName();
}

bool RemoveSignDialog::allowed(QString *error) const {
    const ui::Session *session = m_service->session();
    if (session == nullptr || !session->allows(ui::Role::Operator)) {
        *error = tr("请先用值班员或维护用户登录");
        return false;
    }
    if (m_service->signStore() == nullptr) {
        *error = tr("没有连接配置库，不能摘牌");
        return false;
    }
    return true;
}

void RemoveSignDialog::refreshActions() {
    QString why;
    const bool ok = allowed(&why);
    const arp::HISSIGNDATA *row = selectedRow();
    m_remove->setEnabled(ok && row != nullptr);
    const bool proxy = needsSupervisor();
    m_proxyBox->setVisible(proxy);
    if (proxy) {
        m_proxyHint->setText(
            tr("这块牌是「%1」挂的。非本人摘牌，摘牌人要再输一遍口令，并由另一位值班员或值长监护"
               "确认（监护人不能是本人）。")
                .arg(row->CREATEPERSON.trimmed()));
        m_people->refreshUsers();
    }
    if (!ok) {
        setMessage(why, true);
    }
    // 代摘确认展开、收起时只跟着改高度，宽度不缩（牌名列不被截断）。
    const QSize hint = sizeHint();
    resize(qMax(width(), hint.width()), hint.height());
}

bool RemoveSignDialog::removeSelected(QString *error) {
    if (!allowed(error)) {
        setMessage(*error, true);
        return false;
    }
    const arp::HISSIGNDATA *row = selectedRow();
    if (row == nullptr) {
        *error = m_signs.isEmpty() ? tr("这个设备没有在挂牌") : tr("先选一块标示牌");
        setMessage(*error, true);
        return false;
    }
    const arp::HISSIGNDATA sign = *row;
    wf::RemoveSignRequest request;
    request.signHistoryId = sign.ID;
    request.OVERPERSON = m_service->session()->userName();
    request.requireSamePersonOrSupervisor = true;
    if (needsSupervisor()) {
        // 口令经用户目录核对；监护人下拉里没有本人，DutyPeopleBox 也拒绝本人监护。
        if (!m_people->verify(error)) {
            setMessage(tr("代摘确认没有通过：%1").arg(*error), true);
            return false;
        }
        request.supervisorName = m_people->supervisorName();
    }
    int remaining = 0;
    if (!m_service->signStore()->removeSign(request, &remaining, error)) {
        setMessage(tr("摘牌没有成功：%1").arg(*error), true);
        return false;
    }
    m_service->reloadSigns();
    reload();
    m_remaining = remaining;
    const QString name = signModelName(m_service->config(), sign.MODELID);
    setMessage(remaining > 0 ? tr("已摘除「%1」，该设备还剩 %2 块在挂牌").arg(name).arg(remaining)
                             : tr("已摘除「%1」，该设备已没有在挂牌").arg(name),
               false);
    emit signRemoved(m_equip, sign.ID, remaining);
    return true;
}

QString RemoveSignDialog::message() const { return m_status->text(); }

void RemoveSignDialog::setMessage(const QString &text, bool failed) {
    m_status->setText(text);
    m_status->setTone(failed ? ui::StatusTone::Alarm : ui::StatusTone::Normal);
}

}  // namespace client
}  // namespace arp
