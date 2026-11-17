#include "database_pages.h"

#include "arp/studio/param_spec.h"
#include "arp/studio/record_grid.h"
#include "arp/studio/record_page.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/metrics.h"
#include "arp/ui/tool_bar.h"
#include "arp/ui/widgets.h"
#include "column_labels.h"
#include "studio_ui.h"
#include "unit_model.h"

#include <QAction>
#include <QFileDialog>
#include <QStandardItemModel>
#include <QTableView>
#include <QToolBar>
#include <QVBoxLayout>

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

/* 模板点表的一个页签：一类点（遥测、遥信……），只读表格。page 是页签本身，边距同记录页的表格。 */
struct ModelPointTab {
    ModelPointKind kind;
    QStandardItemModel *model;
    QTableView *view;
    QWidget *page;
};

/*
 * 二次设备模板页：模板参数（CFGUNITMODEL 一行，可编辑，与其他记录页一样经撤销栈、统一保存）
 * 和模板点表。
 * 模板点表是以模板名（UNITMODELNAME）为表名的一张宽表，每个模板一张，表里只有本模板的点；
 * 按 modelPointKinds() 分到遥测、遥信……各页签，每页只列该类点的行和列，只读。
 * 改点表走「导出模板」改好后「从文件替换点表」。
 */
class UnitModelPage : public RecordPage {
public:
    UnitModelPage(const QString &pageKey, StudioContext *context, QWidget *parent)
        : RecordPage(pageKey, QString(), moduleName(), context, parent),
          m_modelId(keyOf(pageKey)),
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

        const QVector<ModelPointKind> kinds = modelPointKinds();
        for (int k = 0; k < kinds.size(); ++k) {
            ModelPointTab tab;
            tab.kind = kinds.at(k);
            tab.model = new QStandardItemModel(this);
            tab.page = new QWidget(this);
            tab.view = new arp::ui::DataTable(tab.page);
            tab.view->setObjectName(QStringLiteral("grid.modelPoints.") + tab.kind.id);
            tab.view->setModel(tab.model);
            QVBoxLayout *layout = new QVBoxLayout(tab.page);
            const int gap = arp::ui::Metrics::gap();
            layout->setContentsMargins(gap, gap, gap, gap);
            layout->addWidget(tab.view);
            addTab(tab.page, tab.kind.title);
            m_pointTabs.append(tab);
        }
        setNote(StudioUi::tr("点表在这里只能查看；要改点表，先导出模板，改好后「从文件替换点表」。"
                             "新建装置时选这个模板，按遥测、遥信、遥控、遥调、遥脉各页的点生成点表。"));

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

    QString statusHint() const override {
        for (int t = 0; t < m_pointTabs.size(); ++t) {
            if (tabs()->currentWidget() == m_pointTabs.at(t).page) {
                return StudioUi::tr("%1 共 %2 个点")
                    .arg(m_pointTabs.at(t).kind.title)
                    .arg(m_pointTabs.at(t).model->rowCount());
            }
        }
        return RecordPage::statusHint();
    }

private:
    QString modelName() const {
        return cellOf(context()->store(), QStringLiteral("CFGUNITMODEL"), m_modelId,
                      QStringLiteral("UNITMODELNAME"));
    }

    void reloadPoints() {
        QVector<RecordRow> rows;
        QString error;
        if (!context()->store()->loadModelPoints(modelName(), &rows, &error)) {
            context()->report(MessageLevel::Warning, moduleName(), error, pageKey());
            rows.clear();
        }
        for (int t = 0; t < m_pointTabs.size(); ++t) {
            fillTab(m_pointTabs.at(t), rows);
        }
    }

    static void fillTab(const ModelPointTab &tab, const QVector<RecordRow> &rows) {
        const TableDef &def = unitModelPointTable();
        const QList<int> lines = modelPointRows(tab.kind, rows);
        const QStringList columns = modelPointColumns(tab.kind, rows, lines);
        tab.model->clear();
        tab.model->setColumnCount(columns.size());
        QList<int> indexes;
        for (int s = 0; s < columns.size(); ++s) {
            // 点号 ID 是模板点表的行号，生成点表时写进 POINTID，这里叫「点号」。
            const QString title = columns.at(s) == QLatin1String("ID")
                                      ? StudioUi::tr("点号")
                                      : columnLabel(columns.at(s));
            QStandardItem *header = new QStandardItem(title);
            header->setToolTip(columns.at(s));
            tab.model->setHorizontalHeaderItem(s, header);
            indexes.append(def.indexOf(columns.at(s)));
        }
        for (int l = 0; l < lines.size(); ++l) {
            const RecordRow &row = rows.at(lines.at(l));
            QList<QStandardItem *> items;
            for (int s = 0; s < indexes.size(); ++s) {
                const int c = indexes.at(s);
                QStandardItem *item = new QStandardItem(row.value(c));
                if (c >= 0 && def.columns.at(c).kind == ColumnKind::Number) {
                    item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
                }
                items.append(item);
            }
            tab.model->appendRow(items);
        }
        arp::ui::DataTable::fitColumns(tab.view, 4, 40);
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
    QList<ModelPointTab> m_pointTabs;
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

/* 二次设备模板列表：一个模板一行，只列装置型号、装置型号id、单元类型、装置厂家（用户 2026-11-17，
 * 标题照 NS3000 的模板列表）；其余列在记录详情和右侧属性里。双击不能编辑的格子打开这个模板。 */
ConfigPage *createModelListPage(const QString &key, StudioContext *context, QWidget *parent) {
    if (key != QLatin1String("db.models")) {
        return nullptr;
    }
    RecordPage *page = new RecordPage(key, StudioUi::tr("二次设备模板配置"), moduleName(), context, parent);
    RecordGridSpec spec;
    spec.table = QStringLiteral("CFGUNITMODEL");
    spec.title = StudioUi::tr("二次设备模板");
    spec.columns = modelListColumns();
    spec.columnTitles.insert(QStringLiteral("UNITMODELNAME"), StudioUi::tr("装置型号"));
    spec.columnTitles.insert(QStringLiteral("UNITMODELID"), StudioUi::tr("装置型号id"));
    spec.columnTitles.insert(QStringLiteral("UNITTYPE"), StudioUi::tr("单元类型"));
    spec.columnTitles.insert(QStringLiteral("COMPANYNAME"), StudioUi::tr("装置厂家"));
    RecordGrid *grid = page->addGrid(spec);
    grid->setActivateHandler(
        [context](const QString &id) { context->requestOpen(QStringLiteral("db.model:") + id); });
    return page;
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
    // 只写名称，不带编号（用户 2026-11-17「无需显示序号」）；没有名称时才用编号。编号在导航树的悬停提示里。
    const QString name = cellOf(store, table, key, nameColumn).trimmed();
    return name.isEmpty() ? key : name;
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
    bool ok = store->saveModelPoints(name, file.points, error) &&
              store->insertRow(QStringLiteral("CFGUNITMODEL"), model, error);
    ok = store->endBatch(error) && ok;
    if (ok && newModelId != nullptr) {
        *newModelId = id;
    }
    return ok;
}

QStringList modelListColumns() {
    return QStringList() << QStringLiteral("UNITMODELNAME") << QStringLiteral("UNITMODELID")
                         << QStringLiteral("UNITTYPE") << QStringLiteral("COMPANYNAME");
}

void registerDatabasePages(StudioRegistry *registry) {
    registry->addPageFactory(QStringLiteral("db.models"), createModelListPage);
    registry->addPageFactory(QStringLiteral("db.model"), createModelPage);
    registry->addPageFactory(QStringLiteral("db.sys"), createSysPage);
    registry->addPageFactory(QStringLiteral("db.node"), createNodePage);
    registry->addPageFactory(QStringLiteral("db.site"), createSitePage);
    registry->addPageFactory(QStringLiteral("db.bay"), createBayPage);
    registry->addPageFactory(QStringLiteral("db.unit"), createUnitPage);
}

}  // namespace studio
}  // namespace arp
