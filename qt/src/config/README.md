# arp_config：配置装载库

把一次性配置表经 `arp_db` 读出来，装成模型结构，供前置（L1）、实时库（L2）、人机（L4）使用。库表说明见 [`db/ghlxagc-scada/README.md`](../../../db/ghlxagc-scada/README.md)。

## 目标与目录

| 目标 | 说明 |
| --- | --- |
| `arp_config` | 静态库。链 `arp_db`、`arp_model`、`arp_acquire`、Qt5::Core |
| `arp_config_load_check` | 自检，ctest 名 `config_load` |

- `include/arp/config/`：公开头文件 `config_row.h`、`config_snapshot.h`、`config_loader.h`、`config_lookup.h`、`config_values.h`、`comm_mount.h`。
- `src/`：实现和内部头文件。`table_specs.h/.cpp` 是每张表的列规格，字段与列一一对应。
- `tests/`：自检。夹具复用 `qt/src/operate/tests/synthetic_fixture.sql`，全部是合成数据。

## 公开接口

```cpp
namespace arp { namespace db { class ArpDb; } }
namespace arp { namespace config {

template <typename Row> struct ConfigRow {
    Row row;                       // 模型字段
    QStringList nullColumns;       // 库里为 NULL 的列名（原大写）
    bool isNull(const QString &column) const;
};

struct ConfigSnapshot {
    QList<ConfigRow<arp::CFGSITE>> sites;
    QList<ConfigRow<arp::CFGBAY>> bays;
    QList<ConfigRow<arp::CFGEQUIP>> equips;
    QList<ConfigRow<arp::RTUNITINFO>> units;
    QList<ConfigRow<arp::RTANALOG>> analogs;
    QList<ConfigRow<arp::RTDIGITAL>> digitals;
    QList<ConfigRow<arp::RTCONTROL>> controls;
    QList<ConfigRow<arp::RTPOWER>> powers;
    QList<ConfigRow<arp::ARPSET>> setpoints;     // 遥设
    QList<ConfigRow<arp::acquire::CFGCOMMPORT>> ports;
    QList<ConfigRow<arp::acquire::CFGSECTION>> sections;
};

class ConfigLoader {
public:
    bool load(arp::db::Database &db, ConfigSnapshot *out, QString *error) const;
    bool loadSites(arp::db::Database &db, QList<ConfigRow<arp::CFGSITE>> *out, QString *error) const;
    // 另有 loadBays、loadEquips、loadUnits、loadAnalogs、loadDigitals、loadControls、
    // loadPowers、loadSetpoints（ARPSET）、loadPorts、loadSections、loadDayStores（HTDAYSTORE），签名同上。
    // loadCalculations（RTCALCULATION）、loadValueUnits（STDVALUNIT）签名同上，不在 load() 里。
};

// 按原列名取一列（config_values.h）：整数 qlonglong、实数 double、文本 QString、时间 QDateTime、
// 二进制 QByteArray；NULL 和不认识的列名给无效 QVariant。有 RTANALOG、RTDIGITAL、RTCONTROL、
// RTPOWER、RTCALCULATION 五个重载，实时数据窗口按列名逐列展示点表时用。
QVariant columnValue(const ConfigRow<arp::RTANALOG> &row, const QString &column);

// 按主键查找，找不到返回空指针。
const ConfigRow<arp::CFGSITE> *findSite(const ConfigSnapshot &s, qint64 siteId);
const ConfigRow<arp::CFGBAY> *findBay(const ConfigSnapshot &s, qint64 bayId);
const ConfigRow<arp::CFGEQUIP> *findEquip(const ConfigSnapshot &s, qint64 equipId);
const ConfigRow<arp::RTUNITINFO> *findUnit(const ConfigSnapshot &s, qint64 unitId);
const ConfigRow<arp::RTANALOG> *findAnalog(const ConfigSnapshot &s, qint64 ycSignalId);
const ConfigRow<arp::RTDIGITAL> *findDigital(const ConfigSnapshot &s, qint64 yxSignalId);
const ConfigRow<arp::RTCONTROL> *findControl(const ConfigSnapshot &s, qint64 ctrlSignalId);
const ConfigRow<arp::RTPOWER> *findPower(const ConfigSnapshot &s, qint64 ymSignalId);
const ConfigRow<arp::ARPSET> *findSetpoint(const ConfigSnapshot &s, qint64 ysSignalId);
const ConfigRow<arp::acquire::CFGCOMMPORT> *findPort(const ConfigSnapshot &s, qint64 portId);
const ConfigRow<arp::acquire::CFGSECTION> *findSection(const ConfigSnapshot &s, qint64 sectId);

// 按上级取子集，保持快照里的顺序（主键升序）。
QList<const ConfigRow<arp::CFGBAY> *> baysOfSite(const ConfigSnapshot &s, qint64 siteId);
QList<const ConfigRow<arp::CFGEQUIP> *> equipsOfBay(const ConfigSnapshot &s, qint64 bayId);
QList<const ConfigRow<arp::RTUNITINFO> *> unitsOfSite(const ConfigSnapshot &s, qint64 siteId);
QList<const ConfigRow<arp::RTANALOG> *> analogsOfUnit(const ConfigSnapshot &s, qint64 unitId);
QList<const ConfigRow<arp::RTDIGITAL> *> digitalsOfUnit(const ConfigSnapshot &s, qint64 unitId);
QList<const ConfigRow<arp::RTCONTROL> *> controlsOfUnit(const ConfigSnapshot &s, qint64 unitId);
QList<const ConfigRow<arp::RTPOWER> *> powersOfUnit(const ConfigSnapshot &s, qint64 unitId);
QList<const ConfigRow<arp::ARPSET> *> setpointsOfUnit(const ConfigSnapshot &s, qint64 unitId);

}} // namespace arp::config
```

## 层级

```
厂站 CFGSITE (SITEID)
├── 间隔 CFGBAY (SITEID)
│   └── 设备 CFGEQUIP (BAYID)
└── 装置 RTUNITINFO (SITEID)
    └── 四遥、遥脉和遥设：RTANALOG、RTDIGITAL、RTCONTROL、RTPOWER、ARPSET（各表的 UNITID）
通信分段 CFGSECTION (SECTID) <- 通信端口 CFGCOMMPORT (PORTINSECTID)
```

`baysOfSite`、`equipsOfBay`、`unitsOfSite`、`analogsOfUnit`、`digitalsOfUnit`、`controlsOfUnit`、`powersOfUnit`、`setpointsOfUnit` 按这条线取子集。查找是线性扫描，快照不建索引。

## 用法

```cpp
#include "arp/config/config_loader.h"
#include "arp/config/config_lookup.h"
#include "arp/db/database.h"

arp::db::Database db;
QString error;
if (!db.loadFromIni(iniPath, &error) || !db.open(&error)) {
    return; // error 里有原因
}
arp::config::ConfigSnapshot snapshot;
if (!arp::config::ConfigLoader().load(db, &snapshot, &error)) {
    return; // error 里有表名、主键、列名
}
const arp::config::ConfigRow<arp::RTANALOG> *point =
    arp::config::findAnalog(snapshot, 1);
QList<const arp::config::ConfigRow<arp::RTANALOG> *> points =
    arp::config::analogsOfUnit(snapshot, 1);
if (point != nullptr && point->isNull(QStringLiteral("REALVALUE"))) {
    // 库里没有实数值，不是 0
}
```

## 空值、类型与错误

- 模型结构没有空值标志。装载层用 `ConfigRow::nullColumns` 记下 NULL 的列；这些字段保持模型默认值（数值 0、文本空串、时间无效）。要区分「库里是 NULL」和「库里是 0 或空串」，用 `isNull(列名)`。
- 整数列要求库里是整数文本，实数列是 `double`，时间列接受 ISO 格式或 `yyyy-MM-dd HH:mm:ss`。
- 转换失败时整次装载失败，错误信息形如：`装载 RTANALOG 失败：主键 YCSIGNALID=1 的列 REALVALUE 不是有效的数值：'xyz'`。
- 装载失败时快照不完整，不要使用。`load` 不会修改数据库。

## 二进制列

`RTUNITINFO.YCYXCHANNELLINKEDINFO` 是 BLOB。版本 2 的 ABI 按原始字节读回，含 0 字节也完整。空二进制和 NULL 分开：空二进制的 `isNull` 为假，`bytes()` 为空。

## 每张表读哪些列

列按装载时 SELECT 的顺序列出：整数、实数、文本、时间四组。列名就是库里的列名，也是模型字段名。

| 表 | 列数 | 主键 | 列 |
| --- | ---: | --- | --- |
| `CFGSITE` | 5 | `SITEID` | SITEID SITETYPE SITEPARA SITENAME GDJNAME |
| `CFGBAY` | 8 | `BAYID` | BAYID SITEID ABNORMALFLASHFLAG BAYWFLOCKYXID PT CT BAYNAME BREAKEROPENALARMMSG |
| `CFGEQUIP` | 39 | `EQUIPID` | EQUIPID BAYID SEQINBAY EQUIPTYPE CLOSETOTALSUM TRIPTOTALSUM FAULTTRIPTOTALSUM CHECKSUM SN CLOSESUM TRIPSUM FAULTTRIPSUM ABNORMALFLASHFLAG VOLTID PROPERTY STATEYXID SHOWRUNTIMELINKYCID REALTIMEINSPECTONFLAG EQUIPRUNWARNTIME EQUIPRUNWARNLINKYXID ACCUMULATERUNTIME LASTSTATISTICEQUIPSTATE SPECIALDXEQUIPID RELATEDDKEQUIPID MAINEQUIPFLAG PATROLEQUIPFLAG LINKUNITID EQUIPNAME EQUIPMONLABEL EQUIPDISPLABEL PRODUCER MODEL WFEQUIPSN APPENDINFO1 APPENDINFO2 USINGSTARTTIME FACTORYDATE LASTCHECKTIME LASTSTATISTICTIME |
| `RTUNITINFO` | 54 | `UNITID` | UNITID SITEID BAYID NODEALIAID PORTLOGICID MAINPORTINSECTID SLAVEPORTINSECTID COMMADDR UNITINNODESEQID UNITPARA UNITMODELID UNITOPERPROP RETURNTYPE ONLINESTATUS OFFLINETIMES AYXID BYXID AYXSTATUS BYXSTAUTS POWERON FILTERYX DOUBLENET PORTA PORTB TCPORUDP PROTOCOL ACHANNELUSINGYXID BCHANNELUSINGYXID CYXID CYXSTATUS PORTC CCHANNELUSINGYXID SECTID LAYERTYPE UNITLOGICID GETWAVEWAY CRCLCK CRCIDX CFGCHECKRESULT PARALLELCONTROLSET PARALLELCONTROLNUM PARALLELSETNUM UNITNAME IPA IPB RES STRFILTERYX IPC WAVEDIR UNITLOGICNAME UNITMAINORSLAVESIGNALINFO IEDNAME RESINFO ONLINESTARTTIME |
| `RTANALOG` | 57 | `YCSIGNALID` | YCSIGNALID SITEID BAYID EQUIPID PROPERTY SIGNALGRADE TYPE NODEALIAID UNITID UNITMODELID POINTID ALARMAVAILBLE ALARMGRADE ALARMPICID ALARMFLASHFLAG SIGUNITNAMEID CALCID STOREMODE STOREPERIOD SEQINNODE STATUS BREAKLIMIT ABNORMALTIMES LINKCTRLID ALARMDELAYTIMER CHANGELESSONFLAG UNITLOGICID FUN INF CPUADR LINKYSID ALARMTOP ALARMTOPDEATH ALARMBOTTOM ALARMBOTTOMDEATH ALARMHITOP ALARMHITOPDEATH ALARMLOWBOTTOM ALARMLOWBOTTOMDEATH ALARMCHANGEVALUE PTORCT TIMESPARA ADDPARA SENSITY VALUEOLD REALVALUE DVALUE SCALE SCOPE YCMAXVALUE LOWVOLTRATING YCSIGNALNAME YCPROPERTYNAME MMSVARNAME YCSN SHORTADDR61850 CURRENTTIMETAG |
| `RTDIGITAL` | 66 | `YXSIGNALID` | YXSIGNALID SITEID BAYID EQUIPID PROPERTY TYPE NODEALIAID UNITID UNITMODELID POINTTYPE POINTID CLOSEPOINTID OPENPOINTID CTRLBYTE ALARMFLAGOPEN ALARMFLAGCLOSE ALARMOPENPICID ALARMCLOSEPICID LINKCTRLID CALCID SEQINNODE CLOSESEQINNODE OPENSEQINNODE VALUEOLD REALVALUE DVALUE STATUS ABNORMALTIMES ALWAYSONOFF OPENALWAYSONOFF CLOSEALWAYSONOFF FILTERCOS FILTERSOE REALARMFLAG SMSSENDFLAG KEEPFROMCLOSETOOTHER KEEPFROMOPENTOOTHER SETVALUE WFSTATUS ALARMSIGNALTYPE ALARMDELAYTIMER ALARMTRIGGER NOFILTERSETTINGCOUNT COUNTSHOWLINKYCID DELAYALARMONFLAG FILTERALARMONFLAG RELATIONFAULTYX SPECCOMPSIGID UNITLOGICID FUN INF CLOSEFUN CLOSEINF OPENFUN OPENINF CPUADR CLOSECPUADR OPENCPUADR YXSIGNALNAME ALARMOPENMSG ALARMCLOSEMSG ALARMCLOSECLOSEMSG ALARMOPENOPENMSG MMSVARNAME SHORTADDR61850 CURRENTTIMETAG |
| `RTCONTROL` | 40 | `CTRLSIGNALID` | CTRLSIGNALID SITEID BAYID EQUIPID NODEALIAID UNITID UNITMODELID CLOSEPOINTID TRIPPOINTID STOPPOINTID CONTROLTYPE OPERTYPE CONDITIONEXPID CLOSESEQINNODE TRIPSEQINNODE STOPSEQINNODE NEEDCHECKSTATE NEEDWFCHECK YKALLOWSTOP WFINVALIDYK CHANNELTYPE UNITLOGICID CLOSEFUN CLOSEINF TRIPFUN TRIPINF STOPFUN STOPINF CLOSECPUADR TRIPCPUADR STOPCPUADR CLOSERULEID TRIPRULEID SETTINGVALUE CTRLSIGNALNAME CLOSEDESCRIPTION TRIPDESCRIPTION MMSVARNAME SHORTADDR61850 YTSTOPMMSVARNAME |
| `RTPOWER` | 32 | `YMSIGNALID` | YMSIGNALID SITEID BAYID EQUIPID NODEALIAID UNITID UNITMODELID POINTID PROPERTY TYPE SIGUNITNAMEID CALCID STOREMODE STOREPERIOD SEQINNODE STATUS UNITLOGICID INITVALUE MAXVALUE PTORCT TIMESPARA ADDPARA SENSITY VALUEOLD REALVALUE DVALUE CUMULATEVALUE SCALE YMSIGNALNAME MMSVARNAME SHORTADDR61850 CURRENTTIMETAG |
| `ARPSET` | 16 | `YSSIGNALID` | YSSIGNALID SITEID BAYID EQUIPID CHANNELTYPE NODEALIAID UNITLOGICID UNITID UNITMODELID CPUADR SEQINNODE POINTID NEEDCHECKVALUE YSSIGNALNAME MMSVARNAME SHORTADDR61850 |
| `CFGSECTION` | 19 | `SECTID` | SECTID SECTALIAID SECTMODELID SITEID NODEALIAID SEQINNODE SECTTYPE SECTPARA SECTNAME SECTALIANAME STRIPA1 STRIPA2 STRIPA3 STRIPA4 STRIPB1 STRIPB2 STRIPB3 STRIPB4 STRIPINF |
| `CFGCOMMPORT` | 35 | `PORTID` | PORTID PORTLOGICID IFOPENED PORTUSAGE NODEALIAID SITEID PORTINSECTID SLAVEPORTINSECTID MAINSLAVE PORTTYPE PORTPROTOCOLID PARAASYNMODE PARAASYNBAUD PARAASYNDATABIT PARAASYNSTOPBIT PARAASYNCHECKBIT PARANETPORT PARANETSPEED PARANETRUNMODE PARACANMODE PARACANSPEED SECTID BOUNDNET IFUSEFLOATIP POLLINGINTV IDLEINTV PORTNAME PORTALIANAMEQ PARANETADDR PARANETMASK PARANETGATE PARANETADDRB RES PORTDESCRIPTION RESINFO |
| `HTDAYSTORE` | 9 | `ID` | ID SIGTYPE SIGID STOREMODE STOREPERIOD SIGNAME SITENAME BAYNAME EQUIPNAME |
| `PICFILEINFO` | 8 | `PICID` | PICID SITEID PICTYPE PICFILENAME PICVERSIONINFO LASTSAVETIME PICCONTENT QTCONTENT |
| `SYMBOLFILEINFO` | 6 | `GRAID` | GRAID FILEID GRATYPE GRPID GRANAME REMARK |
| `SYMBOLGRPINFO` | 3 | `GRPID` | GRPID GRPNAME REMARK |
| `SYMBOLGRPPOLICYINFO` | 4 | `ID` | ID GRPID POLID REMARK（REMARK 是策略编码） |
| `SIGNDATA` | 12 | `LOCALID` | LOCALID REMOTEID SIGNINDEX SIGNTYPE POINTX POINTY TEXTCOLOR BACKCOLOR SHOWTEXT NOACTIVE PICNAME TEXTNAME |
| `CFGDIAODU` | 19 | `DIAODUID` | DIAODUID SITEID NODEALIAID DDNO SECTALIAID MASTERPORTINSECTID SLAVEPORTINSECTID MASTERSTATIONID SLAVESTATIONID NUMYC_A NUMYC_B NUMYC_C NUMYX_SP NUMYX_DP NUMYX_EV ISUSED PROTOCOLID IFFROMHT RES |
| `CFGDIAODUSIG` | 25 | `ID` | ID SITEID NODEALIAID DDSEQID HTSEQID SIGTYPE DDNO UNITID CHANNELID VALIDFLAG DDFUN DDINF UNITLOGICID SIGSUBTYPE CPUADR YCSCOPE YXSOETRANSFER LOCKSVG SCALE YCPTORCT YCOFF YCRANGE CHANNELNAME UNITNAME MMSVARNAME |
| `RTCALCULATION` | 12 | `CALCID`（导出里没有主键约束） | CALCID SITEID EQUIPID SIGNALTYPE SIGNALID EXPRESSION MIDCODE EXPSHARE SHAREMIDCODEUNIT EXPSPLIT SPLITMIDCODE SHAREMIDCODEHMI（后七列是 BLOB） |
| `STDVALUNIT` | 3 | `VALUNITID` | VALUNITID VALUNITNAME TAGINFO |
| `YCDDSCOPEMODEL` | 4 | `ID`（导出里没有主键约束，只有 ID 非空） | ID DDSCOPE YCPROPERTYNAME TAGINFO |

图元三张表的行类型是 `arp::SYMBOLFILEINFO`、`arp::SYMBOLGRPINFO`、`arp::SYMBOLGRPPOLICYINFO`（`arp/symbols/symbol_tables.h`）。

## 通讯组态的共用规则（comm_mount.h）

- `portIndexOfUnit`：装置挂在哪个端口。先按 RTUNITINFO.PORTLOGICID 对 CFGCOMMPORT.PORTLOGICID，对不上再按
  (NODEALIAID, SECTID, MAINPORTINSECTID) 对端口的 (NODEALIAID, SECTID, PORTINSECTID)。前置装配和组态工具都用它。
- `resInfoValues`、`setResInfoValue`、`resInfoFits`：端口保留信息列 CFGCOMMPORT.RESINFO 里的规约参数，「键=值」分号隔开；
  只改要改的键，其他内容原样保留；列宽 480 字节（按 UTF-8 字节数查）。

## 自检

```
arp_config_load_check <arp_db_sqlite 驱动> <01_schema.sql> <synthetic_fixture.sql>
arp_config_load_check --help | --version
ctest -R config_load
```

自检在临时 SQLite 库上建库、装入合成夹具（ini 不写 `password_env`，覆盖免口令打开），核对每张表行数、关键字段、NULL 与空串、层级查找（遥设另写三行合成数据，核对主键顺序、可空列、按装置取子集和类型错误）；再注入整数和实数的类型错误，核对装载失败且错误信息里有表名、主键和列名；恢复后装载成功。计算量与量纲另写几行，核对单独装载、二进制列和按列名取值（类型、NULL、不认识的列）。
