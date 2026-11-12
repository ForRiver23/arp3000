#include "table_page.h"

#include "column_labels.h"
#include "record_dialog.h"
#include "record_model.h"
#include "schema.h"
#include "store.h"
#include "studio_style.h"
#include "studio_ui.h"

#include "arp/ui/palette.h"

#include <QDialog>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPalette>
#include <QPushButton>
#include <QTabWidget>
#include <QTableView>
#include <QVBoxLayout>

namespace arp {
namespace studio {

TablePage::TablePage(StudioStore* store, const QString& table, int filterMode, QWidget* parent)
    : QWidget(parent),
      m_store(store),
      m_table(table),
      m_mode(filterMode),
      m_writable(false),
      m_model(nullptr),
      m_view(nullptr),
      m_count(nullptr),
      m_add(nullptr),
      m_edit(nullptr),
      m_remove(nullptr) {
    setObjectName(QString::fromLatin1("page.") + table);
    m_model = new RecordModel(store, this);
    m_model->setTable(table, filterMode, false);
    m_view = new QTableView(this);
    m_view->setObjectName(QString::fromLatin1("grid.") + table);
    m_view->setModel(m_model);
    StudioStyle::prepareView(m_view);
    connect(m_view, SIGNAL(doubleClicked(QModelIndex)), this, SLOT(onEdit()));

    m_add = new QPushButton(StudioUi::tr("新增"), this);
    m_edit = new QPushButton(StudioUi::tr("修改"), this);
    m_remove = new QPushButton(StudioUi::tr("删除"), this);
    m_add->setObjectName(QString::fromLatin1("add.") + table);
    m_edit->setObjectName(QString::fromLatin1("edit.") + table);
    m_remove->setObjectName(QString::fromLatin1("remove.") + table);
    connect(m_add, SIGNAL(clicked(bool)), this, SLOT(onAdd()));
    connect(m_edit, SIGNAL(clicked(bool)), this, SLOT(onEdit()));
    connect(m_remove, SIGNAL(clicked(bool)), this, SLOT(onRemove()));
    setWritable(false);

    m_count = new QLabel(this);
    QHBoxLayout* tools = new QHBoxLayout;
    StudioStyle::polish(tools);
    tools->addWidget(m_add);
    tools->addWidget(m_edit);
    tools->addWidget(m_remove);
    tools->addStretch(1);
    tools->addWidget(m_count);

    QVBoxLayout* root = new QVBoxLayout(this);
    StudioStyle::polish(root);
    root->addLayout(tools);
    root->addWidget(m_view, 1);

    connect(store, SIGNAL(changed()), this, SLOT(onStoreChanged()));
    updateCount();
}

void TablePage::setContext(const AssetSelection& selection, const UnitScope& scope) {
    m_selection = selection;
    m_scope = scope;
    const int source = currentSource();
    m_model->setContext(selection, scope);
    reselect(source);
    updateCount();
}

void TablePage::setWritable(bool writable) {
    m_writable = writable;
    if (m_add != nullptr) {
        m_add->setEnabled(writable);
    }
    if (m_edit != nullptr) {
        m_edit->setEnabled(writable);
    }
    if (m_remove != nullptr) {
        m_remove->setEnabled(writable);
    }
}

bool TablePage::isWritable() const {
    return m_writable;
}

QString TablePage::tableName() const {
    return m_table;
}

RecordModel* TablePage::model() const {
    return m_model;
}

int TablePage::currentSource() const {
    if (m_view == nullptr || m_view->selectionModel() == nullptr) {
        return -1;
    }
    const QModelIndex current = m_view->selectionModel()->currentIndex();
    if (!current.isValid()) {
        return -1;
    }
    return m_model->sourceRow(current.row());
}

void TablePage::reselect(int source) {
    const int visual = m_model->visualRow(source);
    if (visual >= 0) {
        m_view->selectRow(visual);
    }
}

void TablePage::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() != QEvent::LanguageChange) {
        return;
    }
    if (m_add != nullptr) {
        m_add->setText(StudioUi::tr("新增"));
    }
    if (m_edit != nullptr) {
        m_edit->setText(StudioUi::tr("修改"));
    }
    if (m_remove != nullptr) {
        m_remove->setText(StudioUi::tr("删除"));
    }
    updateCount();
    if (m_model != nullptr) {
        m_model->retranslateHeaders();
    }
}

void TablePage::updateCount() {
    m_count->setText(StudioUi::tr("共 %1 条").arg(m_model->rowCount()));
}

void TablePage::applyDefaults(QVector<QString>* row) const {
    if (row == nullptr) {
        return;
    }
    const TableDef* def = findTable(m_table);
    if (def == nullptr) {
        return;
    }
    const int pk = def->indexOf(def->primaryKey);
    if (pk >= 0) {
        (*row)[pk] = m_store->suggestId(m_table);
    }
    const struct {
        const char* column;
        bool enabled;
        QString value;
    } links[] = {
        {"SITEID", m_selection.hasSite, m_selection.siteId},
        {"BAYID", m_selection.hasBay, m_selection.bayId},
        {"EQUIPID", m_selection.hasEquip, m_selection.equipId},
        {"UNITID", m_selection.hasUnit, m_selection.unitId}
    };
    for (int i = 0; i < 4; ++i) {
        if (!links[i].enabled || links[i].value.isEmpty()) {
            continue;
        }
        const int index = def->indexOf(QString::fromLatin1(links[i].column));
        if (index >= 0 && index != pk) {
            (*row)[index] = links[i].value;
        }
    }
    if (!m_selection.hasUnit && m_scope.unitIds.size() == 1) {
        const int index = def->indexOf(QLatin1String("UNITID"));
        if (index >= 0 && index != pk) {
            (*row)[index] = m_scope.unitIds.at(0);
        }
    }
    if (m_table == QLatin1String("CFGSYSUSER")) {
        const int group = def->indexOf(QLatin1String("USERGROUPID"));
        if (group >= 0 && m_store->rowCount(QLatin1String("CFGSYSUSERGROUP")) > 0) {
            (*row)[group] = m_store->cell(QLatin1String("CFGSYSUSERGROUP"), 0, QLatin1String("ID"));
        }
    }
    if (m_table == QLatin1String("CFGCOMMPORT")) {
        const int type = def->indexOf(QLatin1String("PORTTYPE"));
        if (type >= 0 && ((*row)[type].isEmpty() || (*row)[type] == QLatin1String("0"))) {
            (*row)[type] = QString::fromLatin1("1");
        }
        const int protocol = def->indexOf(QLatin1String("PORTPROTOCOLID"));
        if (protocol >= 0 && m_store->rowCount(QLatin1String("PROTOCOLS")) > 0) {
            (*row)[protocol] = m_store->cell(QLatin1String("PROTOCOLS"), 0, QLatin1String("PROTOCOLID"));
        }
    }
    if (m_table == QLatin1String("PROTOCOLS")) {
        const int protocol = def->indexOf(QLatin1String("PROTOCOLID"));
        if (protocol >= 0 && pk >= 0) {
            (*row)[protocol] = (*row)[pk];
        }
    }
}

void TablePage::onAdd() {
    if (!m_writable) {
        return;
    }
    QVector<QString> row = m_store->blankRow(m_table);
    applyDefaults(&row);
    RecordDialog dialog(m_store, m_table, row, -1, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    QString error;
    if (!commitDialog(&dialog, &error)) {
        QMessageBox box(this);
        box.setIcon(QMessageBox::Warning);
        box.setWindowTitle(StudioUi::tr("无法保存"));
        box.setText(error);
        box.addButton(StudioUi::tr("确定"), QMessageBox::AcceptRole);
        box.exec();
    }
}

void TablePage::onEdit() {
    if (!m_writable) {
        return;
    }
    const int source = currentSource();
    if (source < 0) {
        QMessageBox box(this);
        box.setWindowTitle(StudioUi::tr("修改"));
        box.setText(StudioUi::tr("请先选择记录"));
        box.addButton(StudioUi::tr("确定"), QMessageBox::AcceptRole);
        box.exec();
        return;
    }
    RecordDialog dialog(m_store, m_table, m_store->row(m_table, source), source, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    QString error;
    if (!commitDialog(&dialog, &error)) {
        QMessageBox box(this);
        box.setIcon(QMessageBox::Warning);
        box.setWindowTitle(StudioUi::tr("无法保存"));
        box.setText(error);
        box.addButton(StudioUi::tr("确定"), QMessageBox::AcceptRole);
        box.exec();
    }
}

void TablePage::onRemove() {
    if (!m_writable) {
        return;
    }
    const int source = currentSource();
    if (source < 0) {
        QMessageBox box(this);
        box.setWindowTitle(StudioUi::tr("删除"));
        box.setText(StudioUi::tr("请先选择记录"));
        box.addButton(StudioUi::tr("确定"), QMessageBox::AcceptRole);
        box.exec();
        return;
    }
    QString error;
    if (!m_store->canRemove(m_table, source, &error)) {
        QMessageBox box(this);
        box.setIcon(QMessageBox::Warning);
        box.setWindowTitle(StudioUi::tr("不能删除"));
        box.setText(error);
        box.addButton(StudioUi::tr("确定"), QMessageBox::AcceptRole);
        box.exec();
        return;
    }
    QMessageBox box(this);
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(StudioUi::tr("确认删除"));
    box.setText(StudioUi::tr("确定删除这条记录？"));
    QPushButton* yes = box.addButton(StudioUi::tr("删除"), QMessageBox::AcceptRole);
    box.addButton(StudioUi::tr("取消"), QMessageBox::RejectRole);
    box.exec();
    if (box.clickedButton() != yes) {
        return;
    }
    if (!m_store->removeRow(m_table, source, &error)) {
        QMessageBox warn(this);
        warn.setIcon(QMessageBox::Warning);
        warn.setWindowTitle(StudioUi::tr("不能删除"));
        warn.setText(error);
        warn.addButton(StudioUi::tr("确定"), QMessageBox::AcceptRole);
        warn.exec();
    }
}

bool TablePage::commitDialog(RecordDialog* dialog, QString* error) {
    if (dialog == nullptr || !dialog->committed()) {
        if (error != nullptr) {
            *error = StudioUi::tr("没有可保存的内容");
        }
        return false;
    }
    if (dialog->editIndex() < 0) {
        return m_store->insertRow(m_table, dialog->values(), error);
    }
    return m_store->updateRow(m_table, dialog->editIndex(), dialog->values(), error);
}

void TablePage::onStoreChanged() {
    const int source = currentSource();
    m_model->refresh();
    reselect(source);
    updateCount();
}

PageSet::PageSet(const QString& hint, QWidget* parent)
    : QWidget(parent),
      m_hint(nullptr),
      m_tabs(nullptr) {
    m_hint = new QLabel(hint, this);
    m_hint->setObjectName(QString::fromLatin1("pageset.hint"));
    m_hint->setWordWrap(true);
    QPalette hintPalette = m_hint->palette();
    hintPalette.setColor(QPalette::WindowText, arp::ui::Palette::muted());
    m_hint->setPalette(hintPalette);
    m_tabs = new QTabWidget(this);
    m_tabs->setDocumentMode(true);
    connect(m_tabs, SIGNAL(currentChanged(int)), this, SIGNAL(currentTableChanged()));
    QVBoxLayout* root = new QVBoxLayout(this);
    StudioStyle::polish(root);
    root->addWidget(m_hint);
    root->addWidget(m_tabs, 1);
}

TablePage* PageSet::currentTable() const {
    return qobject_cast<TablePage*>(m_tabs->currentWidget());
}

TablePage* PageSet::addTable(StudioStore* store, const QString& table, int filterMode) {
    TablePage* page = new TablePage(store, table, filterMode, m_tabs);
    m_tabs->addTab(page, tableLabel(table));
    m_pages.append(page);
    return page;
}

void PageSet::setContext(const AssetSelection& selection, const UnitScope& scope) {
    for (int i = 0; i < m_pages.size(); ++i) {
        m_pages.at(i)->setContext(selection, scope);
    }
}

void PageSet::setWritable(bool writable) {
    for (int i = 0; i < m_pages.size(); ++i) {
        m_pages.at(i)->setWritable(writable);
    }
}

void PageSet::setHint(const QString& hint) {
    m_hint->setText(hint);
}

void PageSet::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() != QEvent::LanguageChange || m_tabs == nullptr) {
        return;
    }
    const QString prefix = QString::fromLatin1("page.");
    for (int i = 0; i < m_tabs->count(); ++i) {
        QWidget* page = m_tabs->widget(i);
        if (page == nullptr || !page->objectName().startsWith(prefix)) {
            continue;
        }
        m_tabs->setTabText(i, tableLabel(page->objectName().mid(prefix.size())));
    }
}

}  // namespace studio
}  // namespace arp

