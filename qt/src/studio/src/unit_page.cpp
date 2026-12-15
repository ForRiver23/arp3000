#include "unit_page.h"

#include "arp/protocol/modbus_model.h"
#include "arp/studio/param_form.h"
#include "arp/studio/record_buffer.h"
#include "arp/studio/record_grid.h"
#include "arp/studio/schema.h"
#include "arp/studio/seq_in_node.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/widgets.h"
#include "database_pages.h"
#include "field_rules.h"
#include "studio_ui.h"
#include "unit_model.h"

#include <QAction>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QStandardItemModel>
#include <QTabWidget>
#include <QTableView>
#include <QToolBar>
#include <QUndoCommand>
#include <QUndoStack>
#include <QVBoxLayout>

#include <memory>

namespace arp {
namespace studio {

namespace {

const char *const kPointTables[] = {"RTANALOG", "RTDIGITAL", "RTCONTROL", "RTPOWER", "ARPSET"};

/* RTUNITINFO 里关联遥信的列：A/B/C 网通道状态（AYXID、BYXID、CYXID）和 A/B/C 网使用遥信
 * （*CHANNELUSINGYXID），值是遥信号（YXSIGNALID），-1 未配置。 */
bool isChannelSignal(const QString &column) {
    return column == QLatin1String("AYXID") || column == QLatin1String("BYXID") ||
           column == QLatin1String("CYXID") || column == QLatin1String("ACHANNELUSINGYXID") ||
           column == QLatin1String("BCHANNELUSINGYXID") ||
           column == QLatin1String("CCHANNELUSINGYXID");
}

QString cellOf(const StudioStore *store, const QString &table, const QString &key,
               const char *column) {
    const TableDef *def = findTable(table);
    const int row = def == nullptr ? -1 : store->findRow(table, def->primaryKey, key);
    return row < 0 ? QString() : store->cell(table, row, QLatin1String(column));
}

const char *nameColumnOf(const QString &table) {
    if (table == QLatin1String("RTANALOG")) {
        return "YCSIGNALNAME";
    }
    if (table == QLatin1String("RTDIGITAL")) {
        return "YXSIGNALNAME";
    }
    if (table == QLatin1String("RTCONTROL")) {
        return "CTRLSIGNALNAME";
    }
    if (table == QLatin1String("RTPOWER")) {
        return "YMSIGNALNAME";
    }
    return "YSSIGNALNAME";
}

bool positive(const QString &text) {
    bool ok = false;
    const double value = text.trimmed().toDouble(&ok);
    return ok && value > 0.0;
}

/* BAYID 为空或 0：装置不属于间隔。 */
bool noBay(const QString &bayId) {
    return bayId.trimmed().isEmpty() || bayId.trimmed() == QLatin1String("0");
}

void setError(QString *error, const QString &text) {
    if (error != nullptr) {
        *error = text;
    }
}

}  // namespace

UnitPage::UnitPage(const QString &key, const QString &unitId, StudioContext *context,
                   QWidget *parent)
    : RecordPage(
          key,
          StudioUi::tr("装置 %1").arg(recordCaption(context->store(), QStringLiteral("RTUNITINFO"),
                                                    unitId, QStringLiteral("UNITNAME"))),
          StudioUi::tr("数据库组态"), context, parent),
      m_unitId(unitId),
      m_form(nullptr),
      m_move(false),
      m_equipGrid(nullptr),
      m_equipList(nullptr),
      m_equipModel(nullptr),
      m_equipView(nullptr),
      m_equipAdd(nullptr),
      m_equipEdit(nullptr),
      m_equipRemove(nullptr),
      m_importAction(nullptr),
      m_ratioAction(nullptr),
      m_storageAction(nullptr),
      m_linkAction(nullptr),
      m_stateAction(nullptr) {
    addUnitForm();
    addPointGrids();
    addEquipSection();
    watchChoices();
    buildTools();
    connect(tabs(), &QTabWidget::currentChanged, this, [this]() { updateTools(); });
    connect(m_form->buffer(), &RecordBuffer::cellUpdated, this,
            [this](int, int) { refreshDefaults(); });
    connect(m_form->buffer(), &RecordBuffer::reloaded, this, [this]() { refreshDefaults(); });
    refreshEquipList();
    updateTools();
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
                (it.objectKey.startsWith(QStringLiteral("RTUNITINFO:")) &&
                 sameKey(it.objectKey.section(QLatin1Char(':'), 1), m_unitId))) {
                ValidationIssue local = it;
                local.pageKey = page->pageKey();
                out.append(local);
            }
        }
        const int uRow =
            snapshot.findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), m_unitId);
        if (uRow >= 0) {
            const QStringList rules = arp::protocol::extractCombinedModbusRuleLines(
                snapshot.cell(QStringLiteral("RTUNITINFO"), uRow, QStringLiteral("RESINFO")),
                snapshot.cell(QStringLiteral("RTUNITINFO"), uRow, QStringLiteral("RES")));
            if (!rules.isEmpty()) {
                arp::protocol::ModbusUnitModel parsed;
                QString parseErr;
                if (!arp::protocol::parseModbusModelText(rules.join(QLatin1Char(';')), &parsed,
                                                         true, nullptr, &parseErr)) {
                    ValidationIssue modbusErr;
                    modbusErr.level = MessageLevel::Error;
                    modbusErr.ruleId = QStringLiteral("COMM.MODBUS_MODEL");
                    modbusErr.module = StudioUi::tr("数据库组态");
                    modbusErr.text = StudioUi::tr("装置 Modbus 规约解析规则错误：%1").arg(parseErr);
                    modbusErr.pageKey = page->pageKey();
                    modbusErr.objectKey = QStringLiteral("RTUNITINFO#RESINFO");
                    out.append(modbusErr);
                }
            }
        }
        return out;
    });
}

/* 装置参数：精简展示基础归属、通讯接入与双网、主备互备与录波 21 项核心参数；
 * 运行时状态列、随挂载端口自动同步的底层索引（NODEALIAID/SECTID/MAINPORTINSECTID/SLAVEPORTINSECTID/
 * UNITINNODESEQID）、已迁入通讯组态的规约解析列（RES/RESINFO）、未启用 C 网列与底层校验标志不展示。 */
void UnitPage::addUnitForm() {
    const StudioStore *store = context()->store();
    RecordFormSpec form;
    form.table = QStringLiteral("RTUNITINFO");
    form.key = m_unitId;
    form.title = StudioUi::tr("装置参数");
    const QVector<ParamSpec> rawSpecs = tableParamSpecs(form.table);
    QHash<QString, ParamSpec> byColumn;
    for (int i = 0; i < rawSpecs.size(); ++i) {
        byColumn.insert(rawSpecs.at(i).column, rawSpecs.at(i));
    }
    static const char *const kCoreColumns[] = {
        "UNITID",       "UNITNAME",          "SITEID",            "BAYID",
        "UNITMODELID",  "IEDNAME",           "PORTLOGICID",       "PROTOCOL",
        "COMMADDR",     "DOUBLENET",         "IPA",               "PORTA",
        "IPB",          "PORTB",             "AYXID",             "BYXID",
        "ACHANNELUSINGYXID", "BCHANNELUSINGYXID", "UNITLOGICID",  "UNITLOGICNAME",
        "GETWAVEWAY"};
    for (size_t i = 0; i < sizeof(kCoreColumns) / sizeof(kCoreColumns[0]); ++i) {
        const QString col = QLatin1String(kCoreColumns[i]);
        if (byColumn.contains(col)) {
            form.params.append(byColumn.value(col));
        }
    }
    const QString siteId = cellOf(store, form.table, m_unitId, "SITEID");
    for (int i = 0; i < form.params.size(); ++i) {
        ParamSpec &spec = form.params[i];
        if (spec.column == QLatin1String("SITEID")) {
            spec.readOnly = true;
            spec.note = StudioUi::tr("装置建好后不在这里换厂站");
        } else if (spec.column == QLatin1String("UNITMODELID")) {
            spec.label = StudioUi::tr("二次设备模板");
            spec.readOnly = true;
            spec.note = StudioUi::tr("模板只在新建装置时用来生成点表，建好后不能换");
        } else if (spec.column == QLatin1String("BAYID")) {
            spec.label = StudioUi::tr("所属间隔");
            spec.choices.clear();
            spec.choices.append(ParamChoice{QString(), StudioUi::tr("不属于间隔")});
            spec.filterColumn = QStringLiteral("SITEID");
            spec.filterValue = siteId;
        } else if (spec.column == QLatin1String("IEDNAME")) {
            spec.label = StudioUi::tr("IED 名称");
            spec.note = StudioUi::tr("IEC 61850 装置实例名，修改后保存会自动更新点表 MMS 前缀");
        } else if (spec.column == QLatin1String("PORTLOGICID")) {
            spec.label = StudioUi::tr("挂载采集端口");
            spec.kind = ParamKind::Choice;
            spec.choices = portChoices();
            spec.note = StudioUi::tr("切换端口后保存会自动同步节点、板卡、板内口号与名下测点归属");
        } else if (spec.column == QLatin1String("PROTOCOL")) {
            spec.label = StudioUi::tr("通讯规约");
            spec.kind = ParamKind::Choice;
            spec.choices.clear();
            spec.choices.append(ParamChoice{QStringLiteral("0"), StudioUi::tr("未配置")});
            const QString protoTable = QStringLiteral("PROTOCOLS");
            for (int r = 0; store != nullptr && r < store->rowCount(protoTable); ++r) {
                const QString pid =
                    store->cell(protoTable, r, QStringLiteral("PROTOCOLID")).trimmed();
                const QString pname =
                    store->cell(protoTable, r, QStringLiteral("PROTOCOLNAME")).trimmed();
                if (!pid.isEmpty()) {
                    spec.choices.append(ParamChoice{pid, pname.isEmpty() ? pid : pname});
                }
            }
        } else if (spec.column == QLatin1String("COMMADDR")) {
            spec.kind = ParamKind::Integer;
        } else if (spec.column == QLatin1String("PORTA") ||
                   spec.column == QLatin1String("PORTB")) {
            spec.kind = ParamKind::Integer;
        } else if (spec.column == QLatin1String("DOUBLENET")) {
            spec.kind = ParamKind::Choice;
            spec.choices.clear();
            spec.choices.append(ParamChoice{QStringLiteral("0"), StudioUi::tr("单网")});
            spec.choices.append(ParamChoice{QStringLiteral("1"), StudioUi::tr("双网")});
            spec.note = StudioUi::tr("双网时 B网IP 和所在网口的 B 网地址至少填一个");
        } else if (isChannelSignal(spec.column)) {
            // 通道状态、通道使用遥信选本装置的遥信（-1 未配置），不用记点号。
            spec.kind = ParamKind::Choice;
            spec.source = ParamSource::Digital;
            spec.choices.clear();
            spec.choices.append(ParamChoice{QStringLiteral("-1"), StudioUi::tr("未配置")});
            spec.filterColumn = QStringLiteral("UNITID");
            spec.filterValue = m_unitId;
        } else if (spec.column == QLatin1String("UNITLOGICID")) {
            spec.label = StudioUi::tr("主备逻辑编号");
            spec.kind = ParamKind::Integer;
            spec.note = StudioUi::tr("-1 表示独立装置；主备互备装置填相同的正整数逻辑号");
        } else if (spec.column == QLatin1String("UNITLOGICNAME")) {
            spec.label = StudioUi::tr("主备逻辑名称");
        } else if (spec.column == QLatin1String("GETWAVEWAY")) {
            spec.label = StudioUi::tr("录波文件调取方式");
            spec.kind = ParamKind::Choice;
            spec.choices.clear();
            spec.choices.append(ParamChoice{QStringLiteral("-1"), StudioUi::tr("未配置")});
            spec.choices.append(ParamChoice{QStringLiteral("0"), StudioUi::tr("按照时间段调取")});
            spec.choices.append(ParamChoice{QStringLiteral("1"), StudioUi::tr("按照目录调取")});
        }
    }
    m_form = addForm(form);
}

/* 五张点表按 UNITID 过滤，列全部列出；所属设备、关联遥控是下拉。 */
void UnitPage::addPointGrids() {
    const QString titles[] = {StudioUi::tr("遥测"), StudioUi::tr("遥信"), StudioUi::tr("遥控"),
                              StudioUi::tr("遥脉"), StudioUi::tr("遥设")};
    for (size_t i = 0; i < sizeof(kPointTables) / sizeof(kPointTables[0]); ++i) {
        RecordGridSpec grid;
        grid.table = QLatin1String(kPointTables[i]);
        grid.title = titles[i];
        grid.filterColumn = QStringLiteral("UNITID");
        grid.filterValue = m_unitId;
        grid.defaults = carried();
        grid.choices.insert(QStringLiteral("EQUIPID"), [this]() { return equipChoices(); });
        m_pointGrids.insert(grid.table, addGrid(grid));
    }
    m_pointGrids.value(QStringLiteral("RTDIGITAL"))
        ->setColumnChoices(QStringLiteral("LINKCTRLID"), [this]() { return controlChoices(); });
}

/* 一次设备：CFGEQUIP.LINKUNITID
 * 指向本装置的。表格不直接改，换成精简列表（另带位置遥信、关联遥控两列），
 * 弹窗添加、编辑。保存时先存点表、后存设备表，删设备时点上的引用先清掉。 */
void UnitPage::addEquipSection() {
    RecordGridSpec equips;
    equips.table = QStringLiteral("CFGEQUIP");
    equips.title = StudioUi::tr("一次设备");
    equips.filterColumn = QStringLiteral("LINKUNITID");
    equips.filterValue = m_unitId;
    equips.defaults = carried();
    equips.defaults.insert(QStringLiteral("LINKUNITID"), m_unitId);
    equips.saveOrder = 1;
    m_equipGrid = addGrid(equips);
    const int equipTab = tabs()->indexOf(m_equipGrid);
    tabs()->removeTab(equipTab);
    m_equipList = buildEquipTab();
    tabs()->insertTab(equipTab, m_equipList, StudioUi::tr("一次设备"));
}

/* 一次设备、遥控、遥信改了，各表的下拉（所属设备、关联遥控）和设备列表跟着变。 */
void UnitPage::watchChoices() {
    RecordBuffer *watched[] = {m_equipGrid->buffer(),
                               m_pointGrids.value(QStringLiteral("RTDIGITAL"))->buffer(),
                               m_pointGrids.value(QStringLiteral("RTCONTROL"))->buffer()};
    for (size_t i = 0; i < sizeof(watched) / sizeof(watched[0]); ++i) {
        const auto refresh = [this]() {
            const QList<RecordGrid *> all = m_pointGrids.values();
            for (int g = 0; g < all.size(); ++g) {
                all.at(g)->refreshChoices();
            }
            refreshEquipList();
        };
        connect(watched[i], &RecordBuffer::cellUpdated, this, refresh);
        connect(watched[i], &RecordBuffer::inserted, this, refresh);
        connect(watched[i], &RecordBuffer::removed, this, refresh);
        connect(watched[i], &RecordBuffer::reloaded, this, refresh);
    }
    const QList<RecordGrid *> all = m_pointGrids.values();
    for (int g = 0; g < all.size(); ++g) {
        all.at(g)->refreshChoices();
        connect(all.at(g), &RecordGrid::selectionChanged, this, [this]() { updateTools(); });
    }
}

RecordGrid *UnitPage::pointGrid(const QString &table) const { return m_pointGrids.value(table); }

RecordBuffer *UnitPage::equipBuffer() const { return m_equipGrid->buffer(); }

/* 装置参数里现在的值（改了还没保存的也算）。 */
QString UnitPage::formValue(const QString &column) const {
    RecordBuffer *buffer = m_form->buffer();
    const TableDef *def = buffer->definition();
    const int index = def == nullptr ? -1 : def->indexOf(column);
    return index < 0 || buffer->count() == 0 ? QString() : buffer->value(0, index);
}

/* 新加的点、设备从装置带过去的列：按装置参数里现在的值（改了间隔还没保存时也跟着变）。装置上空着的列不带，
 * 新行用表结构的缺省值（例如逻辑节点没配时 NODEALIAID 是 0，不是空）。 */
QHash<QString, QString> UnitPage::carried() const {
    QHash<QString, QString> values;
    const char *columns[] = {"SITEID", "BAYID", "UNITMODELID", "NODEALIAID"};
    for (size_t i = 0; i < sizeof(columns) / sizeof(columns[0]); ++i) {
        const QString value =
            m_form == nullptr ? QString() : formValue(QLatin1String(columns[i])).trimmed();
        if (!value.isEmpty()) {
            values.insert(QLatin1String(columns[i]), value);
        }
    }
    return values;
}

/* 装置参数改了：各表的缺省值跟上（清空了的列不再带）；所属设备的下拉里同间隔的设备也跟着间隔变。 */
void UnitPage::refreshDefaults() {
    const QHash<QString, QString> now = carried();
    const char *columns[] = {"SITEID", "BAYID", "UNITMODELID", "NODEALIAID"};
    const QList<RecordGrid *> all = grids();
    for (int g = 0; g < all.size(); ++g) {
        QHash<QString, QString> defaults = all.at(g)->rowDefaults();
        for (size_t i = 0; i < sizeof(columns) / sizeof(columns[0]); ++i) {
            defaults.remove(QLatin1String(columns[i]));
        }
        for (QHash<QString, QString>::const_iterator it = now.constBegin(); it != now.constEnd();
             ++it) {
            defaults.insert(it.key(), it.value());
        }
        all.at(g)->setRowDefaults(defaults);
        all.at(g)->refreshChoices();
    }
}

/* 五张点表和一次设备里不在 bayId 这个间隔的行数。 */
int UnitPage::rowsOutside(const QString &bayId) const {
    int count = 0;
    const QList<RecordGrid *> all = grids();
    for (int g = 0; g < all.size(); ++g) {
        const RecordBuffer *buffer = all.at(g)->buffer();
        const TableDef *def = buffer->definition();
        const int column = def == nullptr || buffer->table() == QLatin1String("RTUNITINFO")
                               ? -1
                               : def->indexOf(QStringLiteral("BAYID"));
        if (column < 0) {
            continue;
        }
        const QString expected =
            noBay(bayId) ? blankValue(def->columns.at(column)).trimmed() : bayId.trimmed();
        for (int i = 0; i < buffer->count(); ++i) {
            count += buffer->value(i, column).trimmed() != expected ? 1 : 0;
        }
    }
    return count;
}

QString UnitPage::bayLabel(const QString &bayId) const {
    return noBay(bayId) ? StudioUi::tr("不属于间隔")
                        : recordCaption(context()->store(), QStringLiteral("CFGBAY"),
                                        bayId.trimmed(), QStringLiteral("BAYNAME"));
}

UnitPage::Answer UnitPage::askMove(const QString &from, const QString &to, int rows) {
    // 自检里窗口不上屏，不弹框，按缺省的「同时移动」。
    const QWidget *top = window();
    if (top == nullptr || !top->isVisible() || top->testAttribute(Qt::WA_DontShowOnScreen)) {
        return Answer::Move;
    }
    QMessageBox box(this);
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(StudioUi::tr("装置换间隔"));
    box.setText(StudioUi::tr("装置从「%1」换到「%2」。名下还有 %3 个点或一次设备不在新间隔，"
                             "是否同时移过去？")
                    .arg(bayLabel(from), bayLabel(to))
                    .arg(rows));
    QPushButton *move = box.addButton(StudioUi::tr("同时移动"), QMessageBox::AcceptRole);
    QPushButton *only = box.addButton(StudioUi::tr("只改装置"), QMessageBox::ActionRole);
    QPushButton *cancel = box.addButton(StudioUi::tr("取消"), QMessageBox::RejectRole);
    box.setDefaultButton(move);
    box.setEscapeButton(cancel);
    box.exec();
    if (box.clickedButton() == move) {
        return Answer::Move;
    }
    return box.clickedButton() == only ? Answer::UnitOnly : Answer::Cancel;
}

bool UnitPage::save(QString *error) {
    m_move = false;
    const StudioStore *store = context()->store();
    m_oldIedName = cellOf(store, QStringLiteral("RTUNITINFO"), m_unitId, "IEDNAME").trimmed();
    m_newIedName = formValue(QStringLiteral("IEDNAME")).trimmed();
    if (!recordDeleted()) {
        const QString before =
            cellOf(store, QStringLiteral("RTUNITINFO"), m_unitId, "BAYID").trimmed();
        const QString after = formValue(QStringLiteral("BAYID")).trimmed();
        const int rows = before == after ? 0 : rowsOutside(after);
        if (rows > 0) {
            const Answer answer = askMove(before, after, rows);
            if (answer == Answer::Cancel) {
                setError(error, StudioUi::tr("没有保存：装置换间隔时选了取消"));
                return false;
            }
            m_move = answer == Answer::Move;
            m_moveTo = after;
        }
    }
    const bool ok = RecordPage::save(error);
    m_move = false;
    return ok;
}

/* 选了「同时移动」：在同一次保存里把五张点表和一次设备里名下的行改到新间隔。 */
void UnitPage::moveToBay() {
    const QList<RecordGrid *> all = grids();
    for (int g = 0; g < all.size(); ++g) {
        RecordBuffer *buffer = all.at(g)->buffer();
        const TableDef *def = buffer->definition();
        const int column = def == nullptr || buffer->table() == QLatin1String("RTUNITINFO")
                               ? -1
                               : def->indexOf(QStringLiteral("BAYID"));
        if (column < 0) {
            continue;
        }
        const QString target =
            noBay(m_moveTo) ? blankValue(def->columns.at(column)) : m_moveTo;
        for (int i = 0; i < buffer->count(); ++i) {
            if (buffer->value(i, column).trimmed() != target.trimmed()) {
                buffer->setValue(i, column, target);
            }
        }
    }
}

/* 改了 61850 装置（模板 UNITTYPE 6）的 IEDNAME：五张点表里 MMSVARNAME 的前缀跟着换。 */
void UnitPage::renameMmsPrefix() {
    if (m_newIedName.isEmpty() || m_newIedName == m_oldIedName) {
        return;
    }
    const StudioStore *store = context()->store();
    const QString modelId =
        cellOf(store, QStringLiteral("RTUNITINFO"), m_unitId, "UNITMODELID").trimmed();
    if (!sameKey(cellOf(store, QStringLiteral("CFGUNITMODEL"), modelId, "UNITTYPE").trimmed(),
                 QStringLiteral("6"))) {
        return;
    }
    const QString templateIed =
        cellOf(store, QStringLiteral("CFGUNITMODEL"), modelId, "SERVERNAME61850").trimmed();
    const QString oldPrefix = m_oldIedName.isEmpty() ? templateIed : m_oldIedName;
    if (oldPrefix.isEmpty()) {
        return;
    }
    const QList<RecordGrid *> all = m_pointGrids.values();
    static const char *const kMmsCols[2] = {"MMSVARNAME", "YTSTOPMMSVARNAME"};
    for (int g = 0; g < all.size(); ++g) {
        RecordBuffer *buffer = all.at(g)->buffer();
        for (int c = 0; c < 2; ++c) {
            const int mmsCol = buffer->definition()->indexOf(QLatin1String(kMmsCols[c]));
            for (int i = 0; mmsCol >= 0 && i < buffer->count(); ++i) {
                const QString cur = buffer->value(i, mmsCol).trimmed();
                if (cur.isEmpty()) {
                    continue;
                }
                QString next = replaceMmsIedPrefix(cur, oldPrefix, m_newIedName);
                if (next == cur && !templateIed.isEmpty() && templateIed != oldPrefix) {
                    next = replaceMmsIedPrefix(cur, templateIed, m_newIedName);
                }
                if (next != cur) {
                    buffer->setValue(i, mmsCol, next);
                }
            }
        }
    }
}

/* 挂载采集端口下拉：列本厂站（多节点时优先匹配本装置所属逻辑节点）的全部采集口（PORTUSAGE != 0），
 * 便于在装置参数页直接挂接、改挂或卸下。 */
QVector<ParamChoice> UnitPage::portChoices() const {
    QVector<ParamChoice> choices;
    choices.append(ParamChoice{QString(), StudioUi::tr("（未挂端口）")});
    const StudioStore *store = context()->store();
    const QString portsTable = QStringLiteral("CFGCOMMPORT");
    const QString boardsTable = QStringLiteral("CFGSECTION");
    const QString protoTable = QStringLiteral("PROTOCOLS");
    const QString nodesTable = QStringLiteral("RTNODEINFO");
    const QString unitSite = cellOf(store, QStringLiteral("RTUNITINFO"), m_unitId, "SITEID").trimmed();
    const QString unitNode = cellOf(store, QStringLiteral("RTUNITINFO"), m_unitId, "NODEALIAID").trimmed();
    QHash<QString, QString> nodeSiteByAlias;
    QHash<QString, QString> nodeNameByAlias;
    for (int r = 0; r < store->rowCount(nodesTable); ++r) {
        const QString alias = store->cell(nodesTable, r, QStringLiteral("NODEALIAID")).trimmed();
        if (!alias.isEmpty() && !nodeSiteByAlias.contains(alias)) {
            nodeSiteByAlias.insert(alias, store->cell(nodesTable, r, QStringLiteral("SITEID")).trimmed());
            nodeNameByAlias.insert(alias, store->cell(nodesTable, r, QStringLiteral("NODEALIANAME")).trimmed());
        }
    }
    QSet<QString> unitNodeLogicIds;
    if (!unitNode.isEmpty() && !sameKey(unitNode, QStringLiteral("0"))) {
        for (int r = 0; r < store->rowCount(portsTable); ++r) {
            if (sameKey(store->cell(portsTable, r, QStringLiteral("NODEALIAID")), unitNode)) {
                const QString lid = store->cell(portsTable, r, QStringLiteral("PORTLOGICID")).trimmed();
                if (!lid.isEmpty()) {
                    unitNodeLogicIds.insert(lid);
                }
            }
        }
    }
    for (int r = 0; r < store->rowCount(portsTable); ++r) {
        const QString usage = store->cell(portsTable, r, QStringLiteral("PORTUSAGE")).trimmed();
        if (!usage.isEmpty() && sameKey(usage, QStringLiteral("0"))) {
            continue;  // 0 为监控口，只挂转发通道，不挂采集装置。
        }
        const QString logicId = store->cell(portsTable, r, QStringLiteral("PORTLOGICID")).trimmed();
        if (logicId.isEmpty()) {
            continue;
        }
        const QString portNode = store->cell(portsTable, r, QStringLiteral("NODEALIAID")).trimmed();
        if (!unitSite.isEmpty() && nodeSiteByAlias.contains(portNode) &&
            !sameKey(nodeSiteByAlias.value(portNode), unitSite)) {
            continue;
        }
        // 多节点下若不同节点存在相同 PORTLOGICID，仅保留本装置所属节点上的该逻辑口，防止下拉同值歧义串绑。
        if (!unitNode.isEmpty() && !sameKey(unitNode, QStringLiteral("0")) &&
            !sameKey(portNode, unitNode) && unitNodeLogicIds.contains(logicId)) {
            continue;
        }
        const QString portName = store->cell(portsTable, r, QStringLiteral("PORTNAME")).trimmed();
        const QString sectId = store->cell(portsTable, r, QStringLiteral("SECTID")).trimmed();
        const QString boardName = cellOf(store, boardsTable, sectId, "SECTNAME").trimmed();
        const QString protoId = store->cell(portsTable, r, QStringLiteral("PORTPROTOCOLID")).trimmed();
        const int protoRow = store->findRow(protoTable, QStringLiteral("PROTOCOLID"), protoId);
        const QString protoName =
            protoRow < 0 ? QString()
                         : store->cell(protoTable, protoRow, QStringLiteral("PROTOCOLNAME")).trimmed();
        QString label = portName.isEmpty() ? StudioUi::tr("逻辑口 %1").arg(logicId) : portName;
        if (!boardName.isEmpty()) {
            label = StudioUi::tr("%1 / %2").arg(boardName, label);
        }
        const QString nodeName = nodeNameByAlias.value(portNode);
        if (!nodeName.isEmpty()) {
            label = StudioUi::tr("%1 / %2").arg(nodeName, label);
        }
        if (!protoName.isEmpty()) {
            label += StudioUi::tr(" · %1").arg(protoName);
        }
        choices.append(ParamChoice{logicId, label});
    }
    return choices;
}

/* 装置页改了挂载端口：在同一次保存里自动补齐 NODEALIAID、SECTID、MAINPORTINSECTID、缺省规约/地址，
 * 并同步名下五张点表的 NODEALIAID，保证前置机与通讯组态树完全一致。 */
void UnitPage::syncMountedPort() {
    if (m_form == nullptr || m_form->buffer() == nullptr || m_form->buffer()->count() == 0) {
        return;
    }
    const StudioStore *store = context()->store();
    const QString oldLogic =
        cellOf(store, QStringLiteral("RTUNITINFO"), m_unitId, "PORTLOGICID").trimmed();
    const QString newLogic = formValue(QStringLiteral("PORTLOGICID")).trimmed();
    if (sameKey(oldLogic, newLogic)) {
        return;
    }
    RecordBuffer *unitBuf = m_form->buffer();
    const TableDef *unitDef = unitBuf->definition();
    if (unitDef == nullptr) {
        return;
    }
    const auto setUnit = [unitBuf, unitDef](const char *col, const QString &val) {
        const int idx = unitDef->indexOf(QLatin1String(col));
        if (idx >= 0) {
            unitBuf->setValue(0, idx, val);
        }
    };
    if (newLogic.isEmpty()) {
        setUnit("SECTID", QString());
        setUnit("MAINPORTINSECTID", QString());
        setUnit("SLAVEPORTINSECTID", QString());
        return;
    }
    const QString portsTable = QStringLiteral("CFGCOMMPORT");
    const QString curNode = formValue(QStringLiteral("NODEALIAID")).trimmed();
    int portRow = -1;
    if (!curNode.isEmpty() && !sameKey(curNode, QStringLiteral("0"))) {
        for (int r = 0; r < store->rowCount(portsTable); ++r) {
            if (sameKey(store->cell(portsTable, r, QStringLiteral("NODEALIAID")), curNode) &&
                sameKey(store->cell(portsTable, r, QStringLiteral("PORTLOGICID")), newLogic)) {
                portRow = r;
                break;
            }
        }
    }
    if (portRow < 0) {
        const QString unitSite = formValue(QStringLiteral("SITEID")).trimmed();
        const QString nodesTable = QStringLiteral("RTNODEINFO");
        for (int r = 0; r < store->rowCount(portsTable); ++r) {
            if (!sameKey(store->cell(portsTable, r, QStringLiteral("PORTLOGICID")), newLogic)) {
                continue;
            }
            const QString candNode =
                store->cell(portsTable, r, QStringLiteral("NODEALIAID")).trimmed();
            const int nRow = store->findRow(nodesTable, QStringLiteral("NODEALIAID"), candNode);
            if (unitSite.isEmpty() || nRow < 0 ||
                sameKey(store->cell(nodesTable, nRow, QStringLiteral("SITEID")), unitSite)) {
                portRow = r;
                break;
            }
        }
    }
    if (portRow < 0) {
        portRow = store->findRow(portsTable, QStringLiteral("PORTLOGICID"), newLogic);
    }
    if (portRow < 0) {
        return;
    }
    const QString portNode = store->cell(portsTable, portRow, QStringLiteral("NODEALIAID")).trimmed();
    const QString portSect = store->cell(portsTable, portRow, QStringLiteral("SECTID")).trimmed();
    const QString portInSect =
        store->cell(portsTable, portRow, QStringLiteral("PORTINSECTID")).trimmed();
    const QString portProto =
        store->cell(portsTable, portRow, QStringLiteral("PORTPROTOCOLID")).trimmed();
    const QString oldNode = formValue(QStringLiteral("NODEALIAID")).trimmed();
    const QString oldSect = formValue(QStringLiteral("SECTID")).trimmed();
    setUnit("NODEALIAID", portNode);
    setUnit("SECTID", portSect);
    setUnit("MAINPORTINSECTID", portInSect);
    if (!sameKey(oldNode, portNode) || !sameKey(oldSect, portSect)) {
        setUnit("SLAVEPORTINSECTID", QString());
    }
    const QString curProto = formValue(QStringLiteral("PROTOCOL")).trimmed();
    if ((curProto.isEmpty() || curProto == QLatin1String("0")) && !portProto.isEmpty() &&
        portProto != QLatin1String("0")) {
        setUnit("PROTOCOL", portProto);
    }
    const QString curAddr = formValue(QStringLiteral("COMMADDR")).trimmed();
    if (curAddr.isEmpty() || curAddr == QLatin1String("0")) {
        QSet<qlonglong> used;
        const QString unitsTable = QStringLiteral("RTUNITINFO");
        for (int r = 0; r < store->rowCount(unitsTable); ++r) {
            if (sameKey(store->primaryKeyOf(unitsTable, r), m_unitId)) {
                continue;
            }
            if (!sameKey(store->cell(unitsTable, r, QStringLiteral("PORTLOGICID")), newLogic) ||
                (!portNode.isEmpty() &&
                 !sameKey(store->cell(unitsTable, r, QStringLiteral("NODEALIAID")), portNode))) {
                continue;
            }
            bool ok = false;
            const qlonglong a =
                store->cell(unitsTable, r, QStringLiteral("COMMADDR")).trimmed().toLongLong(&ok);
            if (ok && a > 0) {
                used.insert(a);
            }
        }
        qlonglong next = 1;
        while (used.contains(next)) {
            ++next;
        }
        setUnit("COMMADDR", QString::number(next));
    }
    // 同步五张点表的 NODEALIAID。
    const QList<RecordGrid *> all = m_pointGrids.values();
    for (int g = 0; g < all.size(); ++g) {
        RecordBuffer *buffer = all.at(g)->buffer();
        const int nodeCol = buffer->definition()->indexOf(QStringLiteral("NODEALIAID"));
        for (int i = 0; nodeCol >= 0 && i < buffer->count(); ++i) {
            if (!sameKey(buffer->value(i, nodeCol), portNode)) {
                buffer->setValue(i, nodeCol, portNode);
            }
        }
    }
}

bool UnitPage::beforeSave(QString *error) {
    if (m_move) {
        moveToBay();
    }
    syncMountedPort();
    renameMmsPrefix();
    return syncStore(QStringLiteral("RTANALOG"), QStringLiteral("1"), error) &&
           syncStore(QStringLiteral("RTPOWER"), QStringLiteral("3"), error);
}

/* 点表写回之后：重算本装置的 61850 变量与 SOE 关联，再按逻辑节点重排节点内序号。 */
bool UnitPage::afterBuffersSaved(QString *error) {
    StudioStore *store = context()->store();
    if (!store->syncUnit61850Assoc(m_unitId, error)) {
        return false;
    }
    const QString alias =
        cellOf(store, QStringLiteral("RTUNITINFO"), m_unitId, "NODEALIAID").trimmed();
    if (!alias.isEmpty() && alias != QLatin1String("0")) {
        return rebuildSeqInNode(store, alias, nullptr, error);
    }
    return true;
}

/* 所属设备的下拉：本装置的一次设备（页里的副本，新加还没保存的也算），以及同间隔里挂在别的装置下的设备
 * （点也可以属于它，例如刀闸的位置信号来自另一台装置）。 */
QVector<ParamChoice> UnitPage::equipChoices() const {
    QVector<ParamChoice> choices;
    if (m_equipGrid == nullptr) {
        return choices;
    }
    RecordBuffer *buffer = m_equipGrid->buffer();
    const int name = buffer->definition()->indexOf(QStringLiteral("EQUIPNAME"));
    for (int i = 0; i < buffer->count(); ++i) {
        choices.append(ParamChoice{buffer->keyOf(i), buffer->value(i, name)});
    }
    const StudioStore *store = context()->store();
    const QString bay = formValue(QStringLiteral("BAYID")).trimmed();
    const QString table = QStringLiteral("CFGEQUIP");
    for (int r = 0; !noBay(bay) && r < store->rowCount(table); ++r) {
        const QString id = store->primaryKeyOf(table, r);
        if (sameKey(store->cell(table, r, QStringLiteral("BAYID")), bay) &&
            !sameKey(store->cell(table, r, QStringLiteral("LINKUNITID")), m_unitId) &&
            buffer->findKey(id) < 0) {
            choices.append(ParamChoice{id, store->cell(table, r, QStringLiteral("EQUIPNAME"))});
        }
    }
    return choices;
}

QVector<ParamChoice> UnitPage::controlChoices() const {
    QVector<ParamChoice> choices;
    RecordBuffer *buffer = m_pointGrids.value(QStringLiteral("RTCONTROL"))->buffer();
    const int name = buffer->definition()->indexOf(QStringLiteral("CTRLSIGNALNAME"));
    for (int i = 0; i < buffer->count(); ++i) {
        choices.append(ParamChoice{buffer->keyOf(i), buffer->value(i, name)});
    }
    return choices;
}

QVector<ParamChoice> UnitPage::digitalChoices() const {
    QVector<ParamChoice> choices;
    RecordBuffer *buffer = m_pointGrids.value(QStringLiteral("RTDIGITAL"))->buffer();
    const int name = buffer->definition()->indexOf(QStringLiteral("YXSIGNALNAME"));
    for (int i = 0; i < buffer->count(); ++i) {
        choices.append(ParamChoice{buffer->keyOf(i), buffer->value(i, name)});
    }
    return choices;
}

/* 所属间隔（装置参数里现在选的）在库里的一列。 */
QString UnitPage::bayCell(const char *column) const {
    const QString bay = formValue(QStringLiteral("BAYID")).trimmed();
    return noBay(bay) ? QString()
                      : cellOf(context()->store(), QStringLiteral("CFGBAY"), bay, column).trimmed();
}

int UnitPage::lineOf(RecordBuffer *buffer, const QString &key) const {
    return key.trimmed().isEmpty() ? -1 : buffer->findKey(key.trimmed());
}

/* value 为空表示解除关联：写这一列的空白值（NOT NULL 的 EQUIPID 写 0）。 */
void UnitPage::setCell(RecordBuffer *buffer, int line, const char *column, const QString &value,
                       QUndoCommand *parent) {
    const int c = buffer->definition()->indexOf(QLatin1String(column));
    if (line < 0 || c < 0) {
        return;
    }
    const QString stored =
        value.isEmpty() ? blankValue(buffer->definition()->columns.at(c)) : value;
    if (buffer->value(line, c) != stored) {
        RecordBuffer::makeSetCell(buffer, line, c, stored, parent);
    }
}

QString UnitPage::pointName(const char *table, const QString &id) const {
    RecordGrid *grid = m_pointGrids.value(QLatin1String(table));
    if (grid != nullptr) {
        const int line = lineOf(grid->buffer(), id);
        if (line >= 0) {
            return grid->buffer()->value(line, grid->buffer()->definition()->indexOf(QLatin1String(
                                                   nameColumnOf(QLatin1String(table)))));
        }
    }
    const QString name =
        cellOf(context()->store(), QLatin1String(table), id, nameColumnOf(QLatin1String(table)));
    return name.isEmpty() ? id : name;
}

int UnitPage::importPoints(const QVector<ImportedPoint> &points) {
    if (points.isEmpty()) {
        return 0;
    }
    QUndoCommand *macro = new QUndoCommand(StudioUi::tr("信号导入 %1 个点").arg(points.size()));
    QHash<QString, QStringList> taken;
    QHash<QString, int> next;
    int added = 0;
    for (int i = 0; i < points.size(); ++i) {
        const QString table = points.at(i).table;
        RecordGrid *grid = m_pointGrids.value(table);
        if (grid == nullptr) {
            continue;
        }
        RecordBuffer *buffer = grid->buffer();
        const TableDef *def = buffer->definition();
        if (!taken.contains(table)) {
            taken.insert(table, buffer->keys());
            next.insert(table, buffer->count());
        }
        RecordRow row = points.at(i).row;
        const QString id = context()->store()->suggestId(table, taken.value(table));
        taken[table].append(id);
        row[def->indexOf(def->primaryKey)] = id;
        // 点挂在本装置、装置参数里现在的间隔下。
        row[def->indexOf(QStringLiteral("UNITID"))] = m_unitId;
        row[def->indexOf(QStringLiteral("BAYID"))] = formValue(QStringLiteral("BAYID"));
        RecordBuffer::makeInsert(buffer, next[table]++, row, macro);
        ++added;
    }
    undoStack()->push(macro);
    return added;
}

bool UnitPage::applyRatio(RecordGrid *grid, const QList<int> &lines, Ratio ratio, QString *error) {
    const QString table = grid != nullptr ? grid->buffer()->table() : QString();
    if (table != QLatin1String("RTANALOG") && table != QLatin1String("RTPOWER")) {
        *error = StudioUi::tr("变比只用在遥测、遥脉上");
        return false;
    }
    if (lines.isEmpty()) {
        *error = StudioUi::tr("先选中要改变比的点");
        return false;
    }
    if (ratio != Ratio::Clear && noBay(formValue(QStringLiteral("BAYID")))) {
        *error = StudioUi::tr("装置不属于间隔，没有间隔的 PT、CT 变比");
        return false;
    }
    const QString pt = bayCell("PT");
    const QString ct = bayCell("CT");
    if ((ratio == Ratio::Pt || ratio == Ratio::PtCt) && !positive(pt)) {
        *error = StudioUi::tr("所属间隔还没有填 PT 变比（在「间隔配置」里填）");
        return false;
    }
    if ((ratio == Ratio::Ct || ratio == Ratio::PtCt) && !positive(ct)) {
        *error = StudioUi::tr("所属间隔还没有填 CT 变比（在「间隔配置」里填）");
        return false;
    }
    QString value = QStringLiteral("0");
    if (ratio == Ratio::Pt) {
        value = QString::number(pt.toDouble(), 'g', 12);
    } else if (ratio == Ratio::Ct) {
        value = QString::number(ct.toDouble(), 'g', 12);
    } else if (ratio == Ratio::PtCt) {
        value = QString::number(pt.toDouble() * ct.toDouble(), 'g', 12);
    }
    QUndoCommand *macro = new QUndoCommand(StudioUi::tr("应用间隔变比"));
    for (int i = 0; i < lines.size(); ++i) {
        setCell(grid->buffer(), lines.at(i), "PTORCT", value, macro);
    }
    undoStack()->push(macro);
    return true;
}

bool UnitPage::applyStorage(RecordGrid *grid, const QList<int> &lines, int mode, int period,
                            QString *error) {
    const QString table = grid != nullptr ? grid->buffer()->table() : QString();
    if (table != QLatin1String("RTANALOG") && table != QLatin1String("RTPOWER")) {
        *error = StudioUi::tr("历史存储只用在遥测、遥脉上");
        return false;
    }
    if (lines.isEmpty()) {
        *error = StudioUi::tr("先选中要设置存储的点");
        return false;
    }
    if (mode < 0 || mode > 2) {
        *error = StudioUi::tr("存储方式只能是不存储、分钟级或秒级");
        return false;
    }
    if (mode == 1 && (period <= 0 || 1440 % period != 0)) {
        *error = StudioUi::tr("分钟级存储的周期要是正整数分钟，并且能整除 1440（一天）");
        return false;
    }
    if (mode == 2 && period <= 0) {
        *error = StudioUi::tr("秒级存储的周期要是正整数秒");
        return false;
    }
    QUndoCommand *macro = new QUndoCommand(StudioUi::tr("批量设置历史存储"));
    for (int i = 0; i < lines.size(); ++i) {
        setCell(grid->buffer(), lines.at(i), "STOREMODE", QString::number(mode), macro);
        setCell(grid->buffer(), lines.at(i), "STOREPERIOD",
                mode == 0 ? QStringLiteral("0") : QString::number(period), macro);
    }
    undoStack()->push(macro);
    return true;
}

int UnitPage::linkEquip(RecordGrid *grid, const QList<int> &lines, const QString &equipId) {
    if (grid == nullptr || lines.isEmpty()) {
        return 0;
    }
    QUndoCommand *macro = new QUndoCommand(StudioUi::tr("批量关联一次设备"));
    for (int i = 0; i < lines.size(); ++i) {
        setCell(grid->buffer(), lines.at(i), "EQUIPID", equipId, macro);
    }
    undoStack()->push(macro);
    return lines.size();
}

/* 一台设备现在的样子。位置遥信、关联遥控不在本装置的点表里时照原样带着（编辑时不清掉别的装置的点）。
 */
EquipEdit UnitPage::equipEditOf(const QString &equipId) const {
    EquipEdit edit;
    RecordBuffer *buffer = m_equipGrid->buffer();
    const int line = lineOf(buffer, equipId);
    if (line < 0) {
        return edit;
    }
    const char *columns[] = {"EQUIPNAME", "EQUIPMONLABEL", "EQUIPTYPE",  "EQUIPDISPLABEL",
                             "VOLTID",    "WFEQUIPSN",     "LINKUNITID", "STATEYXID"};
    for (size_t i = 0; i < sizeof(columns) / sizeof(columns[0]); ++i) {
        edit.values.insert(
            QLatin1String(columns[i]),
            buffer->value(line, buffer->definition()->indexOf(QLatin1String(columns[i]))));
    }
    const QString state = edit.values.value(QStringLiteral("STATEYXID")).trimmed();
    RecordBuffer *yx = m_pointGrids.value(QStringLiteral("RTDIGITAL"))->buffer();
    RecordBuffer *yk = m_pointGrids.value(QStringLiteral("RTCONTROL"))->buffer();
    if (!state.isEmpty() && state != QLatin1String("-1")) {
        edit.stateYx = state;
        const int stateLine = lineOf(yx, state);
        const QString link =
            stateLine >= 0
                ? yx->value(stateLine, yx->definition()->indexOf(QStringLiteral("LINKCTRLID")))
                : cellOf(context()->store(), QStringLiteral("RTDIGITAL"), state, "LINKCTRLID");
        if (!link.trimmed().isEmpty() && link.trimmed() != QLatin1String("0")) {
            edit.control = link.trimmed();
        }
    }
    if (edit.control.isEmpty()) {
        const int equipColumn = yk->definition()->indexOf(QStringLiteral("EQUIPID"));
        for (int i = 0; i < yk->count(); ++i) {
            if (sameKey(yk->value(i, equipColumn), equipId)) {
                edit.control = yk->keyOf(i);
                break;
            }
        }
    }
    return edit;
}

QString UnitPage::applyEquipEdit(const QString &equipId, const EquipEdit &edit) {
    RecordBuffer *equip = m_equipGrid->buffer();
    RecordBuffer *yx = m_pointGrids.value(QStringLiteral("RTDIGITAL"))->buffer();
    RecordBuffer *yk = m_pointGrids.value(QStringLiteral("RTCONTROL"))->buffer();
    const EquipEdit before = equipId.isEmpty() ? EquipEdit() : equipEditOf(equipId);
    QUndoCommand *macro = new QUndoCommand(equipId.isEmpty() ? StudioUi::tr("添加一次设备")
                                                             : StudioUi::tr("编辑一次设备"));
    QString id = equipId;
    QHash<QString, QString> values = edit.values;
    values.insert(QStringLiteral("STATEYXID"),
                  edit.stateYx.isEmpty() ? QStringLiteral("-1") : edit.stateYx);
    if (id.isEmpty()) {
        RecordRow row = equip->newRow(m_equipGrid->rowDefaults());
        const TableDef *def = equip->definition();
        id = row.value(def->indexOf(def->primaryKey));
        for (QHash<QString, QString>::const_iterator it = values.constBegin();
             it != values.constEnd(); ++it) {
            const int c = def->indexOf(it.key());
            if (c >= 0) {
                row[c] = it.value();
            }
        }
        RecordBuffer::makeInsert(equip, equip->count(), row, macro);
    } else {
        const int line = lineOf(equip, id);
        for (QHash<QString, QString>::const_iterator it = values.constBegin();
             it != values.constEnd(); ++it) {
            setCell(equip, line, it.key().toLatin1().constData(), it.value(), macro);
        }
    }
    // 改绑、清空：旧的位置遥信不再指向旧遥控，旧遥控不再挂在这台设备上（只改得到本装置的点）。
    if (!before.stateYx.isEmpty() && before.stateYx != edit.stateYx) {
        setCell(yx, lineOf(yx, before.stateYx), "LINKCTRLID", QString(), macro);
    }
    if (!before.control.isEmpty() && before.control != edit.control) {
        setCell(yk, lineOf(yk, before.control), "EQUIPID", QString(), macro);
    }
    // 新的位置遥信、遥控挂到这台设备上，位置遥信指向遥控（运行时据此弹「遥控…」、进操作票、做五防）。
    if (!edit.stateYx.isEmpty()) {
        setCell(yx, lineOf(yx, edit.stateYx), "EQUIPID", id, macro);
        setCell(yx, lineOf(yx, edit.stateYx), "LINKCTRLID", edit.control, macro);
    }
    if (!edit.control.isEmpty()) {
        setCell(yk, lineOf(yk, edit.control), "EQUIPID", id, macro);
    }
    undoStack()->push(macro);
    return id;
}

/* 别的装置的点里，所属设备（EQUIPID）是这台设备的行数（库里现有的）。 */
int UnitPage::outsideEquipRefs(const QString &equipId) const {
    const StudioStore *store = context()->store();
    int count = 0;
    for (size_t t = 0; t < sizeof(kPointTables) / sizeof(kPointTables[0]); ++t) {
        const QString table = QLatin1String(kPointTables[t]);
        for (int r = 0; r < store->rowCount(table); ++r) {
            if (sameKey(store->cell(table, r, QStringLiteral("EQUIPID")), equipId) &&
                !sameKey(store->cell(table, r, QStringLiteral("UNITID")), m_unitId)) {
                ++count;
            }
        }
    }
    return count;
}

bool UnitPage::removeEquip(const QString &equipId, QString *error) {
    RecordBuffer *equip = m_equipGrid->buffer();
    const int line = lineOf(equip, equipId);
    if (line < 0) {
        setError(error, StudioUi::tr("没有这台一次设备"));
        return false;
    }
    const int outside = outsideEquipRefs(equipId);
    if (outside > 0) {
        setError(error, StudioUi::tr("别的装置还有 %1 个点属于这台一次设备。先在那些装置页里把点的"
                                     "所属设备改掉，再删除。")
                            .arg(outside));
        return false;
    }
    QUndoCommand *macro = new QUndoCommand(StudioUi::tr("删除一次设备"));
    // 先清掉点上对它的引用（保存时点表先存、设备表后存），免得留下悬空的设备号。
    const QList<RecordGrid *> all = m_pointGrids.values();
    for (int g = 0; g < all.size(); ++g) {
        RecordBuffer *buffer = all.at(g)->buffer();
        const int column = buffer->definition()->indexOf(QStringLiteral("EQUIPID"));
        for (int i = 0; column >= 0 && i < buffer->count(); ++i) {
            if (sameKey(buffer->value(i, column), equipId)) {
                RecordBuffer::makeSetCell(
                    buffer, i, column, blankValue(buffer->definition()->columns.at(column)), macro);
            }
        }
    }
    const EquipEdit before = equipEditOf(equipId);
    if (!before.stateYx.isEmpty()) {
        RecordBuffer *yx = m_pointGrids.value(QStringLiteral("RTDIGITAL"))->buffer();
        setCell(yx, lineOf(yx, before.stateYx), "LINKCTRLID", QString(), macro);
    }
    RecordBuffer::makeRemove(equip, line, macro);
    undoStack()->push(macro);
    return true;
}

void UnitPage::setControlState(const QString &controlId, const QString &yxId) {
    RecordBuffer *yx = m_pointGrids.value(QStringLiteral("RTDIGITAL"))->buffer();
    const int column = yx->definition()->indexOf(QStringLiteral("LINKCTRLID"));
    QUndoCommand *macro = new QUndoCommand(StudioUi::tr("设置遥控的状态信号"));
    for (int i = 0; i < yx->count(); ++i) {
        if (sameKey(yx->value(i, column), controlId) && !sameKey(yx->keyOf(i), yxId)) {
            RecordBuffer::makeSetCell(yx, i, column,
                                      blankValue(yx->definition()->columns.at(column)), macro);
        }
    }
    if (!yxId.isEmpty()) {
        setCell(yx, lineOf(yx, yxId), "LINKCTRLID", controlId, macro);
    }
    undoStack()->push(macro);
}

/* 遥测（SIGTYPE 1）、遥脉（SIGTYPE 3）改了存储方式、周期、名称：同一次保存里增删改 HTDAYSTORE
 * 的登记（对齐 NS3000 的历史存储配置），arp_hisstore 按它采样，曲线、报表按它查。 */
bool UnitPage::syncStore(const QString &table, const QString &sigType, QString *error) {
    RecordGrid *grid = m_pointGrids.value(table);
    if (grid == nullptr || !grid->buffer()->isModified()) {
        return true;
    }
    StudioStore *store = context()->store();
    RecordBuffer *buffer = grid->buffer();
    const TableDef *def = buffer->definition();
    const int modeColumn = def->indexOf(QStringLiteral("STOREMODE"));
    const int periodColumn = def->indexOf(QStringLiteral("STOREPERIOD"));
    const int nameColumn = def->indexOf(QLatin1String(nameColumnOf(table)));
    const int equipColumn = def->indexOf(QStringLiteral("EQUIPID"));
    const QString reg = QStringLiteral("HTDAYSTORE");
    const TableDef *regDef = findTable(reg);
    const auto registration = [store, &reg, &sigType](const QString &sigId) {
        for (int r = 0; r < store->rowCount(reg); ++r) {
            if (sameKey(store->cell(reg, r, QStringLiteral("SIGTYPE")), sigType) &&
                sameKey(store->cell(reg, r, QStringLiteral("SIGID")), sigId)) {
                return r;
            }
        }
        return -1;
    };
    const QString siteName =
        cellOf(store, QStringLiteral("CFGSITE"), formValue(QStringLiteral("SITEID")), "SITENAME");
    const QString bayName = bayCell("BAYNAME");
    QSet<QString> present;
    for (int i = 0; i < buffer->count(); ++i) {
        const QString id = buffer->keyOf(i);
        present.insert(id);
        if (!buffer->lineChanged(i)) {
            continue;
        }
        const QString mode = buffer->value(i, modeColumn).trimmed();
        const int regRow = registration(id);
        if (mode == QLatin1String("1") || mode == QLatin1String("2")) {
            RecordRow row = regRow >= 0 ? store->row(reg, regRow) : store->blankRow(reg);
            if (regRow < 0) {
                row[regDef->indexOf(QStringLiteral("ID"))] = store->suggestId(reg);
            }
            const RecordRow old = row;
            const QString equipId = buffer->value(i, equipColumn);
            const int equipLine = lineOf(m_equipGrid->buffer(), equipId);
            const QString equipName =
                equipLine >= 0
                    ? m_equipGrid->buffer()->value(
                          equipLine,
                          m_equipGrid->buffer()->definition()->indexOf(QStringLiteral("EQUIPNAME")))
                    : cellOf(store, QStringLiteral("CFGEQUIP"), equipId, "EQUIPNAME");
            const QString values[][2] = {
                {QStringLiteral("SIGTYPE"), sigType},
                {QStringLiteral("SIGID"), id},
                {QStringLiteral("SIGNAME"), buffer->value(i, nameColumn)},
                {QStringLiteral("STOREMODE"), mode},
                {QStringLiteral("STOREPERIOD"), buffer->value(i, periodColumn).trimmed()},
                {QStringLiteral("SITENAME"), siteName},
                {QStringLiteral("BAYNAME"), bayName},
                {QStringLiteral("EQUIPNAME"), equipName}};
            for (size_t v = 0; v < sizeof(values) / sizeof(values[0]); ++v) {
                const int c = regDef->indexOf(values[v][0]);
                const int length = regDef->columns.at(c).length;
                // 登记表的名称列只有 50 字，带间隔名的点名可能更长：截断（只用于历史查询的显示），
                // 不让整次保存失败。
                row[c] = length > 0 ? values[v][1].left(length) : values[v][1];
            }
            if (regRow < 0 ? !store->insertRow(reg, row, error)
                           : (row != old && !store->updateRow(reg, regRow, row, error))) {
                return false;
            }
        } else if (regRow >= 0 && !store->removeRow(reg, regRow, error)) {
            return false;
        }
    }
    // 在这一页里删掉的点：登记一起删。
    for (int r = store->rowCount(table) - 1; r >= 0; --r) {
        const QString id = store->primaryKeyOf(table, r);
        if (!sameKey(store->cell(table, r, QStringLiteral("UNITID")), m_unitId) ||
            present.contains(id)) {
            continue;
        }
        const int regRow = registration(id);
        if (regRow >= 0 && !store->removeRow(reg, regRow, error)) {
            return false;
        }
    }
    return true;
}

/* ---------------------------------------------------------------- 一次设备页签 */

QWidget *UnitPage::buildEquipTab() {
    QWidget *tab = new QWidget(this);
    tab->setObjectName(QStringLiteral("unit.equips.tab"));
    m_equipModel = new QStandardItemModel(tab);
    m_equipView = new arp::ui::DataTable(tab);
    m_equipView->setObjectName(QStringLiteral("unit.equips"));
    m_equipView->setModel(m_equipModel);
    m_equipView->verticalHeader()->setVisible(true);
    m_equipView->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_equipAdd = new QPushButton(StudioUi::tr("添加设备…"), tab);
    m_equipEdit = new QPushButton(StudioUi::tr("编辑…"), tab);
    m_equipRemove = new QPushButton(StudioUi::tr("删除设备"), tab);
    m_equipAdd->setObjectName(QStringLiteral("unit.equips.add"));
    m_equipEdit->setObjectName(QStringLiteral("unit.equips.edit"));
    m_equipRemove->setObjectName(QStringLiteral("unit.equips.remove"));
    const int gap = arp::ui::Metrics::gap();
    QHBoxLayout *top = new QHBoxLayout;
    top->setSpacing(gap);
    top->addWidget(m_equipAdd);
    top->addWidget(m_equipEdit);
    top->addWidget(m_equipRemove);
    top->addStretch(1);
    QVBoxLayout *layout = new QVBoxLayout(tab);
    layout->setContentsMargins(gap, gap, gap, gap);
    layout->setSpacing(gap);
    layout->addLayout(top);
    layout->addWidget(m_equipView, 1);
    connect(m_equipAdd, &QPushButton::clicked, this, [this]() { editEquip(QString()); });
    connect(m_equipEdit, &QPushButton::clicked, this, [this]() {
        if (!selectedEquip().isEmpty()) {
            editEquip(selectedEquip());
        }
    });
    connect(m_equipRemove, &QPushButton::clicked, this, [this]() { confirmRemoveEquip(); });
    connect(m_equipView, &QTableView::doubleClicked, this, [this](const QModelIndex &) {
        if (isEditable() && !selectedEquip().isEmpty()) {
            editEquip(selectedEquip());
        }
    });
    connect(m_equipView->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this]() { updateTools(); });
    return tab;
}

void UnitPage::confirmRemoveEquip() {
    const QString id = selectedEquip();
    const int line = lineOf(m_equipGrid->buffer(), id);
    if (line < 0) {
        return;
    }
    const QString name = m_equipGrid->buffer()->value(
        line, m_equipGrid->buffer()->definition()->indexOf(QStringLiteral("EQUIPNAME")));
    if (!arp::ui::Notice::confirmAction(
            this, StudioUi::tr("删除一次设备"),
            StudioUi::tr("删除一次设备「%1」？点上对它的关联一并清掉，保存后生效。").arg(name),
            StudioUi::tr("删除"))) {
        return;
    }
    QString error;
    if (!removeEquip(id, &error)) {
        arp::ui::Notice::warning(this, StudioUi::tr("删除一次设备"), error);
    }
}

QString UnitPage::selectedEquip() const {
    const QModelIndex current = m_equipView->currentIndex();
    const QStandardItem *item = current.isValid() ? m_equipModel->item(current.row(), 0) : nullptr;
    return item != nullptr ? item->data(Qt::UserRole).toString() : QString();
}

void UnitPage::selectEquip(const QString &equipId) {
    for (int r = 0; r < m_equipModel->rowCount(); ++r) {
        if (sameKey(m_equipModel->item(r, 0)->data(Qt::UserRole).toString(), equipId)) {
            m_equipView->setCurrentIndex(m_equipModel->index(r, 0));
            m_equipView->scrollTo(m_equipModel->index(r, 0));
            return;
        }
    }
}

void UnitPage::refreshEquipList() {
    if (m_equipModel == nullptr) {
        return;
    }
    const QString keep = selectedEquip();
    const StudioStore *store = context()->store();
    RecordBuffer *buffer = m_equipGrid->buffer();
    const TableDef *def = buffer->definition();
    m_equipModel->clear();
    m_equipModel->setHorizontalHeaderLabels(
        QStringList() << StudioUi::tr("设备名称") << StudioUi::tr("设备ID")
                      << StudioUi::tr("设备主编号") << StudioUi::tr("设备类型")
                      << StudioUi::tr("调度标识") << StudioUi::tr("电压等级")
                      << StudioUi::tr("五防编号") << StudioUi::tr("位置遥信")
                      << StudioUi::tr("关联遥控"));
    for (int i = 0; i < buffer->count(); ++i) {
        const auto value = [buffer, def, i](const char *column) {
            return buffer->value(i, def->indexOf(QLatin1String(column))).trimmed();
        };
        const QString id = buffer->keyOf(i);
        const EquipEdit edit = equipEditOf(id);
        const QString type =
            cellOf(store, QStringLiteral("STDEQUIPTYPE"), value("EQUIPTYPE"), "EQUIPTYPENAME");
        const QString voltage =
            cellOf(store, QStringLiteral("STDVOLTAGETYPE"), value("VOLTID"), "VOLTAGENAME");
        QList<QStandardItem *> items;
        items << new QStandardItem(value("EQUIPNAME")) << new QStandardItem(id)
              << new QStandardItem(value("EQUIPMONLABEL")) << new QStandardItem(type)
              << new QStandardItem(value("EQUIPDISPLABEL")) << new QStandardItem(voltage)
              << new QStandardItem(value("WFEQUIPSN"))
              << new QStandardItem(edit.stateYx.isEmpty() ? QString()
                                                          : pointName("RTDIGITAL", edit.stateYx))
              << new QStandardItem(edit.control.isEmpty() ? QString()
                                                          : pointName("RTCONTROL", edit.control));
        for (int c = 0; c < items.size(); ++c) {
            items.at(c)->setEditable(false);
        }
        items.first()->setData(id, Qt::UserRole);
        m_equipModel->appendRow(items);
        if (id == keep) {
            m_equipView->setCurrentIndex(m_equipModel->index(i, 0));
        }
    }
    arp::ui::DataTable::fitColumns(m_equipView, 4, 28);
    updateTools();
}

/* 关联装置的下拉：本装置和同间隔的装置；位置遥信、关联遥控是本装置的点，已经绑着别的装置的点时照列。
 */
void UnitPage::editEquip(const QString &equipId) {
    const StudioStore *store = context()->store();
    const QString bay = formValue(QStringLiteral("BAYID")).trimmed();
    const QString unitTable = QStringLiteral("RTUNITINFO");
    QVector<ParamChoice> units;
    for (int r = 0; r < store->rowCount(unitTable); ++r) {
        const QString id = store->cell(unitTable, r, QStringLiteral("UNITID"));
        if (sameKey(id, m_unitId) ||
            (!noBay(bay) && sameKey(store->cell(unitTable, r, QStringLiteral("BAYID")), bay))) {
            units.append(ParamChoice{id, store->cell(unitTable, r, QStringLiteral("UNITNAME"))});
        }
    }
    EquipEdit initial = equipId.isEmpty() ? EquipEdit() : equipEditOf(equipId);
    if (equipId.isEmpty()) {
        initial.values.insert(QStringLiteral("LINKUNITID"), m_unitId);
    }
    QVector<ParamChoice> digitals = digitalChoices();
    QVector<ParamChoice> controls = controlChoices();
    RecordBuffer *yx = m_pointGrids.value(QStringLiteral("RTDIGITAL"))->buffer();
    RecordBuffer *yk = m_pointGrids.value(QStringLiteral("RTCONTROL"))->buffer();
    if (!initial.stateYx.isEmpty() && lineOf(yx, initial.stateYx) < 0) {
        digitals.append(ParamChoice{initial.stateYx, pointName("RTDIGITAL", initial.stateYx)});
    }
    if (!initial.control.isEmpty() && lineOf(yk, initial.control) < 0) {
        controls.append(ParamChoice{initial.control, pointName("RTCONTROL", initial.control)});
    }
    EquipDialog dialog(store, units, digitals, controls, initial, !equipId.isEmpty(), this);
    if (dialog.exec() == QDialog::Accepted) {
        applyEquipEdit(equipId, dialog.result());
    }
}

/* ---------------------------------------------------------------- 工具条 */

void UnitPage::buildTools() {
    QToolBar *bar = recordToolBar();
    bar->addSeparator();
    const auto add = [bar](arp::ui::IconKind icon, const QString &text, const char *name) {
        QAction *action = bar->addAction(arp::ui::Icons::icon(icon), text);
        action->setObjectName(QLatin1String(name));
        action->setToolTip(text);
        return action;
    };
    m_importAction = add(arp::ui::IconKind::Import, StudioUi::tr("信号导入…"), "unit.import");
    m_ratioAction = add(arp::ui::IconKind::Settings, StudioUi::tr("应用间隔变比…"), "unit.ratio");
    m_storageAction =
        add(arp::ui::IconKind::History, StudioUi::tr("批量设置历史存储…"), "unit.storage");
    m_linkAction =
        add(arp::ui::IconKind::Diagram, StudioUi::tr("批量关联一次设备…"), "unit.linkEquip");
    m_stateAction =
        add(arp::ui::IconKind::Check, StudioUi::tr("设置状态信号…"), "unit.controlState");
    connect(m_importAction, &QAction::triggered, this, [this]() { openImport(); });
    connect(m_ratioAction, &QAction::triggered, this, [this]() { openRatio(); });
    connect(m_storageAction, &QAction::triggered, this, [this]() { openStorage(); });
    connect(m_linkAction, &QAction::triggered, this, [this]() { openLinkEquip(); });
    connect(m_stateAction, &QAction::triggered, this, [this]() { openControlState(); });
}

void UnitPage::updateTools() {
    const bool editable = isEditable();
    RecordGrid *grid = currentGrid();
    const QString table = grid != nullptr ? grid->buffer()->table() : QString();
    const bool point = m_pointGrids.contains(table);
    const bool measure = table == QLatin1String("RTANALOG") || table == QLatin1String("RTPOWER");
    const bool selected = grid != nullptr && !grid->selectedLines().isEmpty();
    if (m_importAction != nullptr) {
        m_importAction->setEnabled(editable);
        m_ratioAction->setEnabled(editable && measure && selected);
        m_storageAction->setEnabled(editable && measure && selected);
        m_linkAction->setEnabled(editable && point && selected);
        m_stateAction->setEnabled(editable && table == QLatin1String("RTCONTROL") && selected);
    }
    if (m_equipAdd != nullptr) {
        const bool hasEquip = !selectedEquip().isEmpty();
        m_equipAdd->setEnabled(editable);
        m_equipEdit->setEnabled(editable && hasEquip);
        m_equipRemove->setEnabled(editable && hasEquip);
    }
}

void UnitPage::setEditable(bool editable) {
    RecordPage::setEditable(editable);
    updateTools();
}

void UnitPage::focusObject(const QString &objectKey) {
    if (objectKey == QLatin1String("CFGEQUIP") ||
        objectKey.startsWith(QLatin1String("CFGEQUIP:"))) {
        tabs()->setCurrentWidget(m_equipList);
        if (objectKey.contains(QLatin1Char(':'))) {
            selectEquip(objectKey.section(QLatin1Char(':'), 1));
        }
        return;
    }
    RecordPage::focusObject(objectKey);
}

SignalImportDialog *UnitPage::createImportDialog(QWidget *parent) {
    const StudioStore *store = context()->store();
    const auto imported = [this](const QString &table, const QString &pointNo) {
        RecordBuffer *buffer = m_pointGrids.value(table)->buffer();
        if (table == QLatin1String("RTCONTROL")) {
            const int closePt = buffer->definition()->indexOf(QStringLiteral("CLOSEPOINTID"));
            const int tripPt = buffer->definition()->indexOf(QStringLiteral("TRIPPOINTID"));
            const int stopPt = buffer->definition()->indexOf(QStringLiteral("STOPPOINTID"));
            for (int i = 0; i < buffer->count(); ++i) {
                if ((closePt >= 0 && sameKey(buffer->value(i, closePt), pointNo)) ||
                    (tripPt >= 0 && sameKey(buffer->value(i, tripPt), pointNo)) ||
                    (stopPt >= 0 && sameKey(buffer->value(i, stopPt), pointNo))) {
                    return true;
                }
            }
            return false;
        }
        const int point = buffer->definition()->indexOf(QStringLiteral("POINTID"));
        for (int i = 0; i < buffer->count(); ++i) {
            if (sameKey(buffer->value(i, point), pointNo)) {
                return true;
            }
        }
        return false;
    };
    // 点名在同一间隔里不重名（全库校验按间隔查重名）：本页的点，加上同间隔别的装置在库里的点。
    const auto names = [this, store](const QString &table) {
        QStringList taken;
        RecordBuffer *buffer = m_pointGrids.value(table)->buffer();
        const QString column = QLatin1String(nameColumnOf(table));
        const int c = buffer->definition()->indexOf(column);
        for (int i = 0; i < buffer->count(); ++i) {
            taken.append(buffer->value(i, c).trimmed());
        }
        const QString bay = formValue(QStringLiteral("BAYID")).trimmed();
        for (int r = 0; r < store->rowCount(table); ++r) {
            if (sameKey(store->cell(table, r, QStringLiteral("BAYID")), bay) &&
                !sameKey(store->cell(table, r, QStringLiteral("UNITID")), m_unitId)) {
                taken.append(store->cell(table, r, column).trimmed());
            }
        }
        return taken;
    };
    QHash<QString, QString> unit;
    const char *columns[] = {"UNITNAME", "SITEID", "BAYID", "UNITMODELID", "NODEALIAID", "IEDNAME"};
    for (size_t i = 0; i < sizeof(columns) / sizeof(columns[0]); ++i) {
        unit.insert(QLatin1String(columns[i]), formValue(QLatin1String(columns[i])).trimmed());
    }
    unit.insert(QStringLiteral("UNITID"), m_unitId);
    return new SignalImportDialog(context(), unit, imported, names, equipChoices(), parent);
}

void UnitPage::openImport() {
    std::unique_ptr<SignalImportDialog> dialog(createImportDialog(this));
    if (dialog->exec() == QDialog::Accepted) {
        const int added = importPoints(dialog->points());
        context()->report(MessageLevel::Info, StudioUi::tr("数据库组态"),
                          StudioUi::tr("信号导入 %1 个点，保存后写库").arg(added), pageKey());
    }
}

void UnitPage::openRatio() {
    RecordGrid *grid = currentGrid();
    bool ok = false;
    const QStringList items = QStringList()
                              << StudioUi::tr("间隔 PT 变比") << StudioUi::tr("间隔 CT 变比")
                              << StudioUi::tr("PT × CT") << StudioUi::tr("清零（不乘变比）");
    const QString picked =
        QInputDialog::getItem(this, StudioUi::tr("应用间隔变比"),
                              StudioUi::tr("按所属间隔「%1」的变比，给选中的 %2 个点的变比填：")
                                  .arg(bayLabel(formValue(QStringLiteral("BAYID"))))
                                  .arg(grid->selectedLines().size()),
                              items, 2, false, &ok);
    if (!ok) {
        return;
    }
    const Ratio ratios[] = {Ratio::Pt, Ratio::Ct, Ratio::PtCt, Ratio::Clear};
    QString error;
    if (!applyRatio(grid, grid->selectedLines(), ratios[items.indexOf(picked)], &error)) {
        arp::ui::Notice::warning(this, StudioUi::tr("应用间隔变比"), error);
    }
}

void UnitPage::openStorage() {
    RecordGrid *grid = currentGrid();
    bool ok = false;
    const QStringList modes = QStringList() << StudioUi::tr("不存储") << StudioUi::tr("分钟级")
                                            << StudioUi::tr("秒级");
    const QString picked = QInputDialog::getItem(this, StudioUi::tr("批量设置历史存储"),
                                                 StudioUi::tr("存储方式："), modes, 1, false, &ok);
    if (!ok) {
        return;
    }
    const int mode = modes.indexOf(picked);
    int period = 0;
    if (mode > 0) {
        period = QInputDialog::getInt(this, StudioUi::tr("批量设置历史存储"),
                                      mode == 1 ? StudioUi::tr("存储周期（分钟，能整除 1440）：")
                                                : StudioUi::tr("存储周期（秒）："),
                                      mode == 1 ? 5 : 1, 1, 86400, 1, &ok);
        if (!ok) {
            return;
        }
    }
    QString error;
    if (!applyStorage(grid, grid->selectedLines(), mode, period, &error)) {
        arp::ui::Notice::warning(this, StudioUi::tr("批量设置历史存储"), error);
    }
}

void UnitPage::openLinkEquip() {
    RecordGrid *grid = currentGrid();
    const QVector<ParamChoice> equips = equipChoices();
    QStringList names;
    names << StudioUi::tr("（不关联）");
    for (int i = 0; i < equips.size(); ++i) {
        names << equips.at(i).text;
    }
    bool ok = false;
    const QString picked = QInputDialog::getItem(
        this, StudioUi::tr("批量关联一次设备"),
        StudioUi::tr("选中的 %1 个点属于：").arg(grid->selectedLines().size()), names, 0, false,
        &ok);
    if (ok) {
        const int index = names.indexOf(picked);
        linkEquip(grid, grid->selectedLines(), index <= 0 ? QString() : equips.at(index - 1).value);
    }
}

void UnitPage::openControlState() {
    RecordGrid *grid = currentGrid();
    const QList<int> lines = grid->selectedLines();
    if (lines.isEmpty()) {
        return;
    }
    const QString controlId = grid->buffer()->keyOf(lines.first());
    const QVector<ParamChoice> digitals = digitalChoices();
    QStringList names;
    names << StudioUi::tr("（无）");
    for (int i = 0; i < digitals.size(); ++i) {
        names << digitals.at(i).text;
    }
    bool ok = false;
    const QString picked = QInputDialog::getItem(
        this, StudioUi::tr("设置状态信号"),
        StudioUi::tr("遥控「%1」的状态信号（遥信）：").arg(pointName("RTCONTROL", controlId)),
        names, 0, false, &ok);
    if (ok) {
        const int index = names.indexOf(picked);
        setControlState(controlId, index <= 0 ? QString() : digitals.at(index - 1).value);
    }
}

}  // namespace studio
}  // namespace arp
