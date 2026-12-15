#include "place_sign_dialog.h"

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
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QStringList>
#include <QTableWidget>
#include <QVBoxLayout>

#include <cmath>

namespace arp {
namespace client {

namespace {

const int kIdRole = Qt::UserRole + 1;

}  // namespace

PlaceSignDialog::PlaceSignDialog(WfService *service, qint64 EQUIPID, const QString &PICNAME,
                                 const QPointF &pos, QWidget *parent)
    : QDialog(parent),
      m_service(service),
      m_equip(EQUIPID),
      m_picName(PICNAME),
      m_pos(pos),
      m_table(nullptr),
      m_existing(nullptr),
      m_description(nullptr),
      m_status(nullptr),
      m_place(nullptr) {
    setObjectName(QStringLiteral("sign.place"));
    setWindowTitle(tr("挂牌"));
    setWindowModality(Qt::WindowModal);
    QString error;
    if (m_service->signStore() == nullptr ||
        !m_service->signStore()->listModels(&m_models, &error)) {
        m_models = m_service->config().tables().signModels;
    }
    build();
    if (!m_models.isEmpty()) {
        m_table->selectRow(0);
    }
    refreshExisting();
    refreshActions();
    if (m_models.isEmpty()) {
        setMessage(tr("配置库里还没有标示牌模板（CFGSIGNMODEL），请先在组态工具里登记"), true);
    }
}

void PlaceSignDialog::build() {
    const int gap = ui::Metrics::gap();
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(gap * 3, gap * 3, gap * 3, gap * 3);
    root->setSpacing(gap * 2);
    QFormLayout *head = new QFormLayout();
    head->setHorizontalSpacing(gap * 3);
    head->setVerticalSpacing(gap + gap / 2);
    QLabel *device = new QLabel(m_service->equipName(m_equip), this);
    device->setObjectName(QStringLiteral("sign.place.device"));
    ui::TextRoles::apply(device, ui::TextRole::Title);
    head->addRow(tr("设备："), device);
    m_existing = new ui::WrapLabel(QString(), this);
    m_existing->setObjectName(QStringLiteral("sign.place.existing"));
    head->addRow(tr("已在挂："), m_existing);
    const ui::Session *session = m_service->session();
    head->addRow(
        tr("挂牌人："),
        new QLabel(session != nullptr && session->isLoggedIn() ? session->userName() : tr("未登录"),
                   this));
    root->addLayout(head);

    m_table = new QTableWidget(m_models.size(), 3, this);
    m_table->setObjectName(QStringLiteral("sign.place.models"));
    m_table->setHorizontalHeaderLabels(QStringList()
                                       << tr("标示牌") << tr("闭锁") << tr("作用范围"));
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    for (int i = 0; i < m_models.size(); ++i) {
        const arp::CFGSIGNMODEL &model = m_models.at(i);
        QTableWidgetItem *name = new QTableWidgetItem(model.SIGNNAME);
        name->setData(kIdRole, model.SIGNID);
        m_table->setItem(i, 0, name);
        QTableWidgetItem *ban = new QTableWidgetItem(signShortText(model.BANTYPE));
        // 闭锁类用告警色，提示类用提醒色，同主接线图角标的红、黄。
        ban->setForeground(ui::StatusColors::paperForeground(
            signBlocking(model.BANTYPE) ? ui::StatusTone::Alarm : ui::StatusTone::LowAlarm, true));
        m_table->setItem(i, 1, ban);
        m_table->setItem(i, 2, new QTableWidgetItem(signScopeText(model.BANOBJECT)));
    }
    connect(m_table, &QTableWidget::itemSelectionChanged, this, [this]() { refreshActions(); });
    const QFontMetrics metrics(font());
    m_table->setMinimumHeight(metrics.height() * 8);
    root->addWidget(m_table, 1);
    m_description = new ui::WrapLabel(QString(), this);
    m_description->setObjectName(QStringLiteral("sign.place.description"));
    ui::TextRoles::apply(m_description, ui::TextRole::Hint);
    root->addWidget(m_description);
    m_status = new ui::StatusLabel(QString(), this);
    m_status->setObjectName(QStringLiteral("sign.place.status"));
    m_status->setWordWrap(true);
    root->addWidget(m_status);

    QHBoxLayout *buttons = new QHBoxLayout();
    buttons->addStretch(1);
    m_place = new ui::CommandButton(tr("挂牌"), ui::CommandRole::Primary, this);
    m_place->setObjectName(QStringLiteral("sign.place.ok"));
    QPushButton *close = new ui::CommandButton(tr("关闭"), ui::CommandRole::Cancel, this);
    close->setObjectName(QStringLiteral("sign.place.close"));
    buttons->addWidget(m_place);
    buttons->addWidget(close);
    root->addLayout(buttons);
    connect(m_place, &QPushButton::clicked, this, [this]() {
        // 作用到整个间隔、全站的牌闭锁面大，挂之前再确认一次（缺省取消）。
        const QString scope = scopeConfirmText();
        if (!scope.isEmpty() && !ui::Notice::confirmAction(this, tr("挂牌"), scope, tr("挂牌"))) {
            return;
        }
        QString error;
        if (place(&error)) {
            accept();
        }
    });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    resize(qMax(sizeHint().width(), metrics.averageCharWidth() * 64), sizeHint().height());
}

int PlaceSignDialog::modelCount() const { return m_models.size(); }

bool PlaceSignDialog::selectModel(qint64 SIGNID) {
    for (int i = 0; i < m_table->rowCount(); ++i) {
        if (m_table->item(i, 0)->data(kIdRole).toLongLong() == SIGNID) {
            m_table->selectRow(i);
            return true;
        }
    }
    return false;
}

qint64 PlaceSignDialog::selectedModel() const {
    const int row = m_table->currentRow();
    const QList<QTableWidgetItem *> selected = m_table->selectedItems();
    if (selected.isEmpty() || row < 0 || m_table->item(row, 0) == nullptr) {
        return 0;
    }
    return m_table->item(row, 0)->data(kIdRole).toLongLong();
}

bool PlaceSignDialog::allowed(QString *error) const {
    const ui::Session *session = m_service->session();
    if (session == nullptr || !session->allows(ui::Role::Operator)) {
        *error = tr("请先用值班员或维护用户登录");
        return false;
    }
    if (m_service->signStore() == nullptr) {
        *error = tr("没有连接配置库，不能挂牌");
        return false;
    }
    if (m_equip <= 0) {
        *error = tr("这个图元没有关联一次设备，不能挂牌");
        return false;
    }
    return true;
}

void PlaceSignDialog::refreshExisting() {
    const QList<arp::HISSIGNDATA> signs = equipSigns(m_service->config(), m_equip);
    if (signs.isEmpty()) {
        m_existing->setText(tr("无"));
        return;
    }
    QStringList names;
    for (int i = 0; i < signs.size(); ++i) {
        names << signModelName(m_service->config(), signs.at(i).MODELID);
    }
    m_existing->setText(tr("%1 块：%2").arg(signs.size()).arg(names.join(QStringLiteral("、"))));
}

void PlaceSignDialog::refreshActions() {
    const qint64 id = selectedModel();
    QString why;
    m_place->setEnabled(id > 0 && allowed(&why));
    const arp::CFGSIGNMODEL *model = nullptr;
    for (int i = 0; i < m_models.size(); ++i) {
        if (m_models.at(i).SIGNID == id) {
            model = &m_models.at(i);
        }
    }
    if (model == nullptr) {
        m_description->clear();
    } else {
        QString text = tr("%1；作用范围：%2")
                           .arg(signBanDetail(model->BANTYPE), signScopeText(model->BANOBJECT));
        if (!model->SIGNDES.trimmed().isEmpty()) {
            text = tr("%1。%2").arg(text, model->SIGNDES.trimmed());
        }
        m_description->setText(text);
    }
    if (!why.isEmpty() && m_status->text().isEmpty()) {
        setMessage(why, true);
    }
}

QString PlaceSignDialog::scopeConfirmText() const {
    const qint64 modelId = selectedModel();
    arp::CFGSIGNMODEL resolved;
    bool haveModel = false;
    QString listErr;
    QList<arp::CFGSIGNMODEL> fresh;
    if (m_service->signStore() != nullptr && m_service->signStore()->listModels(&fresh, &listErr)) {
        for (int i = 0; i < fresh.size(); ++i) {
            if (fresh.at(i).SIGNID == modelId) {
                resolved = fresh.at(i);
                haveModel = true;
                break;
            }
        }
    }
    for (int i = 0; !haveModel && i < m_models.size(); ++i) {
        if (m_models.at(i).SIGNID == modelId) {
            resolved = m_models.at(i);
            haveModel = true;
        }
    }
    if (!haveModel) {
        const arp::CFGSIGNMODEL *cached = m_service->config().findSignModel(modelId);
        if (cached != nullptr) {
            resolved = *cached;
            haveModel = true;
        }
    }
    if (!haveModel || (resolved.BANOBJECT != wf::kSignBanObjectBay &&
                       resolved.BANOBJECT != wf::kSignBanObjectSite)) {
        return QString();
    }
    const QString what = signBlocking(resolved.BANTYPE) ? tr("闭锁") : tr("提示");
    return resolved.BANOBJECT == wf::kSignBanObjectSite
               ? tr("「%1」作用于全站：挂上后对全站所有设备%2（%3）。确定在「%4」上挂这块牌？")
                     .arg(resolved.SIGNNAME.trimmed(), what, signBanDetail(resolved.BANTYPE),
                          m_service->equipName(m_equip))
               : tr("「%1」作用于所属间隔：挂上后对「%4」所在间隔的全部设备%2（%3）。确定挂牌？")
                     .arg(resolved.SIGNNAME.trimmed(), what, signBanDetail(resolved.BANTYPE),
                          m_service->equipName(m_equip));
}

bool PlaceSignDialog::place(QString *error) {
    if (!allowed(error)) {
        setMessage(*error, true);
        return false;
    }
    const qint64 modelId = selectedModel();
    const arp::CFGSIGNMODEL *model = m_service->config().findSignModel(modelId);
    if (modelId <= 0) {
        *error = tr("先选一块标示牌");
        setMessage(*error, true);
        return false;
    }
    wf::PlaceSignRequest request;
    request.MODELID = modelId;
    request.EQUIPID = m_equip;
    request.CREATEPERSON = m_service->session()->userName();
    // 主接线图上的牌记在当前画面、图元坐标处（SIGNDATA），换画面时只显示本画面的牌。
    request.PICNAME = m_picName;
    request.POINTX = qint64(std::floor(m_pos.x() + 0.5));
    request.POINTY = qint64(std::floor(m_pos.y() + 0.5));
    for (int i = 0; i < m_models.size() && model == nullptr; ++i) {
        if (m_models.at(i).SIGNID == modelId) {
            model = &m_models.at(i);
        }
    }
    if (model != nullptr) {
        request.SIZEX = model->ORGSIZEX;
        request.SIZEY = model->ORGSIZEY;
        request.TEXTNAME = model->SIGNNAME;
    }
    wf::PlaceSignResult result;
    if (!m_service->signStore()->placeSign(request, &result, error)) {
        setMessage(tr("挂牌没有成功：%1").arg(*error), true);
        return false;
    }
    m_placed = result.historyRow;
    m_service->reloadSigns();
    refreshExisting();
    const int count = equipSigns(m_service->config(), m_equip).size();
    setMessage(tr("已挂「%1」，该设备现有 %2 块在挂牌")
                   .arg(signModelName(m_service->config(), modelId))
                   .arg(count),
               false);
    emit signPlaced(m_equip, m_placed.ID);
    return true;
}

QString PlaceSignDialog::message() const { return m_status->text(); }

void PlaceSignDialog::setMessage(const QString &text, bool failed) {
    m_status->setText(text);
    m_status->setTone(failed ? ui::StatusTone::Alarm : ui::StatusTone::Normal);
}

}  // namespace client
}  // namespace arp
