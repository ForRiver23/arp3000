#include "database_pages.h"

#include "arp/studio/param_spec.h"
#include "arp/studio/record_grid.h"
#include "arp/studio/record_page.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/tool_bar.h"
#include "arp/ui/widgets.h"
#include "column_labels.h"
#include "studio_ui.h"
#include "unit_model.h"

#include <QAbstractTableModel>
#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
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
        setNote(StudioUi::tr("点表在这里只能查看；要改点表，先导出模板修改，或直接「从文件替换点表」（支持 .txt / .icd / .cid）。"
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
        const QString path = QFileDialog::getOpenFileName(
            this, StudioUi::tr("从文件替换点表"), QString(),
            StudioUi::tr("模板与 ICD 文件 (*.txt *.icd *.cid);;IEC 61850 文件 (*.icd *.cid);;模板文件 (*.txt)"));
        if (path.isEmpty()) {
            return;
        }
        int pointCount = 0;
        QString error;
        if (!replaceUnitModelPointsFromFile(context(), m_modelId, path, &pointCount, &error)) {
            context()->report(MessageLevel::Error, moduleName(), error, pageKey());
            return;
        }
        reloadPoints();
        context()->report(MessageLevel::Info, moduleName(),
                          StudioUi::tr("模板 %1 的点表已替换为 %2 个点").arg(modelName()).arg(pointCount),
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
    if (which == QLatin1String("wf")) {
        RecordFormSpec wfComm;
        wfComm.table = QStringLiteral("WFHOSTCFG");
        wfComm.title = StudioUi::tr("五防通讯配置");
        wfComm.params = sysParamSpecs(QStringLiteral("wfcomm"));
        page->addForm(wfComm);

        RecordFormSpec wfRun;
        wfRun.table = QStringLiteral("CFGWFSYSPARAM");
        wfRun.title = StudioUi::tr("五防运行参数");
        wfRun.params = tableParamSpecs(wfRun.table);
        page->addForm(wfRun);
    }
    return page;
}

const ParamSpec *findParamSpec(const QVector<ParamSpec> &specs, const char *column) {
    const QString target = QLatin1String(column);
    for (int i = 0; i < specs.size(); ++i) {
        if (specs.at(i).column == target) {
            return &specs.at(i);
        }
    }
    return nullptr;
}

QString siteNameOnly(const StudioStore *store, const QString &siteId) {
    if (siteId.isEmpty()) {
        return QString();
    }
    const int row = store->findRow(QStringLiteral("CFGSITE"), QStringLiteral("SITEID"), siteId);
    if (row < 0) {
        return siteId;
    }
    const QString name = store->cell(QStringLiteral("CFGSITE"), row, QStringLiteral("SITENAME")).trimmed();
    return name.isEmpty() ? siteId : name;
}

QString digitalStatusText(const StudioStore *store, const QString &yxId) {
    const QString trimmed = yxId.trimmed();
    if (trimmed.isEmpty() || sameKey(trimmed, QStringLiteral("-1"))) {
        return StudioUi::tr("未配置");
    }
    const int row = store->findRow(QStringLiteral("RTDIGITAL"), QStringLiteral("YXSIGNALID"), trimmed);
    if (row < 0) {
        return trimmed;
    }
    const QString name = store->cell(QStringLiteral("RTDIGITAL"), row, QStringLiteral("YXSIGNALNAME")).trimmed();
    return name.isEmpty() ? trimmed : name;
}

QString nodeTypeName(const StudioStore *store, const QString &raw) {
    const QVector<ParamSpec> specs = nodeParamSpecs();
    const ParamSpec *typeSpec = findParamSpec(specs, "NODETYPE");
    return typeSpec == nullptr ? raw : displayText(*typeSpec, store, raw);
}

/* 站控层设备（RTNODEINFO）添加/编辑对话框：覆盖基本、网络、状态与主备属性。 */
class StationDeviceDialog : public QDialog {
public:
    StationDeviceDialog(StudioStore *store, const QString &editingId, QWidget *parent)
        : QDialog(parent),
          m_store(store),
          m_editingId(editingId),
          m_specs(nodeParamSpecs()),
          m_error(new arp::ui::StatusLabel(QString(), this)) {
        const bool editing = !editingId.isEmpty();
        setObjectName(QStringLiteral("dialog.stationDevice"));
        setWindowTitle(editing ? StudioUi::tr("编辑站控层设备") : StudioUi::tr("添加站控层设备"));

        QFormLayout *left = new QFormLayout;
        QFormLayout *right = new QFormLayout;
        left->setSpacing(arp::ui::Metrics::gap());
        right->setSpacing(arp::ui::Metrics::gap());

        m_nodeId = new QLineEdit(this);
        m_nodeId->setReadOnly(true);
        left->addRow(StudioUi::tr("节点ID"), m_nodeId);
        m_name = addLineEdit(left, StudioUi::tr("名称"));
        m_aliasName = addLineEdit(left, StudioUi::tr("别名"));
        m_aliasId = addLineEdit(left, StudioUi::tr("逻辑ID"));
        m_site = addSiteCombo(left, StudioUi::tr("厂站"));
        m_type = addSpecCombo(left, StudioUi::tr("类型"), "NODETYPE");
        m_ip1 = addLineEdit(left, StudioUi::tr("A网IP"));
        m_ip2 = addLineEdit(left, StudioUi::tr("B网IP"));
        m_ip3 = addLineEdit(left, StudioUi::tr("C网IP"));

        m_card1 = addSpecCombo(right, StudioUi::tr("A网状态"), "CARD1YXID");
        m_card2 = addSpecCombo(right, StudioUi::tr("B网状态"), "CARD2YXID");
        m_card3 = addSpecCombo(right, StudioUi::tr("C网状态"), "CARD3YXID");
        m_hostSlave = addSpecCombo(right, StudioUi::tr("主备属性"), "HOSTSLAVEPROP");
        m_doubleNet = addSpecCombo(right, StudioUi::tr("双网"), "BDOUBLENET");
        m_serverLink = addSpecCombo(right, StudioUi::tr("后台主动连接"), "SERVERLINKYD");
        m_doubleMain = addSpecCombo(right, StudioUi::tr("双主运行模式"), "DOUBLEMAINORMAINSLAVE");

        QHBoxLayout *columns = new QHBoxLayout;
        columns->setSpacing(arp::ui::Metrics::gap() * 4);
        columns->addLayout(left, 1);
        columns->addLayout(right, 1);

        m_error->setWordWrap(true);
        m_error->hide();

        QDialogButtonBox *buttons = new QDialogButtonBox(this);
        buttons->addButton(StudioUi::tr("确定"), QDialogButtonBox::AcceptRole);
        buttons->addButton(StudioUi::tr("取消"), QDialogButtonBox::RejectRole);
        connect(buttons, &QDialogButtonBox::accepted, this, [this]() { onAccept(); });
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

        QVBoxLayout *root = new QVBoxLayout(this);
        root->setSpacing(arp::ui::Metrics::gap() * 2);
        root->addLayout(columns);
        root->addWidget(m_error);
        root->addWidget(buttons);

        loadInitialValues();
    }

    QString nodeId() const { return m_nodeId->text().trimmed(); }

    QHash<QString, QString> values() const {
        QHash<QString, QString> out;
        const QString name = m_name->text().trimmed();
        const QString alias = m_aliasName->text().trimmed();
        out.insert(QStringLiteral("NODENAME"), name);
        out.insert(QStringLiteral("NODEALIANAME"), alias.isEmpty() ? name : alias);
        out.insert(QStringLiteral("NODEALIAID"), m_aliasId->text().trimmed());
        out.insert(QStringLiteral("SITEID"), m_site->currentData().toString());
        out.insert(QStringLiteral("NODETYPE"), m_type->currentData().toString());
        out.insert(QStringLiteral("NODEIP1"), m_ip1->text().trimmed());
        out.insert(QStringLiteral("NODEIP2"), m_ip2->text().trimmed());
        out.insert(QStringLiteral("NODEIP3"), m_ip3->text().trimmed());
        out.insert(QStringLiteral("CARD1YXID"), m_card1->currentData().toString());
        out.insert(QStringLiteral("CARD2YXID"), m_card2->currentData().toString());
        out.insert(QStringLiteral("CARD3YXID"), m_card3->currentData().toString());
        out.insert(QStringLiteral("HOSTSLAVEPROP"), m_hostSlave->currentData().toString());
        out.insert(QStringLiteral("BDOUBLENET"), m_doubleNet->currentData().toString());
        out.insert(QStringLiteral("SERVERLINKYD"), m_serverLink->currentData().toString());
        out.insert(QStringLiteral("DOUBLEMAINORMAINSLAVE"), m_doubleMain->currentData().toString());
        return out;
    }

private:
    QLineEdit *addLineEdit(QFormLayout *layout, const QString &label) {
        QLineEdit *edit = new QLineEdit(this);
        layout->addRow(label, edit);
        return edit;
    }

    QComboBox *addSiteCombo(QFormLayout *layout, const QString &label) {
        QComboBox *box = new QComboBox(this);
        for (int r = 0; r < m_store->rowCount(QStringLiteral("CFGSITE")); ++r) {
            const QString id = m_store->cell(QStringLiteral("CFGSITE"), r, QStringLiteral("SITEID"));
            box->addItem(siteNameOnly(m_store, id), id);
        }
        layout->addRow(label, box);
        return box;
    }

    QComboBox *addSpecCombo(QFormLayout *layout, const QString &label, const char *column) {
        QComboBox *box = new QComboBox(this);
        const ParamSpec *spec = findParamSpec(m_specs, column);
        if (spec != nullptr) {
            const QVector<ParamChoice> items = choicesOf(*spec, m_store);
            for (int i = 0; i < items.size(); ++i) {
                box->addItem(items.at(i).text, items.at(i).value);
            }
        }
        layout->addRow(label, box);
        return box;
    }

    static void selectValue(QComboBox *box, const QString &value) {
        for (int i = 0; i < box->count(); ++i) {
            if (sameKey(box->itemData(i).toString(), value)) {
                box->setCurrentIndex(i);
                return;
            }
        }
        if (box->count() > 0) {
            box->setCurrentIndex(0);
        }
    }

    void loadInitialValues() {
        if (m_editingId.isEmpty()) {
            const QString suggested = m_store->suggestId(QStringLiteral("RTNODEINFO"));
            m_nodeId->setText(suggested);
            m_aliasId->setText(suggested);
            selectValue(m_type, QStringLiteral("2"));
            selectValue(m_card1, QStringLiteral("-1"));
            selectValue(m_card2, QStringLiteral("-1"));
            selectValue(m_card3, QStringLiteral("-1"));
            selectValue(m_hostSlave, QStringLiteral("1"));
            selectValue(m_doubleNet, QStringLiteral("1"));
            selectValue(m_serverLink, QStringLiteral("1"));
            selectValue(m_doubleMain, QStringLiteral("0"));
            return;
        }
        const QString table = QStringLiteral("RTNODEINFO");
        m_nodeId->setText(m_editingId);
        m_name->setText(cellOf(m_store, table, m_editingId, QStringLiteral("NODENAME")));
        m_aliasName->setText(cellOf(m_store, table, m_editingId, QStringLiteral("NODEALIANAME")));
        m_aliasId->setText(cellOf(m_store, table, m_editingId, QStringLiteral("NODEALIAID")));
        selectValue(m_site, cellOf(m_store, table, m_editingId, QStringLiteral("SITEID")));
        selectValue(m_type, cellOf(m_store, table, m_editingId, QStringLiteral("NODETYPE")));
        m_ip1->setText(cellOf(m_store, table, m_editingId, QStringLiteral("NODEIP1")));
        m_ip2->setText(cellOf(m_store, table, m_editingId, QStringLiteral("NODEIP2")));
        m_ip3->setText(cellOf(m_store, table, m_editingId, QStringLiteral("NODEIP3")));
        const QString c1 = cellOf(m_store, table, m_editingId, QStringLiteral("CARD1YXID"));
        const QString c2 = cellOf(m_store, table, m_editingId, QStringLiteral("CARD2YXID"));
        const QString c3 = cellOf(m_store, table, m_editingId, QStringLiteral("CARD3YXID"));
        selectValue(m_card1, c1.isEmpty() ? QStringLiteral("-1") : c1);
        selectValue(m_card2, c2.isEmpty() ? QStringLiteral("-1") : c2);
        selectValue(m_card3, c3.isEmpty() ? QStringLiteral("-1") : c3);
        selectValue(m_hostSlave, cellOf(m_store, table, m_editingId, QStringLiteral("HOSTSLAVEPROP")));
        const QString dbl = cellOf(m_store, table, m_editingId, QStringLiteral("BDOUBLENET"));
        selectValue(m_doubleNet, dbl.isEmpty() ? QStringLiteral("0") : dbl);
        const QString link = cellOf(m_store, table, m_editingId, QStringLiteral("SERVERLINKYD"));
        selectValue(m_serverLink, link.isEmpty() ? QStringLiteral("1") : link);
        const QString dm = cellOf(m_store, table, m_editingId, QStringLiteral("DOUBLEMAINORMAINSLAVE"));
        selectValue(m_doubleMain, dm.isEmpty() ? QStringLiteral("0") : dm);
    }

    void onAccept() {
        const QHash<QString, QString> data = values();
        if (data.value(QStringLiteral("NODENAME")).isEmpty()) {
            showError(StudioUi::tr("名称不能为空"));
            m_name->setFocus();
            return;
        }
        if (data.value(QStringLiteral("SITEID")).isEmpty()) {
            showError(StudioUi::tr("请先在厂站配置中新建厂站"));
            return;
        }
        const QString table = QStringLiteral("RTNODEINFO");
        for (int i = 0; i < m_specs.size(); ++i) {
            const ParamSpec &spec = m_specs.at(i);
            const QString reason = checkParam(spec, table, data.value(spec.column));
            if (!reason.isEmpty()) {
                showError(reason);
                return;
            }
        }
        accept();
    }

    void showError(const QString &text) {
        m_error->setTone(arp::ui::StatusTone::Alarm, true);
        m_error->setText(text);
        m_error->show();
    }

    StudioStore *m_store;
    QString m_editingId;
    QVector<ParamSpec> m_specs;
    QLineEdit *m_nodeId;
    QLineEdit *m_name;
    QLineEdit *m_aliasName;
    QLineEdit *m_aliasId;
    QComboBox *m_site;
    QComboBox *m_type;
    QLineEdit *m_ip1;
    QLineEdit *m_ip2;
    QLineEdit *m_ip3;
    QComboBox *m_card1;
    QComboBox *m_card2;
    QComboBox *m_card3;
    QComboBox *m_hostSlave;
    QComboBox *m_doubleNet;
    QComboBox *m_serverLink;
    QComboBox *m_doubleMain;
    arp::ui::StatusLabel *m_error;
};

/* 网络配置总览表模型（RTNODEINFO）：按 NS3000 顺序展示 12 列并翻译厂站、类型与状态信号名称。 */
class NetworkTableModel : public QAbstractTableModel {
public:
    NetworkTableModel(StudioStore *store, QObject *parent)
        : QAbstractTableModel(parent), m_store(store), m_columns(networkListColumns()) {}

    void reload() {
        beginResetModel();
        endResetModel();
    }

    QString nodeIdAt(int row) const {
        if (row < 0 || row >= m_store->rowCount(QStringLiteral("RTNODEINFO"))) {
            return QString();
        }
        return m_store->cell(QStringLiteral("RTNODEINFO"), row, QStringLiteral("NODEID"));
    }

    int rowOfNode(const QString &nodeId) const {
        return m_store->findRow(QStringLiteral("RTNODEINFO"), QStringLiteral("NODEID"), nodeId);
    }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override {
        return parent.isValid() ? 0 : m_store->rowCount(QStringLiteral("RTNODEINFO"));
    }

    int columnCount(const QModelIndex &parent = QModelIndex()) const override {
        return parent.isValid() ? 0 : m_columns.size();
    }

    QVariant data(const QModelIndex &index, int role) const override {
        if (!index.isValid() || index.row() < 0 || index.row() >= rowCount() ||
            index.column() < 0 || index.column() >= m_columns.size()) {
            return QVariant();
        }
        const QString column = m_columns.at(index.column());
        const QString raw = m_store->cell(QStringLiteral("RTNODEINFO"), index.row(), column);
        if (role == Qt::DisplayRole) {
            if (column == QLatin1String("SITEID")) {
                return siteNameOnly(m_store, raw);
            }
            if (column == QLatin1String("NODETYPE")) {
                return nodeTypeName(m_store, raw);
            }
            if (column == QLatin1String("CARD1YXID") || column == QLatin1String("CARD2YXID") ||
                column == QLatin1String("CARD3YXID")) {
                return digitalStatusText(m_store, raw);
            }
            return raw;
        }
        if (role == Qt::EditRole) {
            return raw;
        }
        if (role == Qt::TextAlignmentRole &&
            (column == QLatin1String("NODEID") || column == QLatin1String("NODEALIAID"))) {
            return int(Qt::AlignRight | Qt::AlignVCenter);
        }
        return QVariant();
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (orientation == Qt::Vertical) {
            return role == Qt::DisplayRole ? QVariant(section + 1) : QVariant();
        }
        if (section < 0 || section >= m_columns.size()) {
            return QVariant();
        }
        if (role == Qt::ToolTipRole) {
            return m_columns.at(section);
        }
        if (role != Qt::DisplayRole) {
            return QVariant();
        }
        static const char *kTitles[] = {"名称", "节点ID", "别名",   "逻辑ID", "厂站",   "类型",
                                        "A网IP", "B网IP",  "C网IP", "A网状态", "B网状态", "C网状态"};
        return StudioUi::tr(kTitles[section]);
    }

private:
    StudioStore *m_store;
    QStringList m_columns;
};

/* 网络配置页（pageKey「db.network」）：展示全部站控层设备并支持工具条与右键增删改。 */
class NetworkConfigPage : public ConfigPage {
public:
    NetworkConfigPage(StudioContext *context, QWidget *parent)
        : ConfigPage(parent),
          m_context(context),
          m_model(new NetworkTableModel(context->store(), this)),
          m_view(new arp::ui::DataTable(this)),
          m_bar(new arp::ui::ToolBar(StudioUi::tr("网络配置"), QStringLiteral("toolbar.network"), this)),
          m_addAction(nullptr),
          m_editAction(nullptr),
          m_removeAction(nullptr) {
        setObjectName(QStringLiteral("page.db.network"));
        m_view->setObjectName(QStringLiteral("grid.RTNODEINFO"));
        m_view->setModel(m_model);
        m_view->verticalHeader()->setVisible(true);
        m_view->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
        m_view->setContextMenuPolicy(Qt::CustomContextMenu);

        m_addAction = m_bar->addCommand(StudioUi::tr("添加站控层设备"), arp::ui::IconKind::AddRow);
        m_editAction = m_bar->addCommand(StudioUi::tr("编辑站控层设备"), arp::ui::IconKind::RecordDetail);
        m_removeAction = m_bar->addCommand(StudioUi::tr("删除站控层设备"), arp::ui::IconKind::RemoveRow);
        m_bar->hide();

        QVBoxLayout *root = new QVBoxLayout(this);
        const int gap = arp::ui::Metrics::gap();
        root->setContentsMargins(gap, gap, gap, gap);
        root->addWidget(m_view, 1);

        connect(m_addAction, &QAction::triggered, this, [this]() { onAdd(); });
        connect(m_editAction, &QAction::triggered, this, [this]() { onEdit(); });
        connect(m_removeAction, &QAction::triggered, this, [this]() { onRemove(); });
        connect(m_view, &QTableView::doubleClicked, this, [this](const QModelIndex &index) {
            const QString id = m_model->nodeIdAt(index.row());
            if (id.isEmpty()) {
                return;
            }
            if (isEditable()) {
                editStationDevice(m_context, id, this);
            } else {
                m_context->requestOpen(QStringLiteral("db.node:") + id);
            }
        });
        connect(m_view, &QWidget::customContextMenuRequested, this,
                [this](const QPoint &pos) { showContextMenu(pos); });
        connect(m_view->selectionModel(), &QItemSelectionModel::selectionChanged, this,
                [this]() { updateActions(); });
        connect(m_context->store(), &StudioStore::changed, this, [this]() { onStoreChanged(); });

        fitColumns();
        updateActions();
    }

    QString pageKey() const override { return QStringLiteral("db.network"); }
    QString pageTitle() const override { return StudioUi::tr("网络配置"); }
    QList<QToolBar *> pageToolBars() override { return QList<QToolBar *>() << m_bar; }

    bool supportsEdit(EditAction action) const override {
        if (!isEditable()) {
            return false;
        }
        if (action == EditAction::New) {
            return true;
        }
        return action == EditAction::Delete && !selectedNodeId().isEmpty();
    }

    void triggerEdit(EditAction action) override {
        if (action == EditAction::New) {
            onAdd();
        } else if (action == EditAction::Delete) {
            onRemove();
        }
    }

    void setEditable(bool editable) override {
        ConfigPage::setEditable(editable);
        updateActions();
    }

    void focusObject(const QString &objectKey) override {
        const QString id = objectKey.contains(QLatin1Char(':'))
                               ? objectKey.section(QLatin1Char(':'), 1)
                               : objectKey;
        selectNode(id);
    }

    QString statusHint() const override {
        return StudioUi::tr("共 %1 台站控层设备").arg(m_model->rowCount());
    }

private:
    QString selectedNodeId() const {
        const QModelIndex current = m_view->currentIndex();
        return current.isValid() ? m_model->nodeIdAt(current.row()) : QString();
    }

    void selectNode(const QString &nodeId) {
        const int row = m_model->rowOfNode(nodeId);
        if (row >= 0) {
            const QModelIndex index = m_model->index(row, 0);
            m_view->setCurrentIndex(index);
            m_view->scrollTo(index);
        }
    }

    void fitColumns() { arp::ui::DataTable::fitColumns(m_view, 4, 32); }

    void updateActions() {
        const bool editable = isEditable();
        const bool hasRow = !selectedNodeId().isEmpty();
        m_addAction->setEnabled(editable);
        m_editAction->setEnabled(editable && hasRow);
        m_removeAction->setEnabled(editable && hasRow);
        emit editStateChanged();
    }

    void onStoreChanged() {
        const QString keep = selectedNodeId();
        m_model->reload();
        if (!keep.isEmpty()) {
            selectNode(keep);
        }
        fitColumns();
        updateActions();
        emit statusHintChanged();
    }

    void onAdd() {
        if (!isEditable()) {
            return;
        }
        QString createdId;
        if (addStationDevice(m_context, this, &createdId) && !createdId.isEmpty()) {
            selectNode(createdId);
        }
    }

    void onEdit() {
        const QString id = selectedNodeId();
        if (!isEditable() || id.isEmpty()) {
            return;
        }
        editStationDevice(m_context, id, this);
    }

    void onRemove() {
        const QString id = selectedNodeId();
        if (!isEditable() || id.isEmpty()) {
            return;
        }
        removeStationDevice(m_context, id, this);
    }

    void showContextMenu(const QPoint &pos) {
        const QModelIndex hit = m_view->indexAt(pos);
        if (hit.isValid()) {
            m_view->setCurrentIndex(hit);
        }
        const QString id = selectedNodeId();
        const bool editable = isEditable();
        QMenu menu(this);
        QAction *addAct = menu.addAction(StudioUi::tr("添加站控层设备"), [this]() { onAdd(); });
        QAction *editAct = menu.addAction(StudioUi::tr("编辑站控层设备"), [this]() { onEdit(); });
        QAction *delAct = menu.addAction(StudioUi::tr("删除站控层设备"), [this]() { onRemove(); });
        addAct->setEnabled(editable);
        editAct->setEnabled(editable && !id.isEmpty());
        delAct->setEnabled(editable && !id.isEmpty());
        if (!id.isEmpty()) {
            menu.addSeparator();
            menu.addAction(StudioUi::tr("打开节点参数页"),
                           [this, id]() { m_context->requestOpen(QStringLiteral("db.node:") + id); });
        }
        menu.exec(m_view->viewport()->mapToGlobal(pos));
    }

    StudioContext *m_context;
    NetworkTableModel *m_model;
    QTableView *m_view;
    arp::ui::ToolBar *m_bar;
    QAction *m_addAction;
    QAction *m_editAction;
    QAction *m_removeAction;
};

ConfigPage *createNetworkPage(const QString &key, StudioContext *context, QWidget *parent) {
    if (key != QLatin1String("db.network")) {
        return nullptr;
    }
    return new NetworkConfigPage(context, parent);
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

const char kUnitPointTables[][12] = {"RTANALOG", "RTDIGITAL", "RTCONTROL", "RTPOWER", "ARPSET"};

QString logicalNodeName(const StudioStore *store, const QString &nodeAliaId) {
    const QString trimmed = nodeAliaId.trimmed();
    if (trimmed.isEmpty()) {
        return QString();
    }
    const QString table = QStringLiteral("RTNODEINFO");
    for (int r = 0; r < store->rowCount(table); ++r) {
        if (sameKey(store->cell(table, r, QStringLiteral("NODEALIAID")), trimmed)) {
            const QString alias = store->cell(table, r, QStringLiteral("NODEALIANAME")).trimmed();
            if (!alias.isEmpty()) {
                return alias;
            }
            const QString name = store->cell(table, r, QStringLiteral("NODENAME")).trimmed();
            return name.isEmpty() ? trimmed : name;
        }
    }
    return trimmed;
}

QString unitModelNameOnly(const StudioStore *store, const QString &modelId) {
    const QString trimmed = modelId.trimmed();
    if (trimmed.isEmpty()) {
        return QString();
    }
    const QString name =
        cellOf(store, QStringLiteral("CFGUNITMODEL"), trimmed, QStringLiteral("UNITMODELNAME")).trimmed();
    return name.isEmpty() ? trimmed : name;
}

QString bayNameOnly(const StudioStore *store, const QString &bayId) {
    const QString trimmed = bayId.trimmed();
    if (trimmed.isEmpty()) {
        return QString();
    }
    const QString name =
        cellOf(store, QStringLiteral("CFGBAY"), trimmed, QStringLiteral("BAYNAME")).trimmed();
    return name.isEmpty() ? trimmed : name;
}

QString protocolNameOnly(const StudioStore *store, const QString &protocolId) {
    const QString trimmed = protocolId.trimmed();
    if (trimmed.isEmpty() || sameKey(trimmed, QStringLiteral("0")) ||
        sameKey(trimmed, QStringLiteral("-1"))) {
        return StudioUi::tr("未配置");
    }
    const QString table = QStringLiteral("PROTOCOLS");
    for (int r = 0; r < store->rowCount(table); ++r) {
        if (sameKey(store->cell(table, r, QStringLiteral("PROTOCOLID")), trimmed)) {
            const QString name = store->cell(table, r, QStringLiteral("PROTOCOLNAME")).trimmed();
            return name.isEmpty() ? trimmed : name;
        }
    }
    return trimmed;
}

QVector<StudioStore::IcdVarRecord> toStoreIcdVars(const QVector<IcdVarAssoc> &vars) {
    QVector<StudioStore::IcdVarRecord> out;
    out.reserve(vars.size());
    for (int i = 0; i < vars.size(); ++i) {
        StudioStore::IcdVarRecord rec;
        rec.appDataType = vars.at(i).appDataType;
        rec.mmsVarName = vars.at(i).mmsVarName;
        rec.mmsDataType = vars.at(i).mmsDataType;
        rec.dataSetName = vars.at(i).dataSetName;
        rec.mmsLevel = vars.at(i).mmsLevel;
        out.append(rec);
    }
    return out;
}

/* 新建装置对话框：名称、所在间隔、模板；选了模板时预览要生成的点数。 */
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

/* 二次设备配置总览表模型（RTUNITINFO）：按 NS3000 顺序展示 24 列并翻译节点、模板、间隔、规约与通道遥信。 */
class SiteUnitsTableModel : public QAbstractTableModel {
public:
    SiteUnitsTableModel(StudioStore *store, const QString &siteId, QObject *parent)
        : QAbstractTableModel(parent),
          m_store(store),
          m_siteId(siteId),
          m_columns(unitListColumns()) {
        reload();
    }

    void reload() {
        beginResetModel();
        m_storeRows.clear();
        const QString table = QStringLiteral("RTUNITINFO");
        for (int r = 0; r < m_store->rowCount(table); ++r) {
            if (sameKey(m_store->cell(table, r, QStringLiteral("SITEID")), m_siteId)) {
                m_storeRows.append(r);
            }
        }
        endResetModel();
    }

    QString unitIdAt(int row) const {
        if (row < 0 || row >= m_storeRows.size()) {
            return QString();
        }
        return m_store->cell(QStringLiteral("RTUNITINFO"), m_storeRows.at(row), QStringLiteral("UNITID"));
    }

    int rowOfUnit(const QString &unitId) const {
        const QString table = QStringLiteral("RTUNITINFO");
        for (int i = 0; i < m_storeRows.size(); ++i) {
            if (sameKey(m_store->cell(table, m_storeRows.at(i), QStringLiteral("UNITID")), unitId)) {
                return i;
            }
        }
        return -1;
    }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override {
        return parent.isValid() ? 0 : m_storeRows.size();
    }

    int columnCount(const QModelIndex &parent = QModelIndex()) const override {
        return parent.isValid() ? 0 : m_columns.size();
    }

    QVariant data(const QModelIndex &index, int role) const override {
        if (!index.isValid() || index.row() < 0 || index.row() >= m_storeRows.size() ||
            index.column() < 0 || index.column() >= m_columns.size()) {
            return QVariant();
        }
        const int storeRow = m_storeRows.at(index.row());
        const QString column = m_columns.at(index.column());
        const QString raw = m_store->cell(QStringLiteral("RTUNITINFO"), storeRow, column);
        if (role == Qt::DisplayRole) {
            if (column == QLatin1String("NODEALIAID")) {
                return logicalNodeName(m_store, raw);
            }
            if (column == QLatin1String("UNITMODELID")) {
                return unitModelNameOnly(m_store, raw);
            }
            if (column == QLatin1String("BAYID")) {
                return bayNameOnly(m_store, raw);
            }
            if (column == QLatin1String("DOUBLENET")) {
                return sameKey(raw, QStringLiteral("1")) ? StudioUi::tr("是") : StudioUi::tr("否");
            }
            if (column == QLatin1String("PROTOCOL")) {
                return protocolNameOnly(m_store, raw);
            }
            if (column == QLatin1String("AYXID") || column == QLatin1String("BYXID") ||
                column == QLatin1String("CYXID") || column == QLatin1String("ACHANNELUSINGYXID") ||
                column == QLatin1String("BCHANNELUSINGYXID") ||
                column == QLatin1String("CCHANNELUSINGYXID")) {
                return digitalStatusText(m_store, raw);
            }
            return raw;
        }
        if (role == Qt::EditRole) {
            return raw;
        }
        if (role == Qt::TextAlignmentRole &&
            (column == QLatin1String("UNITID") || column == QLatin1String("UNITLOGICID") ||
             column == QLatin1String("PORTA") || column == QLatin1String("PORTB") ||
             column == QLatin1String("PORTC") || column == QLatin1String("COMMADDR"))) {
            return int(Qt::AlignRight | Qt::AlignVCenter);
        }
        return QVariant();
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (orientation == Qt::Vertical) {
            return role == Qt::DisplayRole ? QVariant(section + 1) : QVariant();
        }
        if (section < 0 || section >= m_columns.size()) {
            return QVariant();
        }
        if (role == Qt::ToolTipRole) {
            return m_columns.at(section);
        }
        if (role != Qt::DisplayRole) {
            return QVariant();
        }
        static const char *kTitles[] = {
            "单元名称",     "单元ID",       "单元逻辑名称", "单元逻辑ID", "IEDName",      "逻辑节点",
            "单元模板",     "所属间隔",     "主从状态遥信", "AB网互为备用",
            "A网IP",        "A网端口",      "B网IP",        "B网端口",      "C网IP",        "C网端口",
            "通讯规约",     "通讯地址",     "A网通道状态",  "B网通道状态",  "C网通道状态",
            "A网使用遥信",  "B网使用遥信",  "C网使用遥信"};
        return StudioUi::tr(kTitles[section]);
    }

private:
    StudioStore *m_store;
    QString m_siteId;
    QStringList m_columns;
    QVector<int> m_storeRows;
};

/* 二次设备配置总览页（pageKey「db.units:<SITEID>」）：展示该厂站全部装置，支持工具条、右键和双击打开装置页。 */
class SiteUnitsPage : public ConfigPage {
public:
    SiteUnitsPage(const QString &siteId, StudioContext *context, QWidget *parent)
        : ConfigPage(parent),
          m_siteId(siteId),
          m_context(context),
          m_model(new SiteUnitsTableModel(context->store(), siteId, this)),
          m_view(new arp::ui::DataTable(this)),
          m_bar(new arp::ui::ToolBar(StudioUi::tr("二次设备"), QStringLiteral("toolbar.siteUnits"), this)),
          m_addAction(nullptr),
          m_openAction(nullptr),
          m_removeAction(nullptr) {
        setObjectName(QStringLiteral("page.db.units.") + siteId);
        m_view->setObjectName(QStringLiteral("grid.RTUNITINFO"));
        m_view->setModel(m_model);
        m_view->verticalHeader()->setVisible(true);
        m_view->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
        m_view->setContextMenuPolicy(Qt::CustomContextMenu);

        m_addAction = m_bar->addCommand(StudioUi::tr("新建装置…"), arp::ui::IconKind::AddRow);
        m_openAction = m_bar->addCommand(StudioUi::tr("打开装置页"), arp::ui::IconKind::RecordDetail);
        m_removeAction = m_bar->addCommand(StudioUi::tr("删除装置"), arp::ui::IconKind::RemoveRow);
        m_bar->hide();

        QVBoxLayout *root = new QVBoxLayout(this);
        const int gap = arp::ui::Metrics::gap();
        root->setContentsMargins(gap, gap, gap, gap);
        root->addWidget(m_view, 1);

        connect(m_addAction, &QAction::triggered, this, [this]() { onAdd(); });
        connect(m_openAction, &QAction::triggered, this, [this]() { onOpen(); });
        connect(m_removeAction, &QAction::triggered, this, [this]() { onRemove(); });
        connect(m_view, &QTableView::doubleClicked, this, [this](const QModelIndex &index) {
            const QString id = m_model->unitIdAt(index.row());
            if (!id.isEmpty()) {
                m_context->requestOpen(QStringLiteral("db.unit:") + id);
            }
        });
        connect(m_view, &QWidget::customContextMenuRequested, this,
                [this](const QPoint &pos) { showContextMenu(pos); });
        connect(m_view->selectionModel(), &QItemSelectionModel::selectionChanged, this,
                [this]() { updateActions(); });
        connect(m_context->store(), &StudioStore::changed, this, [this]() { onStoreChanged(); });

        fitColumns();
        updateActions();
    }

    QString pageKey() const override { return QStringLiteral("db.units:") + m_siteId; }

    QString pageTitle() const override {
        if (m_context->store()->rowCount(QStringLiteral("CFGSITE")) > 1) {
            return StudioUi::tr("二次设备配置 - %1").arg(siteNameOnly(m_context->store(), m_siteId));
        }
        return StudioUi::tr("二次设备配置");
    }

    QList<QToolBar *> pageToolBars() override { return QList<QToolBar *>() << m_bar; }

    bool supportsEdit(EditAction action) const override {
        if (!isEditable()) {
            return false;
        }
        if (action == EditAction::New) {
            return true;
        }
        return action == EditAction::Delete && !selectedUnitId().isEmpty();
    }

    void triggerEdit(EditAction action) override {
        if (action == EditAction::New) {
            onAdd();
        } else if (action == EditAction::Delete) {
            onRemove();
        }
    }

    void setEditable(bool editable) override {
        ConfigPage::setEditable(editable);
        updateActions();
    }

    void focusObject(const QString &objectKey) override {
        const QString id = objectKey.contains(QLatin1Char(':'))
                               ? objectKey.section(QLatin1Char(':'), 1)
                               : objectKey;
        selectUnit(id);
    }

    QString statusHint() const override {
        return StudioUi::tr("共 %1 台二次设备").arg(m_model->rowCount());
    }

private:
    QString selectedUnitId() const {
        const QModelIndex current = m_view->currentIndex();
        return current.isValid() ? m_model->unitIdAt(current.row()) : QString();
    }

    void selectUnit(const QString &unitId) {
        const int row = m_model->rowOfUnit(unitId);
        if (row >= 0) {
            const QModelIndex index = m_model->index(row, 0);
            m_view->setCurrentIndex(index);
            m_view->scrollTo(index);
        }
    }

    void fitColumns() { arp::ui::DataTable::fitColumns(m_view, 4, 28); }

    void updateActions() {
        const bool editable = isEditable();
        const bool hasRow = !selectedUnitId().isEmpty();
        m_addAction->setEnabled(editable);
        m_openAction->setEnabled(hasRow);
        m_removeAction->setEnabled(editable && hasRow);
        emit editStateChanged();
    }

    void onStoreChanged() {
        const QString keep = selectedUnitId();
        m_model->reload();
        if (!keep.isEmpty()) {
            selectUnit(keep);
        }
        fitColumns();
        updateActions();
        emit statusHintChanged();
    }

    void onAdd() {
        if (!isEditable()) {
            return;
        }
        QString createdId;
        if (createSiteUnit(m_context, m_siteId, QString(), this, &createdId) && !createdId.isEmpty()) {
            selectUnit(createdId);
        }
    }

    void onOpen() {
        const QString id = selectedUnitId();
        if (!id.isEmpty()) {
            m_context->requestOpen(QStringLiteral("db.unit:") + id);
        }
    }

    void onRemove() {
        const QString id = selectedUnitId();
        if (!isEditable() || id.isEmpty()) {
            return;
        }
        removeSiteUnit(m_context, id, this);
    }

    void showContextMenu(const QPoint &pos) {
        const QModelIndex hit = m_view->indexAt(pos);
        if (hit.isValid()) {
            m_view->setCurrentIndex(hit);
        }
        const QString id = selectedUnitId();
        const bool editable = isEditable();
        QMenu menu(this);
        if (!id.isEmpty()) {
            menu.addAction(StudioUi::tr("打开装置页"), [this]() { onOpen(); });
            menu.addSeparator();
        }
        QAction *addAct = menu.addAction(StudioUi::tr("新建装置…"), [this]() { onAdd(); });
        QAction *delAct = menu.addAction(StudioUi::tr("删除装置和它的点表"), [this]() { onRemove(); });
        addAct->setEnabled(editable);
        delAct->setEnabled(editable && !id.isEmpty());
        menu.exec(m_view->viewport()->mapToGlobal(pos));
    }

    QString m_siteId;
    StudioContext *m_context;
    SiteUnitsTableModel *m_model;
    QTableView *m_view;
    arp::ui::ToolBar *m_bar;
    QAction *m_addAction;
    QAction *m_openAction;
    QAction *m_removeAction;
};

ConfigPage *createSiteUnitsPage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString siteId = keyOf(key);
    if (context->store()->findRow(QStringLiteral("CFGSITE"), QStringLiteral("SITEID"), siteId) < 0) {
        return nullptr;
    }
    return new SiteUnitsPage(siteId, context, parent);
}

ConfigPage *createBayPage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString id = keyOf(key);
    StudioStore *store = context->store();
    if (store->findRow(QStringLiteral("CFGBAY"), QStringLiteral("BAYID"), id) < 0) {
        return nullptr;
    }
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
    StudioStore *store = context->store();
    const TableDef *def = findTable(QStringLiteral("CFGUNITMODEL"));
    const int nameColumn = def->indexOf(QStringLiteral("UNITMODELNAME"));
    if (isIcdFilePath(path)) {
        IcdUnitModel icd;
        if (!readIcdUnitModelFile(path, &icd, error)) {
            return false;
        }
        const QString name = icd.model.value(nameColumn).trimmed();
        if (name.isEmpty()) {
            setError(error, StudioUi::tr("ICD 文件里没有可用的模板名称"));
            return false;
        }
        if (store->findRow(QStringLiteral("CFGUNITMODEL"), QStringLiteral("UNITMODELNAME"), name) >= 0) {
            setError(error, StudioUi::tr("已经有名为 %1 的模板").arg(name));
            return false;
        }
        RecordRow model = icd.model;
        const QString id = store->suggestId(QStringLiteral("CFGUNITMODEL"));
        model[def->indexOf(def->primaryKey)] = id;
        const QVector<StudioStore::IcdVarRecord> vars = toStoreIcdVars(icd.varAssocs);
        store->beginBatch();
        bool ok = store->insertRow(QStringLiteral("CFGUNITMODEL"), model, error) &&
                  store->saveModelIcd(id, name, icd.rawBytes, icd.logicalDevices, vars, icd.points,
                                      error);
        ok = store->endBatch(error) && ok;
        if (ok && newModelId != nullptr) {
            *newModelId = id;
        }
        return ok;
    }
    UnitModelFile file;
    if (!readUnitModelFile(path, &file, error)) {
        return false;
    }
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

bool replaceUnitModelPointsFromFile(StudioContext *context, const QString &modelId,
                                    const QString &path, int *pointCount, QString *error) {
    StudioStore *store = context->store();
    const int row = store->findRow(QStringLiteral("CFGUNITMODEL"), QStringLiteral("UNITMODELID"), modelId);
    if (row < 0) {
        setError(error, StudioUi::tr("模板 %1 不存在").arg(modelId));
        return false;
    }
    const QString name =
        store->cell(QStringLiteral("CFGUNITMODEL"), row, QStringLiteral("UNITMODELNAME")).trimmed();
    if (isIcdFilePath(path)) {
        IcdUnitModel icd;
        if (!readIcdUnitModelFile(path, &icd, error)) {
            return false;
        }
        const QVector<StudioStore::IcdVarRecord> vars = toStoreIcdVars(icd.varAssocs);
        if (!store->saveModelIcd(modelId, name, icd.rawBytes, icd.logicalDevices, vars, icd.points,
                                 error)) {
            return false;
        }
        if (pointCount != nullptr) {
            *pointCount = icd.points.size();
        }
        return true;
    }
    UnitModelFile file;
    if (!readUnitModelFile(path, &file, error) || !store->saveModelPoints(name, file.points, error)) {
        return false;
    }
    if (pointCount != nullptr) {
        *pointCount = file.points.size();
    }
    return true;
}

QStringList modelListColumns() {
    return QStringList() << QStringLiteral("UNITMODELNAME") << QStringLiteral("UNITMODELID")
                         << QStringLiteral("UNITTYPE") << QStringLiteral("COMPANYNAME");
}

QStringList networkListColumns() {
    return QStringList() << QStringLiteral("NODENAME") << QStringLiteral("NODEID")
                         << QStringLiteral("NODEALIANAME") << QStringLiteral("NODEALIAID")
                         << QStringLiteral("SITEID") << QStringLiteral("NODETYPE")
                         << QStringLiteral("NODEIP1") << QStringLiteral("NODEIP2")
                         << QStringLiteral("NODEIP3") << QStringLiteral("CARD1YXID")
                         << QStringLiteral("CARD2YXID") << QStringLiteral("CARD3YXID");
}

QStringList unitListColumns() {
    return QStringList() << QStringLiteral("UNITNAME") << QStringLiteral("UNITID")
                         << QStringLiteral("UNITLOGICNAME") << QStringLiteral("UNITLOGICID")
                         << QStringLiteral("IEDNAME") << QStringLiteral("NODEALIAID")
                         << QStringLiteral("UNITMODELID") << QStringLiteral("BAYID")
                         << QStringLiteral("UNITMAINORSLAVESIGNALINFO") << QStringLiteral("DOUBLENET")
                         << QStringLiteral("IPA") << QStringLiteral("PORTA")
                         << QStringLiteral("IPB") << QStringLiteral("PORTB")
                         << QStringLiteral("IPC") << QStringLiteral("PORTC")
                         << QStringLiteral("PROTOCOL") << QStringLiteral("COMMADDR")
                         << QStringLiteral("AYXID") << QStringLiteral("BYXID")
                         << QStringLiteral("CYXID") << QStringLiteral("ACHANNELUSINGYXID")
                         << QStringLiteral("BCHANNELUSINGYXID") << QStringLiteral("CCHANNELUSINGYXID");
}

bool createSiteUnit(StudioContext *context, const QString &siteId, const QString &bayId,
                    QWidget *parent, QString *newUnitId) {
    if (context == nullptr || context->store() == nullptr || !context->canEdit()) {
        return false;
    }
    StudioStore *store = context->store();
    NewUnitDialog dialog(store, siteId, bayId, parent);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    if (dialog.unitName().isEmpty()) {
        context->report(MessageLevel::Warning, moduleName(), StudioUi::tr("装置名称不能为空"));
        return false;
    }
    const QString table = QStringLiteral("RTUNITINFO");
    const TableDef *def = findTable(table);
    RecordRow row = store->blankRow(table);
    const QString id = store->suggestId(table);
    row[def->indexOf(def->primaryKey)] = id;
    QHash<QString, QString> values;
    values.insert(QStringLiteral("UNITNAME"), dialog.unitName());
    values.insert(QStringLiteral("SITEID"), siteId);
    values.insert(QStringLiteral("BAYID"), dialog.bayId());
    values.insert(QStringLiteral("UNITMODELID"), dialog.modelId());
    for (QHash<QString, QString>::const_iterator it = values.constBegin(); it != values.constEnd(); ++it) {
        const int column = def->indexOf(it.key());
        if (column >= 0) {
            row[column] = it.value();
        }
    }
    store->beginBatch();
    QString error;
    bool ok = store->insertRow(table, row, &error);
    if (!ok) {
        context->report(MessageLevel::Error, moduleName(), error);
    }
    int created = 0;
    if (ok && !dialog.modelId().isEmpty()) {
        values.insert(QStringLiteral("UNITID"), id);
        const QList<GeneratedPoints> generated = generateUnitPoints(store, dialog.templatePoints(), values);
        for (int g = 0; ok && g < generated.size(); ++g) {
            for (int r = 0; ok && r < generated.at(g).rows.size(); ++r) {
                QString pointError;
                ok = store->insertRow(generated.at(g).table, generated.at(g).rows.at(r), &pointError);
                if (!ok) {
                    context->report(MessageLevel::Error, moduleName(), pointError);
                }
                ++created;
            }
        }
    }
    QString saveError;
    if (!store->endBatch(&saveError)) {
        if (ok) {
            context->report(MessageLevel::Error, moduleName(), saveError);
        }
        ok = false;
    }
    if (!ok) {
        return false;
    }
    if (newUnitId != nullptr) {
        *newUnitId = id;
    }
    context->report(MessageLevel::Info, moduleName(),
                    StudioUi::tr("已新建装置 %1，按模板生成 %2 个点").arg(dialog.unitName()).arg(created),
                    QStringLiteral("db.unit:") + id);
    context->requestOpen(QStringLiteral("db.unit:") + id);
    return true;
}

bool removeSiteUnit(StudioContext *context, const QString &unitId, QWidget *parent) {
    if (context == nullptr || context->store() == nullptr || !context->canEdit()) {
        return false;
    }
    StudioStore *store = context->store();
    int points = 0;
    for (size_t t = 0; t < sizeof(kUnitPointTables) / sizeof(kUnitPointTables[0]); ++t) {
        const QString table = QLatin1String(kUnitPointTables[t]);
        for (int r = 0; r < store->rowCount(table); ++r) {
            points += sameKey(store->cell(table, r, QStringLiteral("UNITID")), unitId) ? 1 : 0;
        }
    }
    const QString name = recordCaption(store, QStringLiteral("RTUNITINFO"), unitId, QStringLiteral("UNITNAME"));
    if (!arp::ui::Notice::confirm(
            parent, StudioUi::tr("删除装置"),
            StudioUi::tr("确定删除装置「%1」（ID：%2）和它的 %3 个点？").arg(name, unitId).arg(points))) {
        return false;
    }
    store->beginBatch();
    QString error;
    bool ok = true;
    for (size_t t = 0; ok && t < sizeof(kUnitPointTables) / sizeof(kUnitPointTables[0]); ++t) {
        const QString table = QLatin1String(kUnitPointTables[t]);
        for (int r = store->rowCount(table) - 1; ok && r >= 0; --r) {
            if (sameKey(store->cell(table, r, QStringLiteral("UNITID")), unitId)) {
                ok = store->removeRow(table, r, &error);
            }
        }
    }
    const int row = store->findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), unitId);
    ok = ok && row >= 0 && store->removeRow(QStringLiteral("RTUNITINFO"), row, &error);
    ok = store->endBatch(&error) && ok;
    if (!ok) {
        context->report(MessageLevel::Error, moduleName(), error);
        return false;
    }
    context->report(MessageLevel::Info, moduleName(),
                    StudioUi::tr("已删除装置「%1」（ID：%2）及其 %3 个点").arg(name, unitId).arg(points));
    return true;
}

bool addStationDevice(StudioContext *context, QWidget *parent, QString *newNodeId) {
    if (context == nullptr || context->store() == nullptr || !context->canEdit()) {
        return false;
    }
    StudioStore *store = context->store();
    StationDeviceDialog dialog(store, QString(), parent);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    const QString table = QStringLiteral("RTNODEINFO");
    const TableDef *def = findTable(table);
    RecordRow row = store->blankRow(table);
    const QString id = dialog.nodeId().isEmpty() ? store->suggestId(table) : dialog.nodeId();
    row[def->indexOf(def->primaryKey)] = id;
    const QHash<QString, QString> vals = dialog.values();
    for (QHash<QString, QString>::const_iterator it = vals.constBegin(); it != vals.constEnd(); ++it) {
        const int col = def->indexOf(it.key());
        if (col >= 0) {
            row[col] = it.value();
        }
    }
    QString error;
    if (!store->insertRow(table, row, &error)) {
        context->report(MessageLevel::Error, moduleName(), error);
        return false;
    }
    if (newNodeId != nullptr) {
        *newNodeId = id;
    }
    context->report(MessageLevel::Info, moduleName(),
                    StudioUi::tr("已添加站控层设备「%1」（节点 ID：%2）")
                        .arg(vals.value(QStringLiteral("NODENAME")), id),
                    QStringLiteral("db.network"), QStringLiteral("RTNODEINFO:") + id);
    return true;
}

bool editStationDevice(StudioContext *context, const QString &nodeId, QWidget *parent) {
    if (context == nullptr || context->store() == nullptr || !context->canEdit()) {
        return false;
    }
    StudioStore *store = context->store();
    const QString table = QStringLiteral("RTNODEINFO");
    const int row = store->findRow(table, QStringLiteral("NODEID"), nodeId);
    if (row < 0) {
        return false;
    }
    StationDeviceDialog dialog(store, nodeId, parent);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    const QHash<QString, QString> vals = dialog.values();
    QString error;
    if (!store->updateCells(table, row, vals, &error)) {
        context->report(MessageLevel::Error, moduleName(), error, QStringLiteral("db.network"),
                        QStringLiteral("RTNODEINFO:") + nodeId);
        return false;
    }
    context->report(MessageLevel::Info, moduleName(),
                    StudioUi::tr("已更新站控层设备「%1」（节点 ID：%2）")
                        .arg(vals.value(QStringLiteral("NODENAME")), nodeId),
                    QStringLiteral("db.network"), QStringLiteral("RTNODEINFO:") + nodeId);
    return true;
}

bool removeStationDevice(StudioContext *context, const QString &nodeId, QWidget *parent) {
    if (context == nullptr || context->store() == nullptr || !context->canEdit()) {
        return false;
    }
    StudioStore *store = context->store();
    const QString table = QStringLiteral("RTNODEINFO");
    const int row = store->findRow(table, QStringLiteral("NODEID"), nodeId);
    QString error;
    if (row < 0 || !store->canRemove(table, row, &error)) {
        context->report(MessageLevel::Warning, moduleName(), error);
        return false;
    }
    const QString name = recordCaption(store, table, nodeId, QStringLiteral("NODENAME"));
    if (!arp::ui::Notice::confirm(parent, StudioUi::tr("删除站控层设备"),
                                  StudioUi::tr("确定删除站控层设备「%1」（节点 ID：%2）？").arg(name, nodeId))) {
        return false;
    }
    if (!store->removeRow(table, row, &error)) {
        context->report(MessageLevel::Error, moduleName(), error);
        return false;
    }
    context->report(MessageLevel::Info, moduleName(),
                    StudioUi::tr("已删除站控层设备「%1」（节点 ID：%2）").arg(name, nodeId),
                    QStringLiteral("db.network"));
    return true;
}

void registerDatabasePages(StudioRegistry *registry) {
    registry->addPageFactory(QStringLiteral("db.models"), createModelListPage);
    registry->addPageFactory(QStringLiteral("db.model"), createModelPage);
    registry->addPageFactory(QStringLiteral("db.sys"), createSysPage);
    registry->addPageFactory(QStringLiteral("db.network"), createNetworkPage);
    registry->addPageFactory(QStringLiteral("db.node"), createNodePage);
    registry->addPageFactory(QStringLiteral("db.site"), createSitePage);
    registry->addPageFactory(QStringLiteral("db.units"), createSiteUnitsPage);
    registry->addPageFactory(QStringLiteral("db.bay"), createBayPage);
    registry->addPageFactory(QStringLiteral("db.unit"), createUnitPage);
}

}  // namespace studio
}  // namespace arp
