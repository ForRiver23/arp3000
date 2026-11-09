#include "message_page.h"

#include "message_model.h"
#include "store.h"
#include "studio_style.h"
#include "textutil.h"

#include <QLabel>
#include <QTableView>
#include <QVBoxLayout>

MessagePage::MessagePage(StudioStore* store, QWidget* parent)
    : QWidget(parent),
      m_model(nullptr) {
    setObjectName(QString::fromLatin1("page.messages"));
    QLabel* hint = new QLabel(zh("只读监视。不能发送或构造报文。"), this);
    hint->setWordWrap(true);
    m_model = new MessageModel(store, this);
    QTableView* view = new QTableView(this);
    view->setObjectName(QString::fromLatin1("grid.MESSAGE"));
    view->setModel(m_model);
    StudioStyle::prepareView(view);
    QVBoxLayout* root = new QVBoxLayout(this);
    StudioStyle::polish(root);
    root->addWidget(hint);
    root->addWidget(view, 1);
    connect(store, SIGNAL(changed()), this, SLOT(onStoreChanged()));
}

MessageModel* MessagePage::model() const {
    return m_model;
}

void MessagePage::onStoreChanged() {
    m_model->refresh();
}
