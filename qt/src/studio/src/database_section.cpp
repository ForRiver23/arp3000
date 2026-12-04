#include "database_section.h"

#include "arp/studio/navigator_tree.h"
#include "arp/studio/param_spec.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/widgets.h"
#include "bay_actions.h"
#include "database_pages.h"
#include "studio_ui.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QVBoxLayout>
#include <QPair>
#include <QTreeWidget>

#include <algorithm>

namespace arp {
namespace studio {

namespace {

QString moduleName() {
    return StudioUi::tr("数据库组态");
}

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
        // 网络节点、厂站、间隔都不各建页，在总览表里改（用户 2026-11-25「网络配置应该在
        // 总览界面进行修改无需每个项创建一个界面」）。树照 NS3000 列出各项（「参照 NS3000
        // 的样子」），双击打开总览并选中这一行；厂站节点是间隔配置、二次设备配置的上级，
        // 双击打开厂站总览。
        QTreeWidgetItem *network =
            addNode(system, StudioUi::tr("网络配置"), QStringLiteral("db.network"),
                    QStringLiteral("db.root.network"));
        for (int r = 0; r < store->rowCount(QStringLiteral("RTNODEINFO")); ++r) {
            const QString id =
                store->cell(QStringLiteral("RTNODEINFO"), r, QStringLiteral("NODEID"));
            addNode(
                network,
                recordCaption(store, QStringLiteral("RTNODEINFO"), id, QStringLiteral("NODENAME")),
                QStringLiteral("db.network"), QStringLiteral("net.node:") + id,
                QStringLiteral("RTNODEINFO:") + id);
        }
        QTreeWidgetItem *sites =
            addNode(nullptr, StudioUi::tr("厂站配置"), QStringLiteral("db.sites"),
                    QStringLiteral("db.root.sites"));
        for (int r = 0; r < store->rowCount(QStringLiteral("CFGSITE")); ++r) {
            const QString id = store->cell(QStringLiteral("CFGSITE"), r, QStringLiteral("SITEID"));
            QTreeWidgetItem *site = addNode(
                sites,
                recordCaption(store, QStringLiteral("CFGSITE"), id, QStringLiteral("SITENAME")),
                QStringLiteral("db.sites"), QStringLiteral("db.site:") + id,
                QStringLiteral("CFGSITE:") + id);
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
        // 照 NS3000 先「二次设备配置」、后「间隔配置」（用户 2026-11-25「将二次设备上移间隔配置下移」）；
        // 两个节点都打开本站总览。
        QTreeWidgetItem *units =
            addNode(site, StudioUi::tr("二次设备配置"), QStringLiteral("db.units:") + siteId,
                    QStringLiteral("db.site.units:") + siteId);
        // 装置按名称排（库里的行序和名称没关系，几十上百台时按序找不到）。
        QList<QPair<QString, QString> > named;
        for (int r = 0; r < store->rowCount(QStringLiteral("RTUNITINFO")); ++r) {
            if (!sameKey(store->cell(QStringLiteral("RTUNITINFO"), r, QStringLiteral("SITEID")),
                         siteId)) {
                continue;
            }
            const QString id =
                store->cell(QStringLiteral("RTUNITINFO"), r, QStringLiteral("UNITID"));
            named.append(qMakePair(
                recordCaption(store, QStringLiteral("RTUNITINFO"), id, QStringLiteral("UNITNAME")),
                id));
        }
        std::stable_sort(named.begin(), named.end(),
                         [](const QPair<QString, QString> &a, const QPair<QString, QString> &b) {
                             return QString::localeAwareCompare(a.first, b.first) < 0;
                         });
        for (int i = 0; i < named.size(); ++i) {
            addNode(units, named.at(i).first, QStringLiteral("db.unit:") + named.at(i).second,
                    QStringLiteral("site.unit:") + named.at(i).second);
        }
        // 间隔下只列名称（用户 2026-11-25「只显示间隔名称」），双击打开间隔总览并选中它。
        QTreeWidgetItem *bays =
            addNode(site, StudioUi::tr("间隔配置"), QStringLiteral("db.bays:") + siteId,
                    QStringLiteral("db.site.bays:") + siteId);
        for (int b = 0; b < store->rowCount(QStringLiteral("CFGBAY")); ++b) {
            if (!sameKey(store->cell(QStringLiteral("CFGBAY"), b, QStringLiteral("SITEID")),
                         siteId)) {
                continue;
            }
            const QString bayId = store->cell(QStringLiteral("CFGBAY"), b, QStringLiteral("BAYID"));
            addNode(
                bays,
                recordCaption(store, QStringLiteral("CFGBAY"), bayId, QStringLiteral("BAYNAME")),
                QStringLiteral("db.bays:") + siteId, QStringLiteral("site.bay:") + bayId,
                QStringLiteral("CFGBAY:") + bayId);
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
        // 间隔节点的右键照 NS3000 只有间隔的操作（双击打开总览）。
        if (!page.isEmpty() && !key.startsWith(QLatin1String("site.bay:"))) {
            const QString object = objectKeyOf(item);
            menu.addAction(StudioUi::tr("打开"),
                           [this, page, object]() { m_context->requestOpen(page, object); });
            menu.addSeparator();
        }
        if (key == QLatin1String("db.root.models")) {
            edits << menu.addAction(StudioUi::tr("新建模板…"), [this]() { newModel(); });
            edits << menu.addAction(StudioUi::tr("从文件导入模板…"), [this]() { importModel(false); });
            edits << menu.addAction(StudioUi::tr("导入 ICD/CID 模板…"), [this]() { importModel(true); });
        } else if (page.startsWith(QLatin1String("db.model:"))) {
            menu.addAction(StudioUi::tr("导出模板…"), [this, page]() { exportModel(idOf(page)); });
            edits << menu.addAction(StudioUi::tr("删除模板"),
                                    [this, page]() { removeModel(idOf(page)); });
        } else if (key == QLatin1String("db.root.network")) {
            edits << menu.addAction(StudioUi::tr("添加站控层设备"),
                                    [this]() { addStationDevice(m_context, this); });
        } else if (key.startsWith(QLatin1String("net.node:"))) {
            const QString nodeId = idOf(key);
            edits << menu.addAction(StudioUi::tr("修改…"), [this, nodeId]() {
                editStationDevice(m_context, nodeId, this);
            });
            edits << menu.addAction(StudioUi::tr("删除站控层设备"), [this, nodeId]() {
                removeStationDevice(m_context, nodeId, this);
            });
        } else if (key == QLatin1String("db.root.sites")) {
            edits << menu.addAction(StudioUi::tr("新建厂站…"),
                                    [this]() { createSite(m_context, this); });
        } else if (key.startsWith(QLatin1String("db.site:"))) {
            const QString site = parentSite(item);
            edits << menu.addAction(StudioUi::tr("新建装置…"), [this, site]() {
                createSiteUnit(m_context, site, QString(), this);
            });
            edits << menu.addAction(StudioUi::tr("新建间隔…"),
                                    [this, site]() { createBay(m_context, site, this); });
        } else if (key.startsWith(QLatin1String("db.site.units:"))) {
            const QString site = parentSite(item);
            edits << menu.addAction(StudioUi::tr("新建装置…"), [this, site]() {
                createSiteUnit(m_context, site, QString(), this);
            });
        } else if (key.startsWith(QLatin1String("db.site.bays:"))) {
            const QString site = parentSite(item);
            edits << menu.addAction(StudioUi::tr("新建间隔…"),
                                    [this, site]() { createBay(m_context, site, this); });
            addPaste(&menu, site, editable);
        } else if (key.startsWith(QLatin1String("site.bay:"))) {
            fillBayMenu(&menu, item, &edits);
        } else if (page.startsWith(QLatin1String("db.unit:"))) {
            const QString unit = idOf(page);
            edits << menu.addAction(StudioUi::tr("删除装置和它的点表"), [this, unit]() {
                removeSiteUnit(m_context, unit, this);
            });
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

    void importModel(bool icdOnly) {
        const QString title = icdOnly ? StudioUi::tr("导入 ICD/CID/SCD 模板") : StudioUi::tr("导入模板");
        const QString filter =
            icdOnly
                ? StudioUi::tr("IEC 61850 文件 (*.icd *.cid *.scd);;全部文件 (*)")
                : StudioUi::tr("模板与 ICD 文件 (*.txt *.icd *.cid *.scd);;IEC 61850 文件 (*.icd *.cid *.scd);;模板文件 (*.txt)");
        const QString path = QFileDialog::getOpenFileName(this, title, QString(), filter);
        if (path.isEmpty()) {
            return;
        }
        QString targetIed;
        bool canceled = false;
        QString error;
        if (!chooseSclTargetIed(this, path, &targetIed, &canceled, &error)) {
            if (!canceled) {
                m_context->report(MessageLevel::Error, moduleName(), error);
            }
            return;
        }
        QString id;
        if (!importUnitModel(m_context, path, &id, &error, targetIed)) {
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

    /* 删除模板：还有装置在用时弹窗说明（不只写信息输出）；能删时按模板名确认，先关掉模板页。 */
    void removeModel(const QString &id) {
        StudioStore *store = m_context->store();
        const QString table = QStringLiteral("CFGUNITMODEL");
        const int row = store->findRow(table, QStringLiteral("UNITMODELID"), id);
        const QString name = recordCaption(store, table, id, QStringLiteral("UNITMODELNAME"));
        QString error;
        if (row < 0 || !store->canRemove(table, row, &error)) {
            const QString text = StudioUi::tr("模板「%1」不能删除：%2").arg(name, error);
            m_context->report(MessageLevel::Warning, moduleName(), text,
                              QStringLiteral("db.model:") + id);
            arp::ui::Notice::warning(this, StudioUi::tr("不能删除模板"), text);
            return;
        }
        if (!arp::ui::Notice::confirmAction(
                this, StudioUi::tr("删除模板"),
                StudioUi::tr("删除二次设备模板「%1」？删除后不能恢复。").arg(name),
                StudioUi::tr("删除"))) {
            return;
        }
        if (!m_context->closePages(QStringList() << QStringLiteral("db.model:") + id)) {
            return;
        }
        if (!store->removeRow(table, row, &error)) {
            m_context->report(MessageLevel::Error, moduleName(), error);
        }
    }

    /* 间隔节点的右键，照 NS3000（用户 2026-11-25 截图）：添加一次设备、五遥信号导入、间隔信号单元选择、
     * 删除间隔、剪切、复制、粘贴、查找替换。 */
    void fillBayMenu(QMenu *menu, QTreeWidgetItem *item, QList<QAction *> *edits) {
        const QString bay = idOf(nodeKeyOf(item));
        const QString site = parentSite(item);
        *edits << menu->addAction(StudioUi::tr("添加一次设备"),
                                  [this, bay]() { addBayEquip(m_context, bay, this); });
        *edits << menu->addAction(StudioUi::tr("五遥信号导入..."),
                                  [this, bay]() { importBaySignals(m_context, bay, this); });
        *edits << menu->addAction(StudioUi::tr("间隔信号单元选择..."),
                                  [this, bay]() { chooseBayUnits(m_context, bay, this); });
        *edits << menu->addAction(StudioUi::tr("删除间隔"),
                                  [this, bay]() { removeBay(m_context, bay, this); });
        *edits << menu->addAction(StudioUi::tr("剪切"), [this, bay]() {
            m_clipBay = bay;
            m_clipCut = true;
        });
        *edits << menu->addAction(StudioUi::tr("复制"), [this, bay]() {
            m_clipBay = bay;
            m_clipCut = false;
        });
        addPaste(menu, site, m_context->canEdit());
        *edits << menu->addAction(StudioUi::tr("查找替换"),
                                  [this, site]() { findReplaceBays(site); });
    }

    /* 「粘贴」：剪切或复制过间隔才能点。 */
    void addPaste(QMenu *menu, const QString &site, bool editable) {
        QAction *paste = menu->addAction(StudioUi::tr("粘贴"), [this, site]() { pasteBay(site); });
        paste->setEnabled(editable && !m_clipBay.isEmpty());
    }

    /* 复制过的间隔照抄一个到 site 下；剪切过的移到 site 下（同一厂站里不动）。 */
    void pasteBay(const QString &site) {
        StudioStore *store = m_context->store();
        QString error;
        QString id;
        const bool ok = m_clipCut ? moveBayToSite(store, m_clipBay, site, &error)
                                  : copyBay(store, m_clipBay, site, &id, &error);
        if (!ok) {
            m_context->report(MessageLevel::Warning, moduleName(), error);
            arp::ui::Notice::warning(this, StudioUi::tr("粘贴间隔"), error);
            return;
        }
        if (m_clipCut) {
            m_clipBay.clear();
        } else {
            m_context->requestOpen(QStringLiteral("db.bays:") + site,
                                   QStringLiteral("CFGBAY:") + id);
        }
    }

    /* 查找替换间隔名称：查找下一个在树上选中下一个名称含这段文字的间隔，全部替换改本站间隔的名称。
     */
    void findReplaceBays(const QString &site) {
        QDialog dialog(this);
        dialog.setObjectName(QStringLiteral("bayFindReplace"));
        dialog.setWindowTitle(StudioUi::tr("查找替换"));
        QLineEdit *needle = new QLineEdit(&dialog);
        QLineEdit *replacement = new QLineEdit(&dialog);
        QFormLayout *form = new QFormLayout;
        form->addRow(StudioUi::tr("查找"), needle);
        form->addRow(StudioUi::tr("替换为"), replacement);
        QDialogButtonBox *buttons = new QDialogButtonBox(&dialog);
        QPushButton *next =
            buttons->addButton(StudioUi::tr("查找下一个"), QDialogButtonBox::ActionRole);
        QPushButton *all =
            buttons->addButton(StudioUi::tr("全部替换"), QDialogButtonBox::ActionRole);
        all->setEnabled(m_context->canEdit());
        buttons->addButton(StudioUi::tr("关闭"), QDialogButtonBox::RejectRole);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        connect(next, &QPushButton::clicked, &dialog,
                [this, site, needle]() { selectNextBay(site, needle->text()); });
        connect(all, &QPushButton::clicked, &dialog, [this, site, needle, replacement, &dialog]() {
            QString error;
            const int changed = replaceBayNames(m_context->store(), site, needle->text(),
                                                replacement->text(), &error);
            if (changed < 0) {
                arp::ui::Notice::warning(&dialog, StudioUi::tr("查找替换"), error);
            } else {
                arp::ui::Notice::information(&dialog, StudioUi::tr("查找替换"),
                                             StudioUi::tr("改了 %1 个间隔的名称").arg(changed));
            }
        });
        QVBoxLayout *root = new QVBoxLayout(&dialog);
        root->addLayout(form);
        root->addWidget(buttons);
        dialog.exec();
    }

    /* 从当前选中的节点往后，在 site 的「间隔配置」下找下一个名称含 text 的间隔并选中。 */
    void selectNextBay(const QString &site, const QString &text) {
        QTreeWidgetItem *bays = findNode(QStringLiteral("db.site.bays:") + site);
        if (bays == nullptr || text.isEmpty() || bays->childCount() == 0) {
            return;
        }
        const int start = bays->indexOfChild(tree()->currentItem());
        for (int step = 1; step <= bays->childCount(); ++step) {
            QTreeWidgetItem *child = bays->child((start + step) % bays->childCount());
            if (child->text(0).contains(text, Qt::CaseInsensitive)) {
                tree()->setCurrentItem(child);
                tree()->scrollToItem(child);
                return;
            }
        }
    }

    StudioContext *m_context;
    bool m_firstBuild = true;
    // 剪切、复制的间隔（导航树里的剪贴板）。
    QString m_clipBay;
    bool m_clipCut = false;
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
