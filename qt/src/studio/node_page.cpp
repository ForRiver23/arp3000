#include "node_page.h"

#include "field_rules.h"
#include "record_model.h"
#include "store.h"
#include "studio_style.h"
#include "studio_ui.h"

#include <QEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QTableView>
#include <QVBoxLayout>

NodePage::NodePage(StudioStore* store, QWidget* parent)
    : QWidget(parent),
      m_store(store),
      m_model(nullptr),
      m_view(nullptr),
      m_role(nullptr),
      m_dual(nullptr),
      m_card1(nullptr),
      m_card2(nullptr),
      m_swap(nullptr),
      m_writable(false) {
    setObjectName(QString::fromLatin1("page.nodes"));
    QLabel* hint = new QLabel(
        StudioUi::tr("Shows host/standby role, dual network, and NIC status, and can swap host and standby. Node addresses are not shown or written on this page."),
        this);
    hint->setObjectName(QString::fromLatin1("node.hint"));
    hint->setWordWrap(true);

    m_model = new RecordModel(store, this);
    m_model->setTable(QLatin1String("RTNODEINFO"), FilterSite, true);
    m_view = new QTableView(this);
    m_view->setObjectName(QString::fromLatin1("grid.RTNODEINFO"));
    m_view->setModel(m_model);
    StudioStyle::prepareView(m_view);
    connect(m_view->selectionModel(), SIGNAL(currentRowChanged(QModelIndex,QModelIndex)),
            this, SLOT(onRowChanged()));

    m_role = new QLabel(this);
    m_role->setObjectName(QString::fromLatin1("node.role"));
    m_dual = new QLabel(this);
    m_dual->setObjectName(QString::fromLatin1("node.dual"));
    m_card1 = new QLabel(this);
    m_card1->setObjectName(QString::fromLatin1("node.card1"));
    m_card2 = new QLabel(this);
    m_card2->setObjectName(QString::fromLatin1("node.card2"));

    m_swap = new QPushButton(StudioUi::tr("Swap host and standby"), this);
    m_swap->setObjectName(QString::fromLatin1("node.swap"));
    connect(m_swap, SIGNAL(clicked(bool)), this, SLOT(onSwap()));
    setWritable(false);

    QWidget* summary = new QWidget(this);
    QFormLayout* form = new QFormLayout(summary);
    StudioStyle::polish(form);
    form->addRow(StudioUi::tr("Role"), m_role);
    form->addRow(StudioUi::tr("Dual network"), m_dual);
    form->addRow(StudioUi::tr("NIC 1"), m_card1);
    form->addRow(StudioUi::tr("NIC 2"), m_card2);
    form->addRow(QString(), m_swap);

    QSplitter* split = new QSplitter(Qt::Vertical, this);
    split->addWidget(m_view);
    split->addWidget(summary);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 1);
    split->setChildrenCollapsible(false);

    QVBoxLayout* root = new QVBoxLayout(this);
    StudioStyle::polish(root);
    root->addWidget(hint);
    root->addWidget(split, 1);
    connect(store, SIGNAL(changed()), this, SLOT(onStoreChanged()));
    updateSummary();
}

void NodePage::setWritable(bool writable) {
    m_writable = writable;
    if (m_swap != nullptr) {
        m_swap->setEnabled(writable);
    }
}

void NodePage::setContext(const AssetSelection& selection, const UnitScope& scope) {
    const int source = currentSource();
    m_model->setContext(selection, scope);
    const int visual = m_model->visualRow(source);
    if (visual >= 0) {
        m_view->selectRow(visual);
    } else if (m_model->rowCount() > 0) {
        m_view->selectRow(0);
    }
    updateSummary();
}

RecordModel* NodePage::model() const {
    return m_model;
}

int NodePage::currentSource() const {
    if (m_view->selectionModel() == nullptr) {
        return -1;
    }
    const QModelIndex current = m_view->selectionModel()->currentIndex();
    if (!current.isValid()) {
        return -1;
    }
    return m_model->sourceRow(current.row());
}

void NodePage::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() != QEvent::LanguageChange) {
        return;
    }
    QLabel* hint = findChild<QLabel*>(QString::fromLatin1("node.hint"));
    if (hint != nullptr) {
        hint->setText(StudioUi::tr("Shows host/standby role, dual network, and NIC status, and can swap host and standby. Node addresses are not shown or written on this page."));
    }
    if (m_swap != nullptr) {
        m_swap->setText(StudioUi::tr("Swap host and standby"));
    }
    QFormLayout* form = findChild<QFormLayout*>();
    if (form != nullptr) {
        QWidget* roleLabel = form->labelForField(m_role);
        QWidget* dualLabel = form->labelForField(m_dual);
        QWidget* card1Label = form->labelForField(m_card1);
        QWidget* card2Label = form->labelForField(m_card2);
        if (roleLabel != nullptr) {
            static_cast<QLabel*>(roleLabel)->setText(StudioUi::tr("Role"));
        }
        if (dualLabel != nullptr) {
            static_cast<QLabel*>(dualLabel)->setText(StudioUi::tr("Dual network"));
        }
        if (card1Label != nullptr) {
            static_cast<QLabel*>(card1Label)->setText(StudioUi::tr("NIC 1"));
        }
        if (card2Label != nullptr) {
            static_cast<QLabel*>(card2Label)->setText(StudioUi::tr("NIC 2"));
        }
    }
    updateSummary();
}

void NodePage::updateSummary() {
    const int source = currentSource();
    const QString table = QLatin1String("RTNODEINFO");
    QString role = StudioUi::tr("Not selected");
    QString dual = StudioUi::tr("Not selected");
    QString card1 = StudioUi::tr("Not selected");
    QString card2 = StudioUi::tr("Not selected");
    StudioTone card1Tone = StudioTone::None;
    StudioTone card2Tone = StudioTone::None;
    if (source >= 0) {
        const QString host = m_store->cell(table, source, QLatin1String("HOSTSLAVEPROP"));
        const QString net = m_store->cell(table, source, QLatin1String("BDOUBLENET"));
        const QString first = m_store->cell(table, source, QLatin1String("CARD1STATUS"));
        const QString second = m_store->cell(table, source, QLatin1String("CARD2STATUS"));
        if (host == QLatin1String("1")) {
            role = StudioUi::tr("Host");
        } else if (host == QLatin1String("0")) {
            role = StudioUi::tr("Standby");
        } else {
            role = host;
        }
        if (net == QLatin1String("1")) {
            dual = StudioUi::tr("Dual network");
        } else if (net == QLatin1String("0")) {
            dual = StudioUi::tr("Single network");
        } else {
            dual = net;
        }
        card1 = first;
        card2 = second;
        card1Tone = toneForCell(QLatin1String("CARD1STATUS"), first);
        card2Tone = toneForCell(QLatin1String("CARD2STATUS"), second);
    }
    m_role->setText(role);
    m_dual->setText(dual);
    m_card1->setText(card1);
    m_card2->setText(card2);
    StudioStyle::applyTone(m_card1, card1Tone);
    StudioStyle::applyTone(m_card2, card2Tone);
}

void NodePage::onStoreChanged() {
    const int source = currentSource();
    m_model->refresh();
    const int visual = m_model->visualRow(source);
    if (visual >= 0) {
        m_view->selectRow(visual);
    }
    updateSummary();
}

void NodePage::onRowChanged() {
    updateSummary();
}

void NodePage::onSwap() {
    if (!m_writable) {
        return;
    }
    QString error;
    if (!m_store->swapHostSlave(currentSource(), &error)) {
        QMessageBox box(this);
        box.setWindowTitle(StudioUi::tr("Swap host and standby"));
        box.setText(error);
        box.addButton(StudioUi::tr("OK"), QMessageBox::AcceptRole);
        box.exec();
    }
}
