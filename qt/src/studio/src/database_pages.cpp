#include "database_pages.h"

#include "arp/studio/param_spec.h"
#include "arp/studio/record_page.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/metrics.h"
#include "arp/ui/tool_bar.h"
#include "column_labels.h"
#include "studio_ui.h"
#include "unit_model.h"

#include <QAction>
#include <QFileDialog>
#include <QHeaderView>
#include <QStandardItemModel>
#include <QTableView>
#include <QToolBar>

namespace arp {
namespace studio {

namespace {

QString moduleName() {
    return StudioUi::tr("数据库组态");
}

QString keyOf(const QString &pageKey) {
    return pageKey.section(QLatin1Char(':'), 1);
}

void setError(QString *error, const QString &text) {
    if (error != nullptr) {
        *error = text;
    }
}

/* 装置页里不列的列：运行时由前置和 SCADA 写的状态，组态不改。 */
QStringList unitRuntimeColumns() {
    return QStringList() << QStringLiteral("ONLINESTATUS") << QStringLiteral("ONLINESTARTTIME")
                         << QStringLiteral("OFFLINETIMES") << QStringLiteral("AYXSTATUS")
                         << QStringLiteral("BYXSTAUTS") << QStringLiteral("CYXSTATUS");
}

QString cellOf(const StudioStore *store, const QString &table, const QString &key,
               const QString &column) {
    const TableDef *def = findTable(table);
    const int row = def == nullptr ? -1 : store->findRow(table, def->primaryKey, key);
    return row < 0 ? QString() : store->cell(table, row, column);
}

/* 二次设备模板页：模板参数（CFGUNITMODEL 一行）和只读的模板点表，可以导出导入。 */
class UnitModelPage : public RecordPage {
public:
    UnitModelPage(const QString &pageKey, StudioContext *context, QWidget *parent)
        : RecordPage(pageKey, QString(), moduleName(), context, parent),
          m_modelId(keyOf(pageKey)),
          m_points(new QStandardItemModel(this)),
          m_bar(new arp::ui::ToolBar(StudioUi::tr("模板"), QStringLiteral("toolbar.unitModel"), this)),
          m_replace(nullptr) {
        setPageTitle(StudioUi::tr("模板 %1").arg(
            recordCaption(context->store(), QStringLiteral("CFGUNITMODEL"), m_modelId,
                          QStringLiteral("UNITMODELNAME"))));
        RecordFormSpec form;
        form.table = QStringLiteral("CFGUNITMODEL");
        form.key = m_modelId;
        form.title = StudioUi::tr("模板参数");
        form.params = tableParamSpecs(form.table);
        addForm(form);

        QTableView *view = new QTableView(this);
        view->setObjectName(QStringLiteral("grid.unitModelPoints"));
        view->setModel(m_points);
        view->setEditTriggers(QAbstractItemView::NoEditTriggers);
        view->verticalHeader()->setDefaultSectionSize(arp::ui::Metrics::rowHeight(view->fontMetrics()));
        addTab(view, StudioUi::tr("模板点表"));
        setNote(StudioUi::tr("模板点表的表名就是模板名称，点表只读。新建装置时选这个模板，按点表生成四遥点。"));

        QAction *exportAction = m_bar->addCommand(StudioUi::tr("导出模板…"), arp::ui::IconKind::Export);
        QAction *importAction = m_bar->addCommand(StudioUi::tr("从文件替换点表…"), arp::ui::IconKind::Import);
        importAction->setObjectName(QStringLiteral("action.replaceModelPoints"));
        connect(exportAction, &QAction::triggered, this, [this]() { onExport(); });
        connect(importAction, &QAction::triggered, this, [this]() { onReplacePoints(); });
        m_replace = importAction;
        m_bar->hide();
        reloadPoints();
    }

    QList<QToolBar *> pageToolBars() override { return QList<QToolBar *>() << m_bar; }

    void setEditable(bool editable) override {
        RecordPage::setEditable(editable);
        if (m_replace != nullptr) {
            m_replace->setEnabled(editable);
        }
    }

private:
    QString modelName() const {
        return cellOf(context()->store(), QStringLiteral("CFGUNITMODEL"), m_modelId,
                      QStringLiteral("UNITMODELNAME"));
    }

    void reloadPoints() {
        m_points->clear();
        QVector<RecordRow> rows;
        QString error;
        if (!context()->store()->loadModelPoints(modelName(), &rows, &error)) {
            context()->report(MessageLevel::Warning, moduleName(), error, pageKey());
            return;
        }
        const TableDef &def = unitModelPointTable();
        /* 147 列里只列有内容的列，点号一列总是列出。 */
        QList<int> shown;
        for (int c = 0; c < def.columns.size(); ++c) {
            bool any = def.columns.at(c).name == QLatin1String("ID");
            for (int r = 0; !any && r < rows.size(); ++r) {
                any = !rows.at(r).value(c).isEmpty();
            }
            if (any) {
                shown.append(c);
            }
        }
        m_points->setColumnCount(shown.size());
        for (int s = 0; s < shown.size(); ++s) {
            QStandardItem *header = new QStandardItem(columnLabel(def.columns.at(shown.at(s)).name));
            header->setToolTip(def.columns.at(shown.at(s)).name);
            m_points->setHorizontalHeaderItem(s, header);
        }
        for (int r = 0; r < rows.size(); ++r) {
            QList<QStandardItem *> items;
            for (int s = 0; s < shown.size(); ++s) {
                items.append(new QStandardItem(rows.at(r).value(shown.at(s))));
            }
            m_points->appendRow(items);
        }
    }

    void onExport() {
        const QString path = QFileDialog::getSaveFileName(
            this, StudioUi::tr("导出模板"), modelName() + QStringLiteral(".unitmodel.txt"),
            StudioUi::tr("模板文件 (*.txt)"));
        if (path.isEmpty()) {
            return;
        }
        QString error;
        if (exportUnitModel(context(), m_modelId, path, &error)) {
            context()->report(MessageLevel::Info, moduleName(), StudioUi::tr("已导出模板到 %1").arg(path),
                              pageKey());
        } else {
            context()->report(MessageLevel::Error, moduleName(), error, pageKey());
        }
    }

    void onReplacePoints() {
        const QString path = QFileDialog::getOpenFileName(this, StudioUi::tr("从文件替换点表"), QString(),
                                                          StudioUi::tr("模板文件 (*.txt)"));
        if (path.isEmpty()) {
            return;
        }
        UnitModelFile file;
        QString error;
        if (!readUnitModelFile(path, &file, &error) ||
            !context()->store()->saveModelPoints(modelName(), file.points, &error)) {
            context()->report(MessageLevel::Error, moduleName(), error, pageKey());
            return;
        }
        reloadPoints();
        context()->report(MessageLevel::Info, moduleName(),
                          StudioUi::tr("模板 %1 的点表已替换为 %2 个点").arg(modelName()).arg(file.points.size()),
                          pageKey());
    }

    QString m_modelId;
    QStandardItemModel *m_points;
    arp::ui::ToolBar *m_bar;
    QAction *m_replace;
};

ConfigPage *createModelPage(const QString &key, StudioContext *context, QWidget *parent) {
    if (context->store()->findRow(QStringLiteral("CFGUNITMODEL"), QStringLiteral("UNITMODELID"),
                                  keyOf(key)) < 0) {
        return nullptr;
    }
    return new UnitModelPage(key, context, parent);
}

ConfigPage *createSysPage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString which = keyOf(key);
    RecordFormSpec form;
    QString title;
    if (which == QLatin1String("wfrun")) {
        title = StudioUi::tr("五防运行参数");
        form.table = QStringLiteral("CFGWFSYSPARAM");
        form.params = tableParamSpecs(form.table);
    } else {
        const QVector<SysParamPage> pages = sysParamPages();
        for (int i = 0; i < pages.size(); ++i) {
            if (pages.at(i).which == which) {
                title = pages.at(i).title;
                form.table = pages.at(i).table;
                form.params = sysParamSpecs(which);
            }
        }
    }
    if (form.table.isEmpty()) {
        return nullptr;
    }
    form.title = title;
    RecordPage *page = new RecordPage(key, title, moduleName(), context, parent);
    page->addForm(form);
    page->setNote(StudioUi::tr("参数取自 %1 的第一行。名称、单位和取值范围按 NS3000 组态工具查证，推断的项见 README。")
                      .arg(form.table));
    return page;
}

ConfigPage *createNodePage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString id = keyOf(key);
    if (context->store()->findRow(QStringLiteral("RTNODEINFO"), QStringLiteral("NODEID"), id) < 0) {
        return nullptr;
    }
    RecordPage *page = new RecordPage(
        key, StudioUi::tr("节点 %1").arg(recordCaption(context->store(), QStringLiteral("RTNODEINFO"), id,
                                                         QStringLiteral("NODENAME"))),
        moduleName(), context, parent);
    RecordFormSpec form;
    form.table = QStringLiteral("RTNODEINFO");
    form.key = id;
    form.title = StudioUi::tr("节点参数");
    form.params = nodeParamSpecs();
    page->addForm(form);
    page->setNote(StudioUi::tr("A 网、B 网地址是现场数据，只存在配置库里。"));
    return page;
}

ConfigPage *createSitePage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString id = keyOf(key);
    if (context->store()->findRow(QStringLiteral("CFGSITE"), QStringLiteral("SITEID"), id) < 0) {
        return nullptr;
    }
    RecordPage *page = new RecordPage(
        key, StudioUi::tr("厂站 %1").arg(recordCaption(context->store(), QStringLiteral("CFGSITE"), id,
                                                         QStringLiteral("SITENAME"))),
        moduleName(), context, parent);
    RecordFormSpec form;
    form.table = QStringLiteral("CFGSITE");
    form.key = id;
    form.title = StudioUi::tr("厂站参数");
    form.params = tableParamSpecs(form.table);
    page->addForm(form);
    RecordGridSpec bays;
    bays.table = QStringLiteral("CFGBAY");
    bays.title = StudioUi::tr("间隔");
    bays.filterColumn = QStringLiteral("SITEID");
    bays.filterValue = id;
    page->addGrid(bays);
    RecordGridSpec units;
    units.table = QStringLiteral("RTUNITINFO");
    units.title = StudioUi::tr("二次设备");
    units.filterColumn = QStringLiteral("SITEID");
    units.filterValue = id;
    page->addGrid(units);
    return page;
}

ConfigPage *createBayPage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString id = keyOf(key);
    StudioStore *store = context->store();
    if (store->findRow(QStringLiteral("CFGBAY"), QStringLiteral("BAYID"), id) < 0) {
        return nullptr;
    }
    const QString site = cellOf(store, QStringLiteral("CFGBAY"), id, QStringLiteral("SITEID"));
    RecordPage *page = new RecordPage(
        key, StudioUi::tr("间隔 %1").arg(recordCaption(store, QStringLiteral("CFGBAY"), id,
                                                         QStringLiteral("BAYNAME"))),
        moduleName(), context, parent);
    RecordFormSpec form;
    form.table = QStringLiteral("CFGBAY");
    form.key = id;
    form.title = StudioUi::tr("间隔参数");
    form.params = tableParamSpecs(form.table);
    page->addForm(form);
    RecordGridSpec units;
    units.table = QStringLiteral("RTUNITINFO");
    units.title = StudioUi::tr("间隔内装置");
    units.filterColumn = QStringLiteral("BAYID");
    units.filterValue = id;
    units.defaults.insert(QStringLiteral("SITEID"), site);
    page->addGrid(units);
    RecordGridSpec equips;
    equips.table = QStringLiteral("CFGEQUIP");
    equips.title = StudioUi::tr("一次设备");
    equips.filterColumn = QStringLiteral("BAYID");
    equips.filterValue = id;
    page->addGrid(equips);
    return page;
}

ConfigPage *createUnitPage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString id = keyOf(key);
    StudioStore *store = context->store();
    if (store->findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), id) < 0) {
        return nullptr;
    }
    RecordPage *page = new RecordPage(
        key, StudioUi::tr("装置 %1").arg(recordCaption(store, QStringLiteral("RTUNITINFO"), id,
                                                         QStringLiteral("UNITNAME"))),
        moduleName(), context, parent);
    RecordFormSpec form;
    form.table = QStringLiteral("RTUNITINFO");
    form.key = id;
    form.title = StudioUi::tr("装置参数");
    form.params = tableParamSpecs(form.table, unitRuntimeColumns());
    page->addForm(form);
    QHash<QString, QString> defaults;
    const char *carried[] = {"SITEID", "BAYID", "UNITMODELID", "NODEALIAID"};
    for (size_t i = 0; i < sizeof(carried) / sizeof(carried[0]); ++i) {
        defaults.insert(QLatin1String(carried[i]),
                        cellOf(store, QStringLiteral("RTUNITINFO"), id, QLatin1String(carried[i])));
    }
    const char *tables[] = {"RTANALOG", "RTDIGITAL", "RTCONTROL", "RTPOWER", "ARPSET"};
    const QString titles[] = {StudioUi::tr("遥测"), StudioUi::tr("遥信"), StudioUi::tr("遥控"),
                              StudioUi::tr("遥脉"), StudioUi::tr("遥设")};
    for (size_t i = 0; i < sizeof(tables) / sizeof(tables[0]); ++i) {
        RecordGridSpec grid;
        grid.table = QLatin1String(tables[i]);
        grid.title = titles[i];
        grid.filterColumn = QStringLiteral("UNITID");
        grid.filterValue = id;
        grid.defaults = defaults;
        page->addGrid(grid);
    }
    return page;
}

}  // namespace

QString recordCaption(const StudioStore *store, const QString &table, const QString &key,
                      const QString &nameColumn) {
    const QString name = cellOf(store, table, key, nameColumn).trimmed();
    return name.isEmpty() ? key : StudioUi::tr("%1（%2）").arg(name, key);
}

bool exportUnitModel(StudioContext *context, const QString &modelId, const QString &path,
                     QString *error) {
    StudioStore *store = context->store();
    const int row = store->findRow(QStringLiteral("CFGUNITMODEL"), QStringLiteral("UNITMODELID"), modelId);
    if (row < 0) {
        setError(error, StudioUi::tr("模板 %1 不存在").arg(modelId));
        return false;
    }
    QVector<RecordRow> points;
    const QString name = store->cell(QStringLiteral("CFGUNITMODEL"), row, QStringLiteral("UNITMODELNAME"));
    if (!store->loadModelPoints(name, &points, error)) {
        return false;
    }
    return writeUnitModelFile(path, store->row(QStringLiteral("CFGUNITMODEL"), row), points, error);
}

bool importUnitModel(StudioContext *context, const QString &path, QString *newModelId,
                     QString *error) {
    UnitModelFile file;
    if (!readUnitModelFile(path, &file, error)) {
        return false;
    }
    StudioStore *store = context->store();
    const TableDef *def = findTable(QStringLiteral("CFGUNITMODEL"));
    const int nameColumn = def->indexOf(QStringLiteral("UNITMODELNAME"));
    const QString name = file.model.value(nameColumn).trimmed();
    if (store->findRow(QStringLiteral("CFGUNITMODEL"), QStringLiteral("UNITMODELNAME"), name) >= 0) {
        setError(error, StudioUi::tr("已经有名为 %1 的模板").arg(name));
        return false;
    }
    /* 模板号在本库重新编，不沿用文件里的号。 */
    RecordRow model = file.model;
    const QString id = store->suggestId(QStringLiteral("CFGUNITMODEL"));
    model[def->indexOf(def->primaryKey)] = id;
    store->beginBatch();
    const bool ok = store->saveModelPoints(name, file.points, error) &&
                    store->insertRow(QStringLiteral("CFGUNITMODEL"), model, error);
    store->endBatch();
    if (ok && newModelId != nullptr) {
        *newModelId = id;
    }
    return ok;
}

void registerDatabasePages(StudioRegistry *registry) {
    registry->addPageFactory(QStringLiteral("db.model"), createModelPage);
    registry->addPageFactory(QStringLiteral("db.sys"), createSysPage);
    registry->addPageFactory(QStringLiteral("db.node"), createNodePage);
    registry->addPageFactory(QStringLiteral("db.site"), createSitePage);
    registry->addPageFactory(QStringLiteral("db.bay"), createBayPage);
    registry->addPageFactory(QStringLiteral("db.unit"), createUnitPage);
}

}  // namespace studio
}  // namespace arp
