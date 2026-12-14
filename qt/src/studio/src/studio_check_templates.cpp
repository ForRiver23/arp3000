#include "studio_check_harness.h"

#include "arp/studio/config_page.h"
#include "arp/studio/modbus_rule_editor.h"
#include "arp/studio/navigator_tree.h"
#include "arp/studio/record_buffer.h"
#include "arp/studio/record_grid.h"
#include "arp/studio/record_page.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_app.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "arp/studio/studio_window.h"
#include "database_pages.h"
#include "unit_model.h"

#include <QAbstractItemModel>
#include <QFile>
#include <QHeaderView>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTreeWidget>

namespace arp {
namespace studio {
namespace check_detail {

namespace {

QString icdCell(const IcdUnitModel &model, const QString &mmsVar, const char *column) {
    const TableDef &def = unitModelPointTable();
    static const char *const kVarCols[] = {"YCMMSVARNAME61850",
                                           "YXMMSVARNAME61850",
                                           "YKMMSVARNAME61850",
                                           "YSMMSVARNAME61850",
                                           "YMEXTINFO",
                                           "EVENTMMSVARNAME61850",
                                           "MEASUREMMSVARNAME61850",
                                           "DEFMMSVARNAME61850",
                                           "UNITINFOREF61850",
                                           nullptr};
    for (int i = 0; i < model.points.size(); ++i) {
        const RecordRow &r = model.points.at(i);
        for (int c = 0; kVarCols[c] != nullptr; ++c) {
            const QString val = r.value(def.indexOf(QLatin1String(kVarCols[c])));
            if (val == mmsVar ||
                (QLatin1String(kVarCols[c]) == QLatin1String("YMEXTINFO") &&
                 val.section(QLatin1Char(';'), 0, 0).trimmed() == mmsVar)) {
                return r.value(def.indexOf(QLatin1String(column)));
            }
        }
    }
    return QString();
}

/* 表格里原列名为 column 的那一列（表头提示是原列名）的全部取值。 */
QStringList columnTexts(QTableView *view, const QString &column) {
    QStringList texts;
    QAbstractItemModel *model = view == nullptr ? nullptr : view->model();
    for (int c = 0; model != nullptr && c < model->columnCount(); ++c) {
        if (model->headerData(c, Qt::Horizontal, Qt::ToolTipRole).toString() != column) {
            continue;
        }
        for (int r = 0; r < model->rowCount(); ++r) {
            texts.append(model->index(r, c).data(Qt::DisplayRole).toString());
        }
    }
    return texts;
}


/* 模板页里一类点的表格（kindId 见 modelPointKinds）。 */
QTableView *modelPointView(StudioWindow *window, const QString &modelId, const QString &kindId) {
    ConfigPage *page = window->findPage(QStringLiteral("db.model:") + modelId);
    const QString name = QStringLiteral("grid.modelPoints.") + kindId;
    return page == nullptr ? nullptr : page->findChild<QTableView *>(name);
}

/* 第二个合成模板：每类点都有，行数各不相同，用来核对模板页按种类、按模板分开列点。 */
QString addSecondModel(StudioApp *app) {
    StudioStore *store = app->store();
    const TableDef *modelDef = findTable(QStringLiteral("CFGUNITMODEL"));
    RecordRow model = store->blankRow(QStringLiteral("CFGUNITMODEL"));
    const QString id = store->suggestId(QStringLiteral("CFGUNITMODEL"));
    const QString name = QStringLiteral("合成模板二");
    model[modelDef->indexOf(QStringLiteral("UNITMODELID"))] = id;
    model[modelDef->indexOf(QStringLiteral("UNITMODELNAME"))] = name;
    model[modelDef->indexOf(QStringLiteral("COMPANYNAME"))] = QStringLiteral("合成厂家");
    QString error;
    expect(store->insertRow(QStringLiteral("CFGUNITMODEL"), model, &error),
           QStringLiteral("加第二个模板：") + error);
    /* 每行是「列名 取值」成对的一串，第一对是点号。 */
    const char *const lines[] = {
        "ID 1 YCTYPE 1 YCPROPERTYNAME Ua YXTYPE 合位 YKTYPE 合闸 YSTYPE 1 YSNAME 目标电压 "
        "YMTYPE 正向有功 EVENTTYPENAME 过流动作 MEASURETYPENAME 故障电流 SOFTSWITCHNAME 过流投入 "
        "DEFTYPENAME 过流定值 ACCNAME Ia CPUADR 1 CPUNAME CPU1 UNITINFONAME61850 型号",
        "ID 2 YCTYPE 1 YCPROPERTYNAME Ub YCMMSVARNAME61850 LD0/MMXU1.PhV.phsB EVENTTYPENAME 速断动作 "
        "ACCNAME Ib",
        "ID 3 YCTYPE 1 YCPROPERTYNAME Uc ACCNAME Ic",
    };
    const TableDef &def = unitModelPointTable();
    QVector<RecordRow> rows;
    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i) {
        const QStringList cells = words(lines[i]);
        RecordRow row(def.columns.size());
        for (int c = 0; c + 1 < cells.size(); c += 2) {
            row[def.indexOf(cells.at(c))] = cells.at(c + 1);
        }
        rows.append(row);
    }
    store->setFixtureModelPoints(name, rows);
    return id;
}

/* 一个模板页：页签就是能对上表的那几类点，每页只列这个模板里该类点的点号。 */
void checkModelPage(StudioWindow *window, const QString &modelId,
                    const QHash<QString, QStringList> &ids) {
    const QString key = QStringLiteral("db.model:") + modelId;
    RecordPage *page = qobject_cast<RecordPage *>(window->openPage(key));
    expect(page != nullptr, QStringLiteral("打开模板页 ") + key);
    if (page == nullptr) {
        return;
    }
    QStringList tabs;
    for (int i = 0; i < page->tabs()->count(); ++i) {
        tabs.append(page->tabs()->tabText(i));
    }
    // 按 NS3000 模板页的次序（用户 2026-11-25 截图）；谐波系数、保留参数列模板记录上的值。
    expect(
        tabs ==
            words(
                "模板参数 五遥配置 事件 保护测量值 软压板 定值 录波通道 CPU地址 谐波系数 保留参数 "
                "装置信息"),
        key + QStringLiteral(" 的页签：") + tabs.join(QLatin1Char(' ')));
    QTableView *reserve = page->findChild<QTableView *>(QStringLiteral("grid.modelParams.reserve"));
    expect(reserve != nullptr && reserve->model()->rowCount() == 5 &&
               reserve->model()->index(0, 2).data().toString().startsWith(QStringLiteral("0x")),
           key + QStringLiteral(" 的保留参数页列 RES1～RES5，十六进制"));
    expect(page->findChild<ModbusRulesWidget *>(
               QStringLiteral("widget.modelParams.modbusRules")) == nullptr,
           key + QStringLiteral(" 数据库组态模板保留参数页不混入规约解析配置"));
    {
        ModbusRuleEditDialog ruleDlg(QStringLiteral("YC=03,0000,80,1,2,3,0,00020028"));
        expect(ruleDlg.ruleExpression() == QStringLiteral("YC=03,0000,80,1,2,3,0,00020028"),
               QStringLiteral("ModbusRuleEditDialog 正确载入并回显 YC 规则表达式"));
        ruleDlg.setRuleExpression(QStringLiteral("YKB=06,3104,4|3,1,00050002"));
        expect(ruleDlg.ruleExpression() == QStringLiteral("YKB=06,3104,4|3,1,00050002"),
               QStringLiteral("ModbusRuleEditDialog 正确切换并回显 YKB 位控规则"));
    }
    const QVector<ModelPointKind> kinds = modelPointKinds();
    for (int k = 0; k < kinds.size(); ++k) {
        const ModelPointKind &kind = kinds.at(k);
        QTableView *view = modelPointView(window, modelId, kind.id);
        expect(view != nullptr && page->tabs()->indexOf(view->parentWidget()) >= 0,
               key + QStringLiteral(" 有页签 ") + kind.title);
        if (view == nullptr) {
            continue;
        }
        const QStringList listed = columnTexts(view, QStringLiteral("ID"));
        expect(listed == ids.value(kind.id),
               QStringLiteral("%1 的%2只列本模板该类的点：%3")
                   .arg(key, kind.title, listed.join(QLatin1Char(','))));
        const QStringList names = headerNames(view->model(), Qt::ToolTipRole);
        bool own = !names.isEmpty() && names.first() == QLatin1String("ID");
        for (int c = 0; c < names.size(); ++c) {
            own = own && (kind.columns.contains(names.at(c)) ||
                          kind.optionalColumns.contains(names.at(c)));
        }
        expect(own, QStringLiteral("%1 的%2只列该类的列：%3")
                        .arg(key, kind.title, names.join(QLatin1Char(' '))));
        expect(!view->horizontalHeader()->stretchLastSection(),
               QStringLiteral("%1 的%2列宽按内容、右边留空").arg(key, kind.title));
        page->tabs()->setCurrentWidget(view->parentWidget());
        expect(page->statusHint().contains(QString::number(listed.size())),
               QStringLiteral("状态栏写%1的点数：").arg(kind.title) + page->statusHint());
    }
    page->tabs()->setCurrentIndex(0);
}


}  // namespace

void checkTemplates(StudioApp *app) {
    QTemporaryDir dir;
    expect(dir.isValid(), QStringLiteral("临时目录"));
    const QString path = dir.filePath(QStringLiteral("model.txt"));
    QString error;
    expect(exportUnitModel(app->context(), QStringLiteral("1"), path, &error), QStringLiteral("导出模板：") + error);
    UnitModelFile file;
    expect(readUnitModelFile(path, &file, &error) && file.points.size() == 4,
           QStringLiteral("读回模板文件有 4 个点：") + error);
    expect(!importUnitModel(app->context(), path, nullptr, &error), QStringLiteral("同名模板导入被拒"));
    QHash<QString, QString> unit;
    unit.insert(QStringLiteral("UNITID"), QStringLiteral("9"));
    unit.insert(QStringLiteral("UNITNAME"), QStringLiteral("合成新装置"));
    const QList<GeneratedPoints> generated = generateUnitPoints(app->store(), file.points, unit);
    int analog = 0;
    int digital = 0;
    int control = 0;
    for (int i = 0; i < generated.size(); ++i) {
        const int count = generated.at(i).rows.size();
        if (generated.at(i).table == QLatin1String("RTANALOG")) {
            analog = count;
        } else if (generated.at(i).table == QLatin1String("RTDIGITAL")) {
            digital = count;
        } else if (generated.at(i).table == QLatin1String("RTCONTROL")) {
            control = count;
        }
    }
    expect(analog == 2 && digital == 1 && control == 1, QStringLiteral("按模板生成 2 遥测 1 遥信 1 遥控"));

    /* IEC 61850 .icd 文件导入：覆盖 DataTypeTemplates、TEMPLATE→type 命名、WYE 分相展开、
     * 非数据集遥控(SPC)/定值(ASG)/装置信息(DPL)、保护测量值、录波、GOOSE、多 AP 与四遥点生成。 */
    const QString icdPath = dir.filePath(QStringLiteral("sample_relay.icd"));
    QFile icdFile(icdPath);
    expect(icdFile.open(QIODevice::WriteOnly | QIODevice::Truncate), QStringLiteral("写入临时 ICD 文件"));
    const QByteArray icdXml = QByteArray(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<SCL xmlns=\"http://www.iec.ch/61850/2003/SCL\">\n"
        "  <IED name=\"TEMPLATE\" type=\"ARP_SYN_ICD\" desc=\"合成保护模板\" manufacturer=\"合成厂家\">\n"
        "    <AccessPoint name=\"G1\">\n"
        "      <Server>\n"
        "        <LDevice inst=\"GOOSE\">\n"
        "          <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T_LLN0\">\n"
        "            <DataSet name=\"dsGOOSE\">\n"
        "              <FCDA ldInst=\"MEAS\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"Ind1\" daName=\"stVal\" fc=\"ST\"/>\n"
        "            </DataSet>\n"
        "            <GSEControl name=\"gocb1\" datSet=\"dsGOOSE\"/>\n"
        "          </LN0>\n"
        "        </LDevice>\n"
        "      </Server>\n"
        "    </AccessPoint>\n"
        "    <AccessPoint name=\"S1\">\n"
        "      <Server>\n"
        "        <LDevice inst=\"MEAS\">\n"
        "          <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T_LLN0\">\n"
        "            <DataSet name=\"dsAin\">\n"
        "              <FCDA ldInst=\"MEAS\" lnClass=\"MMXU\" lnInst=\"1\" doName=\"PhV\" fc=\"MX\"/>\n"
        "            </DataSet>\n"
        "            <DataSet name=\"dsDin\">\n"
        "              <FCDA ldInst=\"MEAS\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"Ind1\" fc=\"ST\"/>\n"
        "            </DataSet>\n"
        "            <DataSet name=\"dsLog\">\n"
        "              <FCDA ldInst=\"MEAS\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"Ind1\" fc=\"ST\"/>\n"
        "            </DataSet>\n"
        "            <ReportControl name=\"brcbDin\" datSet=\"dsDin\" buffered=\"true\"/>\n"
        "            <LogControl name=\"lcb1\" datSet=\"dsLog\"/>\n"
        "            <DOI name=\"LEDRs\" desc=\"信号复归\"><DAI name=\"dU\"><Val>复归</Val></DAI></DOI>\n"
        "            <DOI name=\"DeviceName\" desc=\"装置名称\"><DAI name=\"dU\"><Val>装置名称</Val></DAI></DOI>\n"
        "            <DOI name=\"LimitVal\" desc=\"越限定值\"><SDI name=\"setMag\"><DAI name=\"f\" sAddr=\"SG02\"/></SDI><DAI name=\"dU\"><Val>越限定值</Val></DAI></DOI>\n"
        "          </LN0>\n"
        "          <LN lnClass=\"LPHD\" inst=\"1\" lnType=\"T_LPHD\">\n"
        "            <DOI name=\"PhyNam\" desc=\"Device Info\"><DAI name=\"dU\"><Val>装置铭牌</Val></DAI></DOI>\n"
        "          </LN>\n"
        "          <LN lnClass=\"MMXU\" inst=\"1\" lnType=\"T_MMXU\">\n"
        "            <DOI name=\"PhV\" desc=\"相电压\">\n"
        "              <SDI name=\"phsA\"><SDI name=\"cVal\"><SDI name=\"mag\"><DAI name=\"f\" sAddr=\"YC_A\"/></SDI></SDI><SDI name=\"units\"><DAI name=\"multiplier\"><Val>k</Val></DAI><DAI name=\"SIUnit\"><Val>V</Val></DAI></SDI><SDI name=\"magSVC\"><DAI name=\"scaleFactor\"><Val>0.01</Val></DAI><DAI name=\"offset\"><Val>0.5</Val></DAI></SDI><DAI name=\"db\"><Val>500</Val></DAI><DAI name=\"zeroDb\"><Val>20</Val></DAI><SDI name=\"rangeC\"><SDI name=\"max\"><DAI name=\"f\"><Val>120</Val></DAI></SDI><SDI name=\"hLim\"><DAI name=\"f\"><Val>115</Val></DAI></SDI><SDI name=\"lLim\"><DAI name=\"f\"><Val>95</Val></DAI></SDI></SDI><DAI name=\"dU\"><Val>A相电压</Val></DAI></SDI>\n"
        "              <SDI name=\"phsB\"><SDI name=\"cVal\"><SDI name=\"mag\"><DAI name=\"f\" sAddr=\"YC_B\"/></SDI></SDI><DAI name=\"dU\"><Val>B相电压</Val></DAI></SDI>\n"
        "              <SDI name=\"phsC\"><SDI name=\"cVal\"><SDI name=\"mag\"><DAI name=\"f\" sAddr=\"YC_C\"/></SDI></SDI><DAI name=\"dU\"><Val>C相电压</Val></DAI></SDI>\n"
        "            </DOI>\n"
        "          </LN>\n"
        "          <LN lnClass=\"GGIO\" inst=\"1\" lnType=\"T_GGIO\">\n"
        "            <DOI name=\"Ind1\"><DAI name=\"stVal\" sAddr=\"YX01\"/><DAI name=\"dU\"><Val>断路器合位</Val></DAI></DOI>\n"
        "          </LN>\n"
        "          <LN lnClass=\"MMTR\" inst=\"1\" lnType=\"T_MMTR\">\n"
        "            <DOI name=\"TotWh\"><DAI name=\"dU\" sAddr=\"YM01\"><Val>正向有功电度</Val></DAI></DOI>\n"
        "          </LN>\n"
        "        </LDevice>\n"
        "        <LDevice inst=\"PROT\">\n"
        "          <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T_LLN0\">\n"
        "            <DataSet name=\"dsRelayAin\">\n"
        "              <FCDA ldInst=\"PROT\" lnClass=\"MMXU\" lnInst=\"2\" doName=\"Hz\" fc=\"MX\"/>\n"
        "            </DataSet>\n"
        "            <DataSet name=\"dsTripInfo\">\n"
        "              <FCDA ldInst=\"PROT\" lnClass=\"PTRC\" lnInst=\"1\" doName=\"Tr\" fc=\"ST\"/>\n"
        "            </DataSet>\n"
        "            <DataSet name=\"dsRelayEna\">\n"
        "              <FCDA ldInst=\"PROT\" lnClass=\"GGIO\" lnInst=\"2\" doName=\"Ena1\" fc=\"ST\"/>\n"
        "            </DataSet>\n"
        "            <DataSet name=\"dsSetting\">\n"
        "              <FCDA ldInst=\"PROT\" lnClass=\"PTOC\" lnInst=\"1\" doName=\"StrVal\" fc=\"SG\"/>\n"
        "            </DataSet>\n"
        "            <DataSet name=\"dsRelayRec\">\n"
        "              <FCDA ldInst=\"PROT\" lnClass=\"RDRE\" lnInst=\"1\" doName=\"RcdMade\" fc=\"ST\"/>\n"
        "            </DataSet>\n"
        "          </LN0>\n"
        "          <LN lnClass=\"MMXU\" inst=\"2\" lnType=\"T_MMXU2\">\n"
        "            <DOI name=\"Hz\"><DAI name=\"dU\"><Val>保护频率</Val></DAI></DOI>\n"
        "          </LN>\n"
        "          <LN lnClass=\"PTRC\" inst=\"1\" lnType=\"T_PTRC\">\n"
        "            <DOI name=\"Tr\"><DAI name=\"dU\"><Val>过流一段动作</Val></DAI></DOI>\n"
        "          </LN>\n"
        "          <LN lnClass=\"GGIO\" inst=\"2\" lnType=\"T_GGIO\">\n"
        "            <DOI name=\"Ena1\"><DAI name=\"dU\"><Val>过流保护软压板</Val></DAI></DOI>\n"
        "          </LN>\n"
        "          <LN lnClass=\"PTOC\" inst=\"1\" lnType=\"T_PTOC\">\n"
        "            <DOI name=\"StrVal\"><DAI name=\"dU\"><Val>过流一段定值</Val></DAI></DOI>\n"
        "          </LN>\n"
        "          <LN lnClass=\"RDRE\" inst=\"1\" lnType=\"T_RDRE\">\n"
        "            <DOI name=\"RcdMade\"><DAI name=\"dU\"><Val>录波完成</Val></DAI></DOI>\n"
        "          </LN>\n"
        "        </LDevice>\n"
        "      </Server>\n"
        "    </AccessPoint>\n"
        "  </IED>\n"
        "  <DataTypeTemplates>\n"
        "    <LNodeType id=\"T_LLN0\" lnClass=\"LLN0\">\n"
        "      <DO name=\"LEDRs\" type=\"DO_SPC\"/>\n"
        "      <DO name=\"DeviceName\" type=\"DO_DPL\"/>\n"
        "      <DO name=\"LimitVal\" type=\"DO_ASG\"/>\n"
        "    </LNodeType>\n"
        "    <LNodeType id=\"T_LPHD\" lnClass=\"LPHD\"><DO name=\"PhyNam\" type=\"DO_DPL\"/></LNodeType>\n"
        "    <LNodeType id=\"T_MMXU\" lnClass=\"MMXU\"><DO name=\"PhV\" type=\"DO_WYE\"/></LNodeType>\n"
        "    <LNodeType id=\"T_MMXU2\" lnClass=\"MMXU\"><DO name=\"Hz\" type=\"DO_MV\"/></LNodeType>\n"
        "    <LNodeType id=\"T_GGIO\" lnClass=\"GGIO\"><DO name=\"Ind1\" type=\"DO_SPS\"/><DO name=\"Ena1\" type=\"DO_SPG\"/></LNodeType>\n"
        "    <LNodeType id=\"T_MMTR\" lnClass=\"MMTR\"><DO name=\"TotWh\" type=\"DO_BCR\"/></LNodeType>\n"
        "    <LNodeType id=\"T_PTRC\" lnClass=\"PTRC\"><DO name=\"Tr\" type=\"DO_ACT\"/></LNodeType>\n"
        "    <LNodeType id=\"T_PTOC\" lnClass=\"PTOC\"><DO name=\"StrVal\" type=\"DO_ASG\"/></LNodeType>\n"
        "    <LNodeType id=\"T_RDRE\" lnClass=\"RDRE\"><DO name=\"RcdMade\" type=\"DO_SPS\"/></LNodeType>\n"
        "    <DOType id=\"DO_SPC\" cdc=\"SPC\"><DA name=\"Oper\" fc=\"CO\" bType=\"Struct\"/><DA name=\"stVal\" fc=\"ST\" bType=\"BOOLEAN\"/></DOType>\n"
        "    <DOType id=\"DO_DPL\" cdc=\"DPL\"><DA name=\"dU\" fc=\"DC\" bType=\"Unicode255\"/></DOType>\n"
        "    <DOType id=\"DO_ASG\" cdc=\"ASG\"><DA name=\"setMag\" fc=\"SE\" bType=\"Struct\"/></DOType>\n"
        "    <DOType id=\"DO_WYE\" cdc=\"WYE\"><SDO name=\"phsA\" type=\"DO_CMV\"/><SDO name=\"phsB\" type=\"DO_CMV\"/><SDO name=\"phsC\" type=\"DO_CMV\"/></DOType>\n"
        "    <DOType id=\"DO_CMV\" cdc=\"CMV\"><DA name=\"cVal\" fc=\"MX\" bType=\"Struct\"/><DA name=\"q\" fc=\"MX\" bType=\"Quality\"/></DOType>\n"
        "    <DOType id=\"DO_MV\" cdc=\"MV\"><DA name=\"mag\" fc=\"MX\" bType=\"Struct\"/></DOType>\n"
        "    <DOType id=\"DO_SPS\" cdc=\"SPS\"><DA name=\"stVal\" fc=\"ST\" bType=\"BOOLEAN\"/><DA name=\"q\" fc=\"ST\" bType=\"Quality\"/><DA name=\"t\" fc=\"ST\" bType=\"Timestamp\"/></DOType>\n"
        "    <DOType id=\"DO_SPG\" cdc=\"SPG\"><DA name=\"setVal\" fc=\"SP\" bType=\"BOOLEAN\"/></DOType>\n"
        "    <DOType id=\"DO_BCR\" cdc=\"BCR\"><DA name=\"actVal\" fc=\"ST\" bType=\"INT32\"/></DOType>\n"
        "    <DOType id=\"DO_ACT\" cdc=\"ACT\"><DA name=\"general\" fc=\"ST\" bType=\"BOOLEAN\"/><DA name=\"phsA\" fc=\"ST\" bType=\"BOOLEAN\"/><DA name=\"q\" fc=\"ST\" bType=\"Quality\"/><DA name=\"t\" fc=\"ST\" bType=\"Timestamp\"/></DOType>\n"
        "  </DataTypeTemplates>\n"
        "</SCL>\n");
    icdFile.write(icdXml);
    icdFile.close();
    expect(isIcdFilePath(icdPath), QStringLiteral("识别 .icd 扩展名"));
    QString icdModelId;
    expect(importUnitModel(app->context(), icdPath, &icdModelId, &error) && !icdModelId.isEmpty(),
           QStringLiteral("导入 ICD 模板成功：") + error);
    const int icdRow = app->store()->findRow(QStringLiteral("CFGUNITMODEL"),
                                             QStringLiteral("UNITMODELID"), icdModelId);
    expect(
        icdRow >= 0 &&
            app->store()->cell(QStringLiteral("CFGUNITMODEL"), icdRow,
                               QStringLiteral("UNITMODELNAME")) == QLatin1String("ARP_SYN_ICD") &&
            app->store()->cell(QStringLiteral("CFGUNITMODEL"), icdRow,
                               QStringLiteral("UNITTYPE")) == QLatin1String("6") &&
            app->store()->cell(QStringLiteral("CFGUNITMODEL"), icdRow,
                               QStringLiteral("SERVERNAME61850")) == QLatin1String("TEMPLATE"),
        QStringLiteral("TEMPLATE 名称回退到 IED type，UNITTYPE=6，SERVERNAME61850 为 IED 名"));
    expect(!importUnitModel(app->context(), icdPath, nullptr, &error),
           QStringLiteral("同名 ICD 模板重复导入被拒"));
    error.clear();
    QVector<RecordRow> icdPoints;
    expect(app->store()->loadModelPoints(QStringLiteral("ARP_SYN_ICD"), &icdPoints, &error) &&
               icdPoints.size() == 17,
           QStringLiteral("ICD 模板点表读回 17 个点（WYE 展开 3 相 + LPHD.PhyNam 4 项 + "
                          "非数据集遥控/定值/铭牌）：") +
               error);
    const QVector<ModelPointKind> kinds = modelPointKinds();
    int classifiedKinds = 0;
    for (int k = 0; k < kinds.size(); ++k) {
        if (!modelPointRows(kinds.at(k), icdPoints).isEmpty()) {
            ++classifiedKinds;
        }
    }
    expect(classifiedKinds == 7,
           QStringLiteral(
               "ICD 点表分到 7 个对应页签（五遥配置/事件/保护测量值/软压板/定值/录波/装置信息）"));
    const TableDef &ptDef = unitModelPointTable();
    bool foundPhaseA = false;
    bool foundPhaseC = false;
    bool foundGooseYx = false;
    bool foundSettingNoDs = false;
    bool foundCtrlNoDs = false;
    bool foundSoftSwitchYx = false;
    for (int i = 0; i < icdPoints.size(); ++i) {
        const RecordRow &r = icdPoints.at(i);
        if (r.value(ptDef.indexOf(QStringLiteral("YCPROPERTYNAME"))) == QStringLiteral("A相电压") &&
            r.value(ptDef.indexOf(QStringLiteral("YCSADDR61850"))) == QLatin1String("YC_A") &&
            r.value(ptDef.indexOf(QStringLiteral("YCLEVEL61850"))) ==
                QLatin1String("1,0,1,1,1,1") &&
            r.value(ptDef.indexOf(QStringLiteral("YCMMSDATATYPE61850"))) == QLatin1String("3") &&
            r.value(ptDef.indexOf(QStringLiteral("YCDATASETNAME61850"))) ==
                QLatin1String("TEMPLATEMEAS/LLN0$dsAin") &&
            r.value(ptDef.indexOf(QStringLiteral("YCSCALE"))) == QLatin1String("0.01") &&
            r.value(ptDef.indexOf(QStringLiteral("YCMAXVALUE"))) == QLatin1String("120") &&
            r.value(ptDef.indexOf(QStringLiteral("YCEXTINFO")))
                .contains(QStringLiteral("死区=500")) &&
            r.value(ptDef.indexOf(QStringLiteral("YCEXTINFO")))
                .contains(QStringLiteral("偏移=0.5"))) {
            foundPhaseA = true;
        }
        if (r.value(ptDef.indexOf(QStringLiteral("YCPROPERTYNAME"))) == QStringLiteral("C相电压") &&
            r.value(ptDef.indexOf(QStringLiteral("YCSADDR61850"))) == QLatin1String("YC_C")) {
            foundPhaseC = true;
        }
        if (r.value(ptDef.indexOf(QStringLiteral("YXTYPE"))) == QStringLiteral("断路器合位") &&
            r.value(ptDef.indexOf(QStringLiteral("YXDATASETNAME61850"))) ==
                QLatin1String("TEMPLATEMEAS/LLN0$dsDin") &&
            r.value(ptDef.indexOf(QStringLiteral("YXGOOSEDATASETNAME"))) ==
                QLatin1String("TEMPLATEGOOSE/LLN0$dsGOOSE") &&
            r.value(ptDef.indexOf(QStringLiteral("YXLEVEL61850"))) == QLatin1String("1,0,1") &&
            r.value(ptDef.indexOf(QStringLiteral("YXSOEQLEVEL61850"))) == QLatin1String("1,0,2") &&
            r.value(ptDef.indexOf(QStringLiteral("YXSOETLEVEL61850"))) == QLatin1String("1,0,3")) {
            foundGooseYx = true;
        }
        if (r.value(ptDef.indexOf(QStringLiteral("YXTYPE"))) == QStringLiteral("过流保护软压板") &&
            r.value(ptDef.indexOf(QStringLiteral("SOFTSWITCHNAME"))) ==
                QStringLiteral("过流保护软压板")) {
            foundSoftSwitchYx = true;
        }
        if (r.value(ptDef.indexOf(QStringLiteral("DEFTYPENAME"))) == QStringLiteral("越限定值") &&
            r.value(ptDef.indexOf(QStringLiteral("DEFSADDR61850"))) == QLatin1String("SG02") &&
            r.value(ptDef.indexOf(QStringLiteral("DEFDATASETNAME61850"))).isEmpty()) {
            foundSettingNoDs = true;
        }
        if (r.value(ptDef.indexOf(QStringLiteral("YKTYPE"))) == QStringLiteral("复归") &&
            r.value(ptDef.indexOf(QStringLiteral("YKMMSVARNAME61850"))) ==
                QLatin1String("TEMPLATEMEAS/LLN0$CO$LEDRs$Oper$ctlVal")) {
            foundCtrlNoDs = true;
        }
    }
    expect(
        foundPhaseA && foundPhaseC && foundGooseYx && foundSettingNoDs && foundCtrlNoDs &&
            foundSoftSwitchYx,
        QStringLiteral(
            "WYE 分相数值层级、GOOSE/Report 分离、软压板进遥信、非数据集定值与叶子遥控均准确解析"));
    int replacedCount = 0;
    expect(replaceUnitModelPointsFromFile(app->context(), icdModelId, icdPath, &replacedCount,
                                          &error) &&
               replacedCount == 17,
           QStringLiteral("用 ICD 文件替换已有模板点表：") + error);
    const QList<GeneratedPoints> icdGen = generateUnitPoints(app->store(), icdPoints, unit);
    int icdYc = 0;
    int icdYx = 0;
    int icdYk = 0;
    int icdYm = 0;
    QString firstYxName;
    QString firstYkName;
    QString firstYmMms;
    bool analogScaleDbMapped = false;
    for (int i = 0; i < icdGen.size(); ++i) {
        if (icdGen.at(i).table == QLatin1String("RTANALOG")) {
            icdYc = icdGen.at(i).rows.size();
            const TableDef *ycDef = findTable(QStringLiteral("RTANALOG"));
            const RecordRow &yc0 = icdGen.at(i).rows.first();
            analogScaleDbMapped =
                yc0.value(ycDef->indexOf(QStringLiteral("SCALE"))) == QLatin1String("0.01") &&
                yc0.value(ycDef->indexOf(QStringLiteral("TIMESPARA"))) == QLatin1String("0.01") &&
                yc0.value(ycDef->indexOf(QStringLiteral("ADDPARA"))) == QLatin1String("0.5") &&
                yc0.value(ycDef->indexOf(QStringLiteral("SENSITY"))) == QLatin1String("500") &&
                yc0.value(ycDef->indexOf(QStringLiteral("ALARMTOP"))) == QLatin1String("115") &&
                yc0.value(ycDef->indexOf(QStringLiteral("ALARMBOTTOM"))) == QLatin1String("95") &&
                yc0.value(ycDef->indexOf(QStringLiteral("SIGUNITNAMEID"))) == QLatin1String("1");
        } else if (icdGen.at(i).table == QLatin1String("RTDIGITAL")) {
            icdYx = icdGen.at(i).rows.size();
            firstYxName = icdGen.at(i).rows.first().value(
                findTable(QStringLiteral("RTDIGITAL"))->indexOf(QStringLiteral("YXSIGNALNAME")));
        } else if (icdGen.at(i).table == QLatin1String("RTCONTROL")) {
            icdYk = icdGen.at(i).rows.size();
            firstYkName = icdGen.at(i).rows.first().value(
                findTable(QStringLiteral("RTCONTROL"))->indexOf(QStringLiteral("CTRLSIGNALNAME")));
        } else if (icdGen.at(i).table == QLatin1String("RTPOWER")) {
            icdYm = icdGen.at(i).rows.size();
            firstYmMms = icdGen.at(i).rows.first().value(
                findTable(QStringLiteral("RTPOWER"))->indexOf(QStringLiteral("MMSVARNAME")));
        }
    }
    expect(icdYc == 4 && icdYx == 3 && icdYk == 1 && icdYm == 1 && analogScaleDbMapped &&
               firstYxName.contains(QStringLiteral("断路器合位")) &&
               firstYkName.contains(QStringLiteral("复归")) &&
               firstYmMms == QLatin1String("TEMPLATEMEAS/MMTR1$ST$TotWh$actVal"),
           QStringLiteral(
               "ICD 模板生成 4 遥测(3 分相+1 保护测量) 3 遥信(合位+跳闸事件+软压板) 1 遥控 1 遥脉"));
    if (icdRow >= 0) {
        app->store()->removeRow(QStringLiteral("CFGUNITMODEL"), icdRow, &error);
    }
}

/* 合成 CID：每条解析规则一个对象（规则来自真实厂家 CID/ICD 的实测，名称都是合成的）。
 * S1 是 MMS 服务端；G1（GOOSE）、M1（采样值）的 Server 下各有一个 LD，不应进点表。 */
QByteArray icdRulesXml() {
    return QByteArray(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<SCL xmlns=\"http://www.iec.ch/61850/2003/SCL\">\n"
        " <IED name=\"ARPCHK\" type=\"ARP_RULES\">\n"
        "  <AccessPoint name=\"S1\"><Server><LDevice inst=\"MEAS\">\n"
        "   <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T_LLN0\">\n"
        "    <DataSet name=\"dsDin\">\n"
        "     <FCDA ldInst=\"MEAS\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"Ind2\" fc=\"ST\"/>\n"
        "     <FCDA ldInst=\"MEAS\" lnClass=\"SIML\" lnInst=\"1\" doName=\"GasAlm\" fc=\"ST\"/>\n"
        "     <FCDA ldInst=\"MEAS\" lnClass=\"CSWI\" lnInst=\"1\" doName=\"Pos\" fc=\"ST\"/>\n"
        "    </DataSet>\n"
        "    <DataSet name=\"dsAlarm\"><FCDA ldInst=\"MEAS\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"Ind3\" fc=\"ST\"/></DataSet>\n"
        "    <DataSet name=\"dsSetting\"><FCDA ldInst=\"MEAS\" lnClass=\"PTOC\" lnInst=\"1\" doName=\"Enable\" fc=\"SG\"/></DataSet>\n"
        "    <ReportControl name=\"brcbDin\" datSet=\"dsDin\"/><ReportControl name=\"brcbAlm\" datSet=\"dsAlarm\"/>\n"
        "    <DOI name=\"Mod\" desc=\"Mod\"/>\n"
        "    <DOI name=\"FuncEna1\"><DAI name=\"ctlModel\"><Val>status-only</Val></DAI><DAI name=\"dU\"><Val>undefine</Val></DAI></DOI>\n"
        "   </LN0>\n"
        "   <LN lnClass=\"GGIO\" inst=\"1\" lnType=\"T_GGIO\">\n"
        "    <DOI name=\"Ind1\"><DAI name=\"dU\"><Val>TWJ</Val></DAI></DOI>\n"
        "    <DOI name=\"Ind2\"><DAI name=\"dU\"><Val>检修硬压板</Val></DAI></DOI>\n"
        "    <DOI name=\"Ind3\"><DAI name=\"dU\"><Val>软压板错</Val></DAI></DOI>\n"
        "   </LN>\n"
        "   <LN lnClass=\"SIML\" inst=\"1\" lnType=\"T_SIML\">\n"
        "    <DOI name=\"TotHyd\" desc=\"总烃\"><DAI name=\"dU\"><Val>TotHyd</Val></DAI></DOI>\n"
        "    <DOI name=\"GasAlm\"><DAI name=\"dU\"><Val>气体告警</Val></DAI></DOI>\n"
        "   </LN>\n"
        "   <LN lnClass=\"ZBAT\" inst=\"1\" lnType=\"T_ZBAT\"><DOI name=\"CellAlm\"><DAI name=\"dU\"><Val>单体电池故障</Val></DAI></DOI></LN>\n"
        "   <LN lnClass=\"MMXU\" inst=\"1\" lnType=\"T_MMXU\"><DOI name=\"PhV\" desc=\"保护相电压\">\n"
        "    <SDI name=\"phsA\"><DAI name=\"dU\"><Val>Ua1</Val></DAI></SDI><SDI name=\"phsB\"><DAI name=\"dU\"><Val>Ub1</Val></DAI></SDI>\n"
        "   </DOI></LN>\n"
        "   <LN lnClass=\"MMXU\" inst=\"2\" lnType=\"T_MMXU\"><DOI name=\"PhV\" desc=\"PhV\">\n"
        "    <SDI name=\"phsA\"><SDI name=\"cVal\"><SDI name=\"mag\" desc=\"Ua幅值\"/></SDI><DAI name=\"dU\"><Val>Ua</Val></DAI></SDI>\n"
        "   </DOI></LN>\n"
        "   <LN lnClass=\"PTRC\" inst=\"1\" lnType=\"T_PTRC\"><DOI name=\"TrStrp\"><DAI name=\"ctlModel\"><Val>status-only</Val></DAI><DAI name=\"dU\"><Val>Trip strap</Val></DAI></DOI></LN>\n"
        "   <LN lnClass=\"PTOC\" inst=\"1\" lnType=\"T_PTOC\"><DOI name=\"Enable\"><DAI name=\"dU\"><Val>过流投入</Val></DAI></DOI></LN>\n"
        "   <LN lnClass=\"CSWI\" inst=\"1\" lnType=\"T_CSWI\"><DOI name=\"Pos\"><DAI name=\"dU\"><Val>断路器位置</Val></DAI></DOI></LN>\n"
        "  </LDevice></Server></AccessPoint>\n"
        "  <AccessPoint name=\"G1\"><Server><LDevice inst=\"PIGO\">\n"
        "   <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T_LLN0\">\n"
        "    <DataSet name=\"dsGOOSE\"><FCDA ldInst=\"PIGO\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"Ind1\" fc=\"ST\"/></DataSet>\n"
        "    <GSEControl name=\"gocb1\" datSet=\"dsGOOSE\"/>\n"
        "   </LN0>\n"
        "   <LN lnClass=\"GGIO\" inst=\"1\" lnType=\"T_GGIO\"><DOI name=\"Ind1\"><DAI name=\"dU\"><Val>出口</Val></DAI></DOI></LN>\n"
        "  </LDevice></Server></AccessPoint>\n"
        "  <AccessPoint name=\"M1\"><Server><LDevice inst=\"MU\">\n"
        "   <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T_LLN0\"><SampledValueControl name=\"smv1\" datSet=\"dsSV\"/></LN0>\n"
        "   <LN lnClass=\"GGIO\" inst=\"2\" lnType=\"T_GGIO\"><DOI name=\"Ind1\"><DAI name=\"dU\"><Val>采样</Val></DAI></DOI></LN>\n"
        "  </LDevice></Server></AccessPoint>\n"
        " </IED>\n"
        " <DataTypeTemplates>\n"
        "  <LNodeType id=\"T_LLN0\" lnClass=\"LLN0\"><DO name=\"Mod\" type=\"DO_INC\" desc=\"模式\"/><DO name=\"FuncEna1\" type=\"DO_SPC\" desc=\"功能压板1\"/></LNodeType>\n"
        "  <LNodeType id=\"T_GGIO\" lnClass=\"GGIO\"><DO name=\"Ind1\" type=\"DO_SPS\" desc=\"开入1\"/><DO name=\"Ind2\" type=\"DO_SPS\"/><DO name=\"Ind3\" type=\"DO_SPS\"/></LNodeType>\n"
        "  <LNodeType id=\"T_SIML\" lnClass=\"SIML\"><DO name=\"TotHyd\" type=\"DO_MV\"/><DO name=\"GasAlm\" type=\"DO_SPS\"/></LNodeType>\n"
        "  <LNodeType id=\"T_ZBAT\" lnClass=\"ZBAT\"><DO name=\"CellAlm\" type=\"DO_SPS\"/></LNodeType>\n"
        "  <LNodeType id=\"T_MMXU\" lnClass=\"MMXU\"><DO name=\"PhV\" type=\"DO_WYE\"/></LNodeType>\n"
        "  <LNodeType id=\"T_PTRC\" lnClass=\"PTRC\"><DO name=\"TrStrp\" type=\"DO_SPC\"/></LNodeType>\n"
        "  <LNodeType id=\"T_PTOC\" lnClass=\"PTOC\"><DO name=\"Enable\" type=\"DO_SPG\"/></LNodeType>\n"
        "  <LNodeType id=\"T_CSWI\" lnClass=\"CSWI\"><DO name=\"Pos\" type=\"DO_DPC\"/></LNodeType>\n"
        "  <DOType id=\"DO_INC\" cdc=\"INC\"><DA name=\"stVal\" fc=\"ST\" bType=\"INT32\"/></DOType>\n"
        "  <DOType id=\"DO_SPC\" cdc=\"SPC\"><DA name=\"Oper\" fc=\"CO\" bType=\"Struct\"/><DA name=\"stVal\" fc=\"ST\" bType=\"BOOLEAN\"/></DOType>\n"
        "  <DOType id=\"DO_DPC\" cdc=\"DPC\"><DA name=\"Oper\" fc=\"CO\" bType=\"Struct\"/><DA name=\"stVal\" fc=\"ST\" bType=\"Dbpos\"/></DOType>\n"
        "  <DOType id=\"DO_SPS\" cdc=\"SPS\"><DA name=\"stVal\" fc=\"ST\" bType=\"BOOLEAN\"/></DOType>\n"
        "  <DOType id=\"DO_MV\" cdc=\"MV\"><DA name=\"mag\" fc=\"MX\" bType=\"Struct\"/></DOType>\n"
        "  <DOType id=\"DO_WYE\" cdc=\"WYE\"><SDO name=\"phsA\" type=\"DO_CMV\"/><SDO name=\"phsB\" type=\"DO_CMV\"/></DOType>\n"
        "  <DOType id=\"DO_CMV\" cdc=\"CMV\"><DA name=\"cVal\" fc=\"MX\" bType=\"Struct\"/></DOType>\n"
        "  <DOType id=\"DO_SPG\" cdc=\"SPG\"><DA name=\"setVal\" fc=\"SG\" bType=\"BOOLEAN\"/></DOType>\n"
        " </DataTypeTemplates>\n"
        "</SCL>\n");
}



void checkIcdParsingRules() {
    IcdUnitModel m;
    QString error;
    expect(readIcdUnitModelBytes(icdRulesXml(), QStringLiteral("rules"), &m, &error),
           QStringLiteral("解析规则用的合成 CID：") + error);
    const TableDef &ptDef = unitModelPointTable();
    bool otherAp = false;
    static const char *const kRefCols[] = {"YCMMSVARNAME61850",
                                           "YXMMSVARNAME61850",
                                           "YKMMSVARNAME61850",
                                           "YSMMSVARNAME61850",
                                           "DEFMMSVARNAME61850",
                                           "UNITINFOREF61850",
                                           nullptr};
    for (int i = 0; i < m.points.size(); ++i) {
        for (int c = 0; kRefCols[c] != nullptr; ++c) {
            const QString ref = m.points.at(i).value(ptDef.indexOf(QLatin1String(kRefCols[c])));
            if (!ref.isEmpty() && !ref.startsWith(QLatin1String("ARPCHKMEAS/"))) {
                otherAp = true;
            }
        }
    }
    expect(m.logicalDevices == QStringList(QStringLiteral("ARPCHKMEAS")) && !otherAp,
           QStringLiteral("只取 MMS 服务端（S1）的逻辑设备，GOOSE、采样值接入点下的 LD 不进点表"));
    expect(m.rcbs.size() == 2 && m.gocbs.size() == 1 &&
               m.gocbs.first().gocbName == QLatin1String("ARPCHKPIGO/LLN0$GO$gocb1"),
           QStringLiteral("提取 RCB 与跨 AP 的 GOCB 控制块"));
    const QString ld = QStringLiteral("ARPCHKMEAS/");
    expect(icdCell(m, ld + QStringLiteral("LLN0$DC$Mod$dU"), "UNITINFONAME61850") ==
                   QStringLiteral("模式") &&
               icdCell(m, ld + QStringLiteral("SIML1$MX$TotHyd$mag$f"), "YCPROPERTYNAME") ==
                   QStringLiteral("总烃") &&
               icdCell(m, ld + QStringLiteral("LLN0$ST$FuncEna1$stVal"), "SOFTSWITCHNAME") ==
                   QStringLiteral("功能压板1") &&
               icdCell(m, ld + QStringLiteral("LLN0$ST$FuncEna1$stVal"), "YXTYPE") ==
                   QStringLiteral("功能压板1") &&
               icdCell(m, ld + QStringLiteral("GGIO1$ST$Ind1$stVal"), "YXTYPE") ==
                   QLatin1String("TWJ"),
           QStringLiteral("描述：跳过占位词，软压板状态同时写入遥信与软压板列"));
    expect(icdCell(m, ld + QStringLiteral("MMXU1$MX$PhV$phsA$cVal$mag$f"), "YCPROPERTYNAME") ==
                   QStringLiteral("保护相电压 Ua1") &&
               icdCell(m, ld + QStringLiteral("MMXU2$MX$PhV$phsA$cVal$mag$f"), "YCPROPERTYNAME") ==
                   QStringLiteral("Ua幅值"),
           QStringLiteral("分相描述：对象的中文描述接相别标签，没有时取幅值上的中文描述"));
    expect(icdCell(m, ld + QStringLiteral("SIML1$ST$GasAlm$stVal"), "YXLEVEL61850") ==
                   QLatin1String("2,0,1") &&
               !icdCell(m, ld + QStringLiteral("ZBAT1$ST$CellAlm$stVal"), "YXTYPE").isEmpty() &&
               icdCell(m, ld + QStringLiteral("GGIO1$ST$Ind2$stVal"), "YXTYPE") ==
                   QStringLiteral("检修硬压板") &&
               icdCell(m, ld + QStringLiteral("GGIO1$ST$Ind3$stVal"), "YXTYPE") ==
                   QStringLiteral("软压板错"),
           QStringLiteral(
               "测量类 LN 里的告警、开入和告警数据集里的压板状态归遥信并按 FCDA 序号编层级"));
    expect(!icdCell(m, ld + QStringLiteral("PTRC1$ST$TrStrp$stVal"), "SOFTSWITCHNAME").isEmpty() &&
               !icdCell(m, ld + QStringLiteral("PTRC1$ST$TrStrp$stVal"), "YXTYPE").isEmpty() &&
               icdCell(m, ld + QStringLiteral("PTOC1$SG$Enable$setVal"), "DEFTYPENAME") ==
                   QStringLiteral("过流投入"),
           QStringLiteral("status-only 的出口压板同时写遥信与软压板，定值组里的投退归定值"));
    expect(icdCell(m, ld + QStringLiteral("CSWI1$ST$Pos$stVal"), "YXDATASETNAME61850") ==
                   QLatin1String("ARPCHKMEAS/LLN0$dsDin") &&
               icdCell(m, ld + QStringLiteral("CSWI1$ST$Pos$stVal"), "YXLEVEL61850") ==
                   QLatin1String("3,0,1") &&
               icdCell(m, ld + QStringLiteral("CSWI1$ST$Pos$stVal"), "YXPROPERTY") ==
                   QLatin1String("1") &&
               icdCell(m, ld + QStringLiteral("CSWI1$ST$Pos$stVal"), "YXMMSDATATYPE61850") ==
                   QLatin1String("16") &&
               icdCell(m, ld + QStringLiteral("CSWI1$CO$Pos$Oper$ctlVal"), "YKTYPE") ==
                   QStringLiteral("断路器位置"),
           QStringLiteral("报告里的 DPC 可控对象：遥信为双点(YXPROPERTY=1, Dbpos=16)，遥控为 CO "
                          "叶子 Oper$ctlVal"));

    /* 夹具 1：标准六统一保护 CID（双网 Communication、BRCB max=4/SGCB/GOCB、mag+ang 双叶子、
     * 软压板 ST+CO、ACD 方向事件 9 级层级、SBOw、ATCC/BSC 虚拟急停、Ed.1 APC、INC
     * 遥设、LPHD.PhyNam）。 */
    const QByteArray fullCid(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<SCL xmlns=\"http://www.iec.ch/61850/2003/SCL\">\n"
        " <Communication>\n"
        "  <SubNetwork name=\"NetA\" type=\"8-MMS\">\n"
        "   <ConnectedAP iedName=\"PROT_SYN\" apName=\"S1\"><Address>"
        "    <P type=\"IP\">192.0.2.11</P><P type=\"IP-SUBNET\">255.255.255.0</P><P "
        "type=\"MMS-Port\">102</P>"
        "   </Address></ConnectedAP>\n"
        "  </SubNetwork>\n"
        "  <SubNetwork name=\"NetB\" type=\"8-MMS\">\n"
        "   <ConnectedAP iedName=\"PROT_SYN\" apName=\"S1\"><Address>"
        "    <P type=\"IP\">198.51.100.11</P><P type=\"IP-SUBNET\">255.255.255.0</P><P "
        "type=\"MMS-Port\">102</P>"
        "   </Address></ConnectedAP>\n"
        "  </SubNetwork>\n"
        " </Communication>\n"
        " <IED name=\"PROT_SYN\" manufacturer=\"合成保护厂家\">\n"
        "  <AccessPoint name=\"S1\"><Server>\n"
        "   <LDevice inst=\"PROT\">\n"
        "    <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T_LLN0\">\n"
        "     <DataSet name=\"dsAin\">\n"
        "      <FCDA ldInst=\"PROT\" lnClass=\"MMXU\" lnInst=\"1\" doName=\"PhV\" fc=\"MX\"/>\n"
        "     </DataSet>\n"
        "     <DataSet name=\"dsDin\">\n"
        "      <FCDA ldInst=\"PROT\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"IndDps\" fc=\"ST\"/>\n"
        "      <FCDA ldInst=\"PROT\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"IndIns\" fc=\"ST\"/>\n"
        "     </DataSet>\n"
        "     <DataSet name=\"dsRelayEna\">\n"
        "      <FCDA ldInst=\"PROT\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"EnaDiff\" fc=\"ST\"/>\n"
        "     </DataSet>\n"
        "     <DataSet name=\"dsTripInfo\">\n"
        "      <FCDA ldInst=\"PROT\" lnClass=\"PTOC\" lnInst=\"1\" doName=\"Str\" fc=\"ST\"/>\n"
        "     </DataSet>\n"
        "     <DataSet name=\"dsYM\">\n"
        "      <FCDA ldInst=\"PROT\" lnClass=\"MMTR\" lnInst=\"1\" doName=\"TotWh\" fc=\"ST\"/>\n"
        "     </DataSet>\n"
        "     <DataSet name=\"dsSetting\">\n"
        "      <FCDA ldInst=\"PROT\" lnClass=\"PTOC\" lnInst=\"1\" doName=\"StrVal\" fc=\"SG\"/>\n"
        "      <FCDA ldInst=\"PROT\" lnClass=\"PTOC\" lnInst=\"1\" doName=\"EnaCtl\" fc=\"SG\"/>\n"
        "     </DataSet>\n"
        "     <ReportControl name=\"brcbDin\" datSet=\"dsDin\" buffered=\"true\"><RptEnabled "
        "max=\"4\"/></ReportControl>\n"
        "     <ReportControl name=\"urcbAin\" datSet=\"dsAin\" buffered=\"false\"/>\n"
        "     <SettingControl numOfSGs=\"8\" actSG=\"1\"/>\n"
        "     <GSEControl name=\"gocb1\" datSet=\"dsDin\" appID=\"0001\"/>\n"
        "    </LN0>\n"
        "    <LN lnClass=\"LPHD\" inst=\"1\" lnType=\"T_LPHD\"/>\n"
        "    <LN lnClass=\"MMXU\" inst=\"1\" lnType=\"T_MMXU\"><DOI name=\"PhV\" "
        "desc=\"相电压\"><SDI name=\"phsA\"><DAI name=\"dU\"><Val>Ua</Val></DAI></SDI></DOI></LN>\n"
        "    <LN lnClass=\"GGIO\" inst=\"1\" lnType=\"T_GGIO\">\n"
        "     <DOI name=\"IndDps\"><DAI name=\"dU\"><Val>开关双点</Val></DAI></DOI>\n"
        "     <DOI name=\"IndIns\"><DAI name=\"dU\"><Val>整型状态</Val></DAI></DOI>\n"
        "     <DOI name=\"EnaDiff\"><DAI name=\"dU\"><Val>差动软压板</Val></DAI></DOI>\n"
        "    </LN>\n"
        "    <LN lnClass=\"PTOC\" inst=\"1\" lnType=\"T_PTOC\">\n"
        "     <DOI name=\"Str\"><DAI name=\"dU\"><Val>过流方向启动</Val></DAI></DOI>\n"
        "     <DOI name=\"StrVal\"><DAI name=\"dU\"><Val>过流定值</Val></DAI></DOI>\n"
        "     <DOI name=\"EnaCtl\"><DAI name=\"dU\"><Val>过流控制字</Val></DAI></DOI>\n"
        "    </LN>\n"
        "    <LN lnClass=\"MMTR\" inst=\"1\" lnType=\"T_MMTR\"><DOI name=\"TotWh\"><DAI "
        "name=\"dU\"><Val>有功电度</Val></DAI></DOI></LN>\n"
        "    <LN lnClass=\"CSWI\" inst=\"1\" lnType=\"T_CSWI\"><DOI name=\"Pos\"><DAI "
        "name=\"dU\"><Val>断路器控制</Val></DAI></DOI></LN>\n"
        "    <LN lnClass=\"ATCC\" inst=\"1\" lnType=\"T_ATCC\"><DOI name=\"TapChg\"><DAI "
        "name=\"dU\"><Val>主变调压</Val></DAI></DOI></LN>\n"
        "    <LN lnClass=\"GAPC\" inst=\"1\" lnType=\"T_GAPC\">\n"
        "     <DOI name=\"Apc1\"><DAI name=\"dU\"><Val>有功设点</Val></DAI></DOI>\n"
        "     <DOI name=\"Inc1\"><DAI name=\"dU\"><Val>整型设点</Val></DAI></DOI>\n"
        "    </LN>\n"
        "   </LDevice>\n"
        "  </Server></AccessPoint>\n"
        " </IED>\n"
        " <DataTypeTemplates>\n"
        "  <LNodeType id=\"T_LLN0\" lnClass=\"LLN0\"/>\n"
        "  <LNodeType id=\"T_LPHD\" lnClass=\"LPHD\"><DO name=\"PhyNam\" "
        "type=\"DO_DPL\"/></LNodeType>\n"
        "  <LNodeType id=\"T_MMXU\" lnClass=\"MMXU\"><DO name=\"PhV\" "
        "type=\"DO_WYE\"/></LNodeType>\n"
        "  <LNodeType id=\"T_GGIO\" lnClass=\"GGIO\"><DO name=\"IndDps\" type=\"DO_DPS\"/><DO "
        "name=\"IndIns\" type=\"DO_INS\"/><DO name=\"EnaDiff\" type=\"DO_SPC_SBO\"/></LNodeType>\n"
        "  <LNodeType id=\"T_PTOC\" lnClass=\"PTOC\"><DO name=\"Str\" type=\"DO_ACD\"/><DO "
        "name=\"StrVal\" type=\"DO_ASG\"/><DO name=\"EnaCtl\" type=\"DO_SPG\"/></LNodeType>\n"
        "  <LNodeType id=\"T_MMTR\" lnClass=\"MMTR\"><DO name=\"TotWh\" "
        "type=\"DO_BCR\"/></LNodeType>\n"
        "  <LNodeType id=\"T_CSWI\" lnClass=\"CSWI\"><DO name=\"Pos\" "
        "type=\"DO_DPC_SBO\"/></LNodeType>\n"
        "  <LNodeType id=\"T_ATCC\" lnClass=\"ATCC\"><DO name=\"TapChg\" "
        "type=\"DO_BSC\"/></LNodeType>\n"
        "  <LNodeType id=\"T_GAPC\" lnClass=\"GAPC\"><DO name=\"Apc1\" type=\"DO_APC_ED1\"/><DO "
        "name=\"Inc1\" type=\"DO_INC\"/></LNodeType>\n"
        "  <DOType id=\"DO_DPL\" cdc=\"DPL\"><DA name=\"vendor\" fc=\"DC\" "
        "bType=\"VisString255\"/><DA name=\"hwRev\" fc=\"DC\" bType=\"VisString255\"/><DA "
        "name=\"swRev\" fc=\"DC\" bType=\"VisString255\"/><DA name=\"serNum\" fc=\"DC\" "
        "bType=\"VisString255\"/></DOType>\n"
        "  <DOType id=\"DO_WYE\" cdc=\"WYE\"><SDO name=\"phsA\" type=\"DO_CMV_MA\"/></DOType>\n"
        "  <DOType id=\"DO_CMV_MA\" cdc=\"CMV\"><DA name=\"cVal\" fc=\"MX\" bType=\"Struct\" "
        "type=\"DA_VEC\"/><DA name=\"q\" fc=\"MX\" bType=\"Quality\"/></DOType>\n"
        "  <DOType id=\"DO_DPS\" cdc=\"DPS\"><DA name=\"stVal\" fc=\"ST\" bType=\"Dbpos\"/><DA "
        "name=\"q\" fc=\"ST\" bType=\"Quality\"/><DA name=\"t\" fc=\"ST\" "
        "bType=\"Timestamp\"/></DOType>\n"
        "  <DOType id=\"DO_INS\" cdc=\"INS\"><DA name=\"stVal\" fc=\"ST\" bType=\"INT32\"/><DA "
        "name=\"q\" fc=\"ST\" bType=\"Quality\"/></DOType>\n"
        "  <DOType id=\"DO_SPC_SBO\" cdc=\"SPC\"><DA name=\"stVal\" fc=\"ST\" "
        "bType=\"BOOLEAN\"/><DA name=\"q\" fc=\"ST\" bType=\"Quality\"/><DA name=\"t\" fc=\"ST\" "
        "bType=\"Timestamp\"/><DA name=\"SBOw\" fc=\"CO\" bType=\"Struct\" "
        "type=\"DA_CTL_B\"/></DOType>\n"
        "  <DOType id=\"DO_DPC_SBO\" cdc=\"DPC\"><DA name=\"stVal\" fc=\"ST\" bType=\"Dbpos\"/><DA "
        "name=\"SBOw\" fc=\"CO\" bType=\"Struct\" type=\"DA_CTL_B\"/></DOType>\n"
        "  <DOType id=\"DO_BSC\" cdc=\"BSC\"><DA name=\"valWTr\" fc=\"ST\" bType=\"Struct\"/><DA "
        "name=\"Oper\" fc=\"CO\" bType=\"Struct\" type=\"DA_CTL_T\"/></DOType>\n"
        "  <DOType id=\"DO_APC_ED1\" cdc=\"APC\"><DA name=\"SBOw\" fc=\"CO\" bType=\"Struct\" "
        "type=\"DA_APC_SBO\"/></DOType>\n"
        "  <DOType id=\"DO_INC\" cdc=\"INC\"><DA name=\"Oper\" fc=\"CO\" bType=\"Struct\" "
        "type=\"DA_CTL_I\"/></DOType>\n"
        "  <DOType id=\"DO_ACD\" cdc=\"ACD\"><DA name=\"general\" fc=\"ST\" bType=\"BOOLEAN\"/><DA "
        "name=\"phsA\" fc=\"ST\" bType=\"BOOLEAN\"/><DA name=\"dirPhsA\" fc=\"ST\" "
        "bType=\"Enum\"/><DA name=\"q\" fc=\"ST\" bType=\"Quality\"/><DA name=\"t\" fc=\"ST\" "
        "bType=\"Timestamp\"/></DOType>\n"
        "  <DOType id=\"DO_BCR\" cdc=\"BCR\"><DA name=\"actVal\" fc=\"ST\" "
        "bType=\"INT64\"/></DOType>\n"
        "  <DOType id=\"DO_ASG\" cdc=\"ASG\"><DA name=\"setMag\" fc=\"SG\" bType=\"Struct\" "
        "type=\"DA_AV\"/></DOType>\n"
        "  <DOType id=\"DO_SPG\" cdc=\"SPG\"><DA name=\"setVal\" fc=\"SG\" "
        "bType=\"BOOLEAN\"/></DOType>\n"
        "  <DAType id=\"DA_AV\"><BDA name=\"f\" bType=\"FLOAT32\"/></DAType>\n"
        "  <DAType id=\"DA_VEC\"><BDA name=\"mag\" bType=\"Struct\" type=\"DA_AV\"/><BDA "
        "name=\"ang\" bType=\"Struct\" type=\"DA_AV\"/></DAType>\n"
        "  <DAType id=\"DA_CTL_B\"><BDA name=\"ctlVal\" bType=\"BOOLEAN\"/></DAType>\n"
        "  <DAType id=\"DA_CTL_T\"><BDA name=\"ctlVal\" bType=\"Tcmd\"/></DAType>\n"
        "  <DAType id=\"DA_CTL_I\"><BDA name=\"ctlVal\" bType=\"INT32\"/></DAType>\n"
        "  <DAType id=\"DA_APC_SBO\"><BDA name=\"setMag\" bType=\"Struct\" "
        "type=\"DA_AV\"/></DAType>\n"
        " </DataTypeTemplates>\n"
        "</SCL>\n");
    IcdUnitModel m1;
    expect(readIcdUnitModelBytes(fullCid, QStringLiteral("full"), &m1, &error),
           QStringLiteral("解析标准六统一保护 CID：") + error);
    const QString p1 = QStringLiteral("PROT_SYNPROT/");
    expect(m1.network.doubleNet && m1.network.ipA == QLatin1String("192.0.2.11") &&
               m1.network.ipB == QLatin1String("198.51.100.11") && m1.network.portA == 102,
           QStringLiteral("解析双网 Communication 参数"));
    expect(m1.rcbs.size() == 5 &&
               m1.rcbs.first().rcbName == QLatin1String("PROT_SYNPROT/LLN0$BR$brcbDin01") &&
               m1.rcbs.at(3).rcbName == QLatin1String("PROT_SYNPROT/LLN0$BR$brcbDin04") &&
               m1.rcbs.at(4).rcbName == QLatin1String("PROT_SYNPROT/LLN0$RP$urcbAin01") &&
               m1.sgcbs.size() == 1 &&
               m1.sgcbs.first().sgcbName == QLatin1String("PROT_SYNPROT/LLN0$SP$SGCB") &&
               m1.gocbs.size() == 1 && m1.gocbs.first().appId == QLatin1String("0001"),
           QStringLiteral("解析 RCB(BR 01..04 + RP 01) / SGCB / GOCB 控制块"));
    expect(icdCell(m1, p1 + QStringLiteral("MMXU1$MX$PhV$phsA$cVal$mag$f"), "YCLEVEL61850") ==
                   QLatin1String("1,0,1,1,1,1") &&
               icdCell(m1, p1 + QStringLiteral("MMXU1$MX$PhV$phsA$cVal$ang$f"), "YCLEVEL61850") ==
                   QLatin1String("1,0,1,1,2,1"),
           QStringLiteral("同相幅值与相角双叶子不冲突且层级精确"));
    expect(icdCell(m1, p1 + QStringLiteral("GGIO1$ST$IndDps$stVal"), "YXPROPERTY") ==
                   QLatin1String("1") &&
               icdCell(m1, p1 + QStringLiteral("GGIO1$ST$IndIns$stVal"), "YXPROPERTY") ==
                   QLatin1String("2") &&
               icdCell(m1, p1 + QStringLiteral("GGIO1$ST$IndIns$stVal"), "YXSOETLEVEL61850") ==
                   QLatin1String("-1") &&
               icdCell(m1, p1 + QStringLiteral("GGIO1$ST$EnaDiff$stVal"), "YXTYPE") ==
                   QStringLiteral("差动软压板") &&
               icdCell(m1, p1 + QStringLiteral("GGIO1$CO$EnaDiff$SBOw$ctlVal"), "YKTYPE") ==
                   QStringLiteral("差动软压板"),
           QStringLiteral("DPS/INS 属性与缺失时标填 -1，软压板同时产出遥信与 SBOw 遥控"));
    expect(icdCell(m1, p1 + QStringLiteral("PTOC1$ST$Str$general"), "EVENTISDIRECTION61850") ==
                   QLatin1String("1") &&
               icdCell(m1, p1 + QStringLiteral("PTOC1$ST$Str$general"), "EVENTGENERALLEVEL61850") ==
                   QLatin1String("1,0,1") &&
               icdCell(m1, p1 + QStringLiteral("PTOC1$ST$Str$general"), "EVENTPHSALEVEL61850") ==
                   QLatin1String("1,0,2") &&
               icdCell(m1, p1 + QStringLiteral("PTOC1$ST$Str$general"), "EVENTPHSBLEVEL61850") ==
                   QLatin1String("-1") &&
               icdCell(m1, p1 + QStringLiteral("PTOC1$ST$Str$general"), "EVENTDIRPHSALEVEL61850") ==
                   QLatin1String("1,0,3") &&
               icdCell(m1, p1 + QStringLiteral("PTOC1$ST$Str$general"), "EVENTQLEVEL61850") ==
                   QLatin1String("1,0,4") &&
               icdCell(m1, p1 + QStringLiteral("PTOC1$ST$Str$general"), "EVENTTLEVEL61850") ==
                   QLatin1String("1,0,5"),
           QStringLiteral("ACD 保护事件 9 级数值层级与缺失项 -1 精确"));
    expect(
        icdCell(m1, p1 + QStringLiteral("CSWI1$CO$Pos$SBOw$ctlVal"), "YKTYPE") ==
                QStringLiteral("断路器控制") &&
            icdCell(m1, p1 + QStringLiteral("ATCC1$CO$TapChg$Oper$ctlVal"), "YKPROPERTY") ==
                QLatin1String("3") &&
            icdCell(m1, p1 + QStringLiteral("ATCC1$CO$TapChg$Oper$cStopVal_Ex"), "YKPROPERTY") ==
                QLatin1String("4") &&
            icdCell(m1, p1 + QStringLiteral("GAPC1$CO$Apc1$SBOw$setMag$f"), "YSNAME") ==
                QStringLiteral("有功设点") &&
            icdCell(m1, p1 + QStringLiteral("GAPC1$CO$Inc1$Oper$ctlVal"), "YSNAME") ==
                QStringLiteral("整型设点") &&
            icdCell(m1, p1 + QStringLiteral("PTOC1$SG$StrVal$setMag$f"), "DEFTYPE") ==
                QLatin1String("1") &&
            icdCell(m1, p1 + QStringLiteral("PTOC1$SG$EnaCtl$setVal"), "DEFTYPE") ==
                QLatin1String("2") &&
            icdCell(m1, p1 + QStringLiteral("MMTR1$ST$TotWh$actVal"), "YMTYPE") ==
                QStringLiteral("有功电度") &&
            icdCell(m1, p1 + QStringLiteral("LPHD1$DC$PhyNam$vendor"), "UNITINFONAME61850") ==
                QStringLiteral("厂家") &&
            icdCell(m1, p1 + QStringLiteral("LPHD1$DC$PhyNam$serNum"), "UNITINFONAME61850") ==
                QStringLiteral("版本序列号"),
        QStringLiteral("SBOw/ATCC虚拟急停/Ed.1 APC/INC遥设/DEFTYPE/BCR actVal/PhyNam 4项全部准确"));

    /* 夹具 2：零 <DOI> 的通用 .icd 模板：依赖 DataTypeTemplates 展开 WYE 三相、CO 遥控与 PhyNam。
     */
    const QByteArray bareIcd(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<SCL xmlns=\"http://www.iec.ch/61850/2003/SCL\">\n"
        " <IED name=\"TEMPLATE\" type=\"BARE_ICD\">\n"
        "  <AccessPoint name=\"S1\"><Server><LDevice inst=\"MEAS\">\n"
        "   <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"TL\">\n"
        "    <DataSet name=\"dsAin\"><FCDA ldInst=\"MEAS\" lnClass=\"MMXU\" lnInst=\"1\" "
        "doName=\"PhV\" fc=\"MX\"/></DataSet>\n"
        "    <ReportControl name=\"brcb1\" datSet=\"dsAin\" buffered=\"true\"/>\n"
        "   </LN0>\n"
        "   <LN lnClass=\"LPHD\" inst=\"1\" lnType=\"TP\"/>\n"
        "   <LN lnClass=\"MMXU\" inst=\"1\" lnType=\"TM\"/>\n"
        "   <LN lnClass=\"CSWI\" inst=\"1\" lnType=\"TC\"/>\n"
        "  </LDevice></Server></AccessPoint>\n"
        " </IED>\n"
        " <DataTypeTemplates>\n"
        "  <LNodeType id=\"TL\" lnClass=\"LLN0\"/>\n"
        "  <LNodeType id=\"TP\" lnClass=\"LPHD\"><DO name=\"PhyNam\" type=\"D_DPL\"/></LNodeType>\n"
        "  <LNodeType id=\"TM\" lnClass=\"MMXU\"><DO name=\"PhV\" type=\"D_WYE\" "
        "desc=\"母线电压\"/></LNodeType>\n"
        "  <LNodeType id=\"TC\" lnClass=\"CSWI\"><DO name=\"Pos\" type=\"D_DPC\" "
        "desc=\"开关位置\"/></LNodeType>\n"
        "  <DOType id=\"D_DPL\" cdc=\"DPL\"><DA name=\"vendor\" fc=\"DC\" "
        "bType=\"VisString255\"/></DOType>\n"
        "  <DOType id=\"D_WYE\" cdc=\"WYE\"><SDO name=\"phsA\" type=\"D_CMV\"/><SDO name=\"phsB\" "
        "type=\"D_CMV\"/><SDO name=\"phsC\" type=\"D_CMV\"/></DOType>\n"
        "  <DOType id=\"D_CMV\" cdc=\"CMV\"><DA name=\"cVal\" fc=\"MX\" "
        "bType=\"Struct\"/></DOType>\n"
        "  <DOType id=\"D_DPC\" cdc=\"DPC\"><DA name=\"SBOw\" fc=\"CO\" "
        "bType=\"Struct\"/></DOType>\n"
        " </DataTypeTemplates>\n"
        "</SCL>\n");
    IcdUnitModel m2;
    expect(readIcdUnitModelBytes(bareIcd, QStringLiteral("bare"), &m2, &error),
           QStringLiteral("解析零 DOI 通用 ICD：") + error);
    expect(
        !icdCell(m2, QStringLiteral("TEMPLATEMEAS/MMXU1$MX$PhV$phsA$cVal$mag$f"), "YCPROPERTYNAME")
                .isEmpty() &&
            !icdCell(m2, QStringLiteral("TEMPLATEMEAS/MMXU1$MX$PhV$phsC$cVal$mag$f"),
                     "YCPROPERTYNAME")
                 .isEmpty() &&
            !icdCell(m2, QStringLiteral("TEMPLATEMEAS/CSWI1$CO$Pos$SBOw$ctlVal"), "YKTYPE")
                 .isEmpty() &&
            icdCell(m2, QStringLiteral("TEMPLATEMEAS/LPHD1$DC$PhyNam$vendor"),
                    "UNITINFONAME61850") == QStringLiteral("厂家"),
        QStringLiteral("零 DOI 通用 ICD 自动展开 WYE 三相、非数据集 CO 遥控和 LPHD.PhyNam"));

    /* 夹具 3：GB18030 原生字节(Ⅰ段过流～保护) + UTF-8 BOM 伪 GB2312 头 + >255 FCDA 16 位层级拆分。
     */
    // GB18030 字节："Ⅰ段过流～保护" = A2 F1 B6 CE B9 FD C1 F7 A1 AB B1 A3 BB A4
    QByteArray gbXml;
    gbXml.append(
        "<?xml version=\"1.0\" encoding=\"GB2312\"?>\n"
        "<SCL xmlns=\"http://www.iec.ch/61850/2003/SCL\"><IED name=\"GB_IED\">"
        "<AccessPoint name=\"S1\"><Server><LDevice inst=\"LD0\"><LN0 lnClass=\"LLN0\" inst=\"\">"
        "<DataSet name=\"dsDin\">");
    for (int f = 1; f <= 260; ++f) {
        gbXml.append("<FCDA ldInst=\"LD0\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"Ind");
        gbXml.append(QByteArray::number(f));
        gbXml.append("\" daName=\"stVal\" fc=\"ST\"/>");
    }
    gbXml.append(
        "</DataSet><ReportControl name=\"b1\" datSet=\"dsDin\" buffered=\"true\"/></LN0>"
        "<LN lnClass=\"GGIO\" inst=\"1\"><DOI name=\"Ind260\"><DAI name=\"dU\"><Val>");
    gbXml.append("\xA2\xF1\xB6\xCE\xB9\xFD\xC1\xF7\xA1\xAB\xB1\xA3\xBB\xA4", 14);
    gbXml.append("</Val></DAI></DOI></LN></LDevice></Server></AccessPoint></IED></SCL>");
    IcdUnitModel m3;
    expect(readIcdUnitModelBytes(gbXml, QStringLiteral("gb"), &m3, &error),
           QStringLiteral("解析 GB18030 + 260 条 FCDA：") + error);
    expect(icdCell(m3, QStringLiteral("GB_IEDLD0/GGIO1$ST$Ind260$stVal"), "YXTYPE") ==
                   QStringLiteral("Ⅰ段过流～保护") &&
               icdCell(m3, QStringLiteral("GB_IEDLD0/GGIO1$ST$Ind260$stVal"), "YXLEVEL61850") ==
                   QLatin1String("4,1"),
           QStringLiteral("GB18030 扩展字符无乱码，第 260 条 FCDA 层级精确拆分为 4,1"));

    QByteArray bomFakeGb("\xEF\xBB\xBF", 3);
    bomFakeGb.append(
        "<?xml version=\"1.0\" encoding=\"GB2312\"?>\n"
        "<SCL xmlns=\"http://www.iec.ch/61850/2003/SCL\"><IED name=\"BOM_IED\">"
        "<AccessPoint name=\"S1\"><Server><LDevice inst=\"LD0\"><LN0 lnClass=\"LLN0\" inst=\"\">"
        "<DataSet name=\"dsDin\"><FCDA ldInst=\"LD0\" lnClass=\"GGIO\" lnInst=\"1\" "
        "doName=\"Ind1\" daName=\"stVal\" fc=\"ST\"/></DataSet>"
        "<ReportControl name=\"b1\" datSet=\"dsDin\"/></LN0>"
        "<LN lnClass=\"GGIO\" inst=\"1\"><DOI name=\"Ind1\"><DAI "
        "name=\"dU\"><Val>UTF8伪声明中文</Val></DAI></DOI></LN>"
        "</LDevice></Server></AccessPoint></IED></SCL>");
    IcdUnitModel m3b;
    expect(readIcdUnitModelBytes(bomFakeGb, QStringLiteral("bom"), &m3b, &error) &&
               icdCell(m3b, QStringLiteral("BOM_IEDLD0/GGIO1$ST$Ind1$stVal"), "YXTYPE") ==
                   QStringLiteral("UTF8伪声明中文"),
           QStringLiteral("UTF-8 BOM 配 GB2312 伪声明无乱码"));

    /* 夹具 4：命名空间前缀 esg:sAddr、2 层嵌套 SDO、50 汉字截断与多 IED SCD（G1 在 S1 前且同名
     * PROT）。 */
    const QString long50Cjk = QString(50, QChar(0x7535));  // 50 个「电」字（150 字节）
    const QByteArray scdXml =
        QStringLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<scl:SCL xmlns:scl=\"http://www.iec.ch/61850/2003/SCL\" "
            "xmlns:esg=\"http://example.invalid/esg\">\n"
            " <scl:IED name=\"IED_ONE\"><scl:AccessPoint name=\"S1\"><scl:Server><scl:LDevice "
            "inst=\"LD1\"/></scl:Server></scl:AccessPoint></scl:IED>\n"
            " <scl:IED name=\"IED_TWO\">\n"
            "  <scl:AccessPoint name=\"G1\"><scl:Server><scl:LDevice inst=\"PROT\"><scl:LN0 "
            "lnClass=\"LLN0\" inst=\"\"><scl:GSEControl name=\"g1\" "
            "datSet=\"dsG\"/></scl:LN0></scl:LDevice></scl:Server></scl:AccessPoint>\n"
            "  <scl:AccessPoint name=\"S1\"><scl:Server><scl:LDevice inst=\"PROT\">\n"
            "   <scl:LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T0\">\n"
            "    <scl:DataSet name=\"dsAin\"><scl:FCDA ldInst=\"PROT\" lnClass=\"MHAI\" "
            "lnInst=\"1\" doName=\"HA\" fc=\"MX\"/></scl:DataSet>\n"
            "    <scl:ReportControl name=\"brcb1\" datSet=\"dsAin\" buffered=\"true\"/>\n"
            "   </scl:LN0>\n"
            "   <scl:LN lnClass=\"MHAI\" inst=\"1\" lnType=\"TMH\">\n"
            "    <scl:DOI name=\"HA\"><scl:SDI name=\"phsAHar\"><scl:SDI name=\"h3\"><scl:DAI "
            "name=\"dU\" "
            "esg:sAddr=\"101\"><scl:Val>%1</scl:Val></scl:DAI></scl:SDI></scl:SDI></scl:DOI>\n"
            "   </scl:LN>\n"
            "  </scl:LDevice></scl:Server></scl:AccessPoint>\n"
            " </scl:IED>\n"
            " <scl:IED name=\"IED_THREE\"><scl:AccessPoint name=\"S1\"><scl:Server><scl:LDevice "
            "inst=\"LD3\"/></scl:Server></scl:AccessPoint></scl:IED>\n"
            " <scl:DataTypeTemplates>\n"
            "  <scl:LNodeType id=\"T0\" lnClass=\"LLN0\"/>\n"
            "  <scl:LNodeType id=\"TMH\" lnClass=\"MHAI\"><scl:DO name=\"HA\" "
            "type=\"D_HWYE\"/></scl:LNodeType>\n"
            "  <scl:DOType id=\"D_HWYE\" cdc=\"HWYE\"><scl:SDO name=\"phsAHar\" "
            "type=\"D_HSEQ\"/></scl:DOType>\n"
            "  <scl:DOType id=\"D_HSEQ\" cdc=\"HMV\"><scl:SDO name=\"h3\" "
            "type=\"D_CMV\"/></scl:DOType>\n"
            "  <scl:DOType id=\"D_CMV\" cdc=\"CMV\"><scl:DA name=\"cVal\" fc=\"MX\" "
            "bType=\"Struct\"/></scl:DOType>\n"
            " </scl:DataTypeTemplates>\n"
            "</scl:SCL>\n")
            .arg(long50Cjk)
            .toUtf8();
    QStringList scdIeds;
    expect(listSclIeds(scdXml, &scdIeds, &error) && scdIeds.size() == 3 &&
               scdIeds.at(1) == QLatin1String("IED_TWO"),
           QStringLiteral("多 IED SCD 列出 3 台装置"));
    IcdUnitModel m4;
    expect(readIcdUnitModelBytes(scdXml, QStringLiteral("scd"), &m4, &error,
                                 QStringLiteral("IED_TWO")),
           QStringLiteral("按指定 targetIedName 解析 SCD 目标装置：") + error);
    const QString harRef = QStringLiteral("IED_TWOPROT/MHAI1$MX$HA$phsAHar$h3$cVal$mag$f");
    const QString clippedName = icdCell(m4, harRef, "YCPROPERTYNAME");
    expect(m4.logicalDevices == QStringList(QStringLiteral("IED_TWOPROT")) &&
               icdCell(m4, harRef, "YCSADDR61850") == QLatin1String("101") &&
               icdCell(m4, harRef, "YCLEVEL61850") == QLatin1String("1,0,1,1,1,1,1") &&
               !clippedName.isEmpty() && clippedName.toUtf8().size() <= 80,
           QStringLiteral(
               "G1 在前不吞 S1 同名 PROT，esg:sAddr、2 层嵌套 SDO 与 UTF-8 字节安全截断全部准确"));
}


/* 二次设备模板配置：模板列表只列四列；模板页按种类分页签，每页只列这个模板的点。 */
void checkTemplatePages(StudioApp *app, StudioWindow *window) {
    NavigatorTree *nav = window->findChild<NavigatorTree *>(QStringLiteral("nav.database"));
    expect(nav != nullptr && nav->tree()->topLevelItemCount() > 0 &&
               NavigatorTree::pageKeyOf(nav->tree()->topLevelItem(0)) == QLatin1String("db.models"),
           QStringLiteral("「二次设备模板配置」节点打开模板列表"));
    RecordPage *list = qobject_cast<RecordPage *>(window->openPage(QStringLiteral("db.models")));
    expect(list != nullptr && list->grids().size() == 1, QStringLiteral("模板列表页有一张表"));
    if (list == nullptr || list->grids().size() != 1) {
        return;
    }
    RecordGrid *grid = list->grids().first();
    QAbstractItemModel *model = grid->view()->model();
    const QStringList titles = headerNames(model, Qt::DisplayRole);
    expect(grid->buffer()->table() == QLatin1String("CFGUNITMODEL"),
           QStringLiteral("模板列表列的是模板"));
    expect(titles == words("装置型号 装置型号id 单元类型 装置厂家"),
           QStringLiteral("模板列表只有四列：") + titles.join(QLatin1Char(' ')));
    expect(headerNames(model, Qt::ToolTipRole) == modelListColumns() &&
               modelListColumns() == words("UNITMODELNAME UNITMODELID UNITTYPE COMPANYNAME"),
           QStringLiteral("模板列表四列依次是型号名称、型号编号、单元类型、厂家"));
    expect(!grid->view()->horizontalHeader()->stretchLastSection(),
           QStringLiteral("模板列表列宽按内容、右边留空"));
    const int before = model->rowCount();
    const QString second = addSecondModel(app);
    settle();
    expect(model->rowCount() == before + 1 &&
               model->rowCount() == app->store()->rowCount(QStringLiteral("CFGUNITMODEL")),
           QStringLiteral("模板列表随配置库刷新，一个模板一行"));

    QHash<QString, QStringList> first;
    first.insert(QStringLiteral("five"), words("1 2 3 4"));
    checkModelPage(window, QStringLiteral("1"), first);
    QHash<QString, QStringList> other;
    const QStringList singles = words("measure softswitch setting cpu unitinfo");
    for (int i = 0; i < singles.size(); ++i) {
        other.insert(singles.at(i), words("1"));
    }
    other.insert(QStringLiteral("five"), words("1 2 3"));
    other.insert(QStringLiteral("wave"), words("1 2 3"));
    other.insert(QStringLiteral("event"), words("1 2"));
    checkModelPage(window, second, other);
    QTableView *analog = modelPointView(window, second, QStringLiteral("five"));
    expect(columnTexts(analog, QStringLiteral("YCPROPERTYNAME")) == words("Ua Ub Uc"),
           QStringLiteral("第二个模板的遥测是它自己的三个点"));
    expect(columnTexts(analog, QStringLiteral("YCMMSVARNAME61850")).size() == 3,
           QStringLiteral("有内容的 61850 列才列出"));
    QTableView *firstAnalog = modelPointView(window, QStringLiteral("1"), QStringLiteral("five"));
    expect(firstAnalog != nullptr &&
               columnTexts(firstAnalog, QStringLiteral("YCMMSVARNAME61850")).isEmpty(),
           QStringLiteral("没有内容的 61850 列不列"));

    /* 双击列表里不能编辑的格子打开模板页。 */
    window->documentTabs()->setCurrentWidget(list);
    const int idColumn = modelListColumns().indexOf(QStringLiteral("UNITMODELID"));
    QModelIndex target;
    for (int r = 0; r < model->rowCount(); ++r) {
        if (model->index(r, idColumn).data(Qt::EditRole).toString() == second) {
            target = model->index(r, idColumn);
        }
    }
    expect(target.isValid() && !(model->flags(target) & Qt::ItemIsEditable),
           QStringLiteral("列表里模板号不能改"));
    if (target.isValid()) {
        emit grid->view()->doubleClicked(target);
        settle();
        expect(window->currentPage() == window->findPage(QStringLiteral("db.model:") + second),
               QStringLiteral("双击模板列表的一行打开这个模板"));
    }
}


}  // namespace check_detail
}  // namespace studio
}  // namespace arp
