#include "database_section.h"

#include "arp/studio/navigator_tree.h"
#include "arp/studio/param_spec.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/metrics.h"
#include "database_pages.h"
#include "studio_ui.h"
#include "unit_model.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace arp {
namespace studio {

namespace {

QString moduleName() {
    return StudioUi::tr("数据库组态");
}

const char kUnitPoints[][12] = {"RTANALOG", "RTDIGITAL", "RTCONTROL", "RTPOWER", "ARPSET"};

/* 新建装置：名称、所在间隔、模板；选了模板时先预览要生成的点数。 */
class NewUnitDialog : public QDialog {
public:
    NewUnitDialog(StudioStore *store, const QString &siteId, const QString &bayId, QWidget *parent)
        : QDialog(parent),
          m_store(store),
          m_name(new QLineEdit(this)),
          m_bay(new QComboBox(this)),
          m_model(new QComboBox(this)),
          m_preview(new QLabel(this)) {
        setWindowTitle(StudioUi::tr("新建装置"));
        m_bay->addItem(StudioUi::tr("不属于间隔"), QString());
        for (int r = 0; r < store->rowCount(QStringLiteral("CFGBAY")); ++r) {
            if (!sameKey(store->cell(QStringLiteral("CFGBAY"), r, QStringLiteral("SITEID")), siteId)) {
                continue;
            }
            const QString id = store->cell(QStringLiteral("CFGBAY"), r, QStringLiteral("BAYID"));
            m_bay->addItem(recordCaption(store, QStringLiteral("CFGBAY"), id, QStringLiteral("BAYNAME")), id);
            if (sameKey(id, bayId)) {
                m_bay->setCurrentIndex(m_bay->count() - 1);
            }
        }
        m_model->addItem(StudioUi::tr("不用模板"), QString());
        for (int r = 0; r < store->rowCount(QStringLiteral("CFGUNITMODEL")); ++r) {
            const QString id = store->cell(QStringLiteral("CFGUNITMODEL"), r, QStringLiteral("UNITMODELID"));
            m_model->addItem(recordCaption(store, QStringLiteral("CFGUNITMODEL"), id,
                                           QStringLiteral("UNITMODELNAME")),
                             id);
        }
        m_preview->setWordWrap(true);
        QFormLayout *form = new QFormLayout;
        form->addRow(StudioUi::tr("装置名称"), m_name);
        form->addRow(StudioUi::tr("所在间隔"), m_bay);
        form->addRow(StudioUi::tr("二次设备模板"), m_model);
        form->addRow(StudioUi::tr("生成点表"), m_preview);
        QDialogButtonBox *buttons = new QDialogButtonBox(this);
        buttons->addButton(StudioUi::tr("确定"), QDialogButtonBox::AcceptRole);
        buttons->addButton(StudioUi::tr("取消"), QDialogButtonBox::RejectRole);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        QVBoxLayout *root = new QVBoxLayout(this);
        root->setSpacing(arp::ui::Metrics::gap() * 2);
        root->addLayout(form);
        root->addWidget(buttons);
        connect(m_model, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
                [this](int) { refreshPreview(); });
        refreshPreview();
    }

    QString unitName() const { return m_name->text().trimmed(); }
    QString bayId() const { return m_bay->currentData().toString(); }
    QString modelId() const { return m_model->currentData().toString(); }
    const QVector<RecordRow> &templatePoints() const { return m_points; }

private:
    void refreshPreview() {
        m_points.clear();
        const QString id = modelId();
        if (id.isEmpty()) {
            m_preview->setText(StudioUi::tr("不生成点，之后在装置页里逐个添加。"));
            return;
        }
        const int row = m_store->findRow(QStringLiteral("CFGUNITMODEL"), QStringLiteral("UNITMODELID"), id);
        QString error;
        if (!m_store->loadModelPoints(
                m_store->cell(QStringLiteral("CFGUNITMODEL"), row, QStringLiteral("UNITMODELNAME")), &m_points,
                &error)) {
            m_preview->setText(error);
            return;
        }
        QHash<QString, QString> unit;
        const QList<GeneratedPoints> generated = generateUnitPoints(m_store, m_points, unit);
        QStringList parts;
        for (int i = 0; i < generated.size(); ++i) {
            parts.append(StudioUi::tr("%1 %2 个").arg(generated.at(i).table).arg(generated.at(i).rows.size()));
        }
        m_preview->setText(parts.isEmpty() ? StudioUi::tr("模板点表是空的，不生成点。")
                                           : parts.join(StudioUi::tr("，")));
    }

    StudioStore *m_store;
    QLineEdit *m_name;
    QComboBox *m_bay;
    QComboBox *m_model;
    QLabel *m_preview;
    QVector<RecordRow> m_points;
};

/* 数据库组态的导航树。 */
class DatabaseNavigator : public NavigatorTree {
public:
    DatabaseNavigator(StudioContext *context, QWidget *parent)
        : NavigatorTree(context, parent), m_context(context) {
        setObjectName(QStringLiteral("nav.database"));
        connect(context->store(), &StudioStore::changed, this, [this]() { rebuild(); });
        connect(this, &NavigatorTree::contextMenuRequested, this,
                [this](QTreeWidgetItem *item, const QPoint &pos) { showMenu(item, pos); });
        rebuild();
    }

    void rebuild() {
        StudioStore *store = m_context->store();
        beginRebuild();
        QTreeWidgetItem *models = addNode(nullptr, StudioUi::tr("二次设备模板配置"),
                                          QStringLiteral("db.models"),
                                          QStringLiteral("db.root.models"));
        for (int r = 0; r < store->rowCount(QStringLiteral("CFGUNITMODEL")); ++r) {
            const QString id = store->cell(QStringLiteral("CFGUNITMODEL"), r, QStringLiteral("UNITMODELID"));
            addNode(models, recordCaption(store, QStringLiteral("CFGUNITMODEL"), id,
                                          QStringLiteral("UNITMODELNAME")),
                    QStringLiteral("db.model:") + id);
        }
        QTreeWidgetItem *system = addNode(nullptr, StudioUi::tr("系统组态"), QString(),
                                          QStringLiteral("db.root.system"));
        QTreeWidgetItem *params = addNode(system, StudioUi::tr("系统参数"),
                                          QStringLiteral("db.sys:system"),
                                          QStringLiteral("db.root.sysparam"));
        const QStringList sysChildren = QStringList()
                                        << QStringLiteral("server") << QStringLiteral("client")
                                        << QStringLiteral("relay") << QStringLiteral("wf");
        const QVector<SysParamPage> pages = sysParamPages();
        for (int i = 0; i < pages.size(); ++i) {
            if (sysChildren.contains(pages.at(i).which)) {
                addNode(params, pages.at(i).title, QStringLiteral("db.sys:") + pages.at(i).which);
            }
        }
        QTreeWidgetItem *network = addNode(system, StudioUi::tr("网络配置"),
                                           QStringLiteral("db.network"),
                                           QStringLiteral("db.root.network"));
        for (int r = 0; r < store->rowCount(QStringLiteral("RTNODEINFO")); ++r) {
            const QString id = store->cell(QStringLiteral("RTNODEINFO"), r, QStringLiteral("NODEID"));
            addNode(network, recordCaption(store, QStringLiteral("RTNODEINFO"), id, QStringLiteral("NODENAME")),
                    QStringLiteral("db.node:") + id);
        }
        QTreeWidgetItem *sites = addNode(nullptr, StudioUi::tr("厂站配置"), QString(),
                                         QStringLiteral("db.root.sites"));
        for (int r = 0; r < store->rowCount(QStringLiteral("CFGSITE")); ++r) {
            const QString id = store->cell(QStringLiteral("CFGSITE"), r, QStringLiteral("SITEID"));
            QTreeWidgetItem *site = addNode(
                sites, recordCaption(store, QStringLiteral("CFGSITE"), id, QStringLiteral("SITENAME")),
                QStringLiteral("db.site:") + id);
            addSiteBranches(site, id);
        }
        endRebuild();
        if (tree()->topLevelItemCount() > 0 && m_firstBuild) {
            m_firstBuild = false;
            for (int i = 0; i < tree()->topLevelItemCount(); ++i) {
                tree()->topLevelItem(i)->setExpanded(true);
            }
            params->setExpanded(true);
            network->setExpanded(true);
            for (int i = 0; i < sites->childCount(); ++i) {
                QTreeWidgetItem *site = sites->child(i);
                site->setExpanded(true);
                if (site->childCount() > 0) {
                    site->child(0)->setExpanded(true);
                }
            }
        }
    }

private:
    void addSiteBranches(QTreeWidgetItem *site, const QString &siteId) {
        StudioStore *store = m_context->store();
        QTreeWidgetItem *units = addNode(site, StudioUi::tr("二次设备配置"), QString(),
                                         QStringLiteral("db.site.units:") + siteId);
        for (int r = 0; r < store->rowCount(QStringLiteral("RTUNITINFO")); ++r) {
            if (!sameKey(store->cell(QStringLiteral("RTUNITINFO"), r, QStringLiteral("SITEID")), siteId)) {
                continue;
            }
            const QString id = store->cell(QStringLiteral("RTUNITINFO"), r, QStringLiteral("UNITID"));
            addNode(units, recordCaption(store, QStringLiteral("RTUNITINFO"), id, QStringLiteral("UNITNAME")),
                    QStringLiteral("db.unit:") + id, QStringLiteral("site.unit:") + id);
        }
        QTreeWidgetItem *bays = addNode(site, StudioUi::tr("间隔配置"), QString(),
                                        QStringLiteral("db.site.bays:") + siteId);
        for (int b = 0; b < store->rowCount(QStringLiteral("CFGBAY")); ++b) {
            if (!sameKey(store->cell(QStringLiteral("CFGBAY"), b, QStringLiteral("SITEID")), siteId)) {
                continue;
            }
            const QString bayId = store->cell(QStringLiteral("CFGBAY"), b, QStringLiteral("BAYID"));
            QTreeWidgetItem *bay = addNode(
                bays, recordCaption(store, QStringLiteral("CFGBAY"), bayId, QStringLiteral("BAYNAME")),
                QStringLiteral("db.bay:") + bayId);
            for (int r = 0; r < store->rowCount(QStringLiteral("RTUNITINFO")); ++r) {
                if (!sameKey(store->cell(QStringLiteral("RTUNITINFO"), r, QStringLiteral("BAYID")), bayId)) {
                    continue;
                }
                const QString id = store->cell(QStringLiteral("RTUNITINFO"), r, QStringLiteral("UNITID"));
                addNode(bay, recordCaption(store, QStringLiteral("RTUNITINFO"), id, QStringLiteral("UNITNAME")),
                        QStringLiteral("db.unit:") + id, QStringLiteral("bay.unit:") + bayId + QLatin1Char(':') + id);
            }
        }
    }

    /* 「db.site.units:3」之类的节点键里取出编号。 */
    static QString idOf(const QString &nodeKey) { return nodeKey.section(QLatin1Char(':'), -1); }

    QString parentSite(QTreeWidgetItem *item) const {
        for (QTreeWidgetItem *p = item; p != nullptr; p = p->parent()) {
            const QString key = nodeKeyOf(p);
            if (key.startsWith(QLatin1String("db.site:"))) {
                return idOf(key);
            }
        }
        return QString();
    }

    void showMenu(QTreeWidgetItem *item, const QPoint &pos) {
        if (item == nullptr) {
            return;
        }
        const QString key = nodeKeyOf(item);
        const QString page = pageKeyOf(item);
        const bool editable = m_context->canEdit();
        QMenu menu;
        QList<QAction *> edits;
        if (!page.isEmpty() && !page.startsWith(QLatin1String("db.node:"))) {
            menu.addAction(StudioUi::tr("打开"), [this, page]() { m_context->requestOpen(page); });
            menu.addSeparator();
        }
        if (key == QLatin1String("db.root.models")) {
            edits << menu.addAction(StudioUi::tr("新建模板…"), [this]() { newModel(); });
            edits << menu.addAction(StudioUi::tr("从文件导入模板…"), [this]() { importModel(); });
        } else if (page.startsWith(QLatin1String("db.model:"))) {
            menu.addAction(StudioUi::tr("导出模板…"), [this, page]() { exportModel(idOf(page)); });
            edits << menu.addAction(StudioUi::tr("删除模板"), [this, page]() {
                removeRecord(QStringLiteral("CFGUNITMODEL"), idOf(page));
            });
        } else if (key == QLatin1String("db.root.network")) {
            edits << menu.addAction(StudioUi::tr("添加站控层设备"), [this]() {
                addStationDevice(m_context, this);
            });
        } else if (page.startsWith(QLatin1String("db.node:"))) {
            const QString nodeId = idOf(page);
            edits << menu.addAction(StudioUi::tr("添加站控层设备"), [this]() {
                addStationDevice(m_context, this);
            });
            edits << menu.addAction(StudioUi::tr("编辑站控层设备"), [this, nodeId]() {
                editStationDevice(m_context, nodeId, this);
            });
            edits << menu.addAction(StudioUi::tr("删除站控层设备"), [this, nodeId]() {
                removeStationDevice(m_context, nodeId, this);
            });
            menu.addSeparator();
            menu.addAction(StudioUi::tr("打开节点参数页"),
                           [this, page]() { m_context->requestOpen(page); });
        } else if (key == QLatin1String("db.root.sites")) {
            edits << menu.addAction(StudioUi::tr("新建厂站…"), [this]() { newSite(); });
        } else if (page.startsWith(QLatin1String("db.site:")) || key.startsWith(QLatin1String("db.site.units:"))) {
            const QString site = parentSite(item);
            edits << menu.addAction(StudioUi::tr("新建装置…"), [this, site]() { newUnit(site, QString()); });
            edits << menu.addAction(StudioUi::tr("新建间隔…"), [this, site]() { newBay(site); });
        } else if (key.startsWith(QLatin1String("db.site.bays:"))) {
            const QString site = parentSite(item);
            edits << menu.addAction(StudioUi::tr("新建间隔…"), [this, site]() { newBay(site); });
        } else if (page.startsWith(QLatin1String("db.bay:"))) {
            const QString site = parentSite(item);
            const QString bay = idOf(page);
            edits << menu.addAction(StudioUi::tr("新建装置…"), [this, site, bay]() { newUnit(site, bay); });
            edits << menu.addAction(StudioUi::tr("删除间隔"), [this, bay]() {
                removeRecord(QStringLiteral("CFGBAY"), bay);
            });
        } else if (page.startsWith(QLatin1String("db.unit:"))) {
            const QString unit = idOf(page);
            edits << menu.addAction(StudioUi::tr("删除装置和它的点表"), [this, unit]() { removeUnit(unit); });
        }
        for (int i = 0; i < edits.size(); ++i) {
            edits.at(i)->setEnabled(editable);
            if (!editable) {
                edits.at(i)->setToolTip(StudioUi::tr("需要维护权限"));
            }
        }
        if (!menu.actions().isEmpty()) {
            menu.exec(pos);
        }
    }

    bool insert(const QString &table, const QHash<QString, QString> &values, QString *id) {
        StudioStore *store = m_context->store();
        const TableDef *def = findTable(table);
        RecordRow row = store->blankRow(table);
        *id = store->suggestId(table);
        row[def->indexOf(def->primaryKey)] = *id;
        for (QHash<QString, QString>::const_iterator it = values.constBegin(); it != values.constEnd(); ++it) {
            const int column = def->indexOf(it.key());
            if (column >= 0) {
                row[column] = it.value();
            }
        }
        QString error;
        if (!store->insertRow(table, row, &error)) {
            m_context->report(MessageLevel::Error, moduleName(), error);
            return false;
        }
        return true;
    }

    QString askName(const QString &title, const QString &label) {
        bool ok = false;
        const QString name = QInputDialog::getText(this, title, label, QLineEdit::Normal, QString(), &ok);
        return ok ? name.trimmed() : QString();
    }

    void newModel() {
        const QString name = askName(StudioUi::tr("新建模板"), StudioUi::tr("模板名称（也是模板点表的表名）"));
        if (name.isEmpty()) {
            return;
        }
        QHash<QString, QString> values;
        values.insert(QStringLiteral("UNITMODELNAME"), name);
        QString id;
        if (insert(QStringLiteral("CFGUNITMODEL"), values, &id)) {
            m_context->requestOpen(QStringLiteral("db.model:") + id);
        }
    }

    void importModel() {
        const QString path = QFileDialog::getOpenFileName(this, StudioUi::tr("导入模板"), QString(),
                                                          StudioUi::tr("模板文件 (*.txt)"));
        if (path.isEmpty()) {
            return;
        }
        QString id;
        QString error;
        if (!importUnitModel(m_context, path, &id, &error)) {
            m_context->report(MessageLevel::Error, moduleName(), error);
            return;
        }
        m_context->report(MessageLevel::Info, moduleName(), StudioUi::tr("已从 %1 导入模板").arg(path),
                          QStringLiteral("db.model:") + id);
        m_context->requestOpen(QStringLiteral("db.model:") + id);
    }

    void exportModel(const QString &id) {
        const QString path = QFileDialog::getSaveFileName(this, StudioUi::tr("导出模板"), QString(),
                                                          StudioUi::tr("模板文件 (*.txt)"));
        if (path.isEmpty()) {
            return;
        }
        QString error;
        if (exportUnitModel(m_context, id, path, &error)) {
            m_context->report(MessageLevel::Info, moduleName(), StudioUi::tr("已导出模板到 %1").arg(path));
        } else {
            m_context->report(MessageLevel::Error, moduleName(), error);
        }
    }

    void newSite() {
        const QString name = askName(StudioUi::tr("新建厂站"), StudioUi::tr("厂站名称"));
        if (name.isEmpty()) {
            return;
        }
        QHash<QString, QString> values;
        values.insert(QStringLiteral("SITENAME"), name);
        QString id;
        if (insert(QStringLiteral("CFGSITE"), values, &id)) {
            m_context->requestOpen(QStringLiteral("db.site:") + id);
        }
    }

    void newBay(const QString &site) {
        const QString name = askName(StudioUi::tr("新建间隔"), StudioUi::tr("间隔名称"));
        if (name.isEmpty()) {
            return;
        }
        QHash<QString, QString> values;
        values.insert(QStringLiteral("BAYNAME"), name);
        values.insert(QStringLiteral("SITEID"), site);
        QString id;
        if (insert(QStringLiteral("CFGBAY"), values, &id)) {
            m_context->requestOpen(QStringLiteral("db.bay:") + id);
        }
    }

    void newUnit(const QString &site, const QString &bay) {
        StudioStore *store = m_context->store();
        NewUnitDialog dialog(store, site, bay, this);
        if (dialog.exec() != QDialog::Accepted) {
            return;
        }
        if (dialog.unitName().isEmpty()) {
            m_context->report(MessageLevel::Warning, moduleName(), StudioUi::tr("装置名称不能为空"));
            return;
        }
        QHash<QString, QString> values;
        values.insert(QStringLiteral("UNITNAME"), dialog.unitName());
        values.insert(QStringLiteral("SITEID"), site);
        values.insert(QStringLiteral("BAYID"), dialog.bayId());
        values.insert(QStringLiteral("UNITMODELID"), dialog.modelId());
        store->beginBatch();
        QString id;
        bool ok = insert(QStringLiteral("RTUNITINFO"), values, &id);
        int created = 0;
        if (ok && !dialog.modelId().isEmpty()) {
            values.insert(QStringLiteral("UNITID"), id);
            const QList<GeneratedPoints> generated = generateUnitPoints(store, dialog.templatePoints(), values);
            for (int g = 0; ok && g < generated.size(); ++g) {
                for (int r = 0; ok && r < generated.at(g).rows.size(); ++r) {
                    QString error;
                    ok = store->insertRow(generated.at(g).table, generated.at(g).rows.at(r), &error);
                    if (!ok) {
                        m_context->report(MessageLevel::Error, moduleName(), error);
                    }
                    ++created;
                }
            }
        }
        QString saveError;
        if (!store->endBatch(&saveError)) {
            /* 整次回滚了（逐条的原因上面已经报过）。 */
            if (ok) {
                m_context->report(MessageLevel::Error, moduleName(), saveError);
            }
            ok = false;
        }
        if (!id.isEmpty() && ok) {
            m_context->report(MessageLevel::Info, moduleName(),
                              StudioUi::tr("已新建装置 %1，按模板生成 %2 个点").arg(dialog.unitName()).arg(created),
                              QStringLiteral("db.unit:") + id);
            m_context->requestOpen(QStringLiteral("db.unit:") + id);
        }
    }

    void removeRecord(const QString &table, const QString &id) {
        StudioStore *store = m_context->store();
        const TableDef *def = findTable(table);
        const int row = store->findRow(table, def->primaryKey, id);
        QString error;
        if (row < 0 || !store->canRemove(table, row, &error)) {
            m_context->report(MessageLevel::Warning, moduleName(), error);
            return;
        }
        if (QMessageBox::question(this, StudioUi::tr("删除"), StudioUi::tr("删除 %1 %2？").arg(table, id)) !=
            QMessageBox::Yes) {
            return;
        }
        if (!store->removeRow(table, row, &error)) {
            m_context->report(MessageLevel::Error, moduleName(), error);
        }
    }

    void removeUnit(const QString &unit) {
        StudioStore *store = m_context->store();
        int points = 0;
        for (size_t t = 0; t < sizeof(kUnitPoints) / sizeof(kUnitPoints[0]); ++t) {
            const QString table = QLatin1String(kUnitPoints[t]);
            for (int r = 0; r < store->rowCount(table); ++r) {
                points += sameKey(store->cell(table, r, QStringLiteral("UNITID")), unit) ? 1 : 0;
            }
        }
        if (QMessageBox::question(this, StudioUi::tr("删除装置"),
                                  StudioUi::tr("删除装置 %1 和它的 %2 个点？").arg(unit).arg(points)) !=
            QMessageBox::Yes) {
            return;
        }
        store->beginBatch();
        QString error;
        bool ok = true;
        for (size_t t = 0; ok && t < sizeof(kUnitPoints) / sizeof(kUnitPoints[0]); ++t) {
            const QString table = QLatin1String(kUnitPoints[t]);
            for (int r = store->rowCount(table) - 1; ok && r >= 0; --r) {
                if (sameKey(store->cell(table, r, QStringLiteral("UNITID")), unit)) {
                    ok = store->removeRow(table, r, &error);
                }
            }
        }
        const int row = store->findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), unit);
        ok = ok && row >= 0 && store->removeRow(QStringLiteral("RTUNITINFO"), row, &error);
        ok = store->endBatch(&error) && ok;
        if (!ok) {
            m_context->report(MessageLevel::Error, moduleName(), error);
        }
    }

    StudioContext *m_context;
    bool m_firstBuild = true;
};

}  // namespace

QString DatabaseSection::title() const {
    return StudioUi::tr("数据库组态");
}

QWidget *DatabaseSection::createWidget(StudioContext *context, QWidget *parent) {
    return new DatabaseNavigator(context, parent);
}

QString DatabaseSection::selectedPageKey(QWidget *widget) const {
    NavigatorTree *tree = static_cast<NavigatorTree *>(widget);
    return tree == nullptr ? QString() : tree->selectedPageKey();
}

}  // namespace studio
}  // namespace arp
