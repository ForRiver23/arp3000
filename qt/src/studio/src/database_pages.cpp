#include "database_pages.h"

#include "arp/protocol/modbus_model.h"
#include "arp/studio/param_form.h"
#include "arp/studio/param_spec.h"
#include "arp/studio/record_buffer.h"
#include "arp/studio/record_grid.h"
#include "arp/studio/record_page.h"
#include "arp/studio/schema.h"
#include "arp/studio/seq_in_node.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"
#include "arp/studio/studio_validator.h"
#include "arp/ui/metrics.h"
#include "bay_actions.h"
#include "bay_dialogs.h"
#include "cell_batch.h"
#include "overview_model.h"
#include "overview_page.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/tool_bar.h"
#include "arp/ui/widgets.h"
#include "column_labels.h"
#include "studio_ui.h"
#include "unit_model.h"
#include "unit_page.h"

#include <QAbstractTableModel>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QWindow>
#include <QSignalBlocker>
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QTableView>
#include <QToolBar>
#include <QUndoStack>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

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
 * 按 modelPointKinds() 分到五遥配置、事件……各页签，每页只列该类点的行和列，只读。
 * 谐波系数、保留参数两页列模板记录上的 COMPENSATE、RES1～RES5（按 NS3000 模板文件的
 * [谐波补偿系数]、 [保留参数]
 * 段推断），只读，值在模板参数里改。改点表走「导出模板」改好后「从文件替换点表」。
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
            // NS3000 的次序：谐波系数、保留参数排在 CPU地址之后、装置信息之前。
            if (kinds.at(k).id == QLatin1String("unitinfo")) {
                addParamTabs();
            }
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

        QAction *exportAction = m_bar->addCommand(StudioUi::tr("导出模板…"), arp::ui::IconKind::Export);
        QAction *importAction = m_bar->addCommand(StudioUi::tr("从文件替换点表…"), arp::ui::IconKind::Import);
        importAction->setObjectName(QStringLiteral("action.replaceModelPoints"));
        connect(exportAction, &QAction::triggered, this, [this]() { onExport(); });
        connect(importAction, &QAction::triggered, this, [this]() { onReplacePoints(); });
        m_replace = importAction;
        m_bar->hide();
        reloadPoints();
        setExtraCheck([this](const RecordPage *page, StudioContext *ctx) {
            QVector<ValidationIssue> out;
            if (ctx == nullptr || ctx->store() == nullptr) {
                return out;
            }
            StudioStore snapshot;
            ctx->store()->buildCheckSnapshot(page->checkBuffers(), &snapshot);
            const QVector<ValidationIssue> dbIssues = validateDatabaseConfig(&snapshot);
            for (int i = 0; i < dbIssues.size(); ++i) {
                const ValidationIssue &it = dbIssues.at(i);
                if (it.pageKey == page->pageKey() ||
                    (it.objectKey.startsWith(QStringLiteral("CFGUNITMODEL:")) &&
                     sameKey(it.objectKey.section(QLatin1Char(':'), 1), m_modelId))) {
                    ValidationIssue local = it;
                    local.pageKey = page->pageKey();
                    out.append(local);
                }
            }
            const int mRow = snapshot.findRow(QStringLiteral("CFGUNITMODEL"),
                                              QStringLiteral("UNITMODELID"), m_modelId);
            if (mRow >= 0) {
                QStringList ruleParts;
                for (int idx = 1; idx <= 5; ++idx) {
                    const QString col = QStringLiteral("RES%1").arg(idx);
                    ruleParts += arp::protocol::extractModbusRuleLines(
                        snapshot.cell(QStringLiteral("CFGUNITMODEL"), mRow, col));
                }
                if (!ruleParts.isEmpty()) {
                    arp::protocol::ModbusUnitModel parsed;
                    QString parseErr;
                    if (!arp::protocol::parseModbusModelText(ruleParts.join(QLatin1Char(';')),
                                                             &parsed, true, nullptr, &parseErr)) {
                        ValidationIssue modbusErr;
                        modbusErr.level = MessageLevel::Error;
                        modbusErr.ruleId = QStringLiteral("COMM.MODBUS_MODEL");
                        modbusErr.module = moduleName();
                        modbusErr.text =
                            StudioUi::tr("模板 Modbus 默认解析规则错误：%1").arg(parseErr);
                        modbusErr.pageKey = page->pageKey();
                        modbusErr.objectKey = QStringLiteral("CFGUNITMODEL#RES1");
                        out.append(modbusErr);
                    }
                }
            }
            return out;
        });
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

    /* 谐波系数、保留参数两页：只展示模板记录上的 COMPENSATE 与 RES1..RES5 十六进制预留字，不混入通讯规约解析。 */
    void addParamTabs() {
        const char *const names[] = {"harmonic", "reserve"};
        const QString titles[] = {StudioUi::tr("谐波系数"), StudioUi::tr("保留参数")};
        RecordBuffer *buffer = forms().first()->buffer();
        for (int i = 0; i < 2; ++i) {
            QWidget *page = new QWidget(this);
            QTableView *view = new arp::ui::DataTable(page);
            view->setObjectName(QStringLiteral("grid.modelParams.") + QLatin1String(names[i]));
            QStandardItemModel *model = new QStandardItemModel(page);
            view->setModel(model);
            QVBoxLayout *layout = new QVBoxLayout(page);
            const int gap = arp::ui::Metrics::gap();
            layout->setContentsMargins(gap, gap, gap, gap);
            layout->addWidget(view);
            addTab(page, titles[i]);
            m_paramModels.append(model);
            m_paramViews.append(view);
        }
        connect(buffer, &RecordBuffer::cellUpdated, this, [this](int, int) { fillParamTabs(); });
        connect(buffer, &RecordBuffer::reloaded, this, [this]() { fillParamTabs(); });
        fillParamTabs();
    }

    QString formValue(const char *column) const {
        RecordBuffer *buffer = forms().first()->buffer();
        const int c = buffer->definition()->indexOf(QLatin1String(column));
        return c < 0 || buffer->count() == 0 ? QString() : buffer->value(0, c).trimmed();
    }

    /* 谐波补偿系数：COMPENSATE 里按空白、逗号、分号分开的数，序号从 1 起（1
     * 是基波）。保留参数：RES1～RES5 是 DWORD，按十六进制写，没填的是 0。 */
    void fillParamTabs() {
        QStandardItemModel *harmonic = m_paramModels.at(0);
        harmonic->clear();
        harmonic->setHorizontalHeaderLabels(QStringList() << StudioUi::tr("谐波序号")
                                                          << StudioUi::tr("补偿系数"));
        // 首尾的分隔符会切出空串，跳过（不用 SkipEmptyParts：它在 Qt 5.14 前后换了所在的类）。
        const QStringList parts =
            formValue("COMPENSATE").split(QRegularExpression(QStringLiteral("[\\s,;，；]+")));
        int index = 0;
        for (int i = 0; i < parts.size(); ++i) {
            if (!parts.at(i).isEmpty()) {
                harmonic->appendRow(QList<QStandardItem *>()
                                    << new QStandardItem(QString::number(++index))
                                    << new QStandardItem(parts.at(i)));
            }
        }
        QStandardItemModel *reserve = m_paramModels.at(1);
        reserve->clear();
        reserve->setHorizontalHeaderLabels(QStringList()
                                           << StudioUi::tr("序号") << StudioUi::tr("列")
                                           << StudioUi::tr("数值(Hex)"));
        for (int i = 1; i <= 5; ++i) {
            const QByteArray column = QByteArray("RES") + QByteArray::number(i);
            bool ok = false;
            const qlonglong number = formValue(column.constData()).toLongLong(&ok);
            reserve->appendRow(
                QList<QStandardItem *>()
                << new QStandardItem(QString::number(i))
                << new QStandardItem(QString::fromLatin1(column))
                << new QStandardItem(QStringLiteral("0x") +
                                     QString::number(ok ? number : 0, 16).toUpper()));
        }
        for (int i = 0; i < m_paramViews.size(); ++i) {
            arp::ui::DataTable::fitColumns(m_paramViews.at(i), 4, 40);
        }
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
            StudioUi::tr("模板与 ICD 文件 (*.txt *.icd *.cid *.scd);;IEC 61850 文件 (*.icd *.cid *.scd);;模板文件 (*.txt)"));
        if (path.isEmpty()) {
            return;
        }
        QString targetIed;
        bool canceled = false;
        QString error;
        if (!chooseSclTargetIed(this, path, &targetIed, &canceled, &error)) {
            if (!canceled) {
                context()->report(MessageLevel::Error, moduleName(), error, pageKey());
            }
            return;
        }
        int pointCount = 0;
        if (!replaceUnitModelPointsFromFile(context(), m_modelId, path, &pointCount, &error, targetIed)) {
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
    QList<QStandardItemModel *> m_paramModels;
    QList<QTableView *> m_paramViews;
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
    page->setExtraCheck([](const RecordPage *p, StudioContext *ctx) {
        QVector<ValidationIssue> out;
        if (ctx == nullptr || ctx->store() == nullptr) {
            return out;
        }
        StudioStore snapshot;
        ctx->store()->buildCheckSnapshot(p->checkBuffers(), &snapshot);
        const QVector<ValidationIssue> dbIssues = validateDatabaseConfig(&snapshot);
        for (int i = 0; i < dbIssues.size(); ++i) {
            const ValidationIssue &it = dbIssues.at(i);
            if (it.pageKey == p->pageKey() ||
                it.objectKey.startsWith(QStringLiteral("CFGUNITMODEL:"))) {
                ValidationIssue local = it;
                local.pageKey = p->pageKey();
                out.append(local);
            }
        }
        return out;
    });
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

/*
 * 节点配置框（RTNODEINFO
 * 一行，站内服务器、工作站、前置机……的添加、修改；网络配置总览右键「修改…」）。项的次序照 NS3000
 * 的节点配置框（用户 2026-11-25 截图）：节点名称、节点别名、隶属厂站、节点类型、节点 IP1～3、 A/B/C
 * 网状态，下面两个勾选「远动工作站/总控/保信子站双主运行模式」「后台 SCADA
 * 主动连接该通讯节点」只对通讯类节点（isCommNodeType）有意义，别的类型灰掉、不保存。节点
 * ID、逻辑号、主备属性、双网排在最后。
 */
class StationDeviceDialog : public QDialog {
public:
    StationDeviceDialog(StudioStore *store, const QString &editingId, QWidget *parent)
        : QDialog(parent),
          m_store(store),
          m_editingId(editingId),
          m_specs(nodeParamSpecs()),
          m_doubleMain(new QCheckBox(StudioUi::tr("远动工作站/总控/保信子站双主运行模式"), this)),
          m_serverLink(new QCheckBox(StudioUi::tr("后台SCADA主动连接该通讯节点"), this)),
          m_error(new arp::ui::StatusLabel(QString(), this)) {
        setObjectName(QStringLiteral("dialog.stationDevice"));
        setWindowTitle(editingId.isEmpty() ? StudioUi::tr("添加节点") : StudioUi::tr("节点配置"));
        const int gap = arp::ui::Metrics::gap();
        QGroupBox *box = new QGroupBox(this);
        QFormLayout *form = new QFormLayout(box);
        form->setSpacing(gap);
        m_name = addLineEdit(form, StudioUi::tr("节点名称"));
        m_aliasName = addLineEdit(form, StudioUi::tr("节点别名"));
        m_site = addSiteCombo(form, StudioUi::tr("隶属厂站"));
        m_type = addSpecCombo(form, StudioUi::tr("节点类型"), "NODETYPE");
        m_ip1 = addLineEdit(form, StudioUi::tr("节点IP1"));
        m_ip2 = addLineEdit(form, StudioUi::tr("节点IP2"));
        m_ip3 = addLineEdit(form, StudioUi::tr("节点IP3"));
        m_card1 = addSpecCombo(form, StudioUi::tr("A网状态"), "CARD1YXID");
        m_card2 = addSpecCombo(form, StudioUi::tr("B网状态"), "CARD2YXID");
        m_card3 = addSpecCombo(form, StudioUi::tr("C网状态"), "CARD3YXID");
        m_nodeId = new QLineEdit(this);
        m_nodeId->setReadOnly(true);
        form->addRow(StudioUi::tr("节点ID"), m_nodeId);
        m_aliasId = addLineEdit(form, StudioUi::tr("节点逻辑号"));
        m_hostSlave = addSpecCombo(form, StudioUi::tr("主备属性"), "HOSTSLAVEPROP");
        m_doubleNet = addSpecCombo(form, StudioUi::tr("双网"), "BDOUBLENET");
        m_doubleMain->setObjectName(QStringLiteral("stationDevice.doubleMain"));
        m_serverLink->setObjectName(QStringLiteral("stationDevice.serverLink"));
        connect(m_type, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
                this, [this](int) { updateCommFlags(); });

        m_error->setWordWrap(true);
        m_error->hide();
        QDialogButtonBox *buttons = new QDialogButtonBox(this);
        buttons->addButton(StudioUi::tr("确定"), QDialogButtonBox::AcceptRole);
        buttons->addButton(StudioUi::tr("取消"), QDialogButtonBox::RejectRole);
        connect(buttons, &QDialogButtonBox::accepted, this, [this]() { onAccept(); });
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

        QWidget *body = new QWidget(this);
        QVBoxLayout *bodyLayout = new QVBoxLayout(body);
        bodyLayout->setContentsMargins(0, 0, 0, 0);
        bodyLayout->setSpacing(gap);
        bodyLayout->addWidget(box);
        bodyLayout->addWidget(m_doubleMain);
        bodyLayout->addWidget(m_serverLink);
        QScrollArea *scroll = new QScrollArea(this);
        scroll->setWidget(body);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);

        QVBoxLayout *root = new QVBoxLayout(this);
        root->setSpacing(gap);
        root->addWidget(scroll, 1);
        root->addWidget(m_error);
        root->addWidget(buttons);

        loadInitialValues();
        updateCommFlags();
        const int scrollBar = style()->pixelMetric(QStyle::PM_ScrollBarExtent);
        const QSize content = body->sizeHint();
        QSize size(content.width() + scrollBar + gap * 6,
                   content.height() + buttons->sizeHint().height() + gap * 8);
        const QScreen *screen =
            (parentWidget() != nullptr && parentWidget()->window() != nullptr &&
             parentWidget()->window()->windowHandle() != nullptr)
                ? parentWidget()->window()->windowHandle()->screen()
                : QGuiApplication::primaryScreen();
        if (screen != nullptr) {
            size = size.boundedTo(screen->availableGeometry().size() * 9 / 10);
        }
        const QWidget *host = parentWidget() != nullptr ? parentWidget()->window() : nullptr;
        if (host != nullptr && host->isVisible() && host->width() > 0 && host->height() > 0) {
            size = size.boundedTo(host->size() * 9 / 10);
        }
        resize(size);
    }

    QString nodeId() const { return m_nodeId->text().trimmed(); }

    bool commType() const { return isCommNodeType(m_type->currentData().toString()); }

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
        // 普通服务器、客户端等不写这两项（没有意义），编辑时库里原有的值不动。
        if (commType()) {
            out.insert(QStringLiteral("SERVERLINKYD"),
                       m_serverLink->isChecked() ? QStringLiteral("1") : QStringLiteral("0"));
            out.insert(QStringLiteral("DOUBLEMAINORMAINSLAVE"),
                       m_doubleMain->isChecked() ? QStringLiteral("1") : QStringLiteral("0"));
        }
        return out;
    }

private:
    void updateCommFlags() {
        m_doubleMain->setEnabled(commType());
        m_serverLink->setEnabled(commType());
    }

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
            // 双网缺省跟系统参数的网络属性（SYSINFOTABLE.NETMODE：0 单网、1 双网）。
            const QString netMode =
                m_store->rowCount(QStringLiteral("SYSINFOTABLE")) > 0
                    ? m_store->cell(QStringLiteral("SYSINFOTABLE"), 0, QStringLiteral("NETMODE"))
                          .trimmed()
                    : QString();
            selectValue(m_doubleNet, netMode.isEmpty() ? QStringLiteral("1") : netMode);
            m_serverLink->setChecked(true);
            m_doubleMain->setChecked(false);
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
        m_serverLink->setChecked(link.trimmed().isEmpty() || sameKey(link, QStringLiteral("1")));
        const QString dm = cellOf(m_store, table, m_editingId, QStringLiteral("DOUBLEMAINORMAINSLAVE"));
        m_doubleMain->setChecked(sameKey(dm, QStringLiteral("1")));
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
            if (!data.contains(spec.column)) {
                continue;
            }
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
    QCheckBox *m_doubleMain;
    QCheckBox *m_serverLink;
    arp::ui::StatusLabel *m_error;
};

/* 网络配置总览的列（NS3000 网络配置表的 12 列）：名称、别名、厂站、类型、三网 IP
 * 在表里就地改；节点ID、逻辑ID
 * 只读（逻辑号连着通讯组态），三网状态遥信要选点，这两样在右键「修改…」的节点配置框里改。 */
QVector<OverviewColumn> networkColumns(const StudioStore *store) {
    static const char *const kTitles[] = {"名称",  "节点ID",  "别名",    "逻辑ID",
                                          "厂站",  "类型",    "A网IP",   "B网IP",
                                          "C网IP", "A网状态", "B网状态", "C网状态"};
    const QStringList names = networkListColumns();
    const QStringList editable = QStringList()
                                 << QStringLiteral("NODENAME") << QStringLiteral("NODEALIANAME")
                                 << QStringLiteral("SITEID") << QStringLiteral("NODETYPE")
                                 << QStringLiteral("NODEIP1") << QStringLiteral("NODEIP2")
                                 << QStringLiteral("NODEIP3");
    const QVector<ParamSpec> specs = nodeParamSpecs();
    QVector<OverviewColumn> columns;
    for (int i = 0; i < names.size(); ++i) {
        OverviewColumn column;
        const QByteArray name = names.at(i).toLatin1();
        const ParamSpec *spec = findParamSpec(specs, name.constData());
        if (spec != nullptr) {
            column.spec = *spec;
        }
        column.spec.column = names.at(i);
        column.spec.label = StudioUi::tr(kTitles[i]);
        column.editable = editable.contains(names.at(i));
        if (names.at(i).startsWith(QLatin1String("CARD"))) {
            column.spec.kind = ParamKind::ReadOnly;
            column.display = [store](const QString &raw) { return digitalStatusText(store, raw); };
        } else if (names.at(i) == QLatin1String("SITEID")) {
            column.display = [store](const QString &raw) { return siteNameOnly(store, raw); };
        } else if (names.at(i) == QLatin1String("NODETYPE")) {
            column.display = [store](const QString &raw) { return nodeTypeName(store, raw); };
        }
        columns.append(column);
    }
    return columns;
}

/* 网络配置页（pageKey「db.network」）：全部站控层设备一张总览表，不给每台设备建页（用户 2026-11-25
 * 「网络配置应该在总览界面进行修改无需每个项创建一个界面」）。能改的列就地改；右键或双击只读的格弹节点配置框
 * 改全部项；工具条、右键添加、删除。 */
class NetworkPage : public OverviewPage {
public:
    NetworkPage(StudioContext *context, QWidget *parent)
        : OverviewPage(context,
                       new OverviewModel(context->store(), QStringLiteral("RTNODEINFO"), QString(),
                                         QString(), networkColumns(context->store()), nullptr),
                       QStringLiteral("grid.RTNODEINFO"), StudioUi::tr("网络配置"),
                       QStringLiteral("toolbar.network"), parent),
          m_addAction(nullptr),
          m_editAction(nullptr),
          m_removeAction(nullptr) {
        setObjectName(QStringLiteral("page.db.network"));
        m_addAction =
            toolBar()->addCommand(StudioUi::tr("添加站控层设备"), arp::ui::IconKind::AddRow);
        m_editAction =
            toolBar()->addCommand(StudioUi::tr("修改…"), arp::ui::IconKind::RecordDetail);
        m_removeAction =
            toolBar()->addCommand(StudioUi::tr("删除站控层设备"), arp::ui::IconKind::RemoveRow);
        connect(m_addAction, &QAction::triggered, this, [this]() { onAdd(); });
        connect(m_editAction, &QAction::triggered, this, [this]() { onEdit(); });
        connect(m_removeAction, &QAction::triggered, this, [this]() { onRemove(); });
        updateActions();
    }

    QString pageKey() const override { return QStringLiteral("db.network"); }
    QString pageTitle() const override { return StudioUi::tr("网络配置"); }

    bool supportsEdit(EditAction action) const override {
        if (!isEditable()) {
            return false;
        }
        return action == EditAction::New ||
               (action == EditAction::Delete && !selectedKey().isEmpty());
    }

    void triggerEdit(EditAction action) override {
        if (action == EditAction::New) {
            onAdd();
        } else if (action == EditAction::Delete) {
            onRemove();
        }
    }

    QString statusHint() const override {
        return StudioUi::tr("共 %1 台站控层设备").arg(model()->rowCount());
    }

protected:
    void updateActions() override {
        const bool editable = isEditable();
        const bool hasRow = !selectedKey().isEmpty();
        m_addAction->setEnabled(editable);
        m_editAction->setEnabled(editable && hasRow);
        m_removeAction->setEnabled(editable && hasRow);
        OverviewPage::updateActions();
    }

    void fillMenu(QMenu *menu) override {
        const bool editable = isEditable();
        const bool hasRow = !selectedKey().isEmpty();
        QAction *editAct = menu->addAction(StudioUi::tr("修改…"), [this]() { onEdit(); });
        menu->addSeparator();
        QAction *addAct = menu->addAction(StudioUi::tr("添加站控层设备"), [this]() { onAdd(); });
        QAction *delAct = menu->addAction(StudioUi::tr("删除站控层设备"), [this]() { onRemove(); });
        editAct->setEnabled(editable && hasRow);
        addAct->setEnabled(editable);
        delAct->setEnabled(editable && hasRow);
    }

    void activateRow(const QString &) override { onEdit(); }

private:
    void onAdd() {
        QString createdId;
        if (isEditable() && !unsavedEdits(pageTitle()) &&
            addStationDevice(context(), this, &createdId) && !createdId.isEmpty()) {
            selectKey(createdId);
        }
    }

    void onEdit() {
        const QString id = selectedKey();
        if (isEditable() && !id.isEmpty() && !unsavedEdits(pageTitle())) {
            editStationDevice(context(), id, this);
        }
    }

    void onRemove() {
        const QString id = selectedKey();
        if (isEditable() && !id.isEmpty() && !unsavedEdits(pageTitle())) {
            removeStationDevice(context(), id, this);
        }
    }

    QAction *m_addAction;
    QAction *m_editAction;
    QAction *m_removeAction;
};

ConfigPage *createNetworkPage(const QString &key, StudioContext *context, QWidget *parent) {
    if (key != QLatin1String("db.network")) {
        return nullptr;
    }
    return new NetworkPage(context, parent);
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

StudioStore::IcdModelData toStoreIcdModelData(const IcdUnitModel &icd) {
    StudioStore::IcdModelData out;
    out.rawBytes = icd.rawBytes;
    out.logicalDevices = icd.logicalDevices;
    out.rcbs = icd.rcbs;
    out.sgcbs = icd.sgcbs;
    out.gocbs = icd.gocbs;
    out.points = icd.points;
    return out;
}

/* 某张表里（filterColumn 为空时整张表，否则只看 filterColumn 等于 filterValue 的行）有没有叫 name
 * 的。 */
bool nameTaken(const StudioStore *store, const QString &table, const QString &nameColumn,
               const QString &filterColumn, const QString &filterValue, const QString &name) {
    for (int r = 0; r < store->rowCount(table); ++r) {
        if (!filterColumn.isEmpty() && !sameKey(store->cell(table, r, filterColumn), filterValue)) {
            continue;
        }
        if (store->cell(table, r, nameColumn).trimmed() == name) {
            return true;
        }
    }
    return false;
}

/* 新建一条记录（厂站、间隔）：主键按库里的规则取一个新号，其余列取 values。成功时 *id 是新号。 */
bool insertRecord(StudioContext *context, const QString &table,
                  const QHash<QString, QString> &values, QString *id) {
    StudioStore *store = context->store();
    const TableDef *def = findTable(table);
    RecordRow row = store->blankRow(table);
    *id = store->suggestId(table);
    row[def->indexOf(def->primaryKey)] = *id;
    for (QHash<QString, QString>::const_iterator it = values.constBegin(); it != values.constEnd();
         ++it) {
        const int column = def->indexOf(it.key());
        if (column >= 0) {
            row[column] = it.value();
        }
    }
    QString error;
    if (!store->insertRow(table, row, &error)) {
        context->report(MessageLevel::Error, moduleName(), error);
        return false;
    }
    return true;
}

/* 对话框里出错的那一行：告警色、可换行，平时藏着。 */
arp::ui::StatusLabel *dialogErrorLabel(const QString &name, QWidget *parent) {
    arp::ui::StatusLabel *label = new arp::ui::StatusLabel(QString(), parent);
    label->setObjectName(name);
    label->setTone(arp::ui::StatusTone::Alarm);
    label->setWordWrap(true);
    label->hide();
    return label;
}

/* 新建厂站、间隔用的名称对话框：名称为空时「确定」不能点；按「确定」先查重名，
 * 有问题就在框里写出原因、不关对话框（填好的名称不丢）。 */
class NameDialog : public QDialog {
public:
    NameDialog(const QString &title, const QString &label,
               const std::function<QString(const QString &)> &problemOf, QWidget *parent)
        : QDialog(parent),
          m_name(new QLineEdit(this)),
          m_error(dialogErrorLabel(QStringLiteral("nameDialog.error"), this)),
          m_ok(nullptr),
          m_problemOf(problemOf) {
        setWindowTitle(title);
        setObjectName(QStringLiteral("nameDialog"));
        m_name->setObjectName(QStringLiteral("nameDialog.name"));
        QFormLayout *form = new QFormLayout;
        form->addRow(label, m_name);
        QDialogButtonBox *buttons = new QDialogButtonBox(this);
        m_ok = buttons->addButton(StudioUi::tr("确定"), QDialogButtonBox::AcceptRole);
        buttons->addButton(StudioUi::tr("取消"), QDialogButtonBox::RejectRole);
        m_ok->setEnabled(false);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(m_name, &QLineEdit::textChanged, this, [this]() {
            m_ok->setEnabled(!name().isEmpty());
            m_error->hide();
        });
        QVBoxLayout *root = new QVBoxLayout(this);
        root->setSpacing(arp::ui::Metrics::gap() * 2);
        root->addLayout(form);
        root->addWidget(m_error);
        root->addWidget(buttons);
    }

    QString name() const { return m_name->text().trimmed(); }

    void accept() override {
        if (name().isEmpty()) {
            return;
        }
        const QString problem = m_problemOf ? m_problemOf(name()) : QString();
        if (!problem.isEmpty()) {
            m_error->setText(problem);
            m_error->show();
            m_name->setFocus();
            m_name->selectAll();
            return;
        }
        QDialog::accept();
    }

private:
    QLineEdit *m_name;
    arp::ui::StatusLabel *m_error;
    QPushButton *m_ok;
    std::function<QString(const QString &)> m_problemOf;
};

/* 新建装置对话框：名称、所在间隔、模板、是否马上按模板生成全部点（不勾时之后在装置页里按需「信号导入…」）；
 * 选了模板时预览要生成的点数。名称为空时「确定」不能点，本厂站里重名时在框里写出原因、不关对话框（选好的
 * 间隔和模板不丢）。 */
class NewUnitDialog : public QDialog {
public:
    NewUnitDialog(StudioContext *context, const QString &siteId, const QString &bayId,
                  QWidget *parent)
        : QDialog(parent),
          m_context(context),
          m_store(context->store()),
          m_siteId(siteId),
          m_name(new QLineEdit(this)),
          m_bay(new QComboBox(this)),
          m_model(new QComboBox(this)),
          m_generate(new QCheckBox(StudioUi::tr("马上按模板生成全部点"), this)),
          m_preview(new QLabel(this)),
          m_error(dialogErrorLabel(QStringLiteral("newUnit.error"), this)),
          m_ok(nullptr) {
        StudioStore *store = m_store;
        setWindowTitle(StudioUi::tr("新建装置"));
        setObjectName(QStringLiteral("newUnitDialog"));
        m_name->setObjectName(QStringLiteral("newUnit.name"));
        m_bay->setObjectName(QStringLiteral("newUnit.bay"));
        m_model->setObjectName(QStringLiteral("newUnit.model"));
        m_generate->setObjectName(QStringLiteral("newUnit.generate"));
        m_generate->setChecked(true);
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
        fillModels(QString());
        m_preview->setWordWrap(true);
        // 就地导入模型文件或点表：导入成模板（立即入库）并选中，不用先退出去导模板。
        QPushButton *import = new QPushButton(StudioUi::tr("导入模型文件/点表…"), this);
        import->setObjectName(QStringLiteral("newUnit.import"));
        connect(import, &QPushButton::clicked, this, [this]() { importModel(); });
        QHBoxLayout *modelRow = new QHBoxLayout;
        modelRow->addWidget(m_model, 1);
        modelRow->addWidget(import);
        QFormLayout *form = new QFormLayout;
        form->addRow(StudioUi::tr("装置名称"), m_name);
        form->addRow(StudioUi::tr("所在间隔"), m_bay);
        form->addRow(StudioUi::tr("二次设备模板"), modelRow);
        form->addRow(QString(), m_generate);
        form->addRow(StudioUi::tr("生成点表"), m_preview);
        QDialogButtonBox *buttons = new QDialogButtonBox(this);
        m_ok = buttons->addButton(StudioUi::tr("确定"), QDialogButtonBox::AcceptRole);
        buttons->addButton(StudioUi::tr("取消"), QDialogButtonBox::RejectRole);
        m_ok->setEnabled(false);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(m_name, &QLineEdit::textChanged, this, [this]() {
            m_ok->setEnabled(!unitName().isEmpty());
            m_error->hide();
        });
        QVBoxLayout *root = new QVBoxLayout(this);
        root->setSpacing(arp::ui::Metrics::gap() * 2);
        root->addLayout(form);
        root->addWidget(m_error);
        root->addWidget(buttons);
        connect(m_model, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
                [this](int) { refreshPreview(); });
        connect(m_bay, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
                [this](int) { refreshPreview(); });
        connect(m_name, &QLineEdit::textChanged, this, [this]() { refreshPreview(); });
        connect(m_generate, &QCheckBox::toggled, this, [this]() { refreshPreview(); });
        refreshPreview();
    }

    QString unitName() const { return m_name->text().trimmed(); }
    QString bayId() const { return m_bay->currentData().toString(); }
    QString modelId() const { return m_model->currentData().toString(); }
    bool generate() const { return m_generate->isChecked(); }

    void accept() override {
        const QString name = unitName();
        if (name.isEmpty()) {
            return;
        }
        if (nameTaken(m_store, QStringLiteral("RTUNITINFO"), QStringLiteral("UNITNAME"),
                      QStringLiteral("SITEID"), m_siteId, name)) {
            m_error->setText(StudioUi::tr("本厂站已经有叫「%1」的装置，换一个名称").arg(name));
            m_error->show();
            m_name->setFocus();
            m_name->selectAll();
            return;
        }
        QDialog::accept();
    }

private:
    void fillModels(const QString &select) {
        const QSignalBlocker blocker(m_model);
        m_model->clear();
        m_model->addItem(StudioUi::tr("不用模板"), QString());
        for (int r = 0; r < m_store->rowCount(QStringLiteral("CFGUNITMODEL")); ++r) {
            const QString id =
                m_store->cell(QStringLiteral("CFGUNITMODEL"), r, QStringLiteral("UNITMODELID"));
            m_model->addItem(recordCaption(m_store, QStringLiteral("CFGUNITMODEL"), id,
                                           QStringLiteral("UNITMODELNAME")),
                             id);
            if (sameKey(id, select)) {
                m_model->setCurrentIndex(m_model->count() - 1);
            }
        }
    }

    void importModel() {
        const QString path = QFileDialog::getOpenFileName(
            this, StudioUi::tr("导入模型文件/点表"), QString(),
            StudioUi::tr("模板与 ICD 文件 (*.txt *.icd *.cid *.scd);;IEC 61850 文件 (*.icd "
                         "*.cid *.scd);;模板文件 (*.txt)"));
        if (path.isEmpty()) {
            return;
        }
        QString targetIed;
        bool canceled = false;
        QString error;
        if (!chooseSclTargetIed(this, path, &targetIed, &canceled, &error)) {
            if (!canceled) {
                m_error->setText(error);
                m_error->show();
            }
            return;
        }
        QString id;
        if (!importUnitModel(m_context, path, &id, &error, targetIed)) {
            m_error->setText(error);
            m_error->show();
            return;
        }
        fillModels(id);
        refreshPreview();
    }

    void refreshPreview() {
        m_points.clear();
        const QString id = modelId();
        m_generate->setEnabled(!id.isEmpty());
        if (id.isEmpty()) {
            m_preview->setText(StudioUi::tr("不用模板，不生成点。"));
            return;
        }
        if (!generate()) {
            m_preview->setText(StudioUi::tr("先不生成点，之后在装置页里按需「信号导入…」。"));
            return;
        }
        const int row =
            m_store->findRow(QStringLiteral("CFGUNITMODEL"), QStringLiteral("UNITMODELID"), id);
        QString error;
        if (!m_store->loadModelPoints(
                m_store->cell(QStringLiteral("CFGUNITMODEL"), row, QStringLiteral("UNITMODELNAME")),
                &m_points, &error)) {
            m_preview->setText(error);
            return;
        }
        QHash<QString, QString> unit;
        unit.insert(QStringLiteral("UNITNAME"), unitName());
        unit.insert(QStringLiteral("BAYID"), bayId());
        const QList<GeneratedPoints> generated = generateUnitPoints(m_store, m_points, unit);
        QStringList parts;
        QString first;
        for (int i = 0; i < generated.size(); ++i) {
            parts.append(StudioUi::tr("%1 %2 个")
                             .arg(tableLabel(generated.at(i).table))
                             .arg(generated.at(i).rows.size()));
            const TableDef *def = findTable(generated.at(i).table);
            if (first.isEmpty() && def != nullptr && !generated.at(i).rows.isEmpty()) {
                const char *nameColumn =
                    generated.at(i).table == QLatin1String("RTANALOG")    ? "YCSIGNALNAME"
                    : generated.at(i).table == QLatin1String("RTDIGITAL") ? "YXSIGNALNAME"
                    : generated.at(i).table == QLatin1String("RTCONTROL") ? "CTRLSIGNALNAME"
                    : generated.at(i).table == QLatin1String("RTPOWER")   ? "YMSIGNALNAME"
                                                                          : "YSSIGNALNAME";
                first = generated.at(i).rows.first().value(def->indexOf(QLatin1String(nameColumn)));
            }
        }
        // 点描述带前缀：属于间隔时是间隔名，不属于间隔的公用装置是装置名。
        const QString prefix = unitPointPrefix(m_store, unit);
        m_preview->setText(parts.isEmpty()
                               ? StudioUi::tr("模板点表是空的，不生成点。")
                               : StudioUi::tr("%1。点描述前缀：%2，第一个点：%3")
                                     .arg(parts.join(StudioUi::tr("，")), prefix, first));
    }

    StudioContext *m_context;
    StudioStore *m_store;
    QString m_siteId;
    QLineEdit *m_name;
    QComboBox *m_bay;
    QComboBox *m_model;
    QCheckBox *m_generate;
    QLabel *m_preview;
    arp::ui::StatusLabel *m_error;
    QPushButton *m_ok;
    QVector<RecordRow> m_points;
};

const int kUnitSortRole = Qt::UserRole + 1;

/* 装置清单的表格模型（RTUNITINFO，一个厂站的全部装置）：按 NS3000 顺序的 24
 * 列，翻译节点、模板、间隔、规约与通道遥信。排序按
 * kUnitSortRole：编号、端口、地址按数，其余按显示的文字。
 * 数据在一份 RecordBuffer
 * 副本里：二次设备配置总览可以就地改（unitListEditableColumns），改动经撤销栈，
 * 保存时写库。 */
class UnitListModel : public QAbstractTableModel {
public:
    UnitListModel(StudioStore *store, const QString &siteId, QObject *parent)
        : QAbstractTableModel(parent),
          m_store(store),
          m_siteId(siteId),
          m_columns(unitListColumns()),
          m_buffer(new RecordBuffer(store, QStringLiteral("RTUNITINFO"), QStringLiteral("SITEID"),
                                    siteId, this)),
          m_undo(nullptr),
          m_editable(false) {
        connect(m_buffer, &RecordBuffer::cellUpdated, this, [this](int line, int) {
            if (line >= 0 && line < rowCount()) {
                emit dataChanged(index(line, 0), index(line, columnCount() - 1));
            }
        });
    }

    /* 库里有变化时重读；表格里还有没保存的修改时不重读（保存后再跟上）。 */
    void reload() {
        if (m_buffer->isModified()) {
            return;
        }
        beginResetModel();
        m_buffer->reload();
        endResetModel();
    }

    RecordBuffer *buffer() const { return m_buffer; }

    /* 就地编辑的撤销栈：给了才能编辑（二次设备配置总览）。 */
    void setUndoStack(QUndoStack *undo) { m_undo = undo; }

    void setEditable(bool editable) {
        m_editable = editable;
        if (rowCount() > 0) {
            emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
        }
    }

    QString columnName(int section) const { return m_columns.value(section); }

    QString rawAt(int row, const QString &column) const {
        const TableDef *def = m_buffer->definition();
        const int c = def == nullptr ? -1 : def->indexOf(column);
        if (row < 0 || row >= m_buffer->count() || c < 0) {
            return QString();
        }
        return m_buffer->value(row, c);
    }

    QString unitIdAt(int row) const { return rawAt(row, QStringLiteral("UNITID")); }

    int rowOfUnit(const QString &unitId) const {
        for (int i = 0; i < m_buffer->count(); ++i) {
            if (sameKey(unitIdAt(i), unitId)) {
                return i;
            }
        }
        return -1;
    }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override {
        return parent.isValid() ? 0 : m_buffer->count();
    }

    int columnCount(const QModelIndex &parent = QModelIndex()) const override {
        return parent.isValid() ? 0 : m_columns.size();
    }

    Qt::ItemFlags flags(const QModelIndex &index) const override {
        if (!index.isValid()) {
            return Qt::NoItemFlags;
        }
        Qt::ItemFlags result = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
        if (m_editable && m_undo != nullptr &&
            unitListEditableColumns().contains(m_columns.value(index.column()))) {
            result |= Qt::ItemIsEditable;
        }
        return result;
    }

    bool setData(const QModelIndex &index, const QVariant &value, int role) override {
        if (!index.isValid() || role != Qt::EditRole || !(flags(index) & Qt::ItemIsEditable)) {
            return false;
        }
        const int c = m_buffer->definition()->indexOf(m_columns.at(index.column()));
        const QString text = value.toString().trimmed();
        if (text == m_buffer->value(index.row(), c)) {
            return false;
        }
        m_undo->push(RecordBuffer::makeSetCell(m_buffer, index.row(), c, text));
        return true;
    }

    QVariant data(const QModelIndex &index, int role) const override {
        if (!index.isValid() || index.row() < 0 || index.row() >= rowCount() ||
            index.column() < 0 || index.column() >= m_columns.size()) {
            return QVariant();
        }
        const QString column = m_columns.at(index.column());
        const QString raw = rawAt(index.row(), column);
        if (role == Qt::DisplayRole) {
            return displayOf(column, raw);
        }
        if (role == Qt::EditRole) {
            return raw;
        }
        if (role == kUnitSortRole) {
            if (numeric(column)) {
                bool ok = false;
                const qlonglong value = raw.trimmed().toLongLong(&ok);
                return ok ? value : std::numeric_limits<qlonglong>::min();
            }
            return displayOf(column, raw);
        }
        if (role == Qt::TextAlignmentRole && numeric(column)) {
            return int(Qt::AlignRight | Qt::AlignVCenter);
        }
        return QVariant();
    }

    /* 就地编辑时下拉的列：AB网互为备用（否 / 是）、通讯规约（规约目录）、录波文件调取方式。其余列是
     * 文本框。 */
    QVector<ParamChoice> choicesAt(int section) const {
        QVector<ParamChoice> choices;
        const QString column = m_columns.value(section);
        if (column == QLatin1String("GETWAVEWAY")) {
            return waveWays();
        }
        if (column == QLatin1String("DOUBLENET")) {
            choices.append(ParamChoice{QStringLiteral("0"), StudioUi::tr("否")});
            choices.append(ParamChoice{QStringLiteral("1"), StudioUi::tr("是")});
        } else if (column == QLatin1String("PROTOCOL")) {
            choices.append(ParamChoice{QStringLiteral("0"), StudioUi::tr("未配置")});
            const QString table = QStringLiteral("PROTOCOLS");
            for (int r = 0; r < m_store->rowCount(table); ++r) {
                const QString id = m_store->cell(table, r, QStringLiteral("PROTOCOLID"));
                choices.append(ParamChoice{id, protocolNameOnly(m_store, id)});
            }
        }
        return choices;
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
            "单元名称", "单元ID",   "所属间隔", "单元模板",     "IEDName",
            "逻辑节点", "通讯规约", "通讯地址", "AB网互为备用", "A网IP",
            "A网端口",  "B网IP",    "B网端口"};
        return StudioUi::tr(kTitles[section]);
    }

private:
    /* RTUNITINFO.GETWAVEWAY（缺省 -1）：NS3000 装置表的「录波文件调取方式」三项，取值按缺省 -1 是
     * 「未配置」推断（README「推断」）。 */
    static QVector<ParamChoice> waveWays() {
        QVector<ParamChoice> choices;
        choices.append(ParamChoice{QStringLiteral("-1"), StudioUi::tr("未配置")});
        choices.append(ParamChoice{QStringLiteral("0"), StudioUi::tr("按照时间段调取")});
        choices.append(ParamChoice{QStringLiteral("1"), StudioUi::tr("按照目录调取")});
        return choices;
    }

    static bool numeric(const QString &column) {
        return column == QLatin1String("UNITID") || column == QLatin1String("UNITLOGICID") ||
               column == QLatin1String("PORTA") || column == QLatin1String("PORTB") ||
               column == QLatin1String("PORTC") || column == QLatin1String("COMMADDR");
    }

    QString displayOf(const QString &column, const QString &raw) const {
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
        if (column == QLatin1String("GETWAVEWAY")) {
            const QVector<ParamChoice> ways = waveWays();
            for (int i = 0; i < ways.size(); ++i) {
                if (sameKey(ways.at(i).value,
                            raw.trimmed().isEmpty() ? QStringLiteral("-1") : raw)) {
                    return ways.at(i).text;
                }
            }
            return raw;
        }
        if (column == QLatin1String("AYXID") || column == QLatin1String("BYXID") ||
            column == QLatin1String("CYXID") || column == QLatin1String("ACHANNELUSINGYXID") ||
            column == QLatin1String("BCHANNELUSINGYXID") ||
            column == QLatin1String("CCHANNELUSINGYXID")) {
            return digitalStatusText(m_store, raw);
        }
        return raw;
    }

    StudioStore *m_store;
    QString m_siteId;
    QStringList m_columns;
    RecordBuffer *m_buffer;
    QUndoStack *m_undo;
    bool m_editable;
};

/* 装置清单的筛选：搜索字按名称、IED 名、IP
 * 找（不分大小写）；可以只看一个间隔（间隔为空表示不属于间隔）。 */
class UnitFilterProxy : public QSortFilterProxyModel {
public:
    UnitFilterProxy(UnitListModel *model, QObject *parent)
        : QSortFilterProxyModel(parent), m_model(model), m_bayFiltered(false) {
        setSourceModel(model);
        setSortRole(kUnitSortRole);
        setSortLocaleAware(true);
    }

    void setNeedle(const QString &needle) {
        m_needle = needle.trimmed();
        invalidateFilter();
    }

    void setBay(bool filtered, const QString &bayId) {
        m_bayFiltered = filtered;
        m_bay = bayId.trimmed();
        invalidateFilter();
    }

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &) const override {
        if (m_bayFiltered) {
            const QString bay = m_model->rawAt(sourceRow, QStringLiteral("BAYID")).trimmed();
            const bool none = bay.isEmpty() || bay == QLatin1String("0");
            if (m_bay.isEmpty() ? !none : !sameKey(bay, m_bay)) {
                return false;
            }
        }
        if (m_needle.isEmpty()) {
            return true;
        }
        static const char *const kColumns[] = {"UNITNAME", "IEDNAME", "IPA", "IPB", "IPC"};
        for (size_t i = 0; i < sizeof(kColumns) / sizeof(kColumns[0]); ++i) {
            if (m_model->rawAt(sourceRow, QLatin1String(kColumns[i]))
                    .contains(m_needle, Qt::CaseInsensitive)) {
                return true;
            }
        }
        return false;
    }

private:
    UnitListModel *m_model;
    QString m_needle;
    bool m_bayFiltered;
    QString m_bay;
};

/*
 * 一个厂站的装置清单（二次设备配置总览）。表头点击排序（打开时按库里的次序），搜索框按名称、IED
 * 名、IP 筛选，另可按「所属间隔」筛选。双击打开装置页。经 enableEditing 可以 Ctrl/Shift
 * 多选、就地改几列（双击能改的格是编辑，其余格打开装置页）。
 * 增删走和导航树相同的新建装置（选模板生成点表）、删除装置（连同点表），不在表格里直接加删行。
 */
class UnitListView : public QWidget {
public:
    struct Options {
        QString viewName;        // 表格的 objectName
        bool bayFilter = false;  // 显示「所属间隔」筛选
        bool buttons = false;    // 表格上方带「新建装置…」「打开装置页」「删除装置」
    };

    UnitListView(StudioContext *context, const QString &siteId, const Options &options,
                 QWidget *parent)
        : QWidget(parent),
          m_context(context),
          m_siteId(siteId),
          m_options(options),
          m_model(new UnitListModel(context->store(), siteId, this)),
          m_proxy(new UnitFilterProxy(m_model, this)),
          m_view(new arp::ui::DataTable(this)),
          m_search(new QLineEdit(this)),
          m_bay(nullptr),
          m_add(nullptr),
          m_open(nullptr),
          m_remove(nullptr) {
        setObjectName(options.viewName + QStringLiteral(".list"));
        m_view->setObjectName(options.viewName);
        m_view->setModel(m_proxy);
        m_view->verticalHeader()->setVisible(true);
        m_view->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
        m_view->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
        m_view->setSortingEnabled(true);
        m_view->setContextMenuPolicy(Qt::CustomContextMenu);
        m_search->setObjectName(options.viewName + QStringLiteral(".search"));
        m_search->setPlaceholderText(StudioUi::tr("按名称、IED 名或 IP 筛选"));
        m_search->setClearButtonEnabled(true);

        const int gap = arp::ui::Metrics::gap();
        QHBoxLayout *top = new QHBoxLayout;
        top->setSpacing(gap);
        top->addWidget(m_search, 1);
        if (options.bayFilter) {
            m_bay = new QComboBox(this);
            m_bay->setObjectName(options.viewName + QStringLiteral(".bay"));
            top->addWidget(new QLabel(StudioUi::tr("所属间隔"), this));
            top->addWidget(m_bay);
            fillBays();
            connect(m_bay, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
                    this, [this](int) { applyBay(); });
        }
        if (options.buttons) {
            m_add = new QPushButton(StudioUi::tr("新建装置…"), this);
            m_open = new QPushButton(StudioUi::tr("打开装置页"), this);
            m_remove = new QPushButton(StudioUi::tr("删除装置"), this);
            m_add->setObjectName(options.viewName + QStringLiteral(".add"));
            m_open->setObjectName(options.viewName + QStringLiteral(".open"));
            m_remove->setObjectName(options.viewName + QStringLiteral(".remove"));
            top->addWidget(m_add);
            top->addWidget(m_open);
            top->addWidget(m_remove);
            connect(m_add, &QPushButton::clicked, this, [this]() { add(); });
            connect(m_open, &QPushButton::clicked, this, [this]() { open(); });
            connect(m_remove, &QPushButton::clicked, this, [this]() { remove(); });
        }
        QVBoxLayout *root = new QVBoxLayout(this);
        root->setContentsMargins(gap, gap, gap, gap);
        root->setSpacing(gap);
        root->addLayout(top);
        root->addWidget(m_view, 1);

        connect(m_search, &QLineEdit::textChanged, this, [this](const QString &text) {
            m_proxy->setNeedle(text);
            changed();
        });
        connect(m_view, &QTableView::doubleClicked, this, [this](const QModelIndex &index) {
            if (m_proxy->flags(index) & Qt::ItemIsEditable) {
                return;
            }
            // 双击的那一行（不一定是当前行）。
            const QModelIndex source = m_proxy->mapToSource(index);
            const QString id = source.isValid() ? m_model->unitIdAt(source.row()) : QString();
            if (!id.isEmpty()) {
                m_context->requestOpen(QStringLiteral("db.unit:") + id);
            }
        });
        connect(m_view, &QWidget::customContextMenuRequested, this,
                [this](const QPoint &pos) { showMenu(pos); });
        connect(m_view->selectionModel(), &QItemSelectionModel::currentChanged, this,
                [this]() { changed(); });
        connect(context->store(), &StudioStore::changed, this, [this]() { reload(); });
        connect(context, &StudioContext::sessionChanged, this, [this]() { updateButtons(); });
        arp::ui::DataTable::fitColumns(m_view, 4, 28);
        updateButtons();
    }

    QTableView *view() const { return m_view; }
    UnitListModel *model() const { return m_model; }
    int totalCount() const { return m_model->rowCount(); }
    int visibleCount() const { return m_proxy->rowCount(); }
    void setOnChanged(const std::function<void()> &onChanged) { m_onChanged = onChanged; }

    /* 二次设备配置总览用：可以 Ctrl/Shift 多选格子，能改的列（unitListEditableColumns）按
     * F2、直接输入或双击就地改，选中的同一列一起改；改动进 undo，由页保存。 */
    void enableEditing(QUndoStack *undo) {
        m_model->setUndoStack(undo);
        m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
        m_view->setSelectionBehavior(QAbstractItemView::SelectItems);
        UnitListModel *model = m_model;
        m_view->setItemDelegate(new OverviewDelegate(
            [model](const QModelIndex &index) { return model->choicesAt(index.column()); },
            OverviewDelegate::SingleCell(), m_view, undo, this));
        m_view->setEditTriggers(QAbstractItemView::DoubleClicked |
                                QAbstractItemView::EditKeyPressed |
                                QAbstractItemView::AnyKeyPressed);
    }

    QString selectedUnitId() const {
        const QModelIndex current = m_proxy->mapToSource(m_view->currentIndex());
        return current.isValid() ? m_model->unitIdAt(current.row()) : QString();
    }

    void selectUnit(const QString &unitId) {
        const int row = m_model->rowOfUnit(unitId);
        const QModelIndex index =
            row < 0 ? QModelIndex() : m_proxy->mapFromSource(m_model->index(row, 0));
        if (index.isValid()) {
            m_view->setCurrentIndex(index);
            m_view->scrollTo(index);
        }
    }

    void add() {
        if (!m_context->canEdit() || unsavedEdits()) {
            return;
        }
        QString createdId;
        if (createSiteUnit(m_context, m_siteId, bayForNew(), this, &createdId) &&
            !createdId.isEmpty()) {
            selectUnit(createdId);
        }
    }

    void open() {
        const QString id = selectedUnitId();
        if (!id.isEmpty()) {
            m_context->requestOpen(QStringLiteral("db.unit:") + id);
        }
    }

    void remove() {
        const QString id = selectedUnitId();
        if (m_context->canEdit() && !id.isEmpty() && !unsavedEdits()) {
            removeSiteUnit(m_context, id, this);
        }
    }

    void importSignals() {
        const QString id = selectedUnitId();
        if (m_context->canEdit() && !id.isEmpty() && !unsavedEdits()) {
            importUnitSignals(m_context, id, this);
        }
    }

    void addEquip() {
        const QString id = selectedUnitId();
        if (m_context->canEdit() && !id.isEmpty() && !unsavedEdits()) {
            addUnitEquip(m_context, id, this);
        }
    }

private:
    /* 表格里还有没保存的就地修改时先不新建、删除装置：新建、删除直接写库，之后再保存这份副本会和库对不上。
     */
    bool unsavedEdits() {
        if (!m_model->buffer()->isModified()) {
            return false;
        }
        QMessageBox::information(
            this, StudioUi::tr("二次设备配置"),
            StudioUi::tr("表格里还有没保存的修改。先保存或撤销，再新建、删除装置。"));
        return true;
    }

    /* 新建装置预选的间隔：正在筛选的间隔（没筛选时不预选）。 */
    QString bayForNew() const {
        if (m_bay != nullptr && m_bay->currentData().toString() != QLatin1String("*")) {
            return m_bay->currentData().toString();
        }
        return QString();
    }

    void fillBays() {
        const QString keep = m_bay->currentData().toString();
        const QSignalBlocker blocker(m_bay);
        m_bay->clear();
        m_bay->addItem(StudioUi::tr("全部间隔"), QStringLiteral("*"));
        m_bay->addItem(StudioUi::tr("不属于间隔"), QString());
        StudioStore *store = m_context->store();
        for (int r = 0; r < store->rowCount(QStringLiteral("CFGBAY")); ++r) {
            if (!sameKey(store->cell(QStringLiteral("CFGBAY"), r, QStringLiteral("SITEID")),
                         m_siteId)) {
                continue;
            }
            const QString id = store->cell(QStringLiteral("CFGBAY"), r, QStringLiteral("BAYID"));
            m_bay->addItem(
                recordCaption(store, QStringLiteral("CFGBAY"), id, QStringLiteral("BAYNAME")), id);
        }
        const int index = keep.isNull() ? 0 : m_bay->findData(keep);
        m_bay->setCurrentIndex(index < 0 ? 0 : index);
    }

    void applyBay() {
        const QString value = m_bay->currentData().toString();
        m_proxy->setBay(value != QLatin1String("*"), value);
        changed();
    }

    void reload() {
        const QString keep = selectedUnitId();
        m_model->reload();
        if (m_bay != nullptr) {
            fillBays();
            applyBay();
        }
        if (!keep.isEmpty()) {
            selectUnit(keep);
        }
        changed();
    }

    void changed() {
        arp::ui::DataTable::fitColumns(m_view, 4, 28);
        updateButtons();
        if (m_onChanged) {
            m_onChanged();
        }
    }

    void updateButtons() {
        const bool editable = m_context->canEdit();
        const bool hasRow = !selectedUnitId().isEmpty();
        if (m_add != nullptr) {
            m_add->setEnabled(editable);
            m_open->setEnabled(hasRow);
            m_remove->setEnabled(editable && hasRow);
        }
    }

    void showMenu(const QPoint &pos) {
        const QModelIndex hit = m_view->indexAt(pos);
        // 点在已选中的格上时不改选中（Ctrl/Shift 多选后右键不打散）。
        if (hit.isValid() && !m_view->selectionModel()->isSelected(hit)) {
            m_view->setCurrentIndex(hit);
        }
        const QString id = selectedUnitId();
        const bool editable = m_context->canEdit();
        QMenu menu(this);
        if (!id.isEmpty()) {
            menu.addAction(StudioUi::tr("打开装置页"), [this]() { open(); });
            QAction *importAct =
                menu.addAction(StudioUi::tr("五遥信号导入…"), [this]() { importSignals(); });
            QAction *equipAct =
                menu.addAction(StudioUi::tr("添加一次设备…"), [this]() { addEquip(); });
            importAct->setEnabled(editable);
            equipAct->setEnabled(editable);
            menu.addSeparator();
        }
        QAction *addAct = menu.addAction(StudioUi::tr("新建装置…"), [this]() { add(); });
        QAction *delAct =
            menu.addAction(StudioUi::tr("删除装置和它的点表"), [this]() { remove(); });
        addAct->setEnabled(editable);
        delAct->setEnabled(editable && !id.isEmpty());
        menu.exec(m_view->viewport()->mapToGlobal(pos));
    }

    StudioContext *m_context;
    QString m_siteId;
    Options m_options;
    UnitListModel *m_model;
    UnitFilterProxy *m_proxy;
    QTableView *m_view;
    QLineEdit *m_search;
    QComboBox *m_bay;
    QPushButton *m_add;
    QPushButton *m_open;
    QPushButton *m_remove;
    std::function<void()> m_onChanged;
};

/* 二次设备配置总览页（pageKey「db.units:<SITEID>」）：展示该厂站全部装置，支持工具条、右键、排序筛选和
 * 双击打开装置页。几列通讯参数可以 Ctrl/Shift 多选后成批就地改（用户
 * 2026-11-25「二次设备配置内为何不采用 ctrl shift
 * 快捷键方式修改选中列」），和别的组态页一样进撤销栈、保存时一个事务写库。 */
class SiteUnitsPage : public ConfigPage {
public:
    SiteUnitsPage(const QString &siteId, StudioContext *context, QWidget *parent)
        : ConfigPage(parent),
          m_siteId(siteId),
          m_context(context),
          m_list(nullptr),
          m_undo(new QUndoStack(this)),
          m_bar(new arp::ui::ToolBar(StudioUi::tr("二次设备"), QStringLiteral("toolbar.siteUnits"),
                                     this)),
          m_addAction(nullptr),
          m_openAction(nullptr),
          m_removeAction(nullptr),
          m_importAction(nullptr),
          m_equipAction(nullptr),
          m_modified(false) {
        setObjectName(QStringLiteral("page.db.units.") + siteId);
        UnitListView::Options options;
        options.viewName = QStringLiteral("grid.RTUNITINFO");
        options.bayFilter = true;
        m_list = new UnitListView(context, siteId, options, this);
        m_list->enableEditing(m_undo);
        connect(m_undo, &QUndoStack::indexChanged, this, [this](int) { refreshModified(); });

        m_addAction = m_bar->addCommand(StudioUi::tr("新建装置…"), arp::ui::IconKind::AddRow);
        m_openAction =
            m_bar->addCommand(StudioUi::tr("打开装置页"), arp::ui::IconKind::RecordDetail);
        m_removeAction = m_bar->addCommand(StudioUi::tr("删除装置"), arp::ui::IconKind::RemoveRow);
        m_bar->addSeparator();
        m_importAction =
            m_bar->addCommand(StudioUi::tr("五遥信号导入…"), arp::ui::IconKind::Import);
        m_equipAction =
            m_bar->addCommand(StudioUi::tr("添加一次设备…"), arp::ui::IconKind::Diagram);
        m_bar->hide();

        QVBoxLayout *root = new QVBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 0);
        root->addWidget(m_list, 1);

        connect(m_addAction, &QAction::triggered, this, [this]() { onAdd(); });
        connect(m_openAction, &QAction::triggered, this, [this]() { m_list->open(); });
        connect(m_removeAction, &QAction::triggered, this, [this]() { onRemove(); });
        connect(m_importAction, &QAction::triggered, this, [this]() { m_list->importSignals(); });
        connect(m_equipAction, &QAction::triggered, this, [this]() { m_list->addEquip(); });
        m_list->setOnChanged([this]() {
            updateActions();
            emit statusHintChanged();
        });
        updateActions();
    }

    QString pageKey() const override { return QStringLiteral("db.units:") + m_siteId; }

    bool isModified() const override { return m_list->model()->buffer()->isModified(); }

    QUndoStack *undoStack() override { return m_undo; }

    /* 只改过的行写回；写之前把这些行里本页没动过的列跟上库里现在的值，免得盖掉装置页刚存的别的列。
     */
    bool save(QString *error) override {
        const bool ok = saveOverviewBuffer(m_context->store(), m_list->model()->buffer(), error);
        if (ok) {
            m_undo->clear();
            m_list->model()->reload();
        }
        refreshModified();
        return ok;
    }

    QString pageTitle() const override {
        if (m_context->store()->rowCount(QStringLiteral("CFGSITE")) > 1) {
            return StudioUi::tr("二次设备配置 - %1")
                .arg(siteNameOnly(m_context->store(), m_siteId));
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
        return action == EditAction::Delete && !m_list->selectedUnitId().isEmpty();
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
        m_list->model()->setEditable(editable);
        updateActions();
    }

    void focusObject(const QString &objectKey) override {
        const QString id = objectKey.contains(QLatin1Char(':'))
                               ? objectKey.section(QLatin1Char(':'), 1)
                               : objectKey;
        m_list->selectUnit(id);
    }

    QList<const RecordBuffer *> checkBuffers() const override {
        QList<const RecordBuffer *> list;
        if (m_list != nullptr && m_list->model() != nullptr &&
            m_list->model()->buffer() != nullptr) {
            list.append(m_list->model()->buffer());
        }
        return list;
    }

    void runCheck(StudioContext *context) override {
        if (context == nullptr || m_list == nullptr || m_list->model() == nullptr) {
            return;
        }
        RecordBuffer *buffer = m_list->model()->buffer();
        if (buffer == nullptr) {
            return;
        }
        int emitted = 0;
        QStringList problems;
        QList<int> lines;
        if (!buffer->validateAll(&problems, &lines)) {
            for (int i = 0; i < problems.size(); ++i) {
                const QString uid =
                    lines.value(i, -1) >= 0 ? buffer->keyOf(lines.value(i)) : QString();
                context->report(MessageLevel::Error, moduleName(),
                                tableLabel(buffer->table()) + QStringLiteral(" ") + problems.at(i),
                                pageKey(), QStringLiteral("RTUNITINFO:") + uid);
                ++emitted;
            }
        }
        if (context->store() != nullptr) {
            StudioStore snapshot;
            context->store()->buildCheckSnapshot(checkBuffers(), &snapshot);
            const QStringList siteUnitIds = buffer->keys();
            const QVector<ValidationIssue> dbIssues = validateDatabaseConfig(&snapshot);
            for (int i = 0; i < dbIssues.size(); ++i) {
                const ValidationIssue &it = dbIssues.at(i);
                bool matches = (it.pageKey == pageKey());
                if (!matches && it.objectKey.startsWith(QStringLiteral("RTUNITINFO:"))) {
                    const QString uid = it.objectKey.section(QLatin1Char(':'), 1);
                    for (int k = 0; k < siteUnitIds.size(); ++k) {
                        if (sameKey(siteUnitIds.at(k), uid)) {
                            matches = true;
                            break;
                        }
                    }
                }
                if (!matches) {
                    continue;
                }
                context->report(it.level, it.module.isEmpty() ? moduleName() : it.module, it.text,
                                pageKey(), it.objectKey);
                ++emitted;
            }
        }
        if (emitted == 0) {
            context->report(MessageLevel::Info, moduleName(),
                            StudioUi::tr("%1：检查通过").arg(pageTitle()), pageKey());
        }
    }

    QString statusHint() const override {
        const int total = m_list->totalCount();
        const int shown = m_list->visibleCount();
        return shown == total ? StudioUi::tr("共 %1 台二次设备").arg(total)
                              : StudioUi::tr("显示 %1 台，共 %2 台二次设备").arg(shown).arg(total);
    }

private:
    void refreshModified() {
        const bool modified = isModified();
        if (modified != m_modified) {
            m_modified = modified;
            emit modifiedChanged(modified);
        }
        updateActions();
    }

    /* 有没保存的就地修改时不新建、删除装置（见 UnitListView::unsavedEdits）。 */
    void updateActions() {
        const bool editable = isEditable();
        const bool hasRow = !m_list->selectedUnitId().isEmpty();
        const bool clean = !isModified();
        m_addAction->setEnabled(editable && clean);
        m_openAction->setEnabled(hasRow);
        m_removeAction->setEnabled(editable && hasRow && clean);
        m_importAction->setEnabled(editable && hasRow && clean);
        m_equipAction->setEnabled(editable && hasRow && clean);
        emit editStateChanged();
    }

    void onAdd() {
        if (isEditable()) {
            m_list->add();
        }
    }

    void onRemove() {
        if (isEditable()) {
            m_list->remove();
        }
    }

    QString m_siteId;
    StudioContext *m_context;
    UnitListView *m_list;
    QUndoStack *m_undo;
    arp::ui::ToolBar *m_bar;
    QAction *m_addAction;
    QAction *m_openAction;
    QAction *m_removeAction;
    QAction *m_importAction;
    QAction *m_equipAction;
    bool m_modified;
};

ConfigPage *createSiteUnitsPage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString siteId = keyOf(key);
    if (context->store()->findRow(QStringLiteral("CFGSITE"), QStringLiteral("SITEID"), siteId) <
        0) {
        return nullptr;
    }
    return new SiteUnitsPage(siteId, context, parent);
}

/* 一列：参数说明取 table 的表结构（校验用），表头写 label。 */
OverviewColumn tableColumn(const QString &table, const char *column, const QString &label,
                           bool editable) {
    OverviewColumn result;
    const QVector<ParamSpec> specs = tableParamSpecs(table);
    const ParamSpec *spec = findParamSpec(specs, column);
    if (spec != nullptr) {
        result.spec = *spec;
    }
    result.spec.column = QLatin1String(column);
    result.spec.label = label;
    result.editable = editable;
    return result;
}

/* 间隔配置总览的列：只列间隔本身的参数（用户
 * 2026-11-25「间隔无需显示一次设备只显示间隔名称」），名称、 PT、CT
 * 变比、异常闪烁、开关分闸告警报文、五防间隔闭锁遥信都在表里就地改；间隔ID 只读。五防闭锁遥信
 * 每行只列本间隔的遥信。 */
QVector<OverviewColumn> bayColumns(const StudioStore *store) {
    const QString table = QStringLiteral("CFGBAY");
    QVector<OverviewColumn> columns;
    columns << tableColumn(table, "BAYNAME", StudioUi::tr("间隔名称"), true)
            << tableColumn(table, "BAYID", StudioUi::tr("间隔ID"), false)
            << tableColumn(table, "PT", StudioUi::tr("PT 变比"), true)
            << tableColumn(table, "CT", StudioUi::tr("CT 变比"), true);
    OverviewColumn flash = tableColumn(table, "ABNORMALFLASHFLAG", StudioUi::tr("异常闪烁"), true);
    flash.choices = [](const QString &) {
        QVector<ParamChoice> choices;
        choices.append(ParamChoice{QStringLiteral("0"), StudioUi::tr("否")});
        choices.append(ParamChoice{QStringLiteral("1"), StudioUi::tr("是")});
        return choices;
    };
    OverviewColumn lock =
        tableColumn(table, "BAYWFLOCKYXID", StudioUi::tr("五防间隔闭锁状态遥信"), true);
    lock.perRow = true;
    lock.choices = [store](const QString &bayId) {
        QVector<ParamChoice> choices;
        choices.append(ParamChoice{QStringLiteral("-1"), StudioUi::tr("未配置")});
        const QString yx = QStringLiteral("RTDIGITAL");
        for (int r = 0; r < store->rowCount(yx); ++r) {
            if (sameKey(store->cell(yx, r, QStringLiteral("BAYID")), bayId)) {
                choices.append(ParamChoice{store->primaryKeyOf(yx, r),
                                           store->cell(yx, r, QStringLiteral("YXSIGNALNAME"))});
            }
        }
        return choices;
    };
    // 显示只查这一个点，不必每画一格把本间隔的遥信列一遍。
    lock.display = [store](const QString &raw) {
        const QString id = raw.trimmed();
        if (id.isEmpty() || id == QLatin1String("-1") || id == QLatin1String("0")) {
            return StudioUi::tr("未配置");
        }
        const QString name =
            cellOf(store, QStringLiteral("RTDIGITAL"), id, QStringLiteral("YXSIGNALNAME"));
        return name.isEmpty() ? id : name;
    };
    columns << flash
            << tableColumn(table, "BREAKEROPENALARMMSG", StudioUi::tr("开关分闸告警报文"), true)
            << lock;
    return columns;
}

/* 同一厂站（或全部厂站）里名称不能空、不能重名：名称列在 nameColumn，按 scopeColumn 分组。 */
QStringList nameProblems(const OverviewModel *model, const QString &nameColumn,
                         const QString &what) {
    QStringList problems;
    QHash<QString, int> seen;
    for (int r = 0; r < model->rowCount(); ++r) {
        const QString name = model->rawAt(r, nameColumn).trimmed();
        if (name.isEmpty()) {
            problems << StudioUi::tr("第 %1 行：%2名称不能为空").arg(r + 1).arg(what);
        } else if (seen.contains(name)) {
            problems << StudioUi::tr("第 %1 行：%2「%3」和第 %4 行重名")
                            .arg(r + 1)
                            .arg(what, name)
                            .arg(seen.value(name) + 1);
        } else {
            seen.insert(name, r);
        }
    }
    return problems;
}

/*
 * 间隔配置页（pageKey「db.bays:<SITEID>」，导航树「间隔配置」节点）：本站全部间隔一张总览表，间隔的参数在
 * 表里就地改（Ctrl/Shift 多选同一列一起改），保存时一个事务写库；不给每个间隔建页。
 * 间隔只管理间隔本身（新建间隔、删除间隔与表格编辑）；装置、五遥信号导入、一次设备归入二次设备配置与装置页。
 */
class SiteBaysPage : public OverviewPage {
public:
    SiteBaysPage(const QString &siteId, StudioContext *context, QWidget *parent)
        : OverviewPage(context,
                       new OverviewModel(context->store(), QStringLiteral("CFGBAY"),
                                         QStringLiteral("SITEID"), siteId,
                                         bayColumns(context->store()), nullptr),
                       QStringLiteral("grid.CFGBAY"), StudioUi::tr("间隔"),
                       QStringLiteral("toolbar.siteBays"), parent),
          m_siteId(siteId),
          m_addAction(nullptr),
          m_removeAction(nullptr) {
        setObjectName(QStringLiteral("page.db.bays.") + siteId);
        m_addAction = toolBar()->addCommand(StudioUi::tr("新建间隔…"), arp::ui::IconKind::AddRow);
        m_removeAction =
            toolBar()->addCommand(StudioUi::tr("删除间隔"), arp::ui::IconKind::RemoveRow);
        connect(m_addAction, &QAction::triggered, this, [this]() { add(); });
        connect(m_removeAction, &QAction::triggered, this, [this]() { remove(); });
        updateActions();
    }

    QString pageKey() const override { return QStringLiteral("db.bays:") + m_siteId; }

    QString pageTitle() const override {
        if (context()->store()->rowCount(QStringLiteral("CFGSITE")) > 1) {
            return StudioUi::tr("间隔配置 - %1").arg(siteNameOnly(context()->store(), m_siteId));
        }
        return StudioUi::tr("间隔配置");
    }

    bool supportsEdit(EditAction action) const override {
        if (action == EditAction::New) {
            return isEditable();
        }
        if (action == EditAction::Delete) {
            return isEditable() && !selectedKey().isEmpty();
        }
        return OverviewPage::supportsEdit(action);
    }

    void triggerEdit(EditAction action) override {
        if (action == EditAction::New) {
            add();
        } else if (action == EditAction::Delete) {
            remove();
        } else {
            OverviewPage::triggerEdit(action);
        }
    }

    QString statusHint() const override {
        return StudioUi::tr("共 %1 个间隔").arg(model()->rowCount());
    }

protected:
    QStringList extraProblems() const override {
        return nameProblems(model(), QStringLiteral("BAYNAME"), StudioUi::tr("间隔"));
    }

    void updateActions() override {
        const bool editable = isEditable();
        const bool ready = editable && !selectedKey().isEmpty();
        m_addAction->setEnabled(editable);
        m_removeAction->setEnabled(ready);
        OverviewPage::updateActions();
    }

    void fillMenu(QMenu *menu) override {
        const QString bay = selectedKey();
        const bool ready = isEditable() && !bay.isEmpty();
        menu->addAction(StudioUi::tr("新建间隔…"), [this]() { add(); })->setEnabled(isEditable());
        menu->addAction(StudioUi::tr("删除间隔"), [this]() { remove(); })->setEnabled(ready);
        menu->addSeparator();
        addEditActions(menu);
    }

private:
    void add() {
        QString id;
        if (isEditable() && !unsavedEdits(pageTitle()) &&
            createBay(context(), m_siteId, this, &id)) {
            selectKey(id);
        }
    }

    void remove() {
        const QString id = selectedKey();
        if (isEditable() && !id.isEmpty() && !unsavedEdits(pageTitle())) {
            removeBay(context(), id, this);
        }
    }

    QString m_siteId;
    QAction *m_addAction;
    QAction *m_removeAction;
};

ConfigPage *createSiteBaysPage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString siteId = keyOf(key);
    if (context->store()->findRow(QStringLiteral("CFGSITE"), QStringLiteral("SITEID"), siteId) <
        0) {
        return nullptr;
    }
    return new SiteBaysPage(siteId, context, parent);
}

/* 厂站配置总览的列（NS3000 厂站表）：厂站名称、厂站类型（电压等级，取
 * STDVOLTAGETYPE）、供电局名称在表里就地改；厂站ID 只读。 */
QVector<OverviewColumn> siteColumns(const StudioStore *store) {
    const QString table = QStringLiteral("CFGSITE");
    OverviewColumn type = tableColumn(table, "SITETYPE", StudioUi::tr("厂站类型"), true);
    type.choices = [store](const QString &) { return voltageTypeChoices(store); };
    QVector<OverviewColumn> columns;
    columns << tableColumn(table, "SITENAME", StudioUi::tr("厂站名称"), true)
            << tableColumn(table, "SITEID", StudioUi::tr("厂站ID"), false) << type
            << tableColumn(table, "GDJNAME", StudioUi::tr("供电局名称"), true);
    return columns;
}

/* 厂站配置页（pageKey「db.sites」，导航树「厂站配置」和各厂站节点）：全部厂站一张总览表，名称、类型、
 * 供电局名称在表里就地改（用户 2026-11-25「选中厂站配置一个能修改厂站名称 id
 * 与电压等级及供电局名称」），不给每个厂站建页；新建厂站在工具条和右键里。 */
class SitesPage : public OverviewPage {
public:
    SitesPage(StudioContext *context, QWidget *parent)
        : OverviewPage(context,
                       new OverviewModel(context->store(), QStringLiteral("CFGSITE"), QString(),
                                         QString(), siteColumns(context->store()), nullptr),
                       QStringLiteral("grid.CFGSITE"), StudioUi::tr("厂站"),
                       QStringLiteral("toolbar.sites"), parent),
          m_addAction(nullptr) {
        setObjectName(QStringLiteral("page.db.sites"));
        m_addAction = toolBar()->addCommand(StudioUi::tr("新建厂站…"), arp::ui::IconKind::AddRow);
        connect(m_addAction, &QAction::triggered, this, [this]() { add(); });
        updateActions();
    }

    QString pageKey() const override { return QStringLiteral("db.sites"); }
    QString pageTitle() const override { return StudioUi::tr("厂站配置"); }

    bool supportsEdit(EditAction action) const override {
        if (action == EditAction::New) {
            return isEditable();
        }
        return OverviewPage::supportsEdit(action);
    }

    void triggerEdit(EditAction action) override {
        if (action == EditAction::New) {
            add();
        } else {
            OverviewPage::triggerEdit(action);
        }
    }

    QString statusHint() const override {
        return StudioUi::tr("共 %1 个厂站").arg(model()->rowCount());
    }

protected:
    QStringList extraProblems() const override {
        return nameProblems(model(), QStringLiteral("SITENAME"), StudioUi::tr("厂站"));
    }

    void updateActions() override {
        m_addAction->setEnabled(isEditable());
        OverviewPage::updateActions();
    }

    void fillMenu(QMenu *menu) override {
        menu->addAction(StudioUi::tr("新建厂站…"), [this]() { add(); })->setEnabled(isEditable());
        menu->addSeparator();
        addEditActions(menu);
    }

private:
    void add() {
        QString id;
        if (isEditable() && !unsavedEdits(pageTitle()) && createSite(context(), this, &id)) {
            selectKey(id);
        }
    }

    QAction *m_addAction;
};

ConfigPage *createSitesPage(const QString &key, StudioContext *context, QWidget *parent) {
    if (key != QLatin1String("db.sites")) {
        return nullptr;
    }
    return new SitesPage(context, parent);
}

/* 装置页：一台二次设备的全部配置（unit_page.h）。 */
ConfigPage *createUnitPage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString id = keyOf(key);
    if (context->store()->findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), id) < 0) {
        return nullptr;
    }
    return new UnitPage(key, id, context, parent);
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

bool chooseSclTargetIed(QWidget *parent, const QString &path, QString *targetIedName,
                        bool *canceled, QString *error) {
    if (canceled != nullptr) {
        *canceled = false;
    }
    if (targetIedName != nullptr) {
        targetIedName->clear();
    }
    if (!isIcdFilePath(path)) {
        return true;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error != nullptr) {
            *error = StudioUi::tr("无法读取 %1：%2").arg(path, file.errorString());
        }
        return false;
    }
    const QByteArray bytes = file.readAll();
    QStringList ieds;
    if (!listSclIeds(bytes, &ieds, error)) {
        return false;
    }
    if (ieds.size() <= 1) {
        if (targetIedName != nullptr && !ieds.isEmpty()) {
            *targetIedName = ieds.first();
        }
        return true;
    }
    bool ok = false;
    const QString picked = QInputDialog::getItem(
        parent, StudioUi::tr("选择 SCD 目标装置"),
        StudioUi::tr("文件包含 %1 台 IED，请选择要导入的装置：").arg(ieds.size()), ieds, 0, false,
        &ok);
    if (!ok || picked.trimmed().isEmpty()) {
        if (canceled != nullptr) {
            *canceled = true;
        }
        return false;
    }
    if (targetIedName != nullptr) {
        *targetIedName = picked.trimmed();
    }
    return true;
}

bool importUnitModel(StudioContext *context, const QString &path, QString *newModelId,
                     QString *error, const QString &targetIedName) {
    StudioStore *store = context->store();
    const TableDef *def = findTable(QStringLiteral("CFGUNITMODEL"));
    const int nameColumn = def->indexOf(QStringLiteral("UNITMODELNAME"));
    if (isIcdFilePath(path)) {
        IcdUnitModel icd;
        if (!readIcdUnitModelFile(path, &icd, error, targetIedName)) {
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
        const StudioStore::IcdModelData icdData = toStoreIcdModelData(icd);
        bool createdTable = false;
        if (!store->prepareModelPointTable(name, &createdTable, error)) {
            return false;
        }
        store->beginBatch();
        bool ok = store->insertRow(QStringLiteral("CFGUNITMODEL"), model, error) &&
                  store->saveModelIcd(id, name, icdData, error);
        ok = store->endBatch(error) && ok;
        if (!ok && createdTable) {
            store->dropModelPointTable(name);
        }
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
    /* 模板号在本库重新编，不沿用文件里的号。先在事务外预建模板点表，再开启 DML 事务登记并写点。 */
    RecordRow model = file.model;
    const QString id = store->suggestId(QStringLiteral("CFGUNITMODEL"));
    model[def->indexOf(def->primaryKey)] = id;
    bool createdTable = false;
    if (!store->prepareModelPointTable(name, &createdTable, error)) {
        return false;
    }
    store->beginBatch();
    bool ok = store->insertRow(QStringLiteral("CFGUNITMODEL"), model, error) &&
              store->saveModelPoints(name, file.points, error);
    ok = store->endBatch(error) && ok;
    if (!ok && createdTable) {
        store->dropModelPointTable(name);
    }
    if (ok && newModelId != nullptr) {
        *newModelId = id;
    }
    return ok;
}

bool replaceUnitModelPointsFromFile(StudioContext *context, const QString &modelId,
                                    const QString &path, int *pointCount, QString *error,
                                    const QString &targetIedName) {
    StudioStore *store = context->store();
    const int row = store->findRow(QStringLiteral("CFGUNITMODEL"), QStringLiteral("UNITMODELID"), modelId);
    if (row < 0) {
        setError(error, StudioUi::tr("模板 %1 不存在").arg(modelId));
        return false;
    }
    const QString name =
        store->cell(QStringLiteral("CFGUNITMODEL"), row, QStringLiteral("UNITMODELNAME")).trimmed();
    if (isIcdFilePath(path)) {
        QString wantedIed = targetIedName.trimmed();
        if (wantedIed.isEmpty()) {
            wantedIed = store->cell(QStringLiteral("CFGUNITMODEL"), row,
                                    QStringLiteral("SERVERNAME61850"))
                            .trimmed();
        }
        IcdUnitModel icd;
        if (!readIcdUnitModelFile(path, &icd, error, wantedIed)) {
            if (targetIedName.trimmed().isEmpty() && !wantedIed.isEmpty()) {
                // 允许用户用新 IED 名的通用 ICD 替换旧模板，目标名未命中时回退首台 IED。
                if (!readIcdUnitModelFile(path, &icd, error)) {
                    return false;
                }
            } else {
                return false;
            }
        }
        const TableDef *modelDef = findTable(QStringLiteral("CFGUNITMODEL"));
        QHash<QString, QString> headerUpdates;
        if (modelDef != nullptr && icd.model.size() == modelDef->columns.size()) {
            static const char *const kSyncCols[] = {"SERVERNAME61850", "UNITTYPE", "COMPANYNAME"};
            for (size_t c = 0; c < sizeof(kSyncCols) / sizeof(kSyncCols[0]); ++c) {
                const int idx = modelDef->indexOf(QLatin1String(kSyncCols[c]));
                if (idx >= 0) {
                    const QString val = icd.model.at(idx).trimmed();
                    if (!val.isEmpty()) {
                        headerUpdates.insert(QLatin1String(kSyncCols[c]), val);
                    }
                }
            }
        }
        bool createdTable = false;
        if (!store->prepareModelPointTable(name, &createdTable, error)) {
            return false;
        }
        const StudioStore::IcdModelData icdData = toStoreIcdModelData(icd);
        store->beginBatch();
        bool ok = (headerUpdates.isEmpty() ||
                   store->updateCells(QStringLiteral("CFGUNITMODEL"), row, headerUpdates, error)) &&
                  store->saveModelIcd(modelId, name, icdData, error);
        ok = store->endBatch(error) && ok;
        if (!ok && createdTable) {
            store->dropModelPointTable(name);
        }
        if (!ok) {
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

QStringList unitListEditableColumns() {
    return QStringList() << QStringLiteral("PROTOCOL") << QStringLiteral("COMMADDR")
                         << QStringLiteral("DOUBLENET") << QStringLiteral("IPA")
                         << QStringLiteral("PORTA") << QStringLiteral("IPB")
                         << QStringLiteral("PORTB");
}

QStringList unitListColumns() {
    return QStringList() << QStringLiteral("UNITNAME") << QStringLiteral("UNITID")
                         << QStringLiteral("BAYID") << QStringLiteral("UNITMODELID")
                         << QStringLiteral("IEDNAME") << QStringLiteral("NODEALIAID")
                         << QStringLiteral("PROTOCOL") << QStringLiteral("COMMADDR")
                         << QStringLiteral("DOUBLENET") << QStringLiteral("IPA")
                         << QStringLiteral("PORTA") << QStringLiteral("IPB")
                         << QStringLiteral("PORTB");
}

namespace {

/* 从 61850 模板的 SERVERNAME61850 读取默认 IED 名，并从 CID <Communication> 带入 A/B 网 IP 与端口。
 * ICD 里的 TEMPLATE 不自动预填 IEDNAME；IEDNAME 列宽为 20 字节，超长时按 UTF-8 字节截断并给出提示。
 */
void applyTemplateIcdDefaults(StudioContext *context, const QString &modelId,
                              const TableDef *unitDef, RecordRow *row,
                              QHash<QString, QString> *values) {
    if (context == nullptr || context->store() == nullptr || unitDef == nullptr || row == nullptr ||
        modelId.trimmed().isEmpty()) {
        return;
    }
    const StudioStore *store = context->store();
    const int modelRow =
        store->findRow(QStringLiteral("CFGUNITMODEL"), QStringLiteral("UNITMODELID"), modelId);
    if (modelRow < 0) {
        return;
    }
    const QString serverName =
        store->cell(QStringLiteral("CFGUNITMODEL"), modelRow, QStringLiteral("SERVERNAME61850"))
            .trimmed();
    const bool is61850 =
        sameKey(store->cell(QStringLiteral("CFGUNITMODEL"), modelRow, QStringLiteral("UNITTYPE")),
                QStringLiteral("6"));
    if (!serverName.isEmpty() &&
        serverName.compare(QLatin1String("TEMPLATE"), Qt::CaseInsensitive) != 0) {
        QString ied = serverName;
        if (ied.toUtf8().size() > 20) {
            ied = clipUtf8Bytes(ied, 20);
            context->report(
                MessageLevel::Warning, moduleName(),
                StudioUi::tr(
                    "模板 IED 名称「%1」超过 20 字节列宽，已截断为「%2」，请在装置参数中核对")
                    .arg(serverName, ied));
        }
        const int iedCol = unitDef->indexOf(QStringLiteral("IEDNAME"));
        if (iedCol >= 0 && !ied.isEmpty()) {
            (*row)[iedCol] = ied;
            if (values != nullptr) {
                values->insert(QStringLiteral("IEDNAME"), ied);
            }
        }
    }
    if (!is61850) {
        return;
    }
    QByteArray raw;
    if (!store->loadModelIcd(modelId, &raw, nullptr) || raw.isEmpty()) {
        return;
    }
    IcdNetworkInfo net;
    if (!readIcdNetworkInfo(raw, &net, serverName, nullptr)) {
        return;
    }
    const auto fillIfPresent = [unitDef, row](const char *colName, const QString &val) {
        if (val.isEmpty()) {
            return;
        }
        const int c = unitDef->indexOf(QLatin1String(colName));
        if (c >= 0 && row->at(c).trimmed().isEmpty()) {
            (*row)[c] = val;
        }
    };
    fillIfPresent("IPA", net.ipA);
    if (!net.ipA.isEmpty() && net.portA > 0) {
        const int c = unitDef->indexOf(QStringLiteral("PORTA"));
        if (c >= 0) {
            (*row)[c] = QString::number(net.portA);
        }
    }
    fillIfPresent("IPB", net.ipB);
    if (!net.ipB.isEmpty() && net.portB > 0) {
        const int c = unitDef->indexOf(QStringLiteral("PORTB"));
        if (c >= 0) {
            (*row)[c] = QString::number(net.portB);
        }
    }
    if (net.doubleNet) {
        const int c = unitDef->indexOf(QStringLiteral("DOUBLENET"));
        if (c >= 0) {
            (*row)[c] = QStringLiteral("1");
        }
    }
    // 将 CID/SCD <Communication> 中的非空 OSI 选择子写入装置 RESINFO，供前置与会话层建链使用。
    const int resCol = unitDef->indexOf(QStringLiteral("RESINFO"));
    if (resCol >= 0) {
        QStringList osiPairs;
        if (!net.tsel.trimmed().isEmpty()) {
            osiPairs.append(QStringLiteral("OSITSEL=") + net.tsel.trimmed());
        }
        if (!net.ssel.trimmed().isEmpty()) {
            osiPairs.append(QStringLiteral("OSISSEL=") + net.ssel.trimmed());
        }
        if (!net.psel.trimmed().isEmpty()) {
            osiPairs.append(QStringLiteral("OSIPSEL=") + net.psel.trimmed());
        }
        if (!net.apTitle.trimmed().isEmpty()) {
            osiPairs.append(QStringLiteral("OSIAPTITLE=") + net.apTitle.trimmed());
        }
        if (!net.aeQualifier.trimmed().isEmpty()) {
            osiPairs.append(QStringLiteral("OSIAEQUAL=") + net.aeQualifier.trimmed());
        }
        if (!osiPairs.isEmpty()) {
            QString existing = row->at(resCol).trimmed();
            const QString joined = osiPairs.join(QStringLiteral("; "));
            existing = existing.isEmpty() ? joined : (existing + QStringLiteral("; ") + joined);
            (*row)[resCol] = clipUtf8Bytes(existing, 255);
            if (values != nullptr) {
                values->insert(QStringLiteral("RESINFO"), row->at(resCol));
            }
        }
    }
}

int countRows(const StudioStore *store, const QString &table, const QString &column,
              const QString &value) {
    int count = 0;
    for (int r = 0; r < store->rowCount(table); ++r) {
        count += sameKey(store->cell(table, r, column), value) ? 1 : 0;
    }
    return count;
}

}  // namespace

QVector<ParamChoice> voltageTypeChoices(const StudioStore *store) {
    struct Entry {
        ParamChoice choice;
        bool hasKv = false;
        double kv = 0.0;
        bool isDc = false;
        qlonglong id = 0;
    };
    QVector<Entry> entries;
    if (store == nullptr) {
        return QVector<ParamChoice>();
    }
    static const QRegularExpression pattern(QStringLiteral("(\\d+(?:\\.\\d+)?)\\s*(kv|千伏|v|伏)?"),
                                            QRegularExpression::CaseInsensitiveOption);
    const QString voltages = QStringLiteral("STDVOLTAGETYPE");
    for (int r = 0; r < store->rowCount(voltages); ++r) {
        Entry e;
        e.choice.value = store->primaryKeyOf(voltages, r);
        e.choice.text = store->cell(voltages, r, QStringLiteral("VOLTAGENAME")).trimmed();
        e.id = e.choice.value.toLongLong();
        e.isDc = e.choice.text.contains(QStringLiteral("±")) ||
                 e.choice.text.contains(QStringLiteral("直流")) ||
                 e.choice.text.contains(QStringLiteral("DC"), Qt::CaseInsensitive);
        const QRegularExpressionMatch match = pattern.match(e.choice.text);
        if (match.hasMatch()) {
            const double num = match.captured(1).toDouble();
            const QString unit = match.captured(2).toLower();
            e.kv = (unit == QLatin1String("v") || unit == QStringLiteral("伏")) ? num / 1000.0 : num;
            e.hasKv = true;
        }
        entries.append(e);
    }
    std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
        if (a.hasKv != b.hasKv) {
            return a.hasKv;
        }
        if (a.hasKv && std::fabs(a.kv - b.kv) > 1e-6) {
            return a.kv > b.kv;
        }
        if (a.isDc != b.isDc) {
            return !a.isDc;
        }
        return a.id < b.id;
    });
    QVector<ParamChoice> choices;
    choices.reserve(entries.size());
    for (int i = 0; i < entries.size(); ++i) {
        choices.append(entries.at(i).choice);
    }
    return choices;
}

bool createSite(StudioContext *context, QWidget *parent, QString *newSiteId) {
    if (context == nullptr || context->store() == nullptr || !context->canEdit()) {
        return false;
    }
    const StudioStore *store = context->store();
    NameDialog dialog(
        StudioUi::tr("新建厂站"), StudioUi::tr("厂站名称"),
        [store](const QString &name) {
            return nameTaken(store, QStringLiteral("CFGSITE"), QStringLiteral("SITENAME"),
                             QString(), QString(), name)
                       ? StudioUi::tr("已经有叫「%1」的厂站，换一个名称").arg(name)
                       : QString();
        },
        parent);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    QHash<QString, QString> values;
    values.insert(QStringLiteral("SITENAME"), dialog.name());
    // 默认填标准电压等级表里 110kV（编号 1）或首项，避免新建厂站后厂站类型落为无效的 0。
    if (store->findRow(QStringLiteral("STDVOLTAGETYPE"), QStringLiteral("VOLTAGEID"),
                       QStringLiteral("1")) >= 0) {
        values.insert(QStringLiteral("SITETYPE"), QStringLiteral("1"));
    } else if (store->rowCount(QStringLiteral("STDVOLTAGETYPE")) > 0) {
        values.insert(QStringLiteral("SITETYPE"),
                      store->primaryKeyOf(QStringLiteral("STDVOLTAGETYPE"), 0));
    }
    QString id;
    if (!insertRecord(context, QStringLiteral("CFGSITE"), values, &id)) {
        return false;
    }
    if (newSiteId != nullptr) {
        *newSiteId = id;
    }
    context->requestOpen(QStringLiteral("db.sites"), QStringLiteral("CFGSITE:") + id);
    return true;
}

bool createBay(StudioContext *context, const QString &siteId, QWidget *parent, QString *newBayId) {
    if (context == nullptr || context->store() == nullptr || !context->canEdit()) {
        return false;
    }
    NewBayDialog dialog(context, siteId, parent);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    QString id;
    QString error;
    if (!createBayRecord(context, siteId, dialog.request(), &id, &error)) {
        context->report(MessageLevel::Error, moduleName(), error);
        arp::ui::Notice::warning(parent, StudioUi::tr("新建间隔"), error);
        return false;
    }
    if (newBayId != nullptr) {
        *newBayId = id;
    }
    context->requestOpen(QStringLiteral("db.bays:") + siteId, QStringLiteral("CFGBAY:") + id);
    return true;
}

QString newBayProblem(const StudioStore *store, const QString &siteId,
                      const NewBayRequest &request) {
    if (request.name.isEmpty()) {
        return StudioUi::tr("间隔名称不能为空");
    }
    if (nameTaken(store, QStringLiteral("CFGBAY"), QStringLiteral("BAYNAME"),
                  QStringLiteral("SITEID"), siteId, request.name)) {
        return StudioUi::tr("本厂站已经有叫「%1」的间隔，换一个名称").arg(request.name);
    }
    bool ok = true;
    if (!request.pt.isEmpty() && (request.pt.toDouble(&ok), !ok)) {
        return StudioUi::tr("PT 变比要是数");
    }
    if (!request.ct.isEmpty() && (request.ct.toDouble(&ok), !ok)) {
        return StudioUi::tr("CT 变比要是数");
    }
    return QString();
}

bool createBayRecord(StudioContext *context, const QString &siteId, const NewBayRequest &request,
                     QString *newBayId, QString *error) {
    StudioStore *store = context->store();
    const QString problem = newBayProblem(store, siteId, request);
    if (!problem.isEmpty()) {
        *error = problem;
        return false;
    }
    const TableDef *def = findTable(QStringLiteral("CFGBAY"));
    RecordRow bay = store->blankRow(QStringLiteral("CFGBAY"));
    const QString bayId = store->suggestId(QStringLiteral("CFGBAY"));
    bay[def->indexOf(QStringLiteral("BAYID"))] = bayId;
    bay[def->indexOf(QStringLiteral("BAYNAME"))] = request.name;
    bay[def->indexOf(QStringLiteral("SITEID"))] = siteId;
    bay[def->indexOf(QStringLiteral("PT"))] = request.pt;
    bay[def->indexOf(QStringLiteral("CT"))] = request.ct;
    if (!store->insertRow(QStringLiteral("CFGBAY"), bay, error)) {
        return false;
    }
    if (newBayId != nullptr) {
        *newBayId = bayId;
    }
    return true;
}

bool removeBay(StudioContext *context, const QString &bayId, QWidget *parent) {
    if (context == nullptr || context->store() == nullptr || !context->canEdit()) {
        return false;
    }
    StudioStore *store = context->store();
    const QString name =
        recordCaption(store, QStringLiteral("CFGBAY"), bayId, QStringLiteral("BAYNAME"));
    const QString unitTable = QStringLiteral("RTUNITINFO");
    int units = 0;
    QStringList unitNames;
    for (int r = 0; r < store->rowCount(unitTable); ++r) {
        if (!sameKey(store->cell(unitTable, r, QStringLiteral("BAYID")), bayId)) {
            continue;
        }
        ++units;
        if (unitNames.size() < 6) {
            const QString unitName =
                store->cell(unitTable, r, QStringLiteral("UNITNAME")).trimmed();
            unitNames.append(unitName.isEmpty()
                                 ? store->cell(unitTable, r, QStringLiteral("UNITID"))
                                 : unitName);
        }
    }
    int points = 0;
    for (size_t t = 0; t < sizeof(kUnitPointTables) / sizeof(kUnitPointTables[0]); ++t) {
        points +=
            countRows(store, QLatin1String(kUnitPointTables[t]), QStringLiteral("BAYID"), bayId);
    }
    const int equips = countRows(store, QStringLiteral("CFGEQUIP"), QStringLiteral("BAYID"), bayId);
    if (units + points + equips > 0) {
        QStringList parts;
        if (units > 0) {
            parts.append(StudioUi::tr("%1 台二次设备").arg(units));
        }
        if (points > 0) {
            parts.append(StudioUi::tr("%1 个点").arg(points));
        }
        if (equips > 0) {
            parts.append(StudioUi::tr("%1 个一次设备").arg(equips));
        }
        QString text =
            StudioUi::tr(
                "间隔「%1」下还有 %2，不能删除。先把它们移到别的间隔或删掉，再删除这个间隔。")
                .arg(name, parts.join(StudioUi::tr("、")));
        if (!unitNames.isEmpty()) {
            text += QStringLiteral("\n\n") +
                    StudioUi::tr("二次设备：%1").arg(unitNames.join(StudioUi::tr("、")));
            if (units > unitNames.size()) {
                text += StudioUi::tr(" 等");
            }
        } else if (points > 0) {
            text += QStringLiteral("\n\n") +
                    StudioUi::tr(
                        "这些点所属的装置已经不在这个间隔：在装置页的点表里把它们的间隔改过来。");
        }
        context->report(MessageLevel::Warning, moduleName(), text,
                        QStringLiteral("db.bays:") + cellOf(store, QStringLiteral("CFGBAY"), bayId,
                                                            QStringLiteral("SITEID")),
                        QStringLiteral("CFGBAY:") + bayId);
        arp::ui::Notice::warning(parent, StudioUi::tr("不能删除间隔"), text);
        return false;
    }
    if (!arp::ui::Notice::confirmAction(parent, StudioUi::tr("删除间隔"),
                                        StudioUi::tr("删除间隔「%1」？删除后不能恢复。").arg(name),
                                        StudioUi::tr("删除"))) {
        return false;
    }
    const int row = store->findRow(QStringLiteral("CFGBAY"), QStringLiteral("BAYID"), bayId);
    QString error;
    if (row < 0 || !store->removeRow(QStringLiteral("CFGBAY"), row, &error)) {
        context->report(MessageLevel::Error, moduleName(), error);
        return false;
    }
    context->report(MessageLevel::Info, moduleName(), StudioUi::tr("已删除间隔「%1」").arg(name));
    return true;
}

bool createUnitRecord(StudioContext *context, const QString &siteId, const NewUnitRequest &request,
                      QString *newUnitId, int *created, QString *error) {
    StudioStore *store = context->store();
    const QString table = QStringLiteral("RTUNITINFO");
    const TableDef *def = findTable(table);
    RecordRow row = store->blankRow(table);
    const QString id = store->suggestId(table);
    QHash<QString, QString> values;
    values.insert(QStringLiteral("UNITID"), id);
    values.insert(QStringLiteral("UNITNAME"), request.name);
    values.insert(QStringLiteral("SITEID"), siteId);
    values.insert(QStringLiteral("BAYID"), request.bayId);
    values.insert(QStringLiteral("UNITMODELID"), request.modelId);
    for (QHash<QString, QString>::const_iterator it = values.constBegin(); it != values.constEnd();
         ++it) {
        row[def->indexOf(it.key())] = it.value();
    }
    // 从 CID/ICD 模板预填 IED 名及 A/B 网参数（通讯要用），之后在装置参数里还能改。
    applyTemplateIcdDefaults(context, request.modelId, def, &row, &values);
    store->beginBatch();
    bool ok = store->insertRow(table, row, error);
    int points = 0;
    if (ok && request.generate && !request.modelId.isEmpty()) {
        // 点描述带间隔名称（NS3000 的信号导入就这样带），不属于间隔时带装置名。
        const QList<GeneratedPoints> generated =
            generateUnitPoints(store, modelPointsOf(store, request.modelId), values);
        for (int g = 0; ok && g < generated.size(); ++g) {
            for (int r = 0; ok && r < generated.at(g).rows.size(); ++r) {
                ok = store->insertRow(generated.at(g).table, generated.at(g).rows.at(r), error);
                ++points;
            }
        }
        if (ok) {
            ok = store->syncUnit61850Assoc(id, error);
        }
    }
    if (!ok) {
        store->failBatch(error != nullptr ? *error : QString());
    }
    QString commitError;
    if (!store->endBatch(&commitError) && ok) {
        ok = false;
        setError(error, commitError);
    }
    if (ok && newUnitId != nullptr) {
        *newUnitId = id;
    }
    if (ok && created != nullptr) {
        *created = points;
    }
    return ok;
}

bool createSiteUnit(StudioContext *context, const QString &siteId, const QString &bayId,
                    QWidget *parent, QString *newUnitId) {
    if (context == nullptr || context->store() == nullptr || !context->canEdit()) {
        return false;
    }
    NewUnitDialog dialog(context, siteId, bayId, parent);
    if (dialog.exec() != QDialog::Accepted || dialog.unitName().isEmpty()) {
        return false;
    }
    NewUnitRequest request;
    request.name = dialog.unitName();
    request.bayId = dialog.bayId();
    request.modelId = dialog.modelId();
    request.generate = dialog.generate();
    QString id;
    int created = 0;
    QString error;
    if (!createUnitRecord(context, siteId, request, &id, &created, &error)) {
        context->report(MessageLevel::Error, moduleName(), error);
        return false;
    }
    if (newUnitId != nullptr) {
        *newUnitId = id;
    }
    context->report(
        MessageLevel::Info, moduleName(),
        StudioUi::tr("已新建装置 %1，按模板生成 %2 个点").arg(request.name).arg(created),
        QStringLiteral("db.unit:") + id);
    // 装置页打开时在「装置参数」页签：IED 名、通讯规约、地址这些还要接着填。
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
        points +=
            countRows(store, QLatin1String(kUnitPointTables[t]), QStringLiteral("UNITID"), unitId);
    }
    const QString name = recordCaption(store, QStringLiteral("RTUNITINFO"), unitId, QStringLiteral("UNITNAME"));
    if (!arp::ui::Notice::confirmAction(
            parent, StudioUi::tr("删除装置"),
            StudioUi::tr("删除装置「%1」（ID：%2）和它的 %3 个点？删除后不能恢复。")
                .arg(name, unitId)
                .arg(points),
            StudioUi::tr("删除"))) {
        return false;
    }
    // 装置页正开着时先关掉（有未保存修改照常问）：否则之后再保存，新加的点会挂到已经删掉的装置上。
    if (!context->closePages(QStringList() << QStringLiteral("db.unit:") + unitId)) {
        return false;
    }
    QSet<QString> unitYxIds;
    const QString yxTable = QStringLiteral("RTDIGITAL");
    for (int r = 0; r < store->rowCount(yxTable); ++r) {
        if (sameKey(store->cell(yxTable, r, QStringLiteral("UNITID")), unitId)) {
            unitYxIds.insert(store->primaryKeyOf(yxTable, r));
        }
    }
    store->beginBatch();
    QString error;
    bool ok = true;
    // 先处理关联本装置（LINKUNITID）或引用本装置位置遥信（STATEYXID）的一次设备：
    // 若设备无间隔归属且未被其他装置测点或顺控/五防引用则一并删除，否则解除对本装置及其遥信的关联。
    const QString eqTable = QStringLiteral("CFGEQUIP");
    for (int r = store->rowCount(eqTable) - 1; ok && r >= 0; --r) {
        const bool linkedUnit =
            sameKey(store->cell(eqTable, r, QStringLiteral("LINKUNITID")), unitId);
        const QString stateYx = store->cell(eqTable, r, QStringLiteral("STATEYXID")).trimmed();
        bool matchesUnitYx = false;
        for (QSet<QString>::const_iterator it = unitYxIds.constBegin();
             it != unitYxIds.constEnd() && !matchesUnitYx; ++it) {
            matchesUnitYx = sameKey(*it, stateYx);
        }
        if (!linkedUnit && !matchesUnitYx) {
            continue;
        }
        const QString eqId = store->primaryKeyOf(eqTable, r);
        const QString eqBay = store->cell(eqTable, r, QStringLiteral("BAYID")).trimmed();
        bool otherPointRef = false;
        for (size_t t = 0; t < sizeof(kUnitPointTables) / sizeof(kUnitPointTables[0]) && !otherPointRef; ++t) {
            const QString ptTable = QLatin1String(kUnitPointTables[t]);
            for (int pr = 0; pr < store->rowCount(ptTable); ++pr) {
                if (sameKey(store->cell(ptTable, pr, QStringLiteral("EQUIPID")), eqId) &&
                    !sameKey(store->cell(ptTable, pr, QStringLiteral("UNITID")), unitId)) {
                    otherPointRef = true;
                    break;
                }
            }
        }
        QString probeErr;
        if (linkedUnit && (eqBay.isEmpty() || sameKey(eqBay, QStringLiteral("0"))) &&
            !otherPointRef && store->canRemove(eqTable, r, &probeErr)) {
            // 先清本装置测点对该设备的 EQUIPID 引用，随后删点与删设备均无悬空引用。
            for (size_t t = 0; ok && t < sizeof(kUnitPointTables) / sizeof(kUnitPointTables[0]); ++t) {
                const QString ptTable = QLatin1String(kUnitPointTables[t]);
                for (int pr = 0; ok && pr < store->rowCount(ptTable); ++pr) {
                    if (sameKey(store->cell(ptTable, pr, QStringLiteral("UNITID")), unitId) &&
                        sameKey(store->cell(ptTable, pr, QStringLiteral("EQUIPID")), eqId)) {
                        QHash<QString, QString> clr;
                        clr.insert(QStringLiteral("EQUIPID"), QStringLiteral("0"));
                        ok = store->updateCells(ptTable, pr, clr, &error);
                    }
                }
            }
            ok = ok && store->removeRow(eqTable, r, &error);
        } else {
            QHash<QString, QString> unlinks;
            if (linkedUnit) {
                unlinks.insert(QStringLiteral("LINKUNITID"), QString());
            }
            if (matchesUnitYx) {
                unlinks.insert(QStringLiteral("STATEYXID"), QStringLiteral("-1"));
            }
            if (!unlinks.isEmpty()) {
                ok = store->updateCells(eqTable, r, unlinks, &error);
            }
        }
    }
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
    const QString blocker = stationDeviceRemovalBlocker(store, nodeId);
    if (!blocker.isEmpty()) {
        context->report(MessageLevel::Warning, moduleName(), blocker, QStringLiteral("db.network"));
        arp::ui::Notice::warning(parent, StudioUi::tr("不能删除站控层设备"), blocker);
        return false;
    }
    if (!arp::ui::Notice::confirmAction(
            parent, StudioUi::tr("删除站控层设备"),
            StudioUi::tr("删除站控层设备「%1」（节点 ID：%2）？删除后不能恢复。").arg(name, nodeId),
            StudioUi::tr("删除"))) {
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

/* 通讯组态按逻辑节点（NODEALIAID，主备物理机共用）挂板卡、端口、装置和转发：同一逻辑号下还有别的物理机时
 * 可以删这一台；是最后一台、而通讯组态还挂着东西时不删，免得这些配置没有了归属。 */
QString stationDeviceRemovalBlocker(const StudioStore *store, const QString &nodeId) {
    const QString table = QStringLiteral("RTNODEINFO");
    const int row = store->findRow(table, QStringLiteral("NODEID"), nodeId);
    if (row < 0) {
        return QString();
    }
    const QString name = recordCaption(store, table, nodeId, QStringLiteral("NODENAME"));
    const QString alias = store->cell(table, row, QStringLiteral("NODEALIAID")).trimmed();
    if (!alias.isEmpty() && countRows(store, table, QStringLiteral("NODEALIAID"), alias) <= 1) {
        const auto count = [store, &alias](const char *refTable) {
            return countRows(store, QLatin1String(refTable), QStringLiteral("NODEALIAID"), alias);
        };
        QStringList parts;
        const int boards = count("CFGSECTION");
        const int ports = count("CFGCOMMPORT");
        const int units = count("RTUNITINFO");
        const int dispatches = count("CFGDIAODU");
        const int hosts = count("CFGHOST");
        if (boards > 0) {
            parts.append(StudioUi::tr("%1 块通讯板卡").arg(boards));
        }
        if (ports > 0) {
            parts.append(StudioUi::tr("%1 个通讯端口").arg(ports));
        }
        if (units > 0) {
            parts.append(StudioUi::tr("%1 台装置").arg(units));
        }
        if (dispatches > 0) {
            parts.append(StudioUi::tr("%1 路调度转发").arg(dispatches));
        }
        if (hosts > 0) {
            parts.append(StudioUi::tr("%1 路主机转发").arg(hosts));
        }
        if (!parts.isEmpty()) {
            return StudioUi::
                tr("「%1」是逻辑节点 %2 下的最后一台设备，通讯组态里还有 %3 挂在这个逻辑节点下，"
                   "不能删除。先在通讯组态里卸下或删掉它们，或者给这个逻辑节点再添加一台设备。")
                    .arg(name, alias, parts.join(StudioUi::tr("、")));
        }
    }
    return QString();
}

void registerDatabasePages(StudioRegistry *registry) {
    registry->addPageFactory(QStringLiteral("db.models"), createModelListPage);
    registry->addPageFactory(QStringLiteral("db.model"), createModelPage);
    registry->addPageFactory(QStringLiteral("db.sys"), createSysPage);
    registry->addPageFactory(QStringLiteral("db.network"), createNetworkPage);
    registry->addPageFactory(QStringLiteral("db.sites"), createSitesPage);
    registry->addPageFactory(QStringLiteral("db.units"), createSiteUnitsPage);
    registry->addPageFactory(QStringLiteral("db.bays"), createSiteBaysPage);
    registry->addPageFactory(QStringLiteral("db.unit"), createUnitPage);
}

}  // namespace studio
}  // namespace arp
