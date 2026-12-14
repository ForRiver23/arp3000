# arp3000 数据库表结构与字段全集说明

> **权威基线**：[`db/ghlxagc-scada/source/oracle_structure.sql`](../../db/ghlxagc-scada/source/oracle_structure.sql)（源库 NS3000-S V2.01beta Oracle 模式 `GHLXAGC` 导出 + 经用户豁免并入四套建库脚本的 3 张 AGVC 关系配置表 `CFGAGVCPARAM`、`CFGAGVCUNIT`、`CFGAGVCVIRTUAL`）。
> **规模总计**：**142 张业务表**（已剔除 Oracle Data Pump 导出临时主表 `ISA300BAK`）、**2 个只读链接视图**（`ANALOGLINKVIEW`、`POWERLINKVIEW`）、**106 个主键约束**、**165 个列缺省值**、**0 个外键约束**、**2 个二级索引**（位于 `HTCOSLOG`）。

## 总体约定与跨库方言映射

1. **硬约束**：业务代码严守原表名与大写原列名，不建外键；除已豁免并入四套脚本的 3 张 AGVC 表外，不新建表、不新造列。原运行库曾引用但导出缺失的 `ALARMSCHEME`、`ALARMEVENTMUSTER`、`ALARMGROUP` 仅作缺口记录，不编造列结构。
2. **五套建库脚本**：[`oracle/01_schema.sql`](../../db/ghlxagc-scada/oracle/01_schema.sql)、[`dameng/01_schema.sql`](../../db/ghlxagc-scada/dameng/01_schema.sql)、[`mysql/01_schema.sql`](../../db/ghlxagc-scada/mysql/01_schema.sql)、[`sqlite/01_schema.sql`](../../db/ghlxagc-scada/sqlite/01_schema.sql)（由 `build_sqlite_schema.py` 自动生成并校验）以及仅承载 `HTDAYSTORE_DATA` 历史采样表的 [`clickhouse/01_schema.sql`](../../db/ghlxagc-scada/clickhouse/01_schema.sql)。

| Oracle 源类型 | 达梦 DM8 | MySQL 8 (`utf8mb4`) | SQLite 3 | 说明 |
| --- | --- | --- | --- | --- |
| `VARCHAR2(n)` | `VARCHAR(n)` | `VARCHAR(n)`（超行宽模板表大列转 `TEXT`） | `VARCHAR(n)` | UTF-8 文本，组态保存时按列长校验 |
| `NVARCHAR2(n)` | `NVARCHAR(n)` | `VARCHAR(n)` | `NVARCHAR(n)` | 报表过滤规则等宽字符列 |
| `CHAR(1)` | `CHAR(1)` | `CHAR(1)` | `CHAR(1)` | 单字符标志 |
| `NUMBER` / `NUMBER(p,s)` / `NUMBER(*,0)` | `NUMBER` / `NUMBER(p,s)` / `NUMBER(38,0)` | `DECIMAL(38,10)` / `DECIMAL(p,s)` / `DECIMAL(38,0)` | `NUMERIC` / `NUMERIC(p,s)` / `NUMERIC(38,0)` | 整数 ID、枚举码或十进制数值 |
| `FLOAT(126)` | `FLOAT(126)` | `DECIMAL(38,10)` | `REAL` | 遥测工程值、系数与定值浮点列 |
| `DATE` | `DATE`（含时分秒） | `DATETIME` | `DATETIME` | 精确到秒的时间戳（`yyyy-MM-dd HH:mm:ss`） |
| `BLOB` | `BLOB` | `LONGBLOB` | `BLOB` | 画面 `QTCONTENT`、61850 `ICDFILE`、报表 JSON、曲线采样包、加密策略包 |

## 核心表关联层次速览

```text
CFGSITE (SITEID 厂站)
├── CFGBAY (BAYID 间隔, 按 SITEID 归属厂站)
│   └── CFGEQUIP (EQUIPID 一次设备, BAYID 归属间隔, LINKUNITID 关联装置, STATEYXID 关联位置遥信)
└── RTUNITINFO (UNITID 二次设备, SITEID 归属厂站, BAYID 归属间隔, UNITMODELID → CFGUNITMODEL)
    ├── 五遥点表：RTANALOG (YC) / RTDIGITAL (YX) / RTCONTROL (YK/YT) / RTPOWER (YM) / ARPSET (YS)
    └── 61850 关联：VARASSOCTABLE61850 / SOEASSOCTABLE61850（模板侧：LD/RCB/GOCB/SGCBTABLE61850）

RTNODEINFO (NODEID 物理节点, 主备前置共用逻辑节点号 NODEALIAID)
└── CFGSECTION (SECTID 通信板卡/分段, 按 NODEALIAID 归属逻辑通讯节点)
    └── CFGCOMMPORT (PORTID / PORTLOGICID 通信端口)
        ├── 对下采集口 (PORTUSAGE != 0) ──> 挂载 RTUNITINFO (PORTLOGICID)
        └── 对上监控口 (PORTUSAGE == 0) ──> CFGDIAODU + CFGDIAODUSIG (调度转发) / CFGHOST (主机转发)
```

## 分章目录（142 张表 + 2 个视图）

- **一、系统参数与基础字典（8 张表）**：`SYSINFOTABLE`、`CFGSITE`、`CFGBAY`、`CFGEQUIP`、`STDEQUIPTYPE`、`STDVOLTAGETYPE`、`STDVALUNIT`、`FILECONF`
- **二、站控层节点与二次设备及模板（9 张表）**：`RTNODEINFO`、`RTUNITINFO`、`RTUNITINFO1`、`CFGUNITMODEL`、`后台AGVC_1`、`升压站数据`、`通讯机虚装置模板`、`虚装置模版`、`远景风机scada数据`
- **三、IEC 61850 模型与关联（6 张表）**：`LDTABLE61850`、`RCBTABLE61850`、`GOCBTABLE61850`、`SGCBTABLE61850`、`VARASSOCTABLE61850`、`SOEASSOCTABLE61850`
- **四、实时测点、计算与逻辑合成（12 张表）**：`RTANALOG`、`RTDIGITAL`、`RTCONTROL`、`RTPOWER`、`ARPSET`、`RTCALCULATION`、`RTCOMPOSITESIGNAL`、`SIGYXANDOR`、`SIGYXANDOR_CONTENT`、`WHOLEYKSIGS`、`RTSCRIPTEXPRESSINFO`、`FUNCTABLE`
- **五、前置通信与远动转发（11 张表）**：`CFGSECTION`、`CFGCOMMPORT`、`SECTMODEL`、`PORTMODEL`、`PORTMODEL1`、`PROTOCOLS`、`STDPROTOCOL`、`CFGDIAODU`、`CFGDIAODUSIG`、`CFGHOST`、`YCDDSCOPEMODEL`
- **六、人机画面、图元与安全挂牌（11 张表）**：`PICFILEINFO`、`SCENEFILEINFO`、`PICCONTROLINFO`、`PICENGINEERINFO`、`SYMBOLFILEINFO`、`SYMBOLGRPINFO`、`SYMBOLGRPPOLICYINFO`、`POLICYFILEINFO`、`CFGSIGNMODEL`、`SIGNDATA`、`HISSIGNDATA`
- **七、报表系统与 Web 归档（14 张表）**：`REPORTINFOU`、`REPORTINFO`、`REPORTINFO1`、`REPORTMODEL`、`CELLINFOU`、`CELLINFO`、`REPORTFILEINFOU`、`REPORTFILEINFO`、`RPTTIMECELLU`、`RPTTIMECELL`、`RULEINFOU`、`RULEINFO`、`WEBREPORT`、`WEBDATA`
- **八、用户权限与登录审计（4 张表）**：`CFGSYSUSER`、`CFGSYSUSERGROUP`、`STDUSERGROUPAUTHORITY`、`USERLOGINFO`
- **九、告警事件与运行历史日志（17 张表）**：`HTLOCALID`、`HTCOSLOG`、`HTSOELOG`、`HTBREAKLIMITLOG`、`HTRLYSOELOG`、`HTRLYSELFCHECKLOG`、`HTOPERATIONLOG`、`SYSERRORINFO`、`SERVEREXITLOG`、`HTEQUIPCHECKLOG`、`HTFAULTCURVELOG`、`HTFAULTREMLOG`、`HTRLYSETTINGLOG`、`HTRLYSETTINGCONSISTLOG`、`HTRLYWAVEANDLOGICLOG`、`HTUSERLOG`、`HTVQCLOG`
- **十、历史采样存储与链接视图（2 张表 + 2 个视图）**：`HTDAYSTORE`、`HTDAYSTORE_DATA`
- **十一、在线改库与版本同步（6 张表）**：`CFGMODIFYINDEXLOG`、`CFGMODIFYLOG`、`RTMODIFYONLINE`、`DBMODIFYVERSION`、`TABLEMODIFYTIME`、`HTMODIFYINFO`
- **十二、五防、顺控、AGVC、VQC 与 CVT 控制子系统（42 张表）**：`CFGWFSYSPARAM`、`WFHOSTCFG`、`WFSYSINFO`、`CFGWFKEYCOMMPARAM`、`CFGWFRULE`、`CFGWFRULEWARNINGTYPE`、`CFGWFEQUIPLOCK`、`STDWFLOCKTYPE`、`STDWFRUNMODE`、`CFGWFDEFAULTOPERTERM`、`CFGWFEQUIPOPERTERM`、`CFGWFLINKDEFINE`、`CFGWFTICKETTEMPLATEPARA`、`WFTICKET`、`WFTICKETITEM`、`WFEXECUTETICKET`、`WFHISTORYTICKET`、`WFPRESAVEDTICKET`、`WFTEMPSAVEDTICKET`、`WFTYPICALTICKET`、`WFTICKETTEMPLATEPARA`、`WFDEFAULTOPERTERM`、`WFEQUIPLOCK`、`WFEQUIPOPERTERM`、`WFSIGMAP`、`WFKEYVIEW`、`SEQCTRLTICKET`、`SEQCTRLTICKETITEM`、`SEQDEVSTATUSGROUP`、`SEQDEVSTATUS`、`AGVCADJUSTOBJ`、`CFGAGVCPARAM`、`CFGAGVCVIRTUAL`、`CFGAGVCUNIT`、`HTAGVCFILE`、`VQCSYS`、`VQCADJUSTOBJ`、`VQCACTCUSTOM`、`VQCOTHER`、`VQCXDL_BUS`、`VQCXDL_FEED`、`CFGCVT`

---

## 一、系统参数与基础字典（8 张表）

### `SYSINFOTABLE` — 全站系统运行参数表

- **列数**：111　｜　**主键**：`ID`（约束名 `KEYSYSINFOID`）
- **用途备注**：全站单行全局参数表（`ID = 1`），存放工程名、主备服务器/前置模式、客户端遥控监护与告警自动确认阈值、五防总开关（`ISWFEXIST`/`WFTYPE`/`WFLOCK`）、AGVC/VQC/CVT 功能投退、峰谷时段与保护工程师站 C 网参数。由 `arp_studio`、`arp_scada`、`arp_client`、`arp_wf`、`arp_mod_agvc` 读取。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `SERVERMODE` | `NUMBER` | 是 |  |  | 服务器方式（`0` 单服务器、`1` 主备双服务器） |
| 2 | `FRONTERMODE` | `NUMBER` |  |  |  | 前置机方式（`0` 单前置、`1` 主备双前置） |
| 3 | `NETMODE` | `NUMBER` |  |  |  | 网络方式（`0` 单网、`1` 双网） |
| 4 | `DEFAULTMAINSERVER` | `VARCHAR2(50)` |  |  |  | 默认主服务器 |
| 5 | `VALLEY` | `VARCHAR2(100)` |  |  |  | 谷 |
| 6 | `PEAK` | `VARCHAR2(100)` |  |  |  | 峰 |
| 7 | `REMOTELOCALYXID` | `NUMBER` |  |  |  | 远方就地遥信标识 |
| 8 | `REMOTELOCALLOCK` | `NUMBER` |  |  |  | 远方就地闭锁 |
| 9 | `WFLOCKYXID` | `NUMBER` |  |  |  | 五防闭锁遥信标识 |
| 10 | `WFLOCK` | `NUMBER` |  |  |  | 五防闭锁（`0` 五防闭锁退出、`1` 五防闭锁投入（总开关）） |
| 11 | `NORMALDAYS` | `NUMBER` |  |  |  | 正常天数 |
| 12 | `FREQUENCEID` | `NUMBER` |  |  |  | 频率标识 |
| 13 | `EVENTSIGNALID` | `NUMBER` |  |  |  | 事件信号标识 |
| 14 | `PROJECTNAME` | `VARCHAR2(50)` |  |  |  | 工程名称 |
| 15 | `CFGVERSION` | `NUMBER` |  |  |  | 配置版本 |
| 16 | `UPDATETIME` | `DATE` |  |  |  | 更新时间 |
| 17 | `SAFETIMESTART` | `DATE` |  |  |  | 安全起始时间 |
| 18 | `CURRENTGROUNDCFG` | `BLOB` |  |  |  | 当前接地配置 |
| 19 | `FAULTREMCFG` | `VARCHAR2(80)` |  |  |  | 故障追忆配置 |
| 20 | `CHECKTIMEALIAFRONTER` | `NUMBER` |  |  |  | 对时别名前置机 |
| 21 | `ANETYXID` | `NUMBER` |  |  |  | A网遥信标识 |
| 22 | `BNETYXID` | `NUMBER` |  |  |  | B网遥信标识 |
| 23 | `CONTROLSTATE` | `NUMBER` | 是 |  |  | 控制状态 |
| 24 | `GOONYT` | `NUMBER` |  |  |  | 遥调允许 |
| 25 | `SOECOSDELAY` | `NUMBER` |  |  |  | 事件与变位延时 |
| 26 | `AUTOACKCOSNUM` | `NUMBER` |  |  |  | 变位自动确认数量 |
| 27 | `AUTOACKCOSTIME` | `NUMBER` |  |  |  | 变位自动确认时间 |
| 28 | `AUTOACKSOENUM` | `NUMBER` |  |  |  | 事件自动确认数量 |
| 29 | `AUTOACKSOETIME` | `NUMBER` |  |  |  | 事件自动确认时间 |
| 30 | `AUTOACKRLYEVENTNUM` | `NUMBER` |  |  |  | 保护事件自动确认数量 |
| 31 | `AUTOACKRLYEVENTTIME` | `NUMBER` |  |  |  | 保护事件自动确认时间 |
| 32 | `AUTOACKOVERLIMITNUM` | `NUMBER` |  |  |  | 越限自动确认数量 |
| 33 | `AUTOACKOVERLIMITTIME` | `NUMBER` |  |  |  | 越限自动确认时间 |
| 34 | `AUTOACKSELFCHECKNUM` | `NUMBER` |  |  |  | 自检自动确认数量 |
| 35 | `AUTOACKSELFCHECKTIME` | `NUMBER` |  |  |  | 自检自动确认时间 |
| 36 | `AUTOACKSYSTEMERRORNUM` | `NUMBER` |  |  |  | 系统错误自动确认数量 |
| 37 | `AUTOACKSYSTEMERRORTIME` | `NUMBER` |  |  |  | 系统错误自动确认时间 |
| 38 | `AUTOACKVQCNUM` | `NUMBER` |  |  |  | 电压无功自动确认数量 |
| 39 | `AUTOACKVQCTIME` | `NUMBER` |  |  |  | 电压无功自动确认时间 |
| 40 | `AUTOACKOPERATIONNUM` | `NUMBER` |  |  |  | 操作自动确认数量 |
| 41 | `STATIONZF` | `NUMBER` |  |  |  | 站转发 |
| 42 | `MAINUNITDATAVER` | `NUMBER(10, 0)` |  | `270` |  | 主装置数据版本 |
| 43 | `YCIDPANEL1` | `NUMBER` |  | `-1` |  | 遥测屏一标识 |
| 44 | `YCIDPANEL2` | `NUMBER` |  | `-1` |  | 遥测屏二标识 |
| 45 | `WFTYPE` | `NUMBER` |  | `0` |  | 五防类型（`1` 一体化五防、`2` 外接独立五防装置） |
| 46 | `WFCOMMNO` | `NUMBER` |  | `1` |  | 五防通讯号 |
| 47 | `WFBAUDRATE` | `NUMBER` |  | `9600` |  | 五防波特率 |
| 48 | `WFDATABIT` | `NUMBER` |  | `8` |  | 五防数据位 |
| 49 | `WFSTOPBIT` | `NUMBER` |  | `1` |  | 五防停止位 |
| 50 | `WFPARITYBIT` | `NUMBER` |  | `0` |  | 五防奇偶位 |
| 51 | `YKMON` | `NUMBER` |  | `0` |  | 遥控监护 |
| 52 | `YTMON` | `NUMBER` |  | `0` |  | 遥调监护 |
| 53 | `RLYSETMON` | `NUMBER` |  | `0` |  | 保护整定监护 |
| 54 | `RLYRESETMON` | `NUMBER` |  | `0` |  | 保护复归监护 |
| 55 | `DBCFGMON` | `NUMBER` |  | `0` |  | 数据库配置监视 |
| 56 | `VQCON` | `NUMBER` |  | `0` |  | 电压无功投入 |
| 57 | `VQCDEBUG` | `NUMBER` |  | `0` |  | 电压无功调试 |
| 58 | `OPERTIMEOUT` | `NUMBER` |  | `15` |  | 操作超时 |
| 59 | `RELAYINFOUSECNET` | `NUMBER` |  | `0` |  | 保护信息使用 C 网（`0` 走站控层 A/B 网、`1` 保护工程师站走独立 C 网） |
| 60 | `RUNWFORDERBYBAY` | `NUMBER(10, 0)` |  |  |  | 五防按间隔排序 |
| 61 | `BAYWFAUTORUNDELAY` | `NUMBER(10, 0)` |  |  |  | 间隔五防自动运行延时 |
| 62 | `PROTOCOLTYPE` | `NUMBER(10, 0)` |  |  |  | 规约类型 |
| 63 | `PTCZFBNO` | `NUMBER(10, 0)` |  |  |  | 转换器转发序号 |
| 64 | `PTCCOMMNO` | `NUMBER(10, 0)` |  |  |  | 转换器通讯号 |
| 65 | `PTCDATABITS` | `NUMBER(10, 0)` |  |  |  | 转换器数据位 |
| 66 | `PTCBAUD` | `NUMBER(10, 0)` |  |  |  | 转换器波特率 |
| 67 | `PTCSTOPBITS` | `NUMBER(10, 0)` |  |  |  | 转换器停止位 |
| 68 | `PTCPARITY` | `NUMBER(10, 0)` |  |  |  | 转换器奇偶校验 |
| 69 | `CVTHIGHTV` | `NUMBER(10, 0)` |  |  |  | 电压互感器监视高电压 |
| 70 | `CVTLOWV` | `NUMBER(10, 0)` |  |  |  | 电压互感器监视低电压 |
| 71 | `SYNREGULATECFG` | `NUMBER(10, 0)` |  |  |  | 同期调节配置 |
| 72 | `ALALMAGAINDELAYTIME` | `NUMBER(10, 0)` |  |  |  | 告警再次延时 |
| 73 | `CLEARDRAWOBJANDALARMVOICE` | `NUMBER(10, 0)` |  |  |  | 清除绘制对象与告警音响 |
| 74 | `ALALMTABLESET` | `NUMBER(10, 0)` |  |  |  | 告警表设置 |
| 75 | `ACKALARMNEEDUSERCHECK` | `NUMBER(10, 0)` |  |  |  | 确认告警需要用户校验 |
| 76 | `NETDISKIP` | `VARCHAR2(80)` |  |  |  | 网络磁盘地址 |
| 77 | `WAVENETDISKROOTDIR` | `VARCHAR2(200)` |  |  |  | 录波网络磁盘根目录 |
| 78 | `WAVEUSENETDISK` | `NUMBER` |  |  |  | 录波使用网络磁盘 |
| 79 | `COUNTSTATISTICSCALE` | `NUMBER` |  | `1` |  | 统计系数 |
| 80 | `COUNTSTATISTICDAYSTARTTIME` | `NUMBER` |  | `0` |  | 统计日起始时间 |
| 81 | `CLASSIFICATIONONFLAG` | `NUMBER` |  | `0` |  | 分类投入标志 |
| 82 | `SOECLASSIFICATIONON` | `NUMBER` |  | `0` |  | 事件分类投入 |
| 83 | `COSCLASSIFICATIONON` | `NUMBER` |  | `0` |  | 变位分类投入 |
| 84 | `OVERLIMITCLASSIFICATIONON` | `NUMBER` |  | `0` |  | 越限分类投入 |
| 85 | `FAULTSOECOSCHANGEON` | `NUMBER` |  | `0` |  | 故障事件变位变化投入 |
| 86 | `ADJCOMBAUD` | `NUMBER` |  | `0` |  | 调节串口波特率 |
| 87 | `ADJCOMCHECKBIT` | `NUMBER` |  | `0` |  | 调节串口校验位 |
| 88 | `ADJCOMDATABIT` | `NUMBER` |  | `0` |  | 调节串口数据位 |
| 89 | `ADJCOMCOMNO` | `NUMBER` |  | `0` |  | 调节串口号 |
| 90 | `ADJCOMSTOPBIT` | `NUMBER` |  | `0` |  | 调节串口停止位 |
| 91 | `CHECKCHANGELESS` | `NUMBER` |  | `0` |  | 无变化检查 |
| 92 | `MAINUNITTYPEINFOFILEDOWNITEMS` | `NUMBER` |  | `31` |  | 主装置类型信息文件下装项数 |
| 93 | `FRONTERVER` | `NUMBER` |  | `204` |  | 前置机版本 |
| 94 | `DUALCTRLID` | `NUMBER` |  | `-1` |  | 双控标识 |
| 95 | `TIMEOFFAULTYXCOSKEEPALIVE` | `NUMBER` |  | `5` |  | 故障遥信变位保持时间 |
| 96 | `RULECHECKYXID` | `NUMBER` |  | `-1` |  | 规则校验遥信标识 |
| 97 | `YTYKOPERPERSONCHECK` | `NUMBER` |  | `1` |  | 遥调遥控操作人校验 |
| 98 | `YTYKMONPERSONCHECK` | `NUMBER` |  | `1` |  | 遥调遥控监护人校验 |
| 99 | `FORCEOPENORCLOSECHECK` | `NUMBER` |  | `1` |  | 强制分合校验 |
| 100 | `HISTORYDATASTOREYEAR` | `NUMBER` |  | `3` |  | 历史数据保存年数 |
| 101 | `ID` | `NUMBER` |  | `1` | PK | 主键 |
| 102 | `VERSION` | `NUMBER` |  | `100` |  | 版本 |
| 103 | `ISCVTEXIST` | `NUMBER` |  |  |  | 是否存在电压互感器监视 |
| 104 | `ISWFEXIST` | `NUMBER` |  |  |  | 是否存在五防（`0` 无五防、`1` 启用五防） |
| 105 | `YKOPERCHECK` | `NUMBER(10, 0)` |  |  |  | 遥控操作校验 |
| 106 | `YTOPERCHECK` | `NUMBER(10, 0)` |  |  |  | 遥调操作校验 |
| 107 | `YSOPERCHECK` | `NUMBER(10, 0)` |  |  |  | 遥设操作校验 |
| 108 | `RLYSETOPERCHECK` | `NUMBER(10, 0)` |  |  |  | 保护整定操作校验 |
| 109 | `RLYRESETOPERCHECK` | `NUMBER(10, 0)` |  |  |  | 保护复归操作校验 |
| 110 | `YSMON` | `NUMBER(10, 0)` |  |  |  | 遥设监护 |
| 111 | `AGVCON` | `NUMBER` |  | `0` |  | 自动发电电压投入（`0` 退出、`1` 投入 AGVC 自动控制） |

### `CFGSITE` — 厂站配置表

- **列数**：5　｜　**主键**：`SITEID`（约束名 `KEYSITEID`）
- **用途备注**：变电站/新能源场站顶层台账，记录厂站编号、名称、电压等级类型（关联 `STDVOLTAGETYPE.VOLTAGEID`）与所属供电局名称。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `SITEID` | `NUMBER` | 是 |  | PK | 厂站标识 |
| 2 | `SITENAME` | `VARCHAR2(80)` | 是 |  |  | 厂站名称 |
| 3 | `SITETYPE` | `NUMBER` | 是 |  |  | 厂站类型 |
| 4 | `SITEPARA` | `NUMBER` |  |  |  | 厂站参数 |
| 5 | `GDJNAME` | `VARCHAR2(80)` |  |  |  | 供电局名称 |

### `CFGBAY` — 间隔配置表

- **列数**：8　｜　**主键**：`BAYID`（约束名 `KEYBAYID`）
- **用途备注**：厂站下属电气间隔台账（按 `SITEID` 归属厂站），记录间隔名称、PT/CT 变比、异常闪烁及间隔级五防闭锁状态遥信（`BAYWFLOCKYXID`）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `BAYID` | `NUMBER` | 是 |  | PK | 间隔标识 |
| 2 | `BAYNAME` | `VARCHAR2(80)` |  |  |  | 间隔名称 |
| 3 | `SITEID` | `NUMBER` | 是 |  |  | 厂站标识 |
| 4 | `ABNORMALFLASHFLAG` | `NUMBER` | 是 |  |  | 异常闪烁标志 |
| 5 | `PT` | `NUMBER` |  |  |  | 电压变比。连续量，用 double |
| 6 | `CT` | `NUMBER` |  |  |  | 电流变比。连续量，用 double |
| 7 | `BREAKEROPENALARMMSG` | `VARCHAR2(80)` |  |  |  | 开关分闸告警语句 |
| 8 | `BAYWFLOCKYXID` | `NUMBER` |  | `-1` |  | 间隔五防闭锁遥信标识 |

### `CFGEQUIP` — 一次设备台账表

- **列数**：39　｜　**主键**：`EQUIPID`（约束名 `KEYEQUIPID`）
- **用途备注**：断路器、隔离开关、接地刀闸、主变、母线等一次设备台账（按 `BAYID` 归属间隔、`LINKUNITID` 关联二次装置），记录设备类型、电压等级、五防设备编号（`WFEQUIPSN`）、位置遥信（`STATEYXID`）及开关动作统计次数。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `EQUIPID` | `NUMBER` | 是 |  | PK | 设备标识 |
| 2 | `EQUIPNAME` | `VARCHAR2(80)` |  |  |  | 设备名称 |
| 3 | `BAYID` | `NUMBER` |  |  |  | 间隔标识 |
| 4 | `SEQINBAY` | `NUMBER` |  |  |  | 间隔内序号 |
| 5 | `EQUIPTYPE` | `NUMBER` |  |  |  | 设备类型 |
| 6 | `EQUIPMONLABEL` | `VARCHAR2(50)` |  |  |  | 监控标号 |
| 7 | `EQUIPDISPLABEL` | `VARCHAR2(50)` |  |  |  | 调度标号 |
| 8 | `CLOSETOTALSUM` | `NUMBER` |  |  |  | 合闸累计次数 |
| 9 | `TRIPTOTALSUM` | `NUMBER` |  |  |  | 分闸累计次数 |
| 10 | `FAULTTRIPTOTALSUM` | `NUMBER` |  |  |  | 事故跳闸累计次数 |
| 11 | `CHECKSUM` | `NUMBER` |  |  |  | 检修次数 |
| 12 | `USINGSTARTTIME` | `DATE` |  |  |  | 投运时间 |
| 13 | `PRODUCER` | `VARCHAR2(80)` |  |  |  | 制造厂家 |
| 14 | `MODEL` | `VARCHAR2(80)` |  |  |  | 型号 |
| 15 | `SN` | `NUMBER` |  |  |  | 出厂序号 |
| 16 | `FACTORYDATE` | `DATE` |  |  |  | 出厂日期 |
| 17 | `CLOSESUM` | `NUMBER` |  |  |  | 合闸次数 |
| 18 | `TRIPSUM` | `NUMBER` |  |  |  | 分闸次数 |
| 19 | `FAULTTRIPSUM` | `NUMBER` |  |  |  | 事故跳闸次数 |
| 20 | `LASTCHECKTIME` | `DATE` |  |  |  | 最近检修时间 |
| 21 | `ABNORMALFLASHFLAG` | `NUMBER` |  |  |  | 异常闪烁标志 |
| 22 | `VOLTID` | `NUMBER` |  |  |  | 电压等级标识 |
| 23 | `PROPERTY` | `NUMBER` |  |  |  | 设备属性 |
| 24 | `WFEQUIPSN` | `VARCHAR2(80)` |  |  |  | 五防设备编号 |
| 25 | `STATEYXID` | `NUMBER` |  | `-1` |  | 状态遥信标识 |
| 26 | `SHOWRUNTIMELINKYCID` | `NUMBER` |  | `-1` |  | 运行时间关联遥测标识 |
| 27 | `REALTIMEINSPECTONFLAG` | `NUMBER` |  | `0` |  | 实时巡检投入标志 |
| 28 | `EQUIPRUNWARNTIME` | `NUMBER` |  | `360000` |  | 运行预警时长 |
| 29 | `EQUIPRUNWARNLINKYXID` | `NUMBER` |  | `-1` |  | 运行预警关联遥信标识 |
| 30 | `ACCUMULATERUNTIME` | `NUMBER` |  | `0` |  | 累计运行时间 |
| 31 | `LASTSTATISTICTIME` | `DATE` |  |  |  | 最近统计时间 |
| 32 | `LASTSTATISTICEQUIPSTATE` | `NUMBER` |  | `0` |  | 最近统计时的设备状态 |
| 33 | `APPENDINFO1` | `VARCHAR2(255)` |  |  |  | 附加信息一 |
| 34 | `APPENDINFO2` | `VARCHAR2(255)` |  |  |  | 附加信息二 |
| 35 | `SPECIALDXEQUIPID` | `NUMBER` |  |  |  | 特殊地线设备标识 |
| 36 | `RELATEDDKEQUIPID` | `NUMBER` |  |  |  | 关联地刀设备标识 |
| 37 | `MAINEQUIPFLAG` | `NUMBER` |  |  |  | 主设备标志 |
| 38 | `PATROLEQUIPFLAG` | `NUMBER` |  |  |  | 巡检设备标志 |
| 39 | `LINKUNITID` | `NUMBER` |  |  |  | 关联装置标识 |

### `STDEQUIPTYPE` — 标准一次设备类型字典表

- **列数**：7　｜　**主键**：`EQUIPTYPEID`（约束名 `STDEQUIPTYPE_PK11154570696218`）
- **用途备注**：一次设备类型枚举字典（如断路器、刀闸、地刀、变压器、母线、电容器、电抗器等），供 `CFGEQUIP.EQUIPTYPE` 引用。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `EQUIPTYPEID` | `NUMBER` | 是 |  | PK | 设备类型标识 |
| 2 | `EQUIPTYPENAME` | `VARCHAR2(80)` | 是 |  |  | 设备类型名称 |
| 3 | `TAGINFO` | `VARCHAR2(80)` |  |  |  | 标签 |
| 4 | `ISPRINT` | `NUMBER` |  |  |  | 是否打印 |
| 5 | `ISDOWNTOKEY` | `NUMBER` |  |  |  | 是否下装到钥匙 |
| 6 | `ISGENBAYLAYERRULE` | `NUMBER` |  |  |  | 是否生成间隔层规则 |
| 7 | `SHORTOFEQUIPTYPECONTRON` | `VARCHAR2(31)` |  |  |  | 设备类型不足对照：设备类型简称。列名保持库中原文 |

### `STDVOLTAGETYPE` — 标准电压等级字典表

- **列数**：3　｜　**主键**：`VOLTAGEID`（约束名 `STDVOLTAGETYP_PK11154570763578`）
- **用途备注**：标准电压等级字典（如 1000kV、500kV、220kV、110kV、35kV、10kV、0.4kV 等），供 `CFGSITE.SITETYPE` 与 `CFGEQUIP.VOLTID` 引用。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `VOLTAGEID` | `NUMBER` | 是 |  | PK | 电压等级标识 |
| 2 | `VOLTAGENAME` | `VARCHAR2(80)` | 是 |  |  | 电压等级名称 |
| 3 | `TAGINFO` | `VARCHAR2(80)` |  |  |  | 标签 |

### `STDVALUNIT` — 标准工程量纲单位字典表

- **列数**：3　｜　**主键**：`VALUNITID`（约束名 `STDVALUNIT_PK11154570750156`）
- **用途备注**：遥测与遥脉测点的物理量纲单位字典（如 `kV`、`A`、`MW`、`Mvar`、`Hz`、`MWh`），供 `RTANALOG.SIGUNITNAMEID` 与 `RTPOWER.SIGUNITNAMEID` 引用。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `VALUNITID` | `NUMBER` | 是 |  | PK | 量纲标识 |
| 2 | `VALUNITNAME` | `VARCHAR2(80)` | 是 |  |  | 量纲名称 |
| 3 | `TAGINFO` | `VARCHAR2(80)` |  |  |  | 标签 |

### `FILECONF` — 系统通用二进制文件表

- **列数**：6　｜　**主键**：`FILEID`（约束名 `FILECONFID`）
- **用途备注**：集中存放系统级二进制配置与快照文件：`FILETYPE = 7` 为画布组合图元模板，`21` 为 AGVC 加密策略包（`.arpctl`），`22` 为 AGVC 冷启动运行态快照，`23` 为 AGVC 日运行快照。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `FILEID` | `NUMBER` | 是 |  | PK | 文件标识：文件编号 |
| 2 | `FILEVERSION` | `NUMBER` |  |  |  | 文件版本号 |
| 3 | `FILETYPE` | `NUMBER` |  |  |  | 文件用途类别（`7` 画布组合图元模板、`21` AGVC 加密策略包、`22` AGVC 冷启动运行态快照、`23` AGVC 日运行快照） |
| 4 | `FILENAME` | `VARCHAR2(480)` |  |  |  | 文件名称 |
| 5 | `FILECONTENT` | `BLOB` |  |  |  | 二进制文件内容负载（BLOB） |
| 6 | `LASTMODIFYTIME` | `DATE` |  |  |  | 最后修改时间 |

---

## 二、站控层节点与二次设备及模板（9 张表）

### `RTNODEINFO` — 站控层网络节点表

- **列数**：41　｜　**主键**：`NODEID`（约束名 `KEYRTNODEINFO`）
- **用途备注**：站控层物理主机与通讯节点台账（服务器、操作员站、前置机、远动工作站、总控、规约转换器、保护管理机、保信子站等）。主备前置共用同一逻辑节点号 `NODEALIAID`；包含 A/B/C 三网 IP 与网卡状态遥信及实时在线状态。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `NODEID` | `NUMBER` | 是 |  | PK | 节点编号：节点标识，非空 |
| 2 | `NODENAME` | `VARCHAR2(50)` | 是 |  |  | 节点名称 |
| 3 | `NODEALIAID` | `NUMBER` | 是 |  |  | 节点别名标识 |
| 4 | `NODEALIANAME` | `VARCHAR2(50)` | 是 |  |  | 节点别名 |
| 5 | `SITEID` | `NUMBER` | 是 |  |  | 厂站标识 |
| 6 | `NODETYPE` | `NUMBER` | 是 |  |  | 节点类型（`1` 前置机、`2` 服务器、`3` 客户端、`4` 配置客户端、`5` 网关、`6` 浏览客户端、`7` 保护工程师站、`8` WEB 服务器、`9` 远动工作站、`10` 五防客户端、`11` 总控、`12` 规约转换器、`13` 保护管理机、`14` 保信子站） |
| 7 | `NODEIP1` | `VARCHAR2(80)` |  |  |  | 节点网络地址一 |
| 8 | `NODEIP2` | `VARCHAR2(50)` |  |  |  | 节点网络地址二 |
| 9 | `HOSTSLAVEPROP` | `NUMBER` | 是 |  |  | 主从属性（`0` 备机、`1` 主机） |
| 10 | `MAINSLAVESTATUS` | `NUMBER` |  |  |  | 主从状态 |
| 11 | `NODESTATUS` | `NUMBER` |  |  |  | 节点状态 |
| 12 | `CARD1STATUS` | `NUMBER` |  |  |  | 网卡一状态 |
| 13 | `CARD2STATUS` | `NUMBER` |  |  |  | 网卡二状态 |
| 14 | `CARD1YXID` | `NUMBER` |  |  |  | 网卡一状态遥信 |
| 15 | `CARD2YXID` | `NUMBER` |  |  |  | 网卡二状态遥信 |
| 16 | `VERSIONINFO` | `VARCHAR2(50)` |  |  |  | 版本信息 |
| 17 | `TIMECHECKBASE` | `NUMBER` |  |  |  | 对时基准 |
| 18 | `HAVEGPS` | `NUMBER` |  | `0` |  | 是否有卫星对时，可空，缺省 0 |
| 19 | `HAVEPRN` | `NUMBER` |  | `0` |  | 是否有打印，可空，缺省 0 |
| 20 | `HAVEVQC` | `NUMBER` |  | `0` |  | 是否有电压无功，可空，缺省 0 |
| 21 | `HAVEXDL` | `NUMBER` |  | `0` |  | 是否有小电流选线，可空，缺省 0 |
| 22 | `RELATEDUNITID` | `NUMBER` |  |  |  | 关联装置标识 |
| 23 | `HAVEGPS_BAK` | `NUMBER` |  | `0` |  | 是否有备用卫星对时，可空，缺省 0 |
| 24 | `PROTOCOLTYPE` | `NUMBER` |  |  |  | 节点规约类型 |
| 25 | `BDOUBLENET` | `NUMBER` |  |  |  | 是否双网 |
| 26 | `GPSTYPE` | `NUMBER` |  |  |  | 对时装置类型 |
| 27 | `RES` | `VARCHAR2(100)` |  |  |  | 保留字段 |
| 28 | `NODEIP3` | `VARCHAR2(80)` |  |  |  | 节点网络地址三 |
| 29 | `CARD3YXID` | `NUMBER` |  |  |  | 网卡三状态遥信 |
| 30 | `SERVERLINKYD` | `NUMBER` | 是 | `1` |  | 服务器连接远动：服务器是否连接远动，非空，缺省 1 |
| 31 | `DOUBLEMAINORMAINSLAVE` | `NUMBER` |  |  |  | 双主或主从方式 |
| 32 | `INITTIME` | `NUMBER` |  |  |  | 初始化时长 |
| 33 | `RESINFO` | `VARCHAR2(480)` |  |  |  | 保留信息 |
| 34 | `USEALLCLOCK` | `NUMBER` |  |  |  | 是否采用全时钟 |
| 35 | `CLOCKINFOFILEID` | `NUMBER` |  |  |  | 时钟信息文件标识 |
| 36 | `SWITCHINFOFILEID` | `NUMBER` |  |  |  | 切换信息文件标识 |
| 37 | `ABFLAG` | `NUMBER` |  |  |  | AB 机标志 |
| 38 | `SECTID` | `NUMBER` |  |  |  | 板卡标识 |
| 39 | `MAINPORTSEQINSECT` | `NUMBER` |  |  |  | 主端口板卡内序号 |
| 40 | `SLAVEPORTSEQINSECT` | `NUMBER` |  |  |  | 从端口板卡内序号 |
| 41 | `POWERON` | `NUMBER` |  | `0` |  | 上电：是否投入，可空，缺省 0 |

### `RTUNITINFO` — 二次设备（测控/保护/虚装置）表

- **列数**：55　｜　**主键**：`UNITID`（约束名 `KEYRTUNITINFO`）
- **用途备注**：间隔层 IED 测控保护装置、通讯管理机子设备及后台虚装置台账。通过 `PORTLOGICID`（或 `NODEALIAID + SECTID + MAINPORTINSECTID`）挂载到采集端口，定义规约、通讯地址、A/B/C 网地址与通道状态遥信、61850 `IEDNAME` 及并行遥控/遥调配额。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `UNITID` | `NUMBER` | 是 |  | PK | 装置标识 |
| 2 | `UNITNAME` | `VARCHAR2(80)` | 是 |  |  | 装置名称 |
| 3 | `SITEID` | `NUMBER` | 是 |  |  | 厂站标识 |
| 4 | `BAYID` | `NUMBER` |  |  |  | 间隔标识 |
| 5 | `NODEALIAID` | `NUMBER` |  |  |  | 节点别名标识 |
| 6 | `PORTLOGICID` | `NUMBER` |  |  |  | 端口逻辑标识（挂载采集端口逻辑号（关联 `CFGCOMMPORT.PORTLOGICID`）） |
| 7 | `MAINPORTINSECTID` | `NUMBER` |  |  |  | 主端口序号：主端口在板卡内的序号 |
| 8 | `SLAVEPORTINSECTID` | `NUMBER` |  |  |  | 从端口序号：从端口在板卡内的序号 |
| 9 | `COMMADDR` | `NUMBER` |  |  |  | 通讯地址 |
| 10 | `UNITINNODESEQID` | `NUMBER` |  |  |  | 装置在节点内的序号 |
| 11 | `UNITPARA` | `NUMBER` |  |  |  | 装置参数 |
| 12 | `UNITMODELID` | `NUMBER` | 是 |  |  | 装置模板标识 |
| 13 | `UNITOPERPROP` | `NUMBER` | 是 |  |  | 运行操作属性 |
| 14 | `RETURNTYPE` | `NUMBER` | 是 |  |  | 复归方式 |
| 15 | `ONLINESTATUS` | `NUMBER` |  |  |  | 在线状态 |
| 16 | `ONLINESTARTTIME` | `DATE` |  |  |  | 本次在线开始时间 |
| 17 | `OFFLINETIMES` | `NUMBER` |  |  |  | 离线次数 |
| 18 | `AYXID` | `NUMBER` |  |  |  | A 网遥信：A 网状态遥信标识 |
| 19 | `BYXID` | `NUMBER` |  |  |  | B 网遥信：B 网状态遥信标识 |
| 20 | `AYXSTATUS` | `NUMBER` |  |  |  | A 网遥信状态 |
| 21 | `BYXSTAUTS` | `NUMBER` |  |  |  | B 网遥信状态。列名保持库中原文 |
| 22 | `POWERON` | `NUMBER` |  |  |  | 投入标志 |
| 23 | `FILTERYX` | `NUMBER` |  |  |  | 过滤遥信 |
| 24 | `DOUBLENET` | `NUMBER` |  |  |  | 双网标志（`0` 单网、`1` A/B 双网冗余） |
| 25 | `IPA` | `VARCHAR2(80)` |  |  |  | A 网地址 |
| 26 | `IPB` | `VARCHAR2(80)` |  |  |  | B 网地址 |
| 27 | `PORTA` | `NUMBER` |  |  |  | A 网端口 |
| 28 | `PORTB` | `NUMBER` |  |  |  | B 网端口 |
| 29 | `TCPORUDP` | `NUMBER` |  |  |  | 传输协议：传输方式，TCP 或 UDP |
| 30 | `PROTOCOL` | `NUMBER` |  |  |  | 规约号 |
| 31 | `ACHANNELUSINGYXID` | `NUMBER` |  |  |  | A 通道占用遥信标识 |
| 32 | `BCHANNELUSINGYXID` | `NUMBER` |  |  |  | B 通道占用遥信标识 |
| 33 | `RES` | `VARCHAR2(80)` |  |  |  | 预留 |
| 34 | `STRFILTERYX` | `VARCHAR2(80)` |  |  |  | 过滤遥信串 |
| 35 | `CYXID` | `NUMBER` |  |  |  | 丙侧遥信：C 网状态遥信标识 |
| 36 | `IPC` | `VARCHAR2(80)` |  |  |  | C 网地址 |
| 37 | `CYXSTATUS` | `NUMBER` |  |  |  | C 网遥信状态 |
| 38 | `PORTC` | `NUMBER` |  |  |  | C 网端口 |
| 39 | `CCHANNELUSINGYXID` | `NUMBER` |  |  |  | 丙通道使用遥信：C 通道占用遥信标识 |
| 40 | `YCYXCHANNELLINKEDINFO` | `BLOB` |  |  |  | 遥测遥信通道关联信息 |
| 41 | `SECTID` | `NUMBER` |  | `0` |  | 板卡标识 |
| 42 | `LAYERTYPE` | `NUMBER` |  |  |  | 层级类型 |
| 43 | `WAVEDIR` | `VARCHAR2(256)` |  |  |  | 录波目录 |
| 44 | `UNITLOGICID` | `NUMBER` | 是 | `-1` |  | 逻辑装置标识 |
| 45 | `UNITLOGICNAME` | `VARCHAR2(480)` |  |  |  | 逻辑装置名称 |
| 46 | `UNITMAINORSLAVESIGNALINFO` | `VARCHAR2(480)` |  |  |  | 主从信号信息 |
| 47 | `GETWAVEWAY` | `NUMBER` | 是 | `-1` |  | 录波获取方式（`-1` 未配置、`0` 按时间段调取、`1` 按目录调取） |
| 48 | `IEDNAME` | `VARCHAR2(20)` |  |  |  | IED 名称 |
| 49 | `CRCLCK` | `NUMBER` |  |  |  | CRC 闭锁 |
| 50 | `CRCIDX` | `NUMBER` |  |  |  | CRC 序号 |
| 51 | `CFGCHECKRESULT` | `NUMBER` | 是 | `1` |  | 配置校验结果 |
| 52 | `RESINFO` | `VARCHAR2(480)` |  |  |  | 预留信息 |
| 53 | `PARALLELCONTROLSET` | `NUMBER` | 是 | `0` |  | 并行控制设置 |
| 54 | `PARALLELCONTROLNUM` | `NUMBER` | 是 | `1` |  | 并行控制数量 |
| 55 | `PARALLELSETNUM` | `NUMBER` | 是 | `1` |  | 并行定值数量 |

### `RTUNITINFO1` — 二次设备补充信息表

- **列数**：13　｜　**主键**：无（原库未建主键约束）
- **用途备注**：原系统导出的二次设备扩展补充表（无主键，保留原表结构兼容）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `SITEID` | `NUMBER` |  |  |  | 厂站标识 |
| 2 | `UNITNODEID` | `NUMBER` | 是 |  |  | 装置节点标识 |
| 3 | `NODEALIAID` | `NUMBER` |  |  |  | 节点别名标识 |
| 4 | `MAINPORTINSECTID` | `NUMBER` |  |  |  | 主端口序号：主端口在板卡内的序号 |
| 5 | `SLAVEPORTINSECTID` | `NUMBER` |  |  |  | 从端口序号：从端口在板卡内的序号 |
| 6 | `COMMADDR` | `NUMBER` |  |  |  | 通讯地址 |
| 7 | `UNITINNODESEQID` | `NUMBER` |  |  |  | 装置在节点内的序号 |
| 8 | `POWERON` | `NUMBER` |  |  |  | 投入标志 |
| 9 | `ZFBINDEX` | `NUMBER` |  |  |  | 转发板序号 |
| 10 | `RES` | `VARCHAR2(80)` |  |  |  | 预留 |
| 11 | `STRFILTERYX` | `VARCHAR2(80)` |  |  |  | 过滤遥信串 |
| 12 | `ID` | `NUMBER` |  |  |  | 记录标识 |
| 13 | `SECTID` | `NUMBER` |  | `0` |  | 板卡标识 |

### `CFGUNITMODEL` — 二次设备模板目录表

- **列数**：23　｜　**主键**：`UNITMODELID`（约束名 `KEYUNITMODELID`）
- **用途备注**：二次设备点表模板登记表。`UNITMODELNAME` 同时作为该模板专属 147 列模板点表的物理表名；IEC 61850 模板（`UNITTYPE = 6`）将原始 ICD/CID 内容存入 `ICDFILE`、默认实例名存入 `SERVERNAME61850`；`VIRTUALFLAG = 1` 标识虚装置模板。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `UNITMODELID` | `NUMBER` | 是 |  | PK | 模板标识 |
| 2 | `UNITMODELNAME` | `VARCHAR2(80)` | 是 |  |  | 模板名称 |
| 3 | `BHEVENTTERMINALSTART` | `NUMBER` | 是 |  |  | 保护事件起始序号 |
| 4 | `BHSELFTERMINALSTART` | `NUMBER` | 是 |  |  | 保护自检起始序号 |
| 5 | `UNITTYPE` | `NUMBER` | 是 |  |  | 装置类型（`6` 表示 IEC 61850 装置模板；其余为常规规约模板） |
| 6 | `SUPPORTOPERPROP` | `NUMBER` | 是 |  |  | 支持的操作属性 |
| 7 | `VIRTUALFLAG` | `NUMBER` | 是 |  |  | 虚装置标志（`1` 表示虚装置（如后台 AGVC 虚装置，控制命令路由至 `kQueueVirtualDown`）） |
| 8 | `COMPANYNAME` | `VARCHAR2(80)` | 是 |  |  | 厂家名称 |
| 9 | `INFSIZE` | `NUMBER` |  |  |  | 信息字长度 |
| 10 | `SELFCHECKOFFSET` | `NUMBER` |  |  |  | 自检偏移 |
| 11 | `IFPOLLINGTIME` | `NUMBER` |  |  |  | 是否轮询对时 |
| 12 | `RETURNTYPE` | `NUMBER` |  |  |  | 复归方式 |
| 13 | `RES1` | `NUMBER` |  |  |  | 预留一 |
| 14 | `RES2` | `NUMBER` |  |  |  | 预留二 |
| 15 | `RES3` | `NUMBER` |  |  |  | 预留三 |
| 16 | `RES4` | `NUMBER` |  |  |  | 预留四 |
| 17 | `RES5` | `NUMBER` |  |  |  | 预留五 |
| 18 | `COMPENSATE` | `VARCHAR2(200)` |  |  |  | 补偿量 |
| 19 | `RES` | `VARCHAR2(800)` |  |  |  | 预留 |
| 20 | `SERVERNAME61850` | `VARCHAR2(80)` |  |  |  | 61850 服务名：IEC 61850 服务器名 |
| 21 | `ICDFILE` | `BLOB` |  |  |  | ICD 文件内容 |
| 22 | `ID` | `NUMBER` |  |  |  | 记录标识 |
| 23 | `RESINFO` | `VARCHAR2(480)` |  |  |  | 预留信息 |

### 二次设备模板点表（5 张同构 147 列表）

每个二次设备模板（`CFGUNITMODEL.UNITMODELNAME`）在库中对应一张以**模板名命名**、列结构完全相同的 147 列宽表（无主键约束，`ID` 列为模板内点号）。源库导出自带以下 **5 张同构物理表**：

- **`后台AGVC_1`**（装置模板点表：后台AGVC_1）：5 张导出自带的 147 列二次设备模板点表之一，定义后台 AGVC 虚装置的五遥测点模板。新建模板时按 `CFGUNITMODEL.UNITMODELNAME` 动态创建同结构表。
- **`升压站数据`**（装置模板点表：升压站数据）：5 张导出自带的 147 列二次设备模板点表之一，定义升压站常规二次设备五遥、保护事件、定值、软压板与录波通道模板。
- **`通讯机虚装置模板`**（装置模板点表：通讯机虚装置模板）：5 张导出自带的 147 列二次设备模板点表之一，定义通讯管理机工况虚装置测点模板。
- **`虚装置模版`**（装置模板点表：虚装置模版）：5 张导出自带的 147 列二次设备模板点表之一，定义站内通用虚装置测点模板。
- **`远景风机scada数据`**（装置模板点表：远景风机scada数据）：5 张导出自带的 147 列二次设备模板点表之一，定义风电机组 SCADA 通讯测点模板。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  |  |  | 编号 |
| 2 | `CPUADR` | `NUMBER` |  |  |  | 处理器地址 |
| 3 | `CPUNAME` | `VARCHAR2(4)` |  |  |  | 处理器名称 |
| 4 | `YCPROPERTY` | `NUMBER` |  |  |  | 遥测属性 |
| 5 | `YCSCOPE` | `NUMBER` |  |  |  | 遥测范围 |
| 6 | `YCMAXVALUE` | `NUMBER` |  |  |  | 遥测满量程 |
| 7 | `YCSCALE` | `NUMBER` |  |  |  | 遥测系数 |
| 8 | `YCTYPE` | `VARCHAR2(480)` |  |  |  | 遥测类型 |
| 9 | `YCPROPERTYNAME` | `VARCHAR2(480)` |  |  |  | 遥测属性名称 |
| 10 | `YCISRLYYC` | `NUMBER` |  |  |  | 遥测是否为保护遥测 |
| 11 | `YCCPUADR` | `NUMBER` |  |  |  | 遥测处理器地址 |
| 12 | `YCMMSVARNAME61850` | `VARCHAR2(80)` |  |  |  | 遥测 MMS 变量名 |
| 13 | `YCMMSDATATYPE61850` | `NUMBER` |  |  |  | 遥测 MMS 数据类型 |
| 14 | `YCLEVEL61850` | `VARCHAR2(80)` |  |  |  | 遥测等级 |
| 15 | `YCDATASETNAME61850` | `VARCHAR2(80)` |  |  |  | 遥测数据集名称 |
| 16 | `YCGOOSEDATASETNAME` | `VARCHAR2(80)` |  |  |  | 遥测 GOOSE 数据集名称 |
| 17 | `YCGOOSELEVEL61850` | `VARCHAR2(80)` |  |  |  | 遥测 GOOSE 等级 |
| 18 | `YCSADDR61850` | `VARCHAR2(80)` |  |  |  | 遥测短地址 |
| 19 | `YCFUN` | `NUMBER` |  |  |  | 遥测功能码 |
| 20 | `YCINF` | `NUMBER` |  |  |  | 遥测信息体 |
| 21 | `YCZFB1SCALE` | `NUMBER` |  |  |  | 遥测转发一系数 |
| 22 | `YCZFB2SCALE` | `NUMBER` |  |  |  | 遥测转发二系数 |
| 23 | `YCZFB3SCALE` | `NUMBER` |  |  |  | 遥测转发三系数 |
| 24 | `YCZFB4SCALE` | `NUMBER` |  |  |  | 遥测转发四系数 |
| 25 | `YCDDSQ` | `NUMBER` |  |  |  | 遥测调度序号 |
| 26 | `YXFUN` | `NUMBER` |  |  |  | 遥信功能码 |
| 27 | `YXINF` | `NUMBER` |  |  |  | 遥信信息体 |
| 28 | `ALWAYSONOFF` | `NUMBER` |  |  |  | 常开常闭 |
| 29 | `YXTYPE` | `VARCHAR2(480)` |  |  |  | 遥信类型 |
| 30 | `YXPROPERTY` | `NUMBER` |  |  |  | 遥信属性 |
| 31 | `YXMMSVARNAME61850` | `VARCHAR2(80)` |  |  |  | 遥信 MMS 变量名 |
| 32 | `YXMMSDATATYPE61850` | `NUMBER` |  |  |  | 遥信 MMS 数据类型 |
| 33 | `YXLEVEL61850` | `VARCHAR2(80)` |  |  |  | 遥信等级 |
| 34 | `YXDATASETNAME61850` | `VARCHAR2(80)` |  |  |  | 遥信数据集名称 |
| 35 | `YXSOESTVALLEVEL61850` | `VARCHAR2(80)` |  |  |  | 遥信事件状态值等级 |
| 36 | `YXSOEQLEVEL61850` | `VARCHAR2(80)` |  |  |  | 遥信事件品质等级 |
| 37 | `YXSOETLEVEL61850` | `VARCHAR2(80)` |  |  |  | 遥信事件时标等级 |
| 38 | `YXGOOSEDATASETNAME` | `VARCHAR2(80)` |  |  |  | 遥信 GOOSE 数据集名称 |
| 39 | `YXGOOSELEVEL61850` | `VARCHAR2(80)` |  |  |  | 遥信 GOOSE 等级 |
| 40 | `YX61850SHOWASEVENT` | `NUMBER` |  |  |  | 遥信按事件显示 |
| 41 | `YXCPUADR` | `NUMBER` |  |  |  | 遥信处理器地址 |
| 42 | `YXSADDR61850` | `VARCHAR2(80)` |  |  |  | 遥信短地址 |
| 43 | `YKFUN` | `NUMBER` |  |  |  | 遥控功能码 |
| 44 | `YKINF` | `NUMBER` |  |  |  | 遥控信息体 |
| 45 | `YKPROPERTY` | `NUMBER` |  |  |  | 遥控属性 |
| 46 | `YKTYPE` | `VARCHAR2(480)` |  |  |  | 遥控类型 |
| 47 | `YKCPUADR` | `NUMBER` |  |  |  | 遥控处理器地址 |
| 48 | `YKMMSVARNAME61850` | `VARCHAR2(80)` |  |  |  | 遥控 MMS 变量名 |
| 49 | `YKMMSDATATYPE61850` | `NUMBER` |  |  |  | 遥控 MMS 数据类型 |
| 50 | `YKSADDR61850` | `VARCHAR2(80)` |  |  |  | 遥控短地址 |
| 51 | `YSTYPE` | `NUMBER` |  |  |  | 遥设类型 |
| 52 | `YSCPUADR` | `NUMBER` |  |  |  | 遥设处理器地址 |
| 53 | `YSNAME` | `VARCHAR2(480)` |  |  |  | 遥设名称 |
| 54 | `YSMMSVARNAME61850` | `VARCHAR2(80)` |  |  |  | 遥设 MMS 变量名 |
| 55 | `YSMMSDATATYPE61850` | `NUMBER` |  |  |  | 遥设 MMS 数据类型 |
| 56 | `YSSADDR61850` | `VARCHAR2(80)` |  |  |  | 遥设短地址 |
| 57 | `YSFUN` | `NUMBER` |  |  |  | 遥设功能码 |
| 58 | `YSINF` | `NUMBER` |  |  |  | 遥设信息体 |
| 59 | `YMSCALE` | `NUMBER` |  |  |  | 遥脉系数 |
| 60 | `YMTYPE` | `VARCHAR2(480)` |  |  |  | 遥脉类型 |
| 61 | `YMSADDR61850` | `VARCHAR2(80)` |  |  |  | 遥脉短地址 |
| 62 | `EVENTFUNID` | `NUMBER` |  |  |  | 事件功能码标识 |
| 63 | `EVENTTYPEID` | `NUMBER` |  |  |  | 事件类型标识 |
| 64 | `EVENTCODE` | `NUMBER` |  |  |  | 事件代码 |
| 65 | `EVENTKIND` | `NUMBER` |  |  |  | 事件种类 |
| 66 | `EVENTRETURNTYPE` | `NUMBER` |  |  |  | 事件返回类型 |
| 67 | `EVENTTYPENAME` | `VARCHAR2(480)` |  |  |  | 事件类型名称 |
| 68 | `EVENTCPUADR` | `NUMBER` |  |  |  | 事件处理器地址 |
| 69 | `EVENTISDIRECTION61850` | `NUMBER` |  |  |  | 事件是否方向 |
| 70 | `EVENTDATASETNAME61850` | `VARCHAR2(80)` |  |  |  | 事件数据集名称 |
| 71 | `EVENTMMSVARNAME61850` | `VARCHAR2(80)` |  |  |  | 事件 MMS 变量名 |
| 72 | `EVENTGENERALLEVEL61850` | `VARCHAR2(80)` |  |  |  | 事件一般等级 |
| 73 | `EVENTRECOVERLEVEL61850` | `VARCHAR2(80)` |  |  |  | 事件复归等级 |
| 74 | `EVENTPHSALEVEL61850` | `VARCHAR2(80)` |  |  |  | 事件 A 相等级 |
| 75 | `EVENTPHSBLEVEL61850` | `VARCHAR2(80)` |  |  |  | 事件 B 相等级 |
| 76 | `EVENTPHSCLEVEL61850` | `VARCHAR2(80)` |  |  |  | 事件 C 相等级 |
| 77 | `EVENTNEUTLEVEL61850` | `VARCHAR2(80)` |  |  |  | 事件零序等级 |
| 78 | `EVENTMEASURELEVEL61850` | `VARCHAR2(80)` |  |  |  | 事件测量等级 |
| 79 | `EVENTDIRPHSALEVEL61850` | `VARCHAR2(80)` |  |  |  | 事件方向 A 相等级 |
| 80 | `EVENTDIRPHSBLEVEL61850` | `VARCHAR2(80)` |  |  |  | 事件方向 B 相等级 |
| 81 | `EVENTDIRPHSCLEVEL61850` | `VARCHAR2(80)` |  |  |  | 事件方向 C 相等级 |
| 82 | `EVENTDIRNEUTLEVEL61850` | `VARCHAR2(80)` |  |  |  | 事件方向零序等级 |
| 83 | `EVENTTLEVEL61850` | `VARCHAR2(80)` |  |  |  | 事件时标等级 |
| 84 | `EVENTQLEVEL61850` | `VARCHAR2(80)` |  |  |  | 事件品质等级 |
| 85 | `EVENTSADDR61850` | `VARCHAR2(80)` |  |  |  | 事件短地址 |
| 86 | `SELFCHECKCODE` | `NUMBER` |  |  |  | 自检代码 |
| 87 | `SELFCHECKFUNID` | `NUMBER` |  |  |  | 自检功能码标识 |
| 88 | `SELFCHECKTYPEID` | `NUMBER` |  |  |  | 自检类型标识 |
| 89 | `SELFCHECKTYPENAME` | `VARCHAR2(480)` |  |  |  | 自检类型名称 |
| 90 | `SELFCHECKRETURNTYPE` | `NUMBER` |  |  |  | 自检返回类型 |
| 91 | `FAULTTYPEID` | `NUMBER` |  |  |  | 故障类型标识 |
| 92 | `FAULTTYPENAME` | `VARCHAR2(480)` |  |  |  | 故障类型名称 |
| 93 | `MEASUREFUN` | `NUMBER` |  |  |  | 测量功能码 |
| 94 | `MEASUREINF` | `NUMBER` |  |  |  | 测量信息体 |
| 95 | `MEASURETYPEID` | `NUMBER` |  |  |  | 测量类型标识 |
| 96 | `MEASURESCALE` | `NUMBER` |  |  |  | 测量系数 |
| 97 | `MEASUREUNITID` | `NUMBER` |  |  |  | 测量单位 |
| 98 | `MEASURETYPENAME` | `VARCHAR2(480)` |  |  |  | 测量类型名称 |
| 99 | `MEASURECPUADR` | `NUMBER` |  |  |  | 测量处理器地址 |
| 100 | `MEASUREMMSVARNAME61850` | `VARCHAR2(80)` |  |  |  | 测量 MMS 变量名 |
| 101 | `MEASUREMMSDATATYPE61850` | `NUMBER` |  |  |  | 测量 MMS 数据类型 |
| 102 | `MEASUREDATASETNAME61850` | `VARCHAR2(80)` |  |  |  | 测量数据集名称 |
| 103 | `MEASURESADDR61850` | `VARCHAR2(80)` |  |  |  | 测量短地址 |
| 104 | `MEASURELEVEL61850` | `VARCHAR2(80)` |  |  |  | 测量等级 |
| 105 | `ACCFUN` | `NUMBER` |  |  |  | 通道功能码 |
| 106 | `ACCINF` | `NUMBER` |  |  |  | 通道信息体 |
| 107 | `ACCTYPE` | `NUMBER` |  |  |  | 通道类型 |
| 108 | `ACCUNITID` | `NUMBER` |  |  |  | 通道单位 |
| 109 | `ACC` | `NUMBER` |  |  |  | 通道号 |
| 110 | `ACCNAME` | `VARCHAR2(480)` |  |  |  | 通道名称 |
| 111 | `ACCPHASE` | `VARCHAR2(480)` |  |  |  | 通道相别 |
| 112 | `ACCCPUADR` | `NUMBER` |  |  |  | 通道处理器地址 |
| 113 | `DEFGROUP` | `NUMBER` |  |  |  | 定值组号 |
| 114 | `DEFTYPEID` | `NUMBER` |  |  |  | 定值类型标识 |
| 115 | `DEFTYPE` | `NUMBER` |  |  |  | 定值类型 |
| 116 | `DEFSCALE` | `NUMBER` |  |  |  | 定值系数 |
| 117 | `DEFUNITID` | `NUMBER` |  |  |  | 定值单位 |
| 118 | `DEFTYPENAME` | `VARCHAR2(480)` |  |  |  | 定值类型名称 |
| 119 | `DEFTAGCTRLWORD` | `VARCHAR2(4000)` |  |  |  | 定值标签控制字 |
| 120 | `DEFTYPECPUADR` | `NUMBER` |  |  |  | 定值处理器地址 |
| 121 | `DEFDATASETNAME61850` | `VARCHAR2(80)` |  |  |  | 定值数据集名称 |
| 122 | `DEFMMSVARNAME61850` | `VARCHAR2(80)` |  |  |  | 定值 MMS 变量名 |
| 123 | `DEFLEVEL61850` | `VARCHAR2(80)` |  |  |  | 定值等级 |
| 124 | `DEFDATATYPE61850` | `NUMBER` |  |  |  | 定值数据类型 |
| 125 | `DEFSADDR61850` | `VARCHAR2(80)` |  |  |  | 定值短地址 |
| 126 | `UNITINFOREF61850` | `VARCHAR2(80)` |  |  |  | 装置信息引用 |
| 127 | `UNITINFONAME61850` | `VARCHAR2(80)` |  |  |  | 装置信息名称 |
| 128 | `UNITINFOMMSDATATYPE61850` | `NUMBER` |  |  |  | 装置信息 MMS 数据类型 |
| 129 | `SOFTSWITCHNAME` | `VARCHAR2(480)` |  |  |  | 软压板名称 |
| 130 | `SOFTSWITCHFUN` | `NUMBER` |  |  |  | 软压板功能码 |
| 131 | `SOFTSWITCHINF` | `NUMBER` |  |  |  | 软压板信息体 |
| 132 | `SOFTSWITCHCPUADR` | `NUMBER` |  |  |  | 软压板处理器地址 |
| 133 | `SOFTSWITCHSADDR61850` | `VARCHAR2(80)` |  |  |  | 软压板短地址 |
| 134 | `SEQOPRESULTREF61850` | `VARCHAR2(80)` |  |  |  | 顺控结果引用 |
| 135 | `SEQOPRESULTDATASETNAME61850` | `VARCHAR2(80)` |  |  |  | 顺控结果数据集名称 |
| 136 | `SEQOPRESULTLEVEL61850` | `VARCHAR2(1000)` |  |  |  | 顺控结果等级 |
| 137 | `SEQOPRESULTTYPE61850` | `NUMBER` |  |  |  | 顺控结果类型 |
| 138 | `SEQRWOBJECTREF61850` | `VARCHAR2(240)` |  |  |  | 顺控读写对象引用 |
| 139 | `SEQRWOBJECTTYPE` | `NUMBER` |  |  |  | 顺控读写对象类型 |
| 140 | `YCEXTINFO` | `VARCHAR2(1200)` |  |  |  | 遥测扩展信息 |
| 141 | `YMEXTINFO` | `VARCHAR2(1200)` |  |  |  | 遥脉扩展信息 |
| 142 | `YXEXTINFO` | `VARCHAR2(1200)` |  |  |  | 遥信扩展信息 |
| 143 | `DZEXTINFO` | `VARCHAR2(1200)` |  |  |  | 定值扩展信息 |
| 144 | `ZJEXTINFO` | `VARCHAR2(1200)` |  |  |  | 自检扩展信息 |
| 145 | `SJEXTINFO` | `VARCHAR2(1200)` |  |  |  | 升降扩展信息 |
| 146 | `BHYCEXTINFO` | `VARCHAR2(1200)` |  |  |  | 保护遥测扩展信息 |
| 147 | `CMDERRORCODEREF61850` | `VARCHAR2(80)` |  |  |  | 命令错误代码引用 |

---

## 三、IEC 61850 模型与关联（6 张表）

### `LDTABLE61850` — IEC 61850 逻辑设备（LD）表

- **列数**：3　｜　**主键**：`ID`（约束名 `LDTABLE61850ID`）
- **用途备注**：记录 61850 装置模板（`MODELID` → `CFGUNITMODEL.UNITMODELID`）包含的逻辑设备引用（`LDREF`）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号：记录标识，非空 |
| 2 | `MODELID` | `NUMBER` | 是 |  |  | 型号标识 |
| 3 | `LDREF` | `VARCHAR2(80)` | 是 |  |  | 逻辑设备引用 |

### `RCBTABLE61850` — IEC 61850 报告控制块（BRCB/URCB）表

- **列数**：5　｜　**主键**：`ID`（约束名 `RCBTABLE61850ID`）
- **用途备注**：记录 61850 模板中的缓存/非缓存报告控制块引用、数据集引用及报告使能配置，供前置 `Iec61850PortChannel` 自动订阅报告。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号：记录标识，非空 |
| 2 | `MODELID` | `NUMBER` | 是 |  |  | 型号标识 |
| 3 | `LDNAME` | `VARCHAR2(80)` | 是 |  |  | 逻辑设备名称 |
| 4 | `RCBNAME` | `VARCHAR2(80)` | 是 |  |  | 报告控制块名称 |
| 5 | `DATASETNAME` | `VARCHAR2(80)` | 是 |  |  | 数据集名称 |

### `GOCBTABLE61850` — IEC 61850 GOOSE 控制块表

- **列数**：6　｜　**主键**：`ID`（约束名 `GOCBTABLE61850ID`）
- **用途备注**：记录 61850 模板中的 GOOSE 控制块（GoCB）引用、AppID 与数据集信息。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号：记录标识，非空 |
| 2 | `MODELID` | `NUMBER` | 是 |  |  | 型号标识 |
| 3 | `LDNAME` | `VARCHAR2(80)` | 是 |  |  | 逻辑设备名称 |
| 4 | `GOCBNAME` | `VARCHAR2(80)` | 是 |  |  | GOOSE 控制块名称 |
| 5 | `DATASETNAME` | `VARCHAR2(80)` | 是 |  |  | 数据集名称 |
| 6 | `APPID` | `VARCHAR2(80)` | 是 |  |  | 应用标识 |

### `SGCBTABLE61850` — IEC 61850 定值组控制块（SGCB）表

- **列数**：5　｜　**主键**：`ID`（约束名 `SGCBTABLE61850ID`）
- **用途备注**：记录 61850 模板中各逻辑设备的定值组控制块引用与定值区总数，供前置定值区切换与读写使用。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号：记录标识，非空 |
| 2 | `DEVICEID` | `NUMBER` | 是 |  |  | 装置标识 |
| 3 | `LDNAME` | `VARCHAR2(80)` | 是 |  |  | 逻辑设备名称 |
| 4 | `SGCBNAME` | `VARCHAR2(80)` | 是 |  |  | 定值组控制块名称 |
| 5 | `MODELID` | `NUMBER` | 是 |  |  | 型号标识 |

### `VARASSOCTABLE61850` — IEC 61850 测点与 MMS 变量关联表

- **列数**：9　｜　**主键**：`ID`（约束名 `VARASSOCTABLE61850ID`）
- **用途备注**：建立实例化二次设备（`UNITID`）的五遥测点与 IEC 61850 MMS 变量路径、功能约束（FC）之间的映射；在组态新建装置、信号导入或改 `IEDNAME` 保存时由 `StudioStore::syncUnit61850Assoc` 自动维护。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号：记录标识，非空 |
| 2 | `SCADALINKID` | `NUMBER` | 是 |  |  | 监控侧关联标识 |
| 3 | `DEVICEID` | `NUMBER` | 是 |  |  | 装置标识 |
| 4 | `MODELID` | `NUMBER` | 是 |  |  | 型号标识 |
| 5 | `APPDATATYPE` | `NUMBER` | 是 |  |  | 应用数据类型 |
| 6 | `MMSVARNAME` | `VARCHAR2(80)` | 是 |  |  | MMS 变量名 |
| 7 | `MMSDATATYPE` | `NUMBER` | 是 |  |  | MMS 数据类型 |
| 8 | `DATASETNAME` | `VARCHAR2(80)` | 是 |  |  | 数据集名称 |
| 9 | `MMSLEVEL` | `VARCHAR2(80)` | 是 |  |  | MMS 层级 |

### `SOEASSOCTABLE61850` — IEC 61850 SOE 与报告数据集关联表

- **列数**：9　｜　**主键**：`ID`（约束名 `SOEASSOCTABLE61850ID`）
- **用途备注**：建立 61850 装置带时标变位（SOE/品质/时标属性路径）与报告数据集成员的关联，供前置报告解包配对状态值与 `t` 时标。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号：记录标识，非空 |
| 2 | `SCADALINKID` | `NUMBER` | 是 |  |  | 监控侧关联标识 |
| 3 | `DEVICEID` | `NUMBER` | 是 |  |  | 装置标识 |
| 4 | `MODELID` | `NUMBER` | 是 |  |  | 型号标识 |
| 5 | `DATASETNAME` | `VARCHAR2(80)` | 是 |  |  | 数据集名称 |
| 6 | `STATEIDX` | `NUMBER` | 是 | `0` |  | 状态序号，非空，缺省 0 |
| 7 | `STVALLEVEL` | `VARCHAR2(80)` | 是 |  |  | 状态值层级 |
| 8 | `QLEVEL` | `VARCHAR2(80)` | 是 |  |  | 品质层级 |
| 9 | `TLEVEL` | `VARCHAR2(80)` | 是 |  |  | 时标层级 |

---

## 四、实时测点、计算与逻辑合成（12 张表）

### `RTANALOG` — 遥测（YC）点表

- **列数**：57　｜　**主键**：`YCSIGNALID`（约束名 `KEYRTANLOG`）
- **用途备注**：全站模拟量测点配置与断面初值表。按 `UNITID` 归属装置、`BAYID` 归属间隔、`EQUIPID` 关联一次设备；包含变比/基值/系数变换（`PTORCT`/`TIMESPARA`/`ADDPARA`/`SCALE`）、四级越限告警定值与死区、历史采样存储方式（`STOREMODE`/`STOREPERIOD`）、节点内序号（`SEQINNODE`）及遥设返校关联（`LINKYSID`）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `YCSIGNALID` | `NUMBER` | 是 |  | PK | 遥测信号标识 |
| 2 | `YCSIGNALNAME` | `VARCHAR2(128)` | 是 |  |  | 遥测信号名称 |
| 3 | `SITEID` | `NUMBER` | 是 |  |  | 厂站标识 |
| 4 | `BAYID` | `NUMBER` | 是 |  |  | 间隔标识 |
| 5 | `EQUIPID` | `NUMBER` |  |  |  | 设备标识 |
| 6 | `PROPERTY` | `NUMBER` | 是 |  |  | 信号属性 |
| 7 | `SIGNALGRADE` | `NUMBER` | 是 |  |  | 信号等级 |
| 8 | `TYPE` | `NUMBER` | 是 |  |  | 信号类型 |
| 9 | `NODEALIAID` | `NUMBER` | 是 |  |  | 节点别名标识 |
| 10 | `UNITID` | `NUMBER` | 是 |  |  | 装置标识 |
| 11 | `UNITMODELID` | `NUMBER` | 是 |  |  | 装置模板标识 |
| 12 | `POINTID` | `NUMBER` | 是 |  |  | 点号 |
| 13 | `ALARMAVAILBLE` | `NUMBER` | 是 |  |  | 告警有效：告警允许。列名保持库中原文 |
| 14 | `ALARMTOP` | `NUMBER` | 是 |  |  | 告警上限。连续量，用 double |
| 15 | `ALARMTOPDEATH` | `NUMBER` | 是 |  |  | 告警上限死区：上限死区。连续量，用 double |
| 16 | `ALARMBOTTOM` | `NUMBER` | 是 |  |  | 告警下限。连续量，用 double |
| 17 | `ALARMBOTTOMDEATH` | `NUMBER` | 是 |  |  | 告警下限死区：下限死区。连续量，用 double |
| 18 | `ALARMGRADE` | `NUMBER` | 是 |  |  | 告警等级 |
| 19 | `ALARMHITOP` | `NUMBER` | 是 |  |  | 告警上上限：上上限。连续量，用 double |
| 20 | `ALARMHITOPDEATH` | `NUMBER` | 是 |  |  | 告警上上限死区：上上限死区。连续量，用 double |
| 21 | `ALARMLOWBOTTOM` | `NUMBER` | 是 |  |  | 告警下下限：下下限。连续量，用 double |
| 22 | `ALARMLOWBOTTOMDEATH` | `NUMBER` | 是 |  |  | 告警下下限死区：下下限死区。连续量，用 double |
| 23 | `ALARMCHANGEVALUE` | `NUMBER` | 是 |  |  | 告警变化量：变化告警门槛。连续量，用 double |
| 24 | `ALARMPICID` | `NUMBER` |  |  |  | 告警画面标识 |
| 25 | `ALARMFLASHFLAG` | `NUMBER` |  |  |  | 告警闪烁标志 |
| 26 | `PTORCT` | `NUMBER` | 是 |  |  | 变比。连续量，用 double |
| 27 | `TIMESPARA` | `NUMBER` | 是 |  |  | 倍率：乘系数。连续量，用 double |
| 28 | `ADDPARA` | `NUMBER` | 是 |  |  | 加系数。连续量，用 double |
| 29 | `SIGUNITNAMEID` | `NUMBER` | 是 |  |  | 量纲标识 |
| 30 | `SENSITY` | `NUMBER` | 是 |  |  | 灵敏度。连续量，用 double |
| 31 | `CALCID` | `NUMBER` | 是 |  |  | 计算公式标识 |
| 32 | `STOREMODE` | `NUMBER` | 是 |  |  | 存储方式（`0` 不存储、`1` 分钟级（`STOREPERIOD` 须整除 1440）、`2` 秒级；同步登记 `HTDAYSTORE`） |
| 33 | `STOREPERIOD` | `NUMBER` |  |  |  | 存储周期 |
| 34 | `SEQINNODE` | `NUMBER` |  |  |  | 节点内序号 |
| 35 | `VALUEOLD` | `NUMBER` |  |  |  | 原值：上次值。连续量，用 double |
| 36 | `REALVALUE` | `NUMBER` |  |  |  | 实时值。连续量，用 double |
| 37 | `DVALUE` | `NUMBER` |  |  |  | 差值。连续量，用 double |
| 38 | `STATUS` | `NUMBER` |  |  |  | 质量状态 |
| 39 | `BREAKLIMIT` | `NUMBER` |  |  |  | 越限标志 |
| 40 | `ABNORMALTIMES` | `NUMBER` |  |  |  | 异常次数 |
| 41 | `CURRENTTIMETAG` | `DATE` |  |  |  | 当前时标 |
| 42 | `LINKCTRLID` | `NUMBER` | 是 |  |  | 关联控制标识 |
| 43 | `SCALE` | `NUMBER` | 是 |  |  | 标度。连续量，用 double |
| 44 | `SCOPE` | `NUMBER` | 是 |  |  | 量程。连续量，用 double |
| 45 | `YCMAXVALUE` | `NUMBER` | 是 |  |  | 遥测满量程：遥测最大值。连续量，用 double |
| 46 | `YCPROPERTYNAME` | `VARCHAR2(80)` |  |  |  | 遥测属性名称 |
| 47 | `ALARMDELAYTIMER` | `NUMBER` |  |  |  | 告警延时 |
| 48 | `LOWVOLTRATING` | `NUMBER` |  |  |  | 低电压额定值。连续量，用 double |
| 49 | `CHANGELESSONFLAG` | `NUMBER` |  | `0` |  | 变化率投入：不变监视投入标志 |
| 50 | `MMSVARNAME` | `VARCHAR2(80)` |  |  |  | MMS 变量名 |
| 51 | `UNITLOGICID` | `NUMBER` | 是 | `-1` |  | 逻辑装置标识 |
| 52 | `FUN` | `NUMBER` | 是 | `-1` |  | 功能码 |
| 53 | `INF` | `NUMBER` | 是 | `-1` |  | 信息序号 |
| 54 | `YCSN` | `VARCHAR2(128)` |  |  |  | 遥测短名称 |
| 55 | `CPUADR` | `NUMBER` | 是 | `0` |  | CPU 地址 |
| 56 | `LINKYSID` | `NUMBER` | 是 | `-1` |  | 关联遥设标识（关联遥设点号（`ARPSET.YSSIGNALID`），提供遥设返校与工程量反算系数） |
| 57 | `SHORTADDR61850` | `VARCHAR2(80)` |  |  |  | IEC 61850 短地址 |

### `RTDIGITAL` — 遥信（YX）点表

- **列数**：66　｜　**主键**：`YXSIGNALID`（约束名 `KEYRTDIGITAL`）
- **用途备注**：全站开关量/状态量测点表。支持单点与双点遥信（`POINTTYPE`）、COS/SOE 过滤、分合告警级别与报文、画面推图、遥控关联（`LINKCTRLID`）及五防状态标志。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `YXSIGNALID` | `NUMBER` | 是 |  | PK | 遥信信号标识 |
| 2 | `YXSIGNALNAME` | `VARCHAR2(128)` | 是 |  |  | 遥信信号名称 |
| 3 | `SITEID` | `NUMBER` | 是 |  |  | 厂站标识 |
| 4 | `BAYID` | `NUMBER` | 是 |  |  | 间隔标识 |
| 5 | `EQUIPID` | `NUMBER` | 是 |  |  | 设备标识 |
| 6 | `PROPERTY` | `NUMBER` | 是 |  |  | 信号属性 |
| 7 | `TYPE` | `NUMBER` | 是 |  |  | 信号类型 |
| 8 | `NODEALIAID` | `NUMBER` | 是 |  |  | 节点别名标识 |
| 9 | `UNITID` | `NUMBER` | 是 |  |  | 装置标识 |
| 10 | `UNITMODELID` | `NUMBER` | 是 |  |  | 装置模板标识 |
| 11 | `POINTTYPE` | `NUMBER` | 是 |  |  | 点类型（`0` 单点遥信、`1` 双点遥信） |
| 12 | `POINTID` | `NUMBER` | 是 |  |  | 点号 |
| 13 | `CLOSEPOINTID` | `NUMBER` |  |  |  | 合位点号 |
| 14 | `OPENPOINTID` | `NUMBER` |  |  |  | 分位点号 |
| 15 | `CTRLBYTE` | `NUMBER` |  |  |  | 控制字 |
| 16 | `ALARMFLAGOPEN` | `NUMBER` | 是 |  |  | 分告警标志 |
| 17 | `ALARMFLAGCLOSE` | `NUMBER` | 是 |  |  | 合告警标志 |
| 18 | `ALARMOPENPICID` | `NUMBER` |  |  |  | 分告警画面标识 |
| 19 | `ALARMCLOSEPICID` | `NUMBER` |  |  |  | 合告警画面标识 |
| 20 | `ALARMOPENMSG` | `VARCHAR2(80)` |  |  |  | 分告警语句 |
| 21 | `ALARMCLOSEMSG` | `VARCHAR2(80)` |  |  |  | 合告警语句 |
| 22 | `LINKCTRLID` | `NUMBER` |  |  |  | 关联控制标识（关联遥控点号（`RTCONTROL.CTRLSIGNALID`），主接线图据此弹出遥控与五防确认） |
| 23 | `CALCID` | `NUMBER` | 是 |  |  | 计算公式标识 |
| 24 | `SEQINNODE` | `NUMBER` |  |  |  | 节点内序号 |
| 25 | `CLOSESEQINNODE` | `NUMBER` |  |  |  | 合位在节点内的序号 |
| 26 | `OPENSEQINNODE` | `NUMBER` |  |  |  | 分位在节点内的序号 |
| 27 | `VALUEOLD` | `NUMBER` |  |  |  | 上次值 |
| 28 | `REALVALUE` | `NUMBER` |  |  |  | 实时值 |
| 29 | `DVALUE` | `NUMBER` |  |  |  | 变位值 |
| 30 | `STATUS` | `NUMBER` |  |  |  | 质量状态 |
| 31 | `ABNORMALTIMES` | `NUMBER` |  |  |  | 异常次数 |
| 32 | `CURRENTTIMETAG` | `DATE` |  |  |  | 当前时标 |
| 33 | `ALWAYSONOFF` | `NUMBER` | 是 |  |  | 常开常闭属性 |
| 34 | `OPENALWAYSONOFF` | `NUMBER` | 是 |  |  | 分位常开常闭 |
| 35 | `CLOSEALWAYSONOFF` | `NUMBER` | 是 |  |  | 合位常开常闭 |
| 36 | `ALARMCLOSECLOSEMSG` | `VARCHAR2(80)` |  |  |  | 合到合告警语句 |
| 37 | `ALARMOPENOPENMSG` | `VARCHAR2(80)` |  |  |  | 分到分告警语句 |
| 38 | `FILTERCOS` | `NUMBER` |  |  |  | 过滤变位 |
| 39 | `FILTERSOE` | `NUMBER` |  |  |  | 过滤事件顺序记录 |
| 40 | `REALARMFLAG` | `NUMBER` |  |  |  | 重复告警标志 |
| 41 | `SMSSENDFLAG` | `NUMBER` |  |  |  | 短信发送标志 |
| 42 | `KEEPFROMCLOSETOOTHER` | `NUMBER` |  |  |  | 合位保持时间 |
| 43 | `KEEPFROMOPENTOOTHER` | `NUMBER` |  |  |  | 分位保持时间 |
| 44 | `SETVALUE` | `NUMBER` |  |  |  | 人工置数值 |
| 45 | `WFSTATUS` | `NUMBER` |  |  |  | 五防状态 |
| 46 | `ALARMSIGNALTYPE` | `NUMBER` |  |  |  | 告警信号类型 |
| 47 | `ALARMDELAYTIMER` | `NUMBER` |  |  |  | 告警延时 |
| 48 | `ALARMTRIGGER` | `NUMBER` |  |  |  | 告警触发方式 |
| 49 | `NOFILTERSETTINGCOUNT` | `NUMBER` |  | `0` |  | 免过滤次数 |
| 50 | `COUNTSHOWLINKYCID` | `NUMBER` |  | `-1` |  | 计数显示关联遥测标识 |
| 51 | `DELAYALARMONFLAG` | `NUMBER` |  | `0` |  | 延时告警投入 |
| 52 | `FILTERALARMONFLAG` | `NUMBER` |  | `0` |  | 过滤告警投入 |
| 53 | `RELATIONFAULTYX` | `NUMBER` |  | `-1` |  | 关联事故遥信标识 |
| 54 | `SPECCOMPSIGID` | `NUMBER` | 是 | `-1` |  | 指定合成信号标识 |
| 55 | `MMSVARNAME` | `VARCHAR2(80)` |  |  |  | MMS 变量名 |
| 56 | `UNITLOGICID` | `NUMBER` | 是 | `-1` |  | 逻辑装置标识 |
| 57 | `FUN` | `NUMBER` | 是 | `-1` |  | 功能码 |
| 58 | `INF` | `NUMBER` | 是 | `-1` |  | 信息序号 |
| 59 | `CLOSEFUN` | `NUMBER` | 是 | `-1` |  | 合位功能码 |
| 60 | `CLOSEINF` | `NUMBER` | 是 | `-1` |  | 合位信息序号 |
| 61 | `OPENFUN` | `NUMBER` | 是 | `-1` |  | 分位功能码 |
| 62 | `OPENINF` | `NUMBER` | 是 | `-1` |  | 分位信息序号 |
| 63 | `CPUADR` | `NUMBER` | 是 | `0` |  | CPU 地址 |
| 64 | `CLOSECPUADR` | `NUMBER` | 是 | `0` |  | 合处理器地址：合位 CPU 地址 |
| 65 | `OPENCPUADR` | `NUMBER` | 是 | `0` |  | 分处理器地址：分位 CPU 地址 |
| 66 | `SHORTADDR61850` | `VARCHAR2(80)` |  |  |  | IEC 61850 短地址 |

### `RTCONTROL` — 遥控/遥调（YK/YT）点表

- **列数**：40　｜　**主键**：`CTRLSIGNALID`（约束名 `KEYRTCONTROL`）
- **用途备注**：全站离散遥控与步调节/设点遥调表。定义控制类别（`CONTROLTYPE`）、分/合/急停点号与节点内序号、双位置返校与同期检查、五防校验标志（`NEEDWFCHECK`/`WFINVALIDYK`）及分合五防规则号（`TRIPRULEID`/`CLOSERULEID`）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `CTRLSIGNALID` | `NUMBER` | 是 |  | PK | 遥控信号标识 |
| 2 | `CTRLSIGNALNAME` | `VARCHAR2(128)` | 是 |  |  | 遥控信号名称 |
| 3 | `SITEID` | `NUMBER` | 是 |  |  | 厂站标识 |
| 4 | `BAYID` | `NUMBER` | 是 |  |  | 间隔标识 |
| 5 | `EQUIPID` | `NUMBER` | 是 |  |  | 设备标识 |
| 6 | `NODEALIAID` | `NUMBER` | 是 |  |  | 节点别名标识 |
| 7 | `UNITID` | `NUMBER` | 是 |  |  | 装置标识 |
| 8 | `UNITMODELID` | `NUMBER` | 是 |  |  | 装置模板标识 |
| 9 | `CLOSEPOINTID` | `NUMBER` | 是 |  |  | 合闸点号 |
| 10 | `TRIPPOINTID` | `NUMBER` | 是 |  |  | 跳闸点号 |
| 11 | `STOPPOINTID` | `NUMBER` | 是 |  |  | 急停点号 |
| 12 | `CONTROLTYPE` | `NUMBER` | 是 |  |  | 控制类型（`0` 单点遥控、`1` 双点遥控、`2` Modbus 线圈、`3` 写寄存器、`4` 归一化设点、`5` 标度化设点、`6` 短浮点设点、`7` 步调节分接头） |
| 13 | `OPERTYPE` | `NUMBER` |  |  |  | 操作类型 |
| 14 | `CONDITIONEXPID` | `NUMBER` | 是 |  |  | 闭锁条件标识 |
| 15 | `CLOSEDESCRIPTION` | `VARCHAR2(50)` |  |  |  | 合闸描述 |
| 16 | `TRIPDESCRIPTION` | `VARCHAR2(50)` |  |  |  | 跳闸描述 |
| 17 | `SETTINGVALUE` | `NUMBER` |  |  |  | 整定值：设定值。连续量，用 double |
| 18 | `CLOSESEQINNODE` | `NUMBER` | 是 |  |  | 合闸在节点内的序号 |
| 19 | `TRIPSEQINNODE` | `NUMBER` | 是 |  |  | 跳节点内序号：跳闸在节点内的序号 |
| 20 | `STOPSEQINNODE` | `NUMBER` |  |  |  | 停节点内序号：急停在节点内的序号 |
| 21 | `NEEDCHECKSTATE` | `NUMBER` | 是 |  |  | 是否核对状态 |
| 22 | `NEEDWFCHECK` | `NUMBER` | 是 |  |  | 是否做五防校验（`0` 免五防校验、非 `0` 须经五防校验） |
| 23 | `YKALLOWSTOP` | `NUMBER` | 是 |  |  | 是否允许急停 |
| 24 | `WFINVALIDYK` | `NUMBER` |  | `0` |  | 五防无效遥控：五防无效时是否仍允许遥控（非 `0` 表示五防闭锁投入但五防不可用时仍允许按设置放行） |
| 25 | `MMSVARNAME` | `VARCHAR2(80)` |  |  |  | MMS 变量名 |
| 26 | `CHANNELTYPE` | `NUMBER` | 是 | `0` |  | 通道类型 |
| 27 | `UNITLOGICID` | `NUMBER` | 是 | `-1` |  | 逻辑装置标识 |
| 28 | `CLOSEFUN` | `NUMBER` | 是 | `-1` |  | 合闸功能码 |
| 29 | `CLOSEINF` | `NUMBER` | 是 | `-1` |  | 合闸信息序号 |
| 30 | `TRIPFUN` | `NUMBER` | 是 | `-1` |  | 跳闸功能码 |
| 31 | `TRIPINF` | `NUMBER` | 是 | `-1` |  | 跳闸信息序号 |
| 32 | `STOPFUN` | `NUMBER` | 是 | `-1` |  | 急停功能码 |
| 33 | `STOPINF` | `NUMBER` | 是 | `-1` |  | 急停信息序号 |
| 34 | `CLOSECPUADR` | `NUMBER` | 是 | `0` |  | 合处理器地址：合闸 CPU 地址 |
| 35 | `TRIPCPUADR` | `NUMBER` | 是 | `0` |  | 跳处理器地址：跳闸 CPU 地址 |
| 36 | `STOPCPUADR` | `NUMBER` | 是 | `0` |  | 停处理器地址：急停 CPU 地址 |
| 37 | `SHORTADDR61850` | `VARCHAR2(80)` |  |  |  | IEC 61850 短地址 |
| 38 | `CLOSERULEID` | `NUMBER` | 是 | `-1` |  | 合规则：合闸规则标识 |
| 39 | `TRIPRULEID` | `NUMBER` | 是 | `-1` |  | 跳规则：跳闸规则标识 |
| 40 | `YTSTOPMMSVARNAME` | `VARCHAR2(80)` |  |  |  | 遥调急停变量名 |

### `RTPOWER` — 遥脉/电度（YM）点表

- **列数**：32　｜　**主键**：`YMSIGNALID`（约束名 `KEYRTPOER`）
- **用途备注**：全站电能脉冲/累计电度量测点表。包含表底初值、满度翻转值、倍率变比、分钟/秒级历史存储设置及节点内序号。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `YMSIGNALID` | `NUMBER` | 是 |  | PK | 遥脉信号标识 |
| 2 | `YMSIGNALNAME` | `VARCHAR2(128)` | 是 |  |  | 遥脉信号名称 |
| 3 | `SITEID` | `NUMBER` | 是 |  |  | 厂站标识 |
| 4 | `BAYID` | `NUMBER` | 是 |  |  | 间隔标识 |
| 5 | `EQUIPID` | `NUMBER` | 是 |  |  | 设备标识 |
| 6 | `NODEALIAID` | `NUMBER` | 是 |  |  | 节点别名标识 |
| 7 | `UNITID` | `NUMBER` | 是 |  |  | 装置标识 |
| 8 | `UNITMODELID` | `NUMBER` | 是 |  |  | 装置模板标识 |
| 9 | `POINTID` | `NUMBER` | 是 |  |  | 点号 |
| 10 | `PROPERTY` | `NUMBER` | 是 |  |  | 信号属性 |
| 11 | `TYPE` | `NUMBER` | 是 |  |  | 信号类型 |
| 12 | `INITVALUE` | `NUMBER` | 是 |  |  | 初始值：初值。连续量，用 double |
| 13 | `MAXVALUE` | `NUMBER` | 是 |  |  | 最大值：满码值。连续量，用 double |
| 14 | `PTORCT` | `NUMBER` | 是 |  |  | 变比。连续量，用 double |
| 15 | `TIMESPARA` | `NUMBER` | 是 |  |  | 倍率：乘系数。连续量，用 double |
| 16 | `ADDPARA` | `NUMBER` | 是 |  |  | 加系数。连续量，用 double |
| 17 | `SIGUNITNAMEID` | `NUMBER` | 是 |  |  | 量纲标识 |
| 18 | `SENSITY` | `NUMBER` | 是 |  |  | 灵敏度。连续量，用 double |
| 19 | `CALCID` | `NUMBER` |  |  |  | 计算公式标识 |
| 20 | `STOREMODE` | `NUMBER` | 是 |  |  | 存储方式（`0` 不存储、`1` 分钟级、`2` 秒级；同步登记 `HTDAYSTORE`） |
| 21 | `STOREPERIOD` | `NUMBER` |  |  |  | 存储周期 |
| 22 | `SEQINNODE` | `NUMBER` |  |  |  | 节点内序号 |
| 23 | `VALUEOLD` | `NUMBER` |  |  |  | 原值：上次值。连续量，用 double |
| 24 | `REALVALUE` | `NUMBER` |  |  |  | 实时值。连续量，用 double |
| 25 | `DVALUE` | `NUMBER` |  |  |  | 差值。连续量，用 double |
| 26 | `CUMULATEVALUE` | `NUMBER` |  |  |  | 累计值：累加值。连续量，用 double |
| 27 | `STATUS` | `NUMBER` |  |  |  | 质量状态 |
| 28 | `CURRENTTIMETAG` | `DATE` |  |  |  | 当前时标 |
| 29 | `SCALE` | `NUMBER` | 是 |  |  | 标度。连续量，用 double |
| 30 | `MMSVARNAME` | `VARCHAR2(80)` |  |  |  | MMS 变量名 |
| 31 | `UNITLOGICID` | `NUMBER` | 是 | `-1` |  | 逻辑装置标识 |
| 32 | `SHORTADDR61850` | `VARCHAR2(80)` |  |  |  | IEC 61850 短地址 |

### `ARPSET` — 遥设/设定值（YS）点表

- **列数**：16　｜　**主键**：`YSSIGNALID`（约束名 `ARPSETID`）
- **用途备注**：模拟量连续设定值（有功/无功/电压目标等）点表。与 `RTCONTROL` 通过实时库 `targetKind` 严格区分主键空间，供人机设点、调度 104 转发设点及 AGVC 自动遥调邮箱下发使用。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `YSSIGNALID` | `NUMBER` | 是 |  | PK | 遥设信号标识 |
| 2 | `YSSIGNALNAME` | `VARCHAR2(128)` |  |  |  | 遥设信号名称 |
| 3 | `SITEID` | `NUMBER` | 是 |  |  | 厂站标识 |
| 4 | `BAYID` | `NUMBER` | 是 |  |  | 间隔标识 |
| 5 | `EQUIPID` | `NUMBER` | 是 |  |  | 设备标识 |
| 6 | `CHANNELTYPE` | `NUMBER` | 是 |  |  | 通道类型 |
| 7 | `NODEALIAID` | `NUMBER` | 是 |  |  | 节点别名标识 |
| 8 | `UNITLOGICID` | `NUMBER` | 是 |  |  | 逻辑装置标识 |
| 9 | `UNITID` | `NUMBER` | 是 |  |  | 装置标识 |
| 10 | `UNITMODELID` | `NUMBER` | 是 |  |  | 装置模板标识 |
| 11 | `CPUADR` | `NUMBER` | 是 |  |  | CPU 地址 |
| 12 | `MMSVARNAME` | `VARCHAR2(480)` |  |  |  | MMS 变量名 |
| 13 | `SEQINNODE` | `NUMBER` | 是 |  |  | 节点内序号 |
| 14 | `POINTID` | `NUMBER` | 是 |  |  | 点号 |
| 15 | `SHORTADDR61850` | `VARCHAR2(80)` |  |  |  | IEC 61850 短地址 |
| 16 | `NEEDCHECKVALUE` | `NUMBER(10, 0)` |  |  |  | 是否核对返回值 |

### `RTCALCULATION` — 实时计算量公式表

- **列数**：12　｜　**主键**：无（原库未建主键约束）
- **用途备注**：由 `arp_rtcalc` 执行的遥测/遥信/遥脉派生计算公式表，记录目标信号类别（`SIGNALTYPE`）、目标点号（`SIGNALID`）与计算表达式文本/编译字节码。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `CALCID` | `NUMBER` |  |  |  | 计算公式标识 |
| 2 | `SITEID` | `NUMBER` |  |  |  | 厂站标识 |
| 3 | `EQUIPID` | `NUMBER` |  |  |  | 设备标识 |
| 4 | `SIGNALTYPE` | `NUMBER` |  |  |  | 参与计算的信号类型 |
| 5 | `SIGNALID` | `NUMBER` |  |  |  | 参与计算的信号标识 |
| 6 | `EXPRESSION` | `BLOB` |  |  |  | 计算表达式 |
| 7 | `MIDCODE` | `BLOB` |  |  |  | 中间码 |
| 8 | `EXPSHARE` | `BLOB` |  |  |  | 共享表达式 |
| 9 | `SHAREMIDCODEUNIT` | `BLOB` |  |  |  | 装置侧共享中间码 |
| 10 | `EXPSPLIT` | `BLOB` |  |  |  | 分解表达式 |
| 11 | `SPLITMIDCODE` | `BLOB` |  |  |  | 分解中间码 |
| 12 | `SHAREMIDCODEHMI` | `BLOB` |  |  |  | 人机侧共享中间码 |

### `RTCOMPOSITESIGNAL` — 合成信号配置表

- **列数**：13　｜　**主键**：无（原库未建主键约束）
- **用途备注**：多路遥信按逻辑组合生成综合事故总/间隔异常等合成遥信的配置表。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 | `-1` |  | 记录标识 |
| 2 | `YXLINKID` | `NUMBER` | 是 |  |  | 结果遥信标识 |
| 3 | `DELAYRETURNON` | `NUMBER` | 是 | `0` |  | 延时返回投入 |
| 4 | `DELAYTIMESETTING` | `NUMBER` | 是 | `0` |  | 延时定值 |
| 5 | `COMPISITETYPE` | `NUMBER` | 是 | `0` |  | 合成方式 |
| 6 | `COSSIGORCOMPOSITEIDSTR` | `VARCHAR2(1024)` |  |  |  | 参与合成的信号串 |
| 7 | `FAULTLOCKCOMPOSITEID` | `NUMBER` |  | `-1` |  | 事故总闭锁标识 |
| 8 | `FAULTLOCKVALUE` | `NUMBER` |  | `1` |  | 事故总闭锁值 |
| 9 | `SWTICHHW` | `NUMBER` |  | `-1` |  | 开关合位。列名保持库中原文 |
| 10 | `SWTICHTW` | `NUMBER` |  | `-1` |  | 开关跳位。列名保持库中原文 |
| 11 | `SWTICHHH` | `NUMBER` |  | `-1` |  | 开关合后。列名保持库中原文 |
| 12 | `PROTECTCOMPOSITEIDSTR` | `VARCHAR2(1024)` |  |  |  | 保护信号串 |
| 13 | `SWITCHFAULTYXID` | `NUMBER` |  | `-1` |  | 开关事故遥信标识 |

### `SIGYXANDOR` — 虚遥信逻辑与或主表

- **列数**：17　｜　**主键**：`ID`（约束名 `SIGYXANDOR_PK11154570663953`）
- **用途备注**：由多路分量遥信经「与 / 或」布尔运算合成虚遥信的主记录表，由 `arp_scada` 实时求值。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 记录标识 |
| 2 | `SIGNAME` | `VARCHAR2(50)` |  |  |  | 虚信号名称 |
| 3 | `SITEID` | `NUMBER` |  |  |  | 厂站标识 |
| 4 | `NODEALIAID` | `NUMBER` |  |  |  | 节点别名标识 |
| 5 | `UNITID` | `NUMBER` |  |  |  | 装置标识 |
| 6 | `CHANNELID` | `NUMBER` |  |  |  | 通道号 |
| 7 | `CHANNELNAME` | `VARCHAR2(80)` |  |  |  | 通道名称 |
| 8 | `SIGTYPE` | `NUMBER` |  |  |  | 信号类型 |
| 9 | `DELAYCLOSE` | `NUMBER` |  |  |  | 合闸延时 |
| 10 | `DELAYOPEN` | `NUMBER` |  |  |  | 分闸延时 |
| 11 | `MMSVARNAME` | `VARCHAR2(80)` |  |  |  | MMS 变量名 |
| 12 | `VYXFUN` | `NUMBER` |  | `0` |  | 虚遥信功能码 |
| 13 | `VYXINF` | `NUMBER` |  | `0` |  | 虚遥信信息序号 |
| 14 | `RES` | `NUMBER` |  | `0` |  | 预留 |
| 15 | `CPUADR` | `NUMBER` |  |  |  | CPU 地址 |
| 16 | `UNITLOGICID` | `NUMBER` |  |  |  | 逻辑装置标识 |
| 17 | `CALSIGTYPE` | `NUMBER` |  |  |  | 计算信号类型 |

### `SIGYXANDOR_CONTENT` — 虚遥信逻辑与或分量明细表

- **列数**：17　｜　**主键**：`ID`（约束名 `SIGYXANDOR_CO_PK11154570677875`）
- **用途备注**：挂接在 `SIGYXANDOR` 下的输入分量遥信清单及取反/权重属性。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 记录标识 |
| 2 | `SIGYXANDORID` | `NUMBER` |  |  |  | 所属虚遥信标识 |
| 3 | `SEQID` | `NUMBER` |  |  |  | 分量序号 |
| 4 | `HTSEQID` | `NUMBER` |  |  |  | 后台序号 |
| 5 | `UNITID` | `NUMBER` |  |  |  | 装置标识 |
| 6 | `CHANNELID` | `NUMBER` |  |  |  | 通道号 |
| 7 | `UNITNAME` | `VARCHAR2(80)` |  |  |  | 装置名称 |
| 8 | `CHANNELNAME` | `VARCHAR2(80)` |  |  |  | 通道名称 |
| 9 | `VALIDFLAG` | `NUMBER` |  |  |  | 有效标志 |
| 10 | `SIGTYPE` | `NUMBER` |  |  |  | 信号类型 |
| 11 | `MMSVARNAME` | `VARCHAR2(80)` |  |  |  | MMS 变量名 |
| 12 | `VYXFUN` | `NUMBER` |  | `0` |  | 虚遥信功能码 |
| 13 | `VYXINF` | `NUMBER` |  | `0` |  | 虚遥信信息序号 |
| 14 | `UNITLOGICID` | `NUMBER` |  |  |  | 逻辑装置标识 |
| 15 | `CPUADR` | `NUMBER` |  |  |  | CPU 地址 |
| 16 | `SIGSUBTYPE` | `NUMBER` |  |  |  | 信号子类型 |
| 17 | `YCMULTIPLIER` | `NUMBER` |  |  |  | 遥测系数。连续量，用 double |

### `WHOLEYKSIGS` — 全站遥控公共闭锁信号表

- **列数**：9　｜　**主键**：`ID`（约束名 `WHOLEYKSIGS_PK11154570988375`）
- **用途备注**：定义全站级远方/就地或公共遥控闭锁关联信号。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号：记录标识，非空 |
| 2 | `SITEID` | `NUMBER` |  |  |  | 厂站标识 |
| 3 | `NODEALIAID` | `NUMBER` |  |  |  | 节点别名标识 |
| 4 | `LOCKSTATE` | `NUMBER` |  |  |  | 闭锁状态 |
| 5 | `UNITID_YK` | `NUMBER` |  |  |  | 遥控装置标识 |
| 6 | `CHANNELID_YK` | `NUMBER` |  |  |  | 遥控通道号 |
| 7 | `UNITID_LOCKYX` | `NUMBER` |  |  |  | 闭锁遥信装置标识 |
| 8 | `CHANNELID_LOCKYX` | `NUMBER` |  |  |  | 闭锁遥信通道号 |
| 9 | `LOCKYX` | `VARCHAR2(480)` |  |  |  | 闭锁遥信内容 |

### `RTSCRIPTEXPRESSINFO` — 自定义脚本表达式表

- **列数**：4　｜　**主键**：`SCRIPTID`（约束名 `RTSCRIPTEXPRESSINFOID`）
- **用途备注**：存放 `arp_rtcalc` 高级计算脚本源码与标识。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `SCRIPTID` | `NUMBER` | 是 |  | PK | 脚本标识 |
| 2 | `SCRIPTTYPE` | `NUMBER` |  |  |  | 脚本类型 |
| 3 | `SCRIPTEXP` | `VARCHAR2(2048)` |  |  |  | 脚本原文 |
| 4 | `SCRIPTMIDCODE` | `BLOB` |  |  |  | 脚本中间码 |

### `FUNCTABLE` — 计算引擎自定义函数库表

- **列数**：7　｜　**主键**：`FUNCID`（约束名 `KEYFUNCID`）
- **用途备注**：存放 `arp_rtcalc` 可复用的自定义函数名、参数签名、说明及表达式内容。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `FUNCID` | `NUMBER` | 是 |  | PK | 函数标识 |
| 2 | `NAME` | `VARCHAR2(100)` |  |  |  | 函数名称 |
| 3 | `EXPLAIN` | `VARCHAR2(500)` |  |  |  | 函数说明 |
| 4 | `VARTYPE` | `VARCHAR2(300)` |  |  |  | 变量类型描述 |
| 5 | `DATATYPE` | `NUMBER` |  |  |  | 返回值类型 |
| 6 | `MIDCODE` | `BLOB` |  |  |  | 中间码 |
| 7 | `EXPRESSION` | `BLOB` |  |  |  | 表达式 |

---

## 五、前置通信与远动转发（11 张表）

### `CFGSECTION` — 前置通信板卡/分段表

- **列数**：19　｜　**主键**：`SECTID`（约束名 `KEYSECTID`）
- **用途备注**：逻辑通讯节点（`NODEALIAID`）下的通信板卡或网络分段配置（串口服务器卡、以太网卡段等），定义板卡类型与多网段绑定 IP。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `SECTID` | `NUMBER` | 是 |  | PK | 区段编号：板卡标识，非空 |
| 2 | `SECTALIAID` | `NUMBER` |  |  |  | 板卡别名标识 |
| 3 | `SECTMODELID` | `NUMBER` |  |  |  | 板卡型号标识 |
| 4 | `SECTNAME` | `VARCHAR2(80)` | 是 |  |  | 板卡名称 |
| 5 | `SECTALIANAME` | `VARCHAR2(80)` |  |  |  | 板卡别名 |
| 6 | `SITEID` | `NUMBER` |  |  |  | 厂站标识 |
| 7 | `NODEALIAID` | `NUMBER` | 是 |  |  | 节点别名标识 |
| 8 | `SEQINNODE` | `NUMBER` | 是 |  |  | 节点内序号 |
| 9 | `SECTTYPE` | `NUMBER` | 是 |  |  | 板卡类型 |
| 10 | `SECTPARA` | `NUMBER` |  |  |  | 板卡参数 |
| 11 | `STRIPA1` | `VARCHAR2(80)` |  |  |  | A 网地址一 |
| 12 | `STRIPA2` | `VARCHAR2(80)` |  |  |  | A 网地址二 |
| 13 | `STRIPA3` | `VARCHAR2(80)` |  |  |  | A 网地址三 |
| 14 | `STRIPA4` | `VARCHAR2(80)` |  |  |  | A 网地址四 |
| 15 | `STRIPB1` | `VARCHAR2(80)` |  |  |  | B 网地址一 |
| 16 | `STRIPB2` | `VARCHAR2(80)` |  |  |  | B 网地址二 |
| 17 | `STRIPB3` | `VARCHAR2(80)` |  |  |  | B 网地址三 |
| 18 | `STRIPB4` | `VARCHAR2(80)` |  |  |  | B 网地址四 |
| 19 | `STRIPINF` | `VARCHAR2(480)` |  |  |  | 地址附加信息 |

### `CFGCOMMPORT` — 前置通信端口表

- **列数**：35　｜　**主键**：`PORTID`（约束名 `CFGCOMMPORTID`）
- **用途备注**：挂载在 `CFGSECTION` 下的物理/逻辑通信口。`PORTUSAGE != 0` 为对下采集口（挂接 `RTUNITINFO` 装置），`PORTUSAGE = 0` 为对上监控/转发口（挂接 `CFGDIAODU` 或 `CFGHOST`）；记录串口参数、以太网 A/B 地址端口、规约号（`PORTPROTOCOLID`）及 `RESINFO` 扩展规约键值。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `PORTID` | `NUMBER` | 是 |  | PK | 端口编号：端口标识，非空 |
| 2 | `PORTLOGICID` | `NUMBER` |  |  |  | 端口逻辑标识 |
| 3 | `IFOPENED` | `NUMBER` |  |  |  | 是否打开 |
| 4 | `PORTUSAGE` | `NUMBER` |  |  |  | 端口用途（`0` 对上监控/转发口、非 `0` 对下采集口） |
| 5 | `NODEALIAID` | `NUMBER` | 是 |  |  | 节点别名标识 |
| 6 | `SITEID` | `NUMBER` |  |  |  | 厂站标识 |
| 7 | `PORTINSECTID` | `NUMBER` | 是 |  |  | 板卡内端口序号 |
| 8 | `SLAVEPORTINSECTID` | `NUMBER` |  |  |  | 从端口序号：从端口板卡内序号 |
| 9 | `MAINSLAVE` | `NUMBER` |  |  |  | 主从标志 |
| 10 | `PORTNAME` | `VARCHAR2(80)` | 是 |  |  | 端口名称 |
| 11 | `PORTALIANAMEQ` | `VARCHAR2(80)` |  |  |  | 端口别名 |
| 12 | `PORTTYPE` | `NUMBER` | 是 |  |  | 端口类型（端口物理介质类别（串口 COM / 以太网口 ETH / CAN）） |
| 13 | `PORTPROTOCOLID` | `NUMBER` | 是 |  |  | 端口规约标识，非空。IEC 103、IEC 104、Modbus RTU、Modbus TCP、CAN 只作为端口规约注释，不新建协议类（通讯规约编号（关联 `PROTOCOLS.PROTOCOLID`）） |
| 14 | `PARAASYNMODE` | `NUMBER` |  |  |  | 异步串口模式，可空。串口端口规约包括 IEC 103、Modbus RTU，不新建协议类 |
| 15 | `PARAASYNBAUD` | `NUMBER` |  |  |  | 异步串口波特率 |
| 16 | `PARAASYNDATABIT` | `NUMBER` |  |  |  | 异步串口数据位 |
| 17 | `PARAASYNSTOPBIT` | `NUMBER` |  |  |  | 异步串口停止位 |
| 18 | `PARAASYNCHECKBIT` | `NUMBER` |  |  |  | 异步串口校验位 |
| 19 | `PARANETPORT` | `NUMBER` |  |  |  | 网络端口号，可空。网络端口规约包括 IEC 104、Modbus TCP，不新建协议类 |
| 20 | `PARANETADDR` | `VARCHAR2(50)` |  |  |  | 网络地址 |
| 21 | `PARANETMASK` | `VARCHAR2(50)` |  |  |  | 子网掩码 |
| 22 | `PARANETGATE` | `VARCHAR2(50)` |  |  |  | 网关 |
| 23 | `PARANETSPEED` | `NUMBER` |  |  |  | 网络速率 |
| 24 | `PARANETRUNMODE` | `NUMBER` |  |  |  | 网络运行方式 |
| 25 | `PARACANMODE` | `NUMBER` |  |  |  | 控制器局域网模式：CAN 模式，可空。CAN 只作为端口规约注释，不新建协议类 |
| 26 | `PARACANSPEED` | `NUMBER` |  |  |  | CAN 速率 |
| 27 | `PARANETADDRB` | `VARCHAR2(50)` |  |  |  | 备用网络地址 |
| 28 | `RES` | `VARCHAR2(255)` |  |  |  | 保留字段 |
| 29 | `SECTID` | `NUMBER` |  | `0` |  | 区段编号：板卡标识，可空，缺省 0 |
| 30 | `PORTDESCRIPTION` | `VARCHAR2(80)` |  |  |  | 端口描述 |
| 31 | `BOUNDNET` | `NUMBER` |  |  |  | 绑定网号 |
| 32 | `IFUSEFLOATIP` | `NUMBER` |  |  |  | 是否使用浮动地址 |
| 33 | `POLLINGINTV` | `NUMBER` |  |  |  | 轮询间隔 |
| 34 | `RESINFO` | `VARCHAR2(480)` |  |  |  | 保留信息（分号分隔的 `键=值` 规约扩展参数（隔离方式、CP56Time2a 时标、Modbus 解析规则、控制并发度等，上限 480 字节）） |
| 35 | `IDLEINTV` | `NUMBER` |  |  |  | 空闲间隔 |

### `SECTMODEL` — 通信板卡/分段模板表

- **列数**：4　｜　**主键**：`ID`（约束名 `SECTMODELID`）
- **用途备注**：通信分段型号字典模板，供 `CFGSECTION.SECTMODELID` 引用。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号：记录标识，非空 |
| 2 | `SECTTYPE` | `NUMBER` |  |  |  | 板卡类型 |
| 3 | `SECTTYPENAME` | `VARCHAR2(80)` |  |  |  | 板卡类型名称 |
| 4 | `SECTPARA` | `NUMBER` |  |  |  | 板卡参数 |

### `PORTMODEL` — 通信端口模板表

- **列数**：20　｜　**主键**：`ID`（约束名 `PORTMODELID`）
- **用途备注**：各类通信端口缺省参数模板。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER(10, 0)` | 是 |  | PK | 编号：记录标识，非空 |
| 2 | `SECTTYPE` | `NUMBER(10, 0)` |  |  |  | 板卡类型 |
| 3 | `PORTINSECTID` | `NUMBER(10, 0)` |  |  |  | 板卡内端口序号 |
| 4 | `PORTNAME` | `VARCHAR2(80)` |  |  |  | 端口名称 |
| 5 | `PORTTYPE` | `NUMBER(10, 0)` |  |  |  | 端口类型 |
| 6 | `PORTPROTOCOLID` | `NUMBER(10, 0)` |  |  |  | 端口规约标识，可空。IEC 103、IEC 104、Modbus RTU、Modbus TCP、CAN 只作为端口规约注释，不新建协议类 |
| 7 | `PARAASYNBAUD` | `NUMBER(10, 0)` |  |  |  | 异步串口波特率 |
| 8 | `PARAASYNDATABIT` | `NUMBER(10, 0)` |  |  |  | 异步串口数据位 |
| 9 | `PARAASYNSTOPBIT` | `NUMBER(10, 0)` |  |  |  | 异步串口停止位 |
| 10 | `PARAASYNCHECKBIT` | `NUMBER(10, 0)` |  |  |  | 异步串口校验位 |
| 11 | `PARAASYNMODE` | `NUMBER(10, 0)` |  |  |  | 异步串口模式，可空。串口端口规约包括 IEC 103、Modbus RTU，不新建协议类 |
| 12 | `PARANETSECT` | `NUMBER(10, 0)` |  |  |  | 网络侧板卡 |
| 13 | `PARANETADDR` | `VARCHAR2(50)` |  |  |  | 网络地址 |
| 14 | `PARANETPORT` | `NUMBER(10, 0)` |  |  |  | 网络端口号，可空。网络端口规约包括 IEC 104、Modbus TCP，不新建协议类 |
| 15 | `PARANETMASK` | `VARCHAR2(50)` |  |  |  | 子网掩码 |
| 16 | `PARANETGATE` | `VARCHAR2(50)` |  |  |  | 网关 |
| 17 | `PARANETSPEED` | `NUMBER(10, 0)` |  |  |  | 网络速率 |
| 18 | `PARANETRUNMODE` | `NUMBER(10, 0)` |  |  |  | 网络运行方式 |
| 19 | `PARACANMODE` | `NUMBER(10, 0)` |  |  |  | 控制器局域网模式：CAN 模式，可空。CAN 只作为端口规约注释，不新建协议类 |
| 20 | `PARACANSPEED` | `NUMBER(10, 0)` |  |  |  | CAN 速率 |

### `PORTMODEL1` — 通信端口扩展模板表

- **列数**：21　｜　**主键**：无（原库未建主键约束）
- **用途备注**：原系统导出的通信端口补充模板表（保留兼容）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  |  | 记录标识 |
| 2 | `SECTTYPE` | `NUMBER` |  |  |  | 板卡类型 |
| 3 | `PORTINSECTID` | `NUMBER` |  |  |  | 板卡内端口序号 |
| 4 | `PORTNAME` | `VARCHAR2(80)` |  |  |  | 端口名称 |
| 5 | `PORTTYPE` | `NUMBER` |  |  |  | 端口类型 |
| 6 | `PORTPROTOCOLID` | `NUMBER` |  |  |  | 端口规约标识，可空。IEC 103、IEC 104、Modbus RTU、Modbus TCP、CAN 只作为端口规约注释，不新建协议类 |
| 7 | `PARAASYNBAUD` | `NUMBER` |  |  |  | 异步串口波特率 |
| 8 | `PARAASYNDATABIT` | `NUMBER` |  |  |  | 异步串口数据位 |
| 9 | `PARAASYNSTOPBIT` | `NUMBER` |  |  |  | 异步串口停止位 |
| 10 | `PARAASYNCHECKBIT` | `NUMBER` |  |  |  | 异步串口校验位 |
| 11 | `PARAASYNMODE` | `NUMBER` |  |  |  | 异步串口模式，可空。串口端口规约包括 IEC 103、Modbus RTU，不新建协议类 |
| 12 | `PARANETSECT` | `NUMBER` |  |  |  | 网络侧板卡 |
| 13 | `PARANETADDR` | `VARCHAR2(50)` |  |  |  | 网络地址 |
| 14 | `PARANETPORT` | `NUMBER` |  |  |  | 网络端口号，可空。网络端口规约包括 IEC 104、Modbus TCP，不新建协议类 |
| 15 | `PARANETMASK` | `VARCHAR2(50)` |  |  |  | 子网掩码 |
| 16 | `PARANETGATE` | `VARCHAR2(50)` |  |  |  | 网关 |
| 17 | `PARANETSPEED` | `NUMBER` |  |  |  | 网络速率 |
| 18 | `PARANETRUNMODE` | `NUMBER` |  |  |  | 网络运行方式 |
| 19 | `PARACANMODE` | `NUMBER` |  |  |  | 控制器局域网模式：CAN 模式，可空。CAN 只作为端口规约注释，不新建协议类 |
| 20 | `PARACANSPEED` | `NUMBER` |  |  |  | CAN 速率 |
| 21 | `EVENTTYPELEVEL` | `NUMBER(10, 0)` |  |  |  | 事件类型等级 |

### `PROTOCOLS` — 通讯规约目录表

- **列数**：4　｜　**主键**：`ID`（约束名 `PROTOCOLSID`）
- **用途备注**：系统中注册可用的通讯规约清单（如 IEC 103、IEC 104、IEC 61850、Modbus RTU/TCP、CDT 等），供端口 `PORTPROTOCOLID` 与装置 `PROTOCOL` 引用。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER(10, 0)` | 是 |  | PK | 编号：记录标识，非空 |
| 2 | `PROTOCOLID` | `NUMBER(10, 0)` | 是 |  |  | 规约编号：规约标识，非空。IEC 103、IEC 104、Modbus RTU、Modbus TCP、CAN 只作为端口规约注释，不新建协议类 |
| 3 | `PROTOCOLNAME` | `VARCHAR2(50)` | 是 |  |  | 规约名称，非空。不按名称新建协议类 |
| 4 | `REALPROTOCOLID` | `VARCHAR2(80)` |  |  |  | 实际规约标识 |

### `STDPROTOCOL` — 标准规约分类字典表

- **列数**：3　｜　**主键**：`PROTOCOLID`（约束名 `STDPROTOCOL_PK11154570712531`）
- **用途备注**：标准规约大类编号与名称字典。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `PROTOCOLID` | `NUMBER` | 是 |  | PK | 规约编号：规约标识，非空，主键。IEC 103、IEC 104、Modbus RTU、Modbus TCP、CAN 只作为端口规约注释，不新建协议类 |
| 2 | `PROTOCOLNAME` | `VARCHAR2(80)` | 是 |  |  | 规约名称，非空。不按名称新建协议类 |
| 3 | `TAGINFO` | `VARCHAR2(80)` |  |  |  | 附加标记 |

### `CFGDIAODU` — 对上调度转发通道表

- **列数**：19　｜　**主键**：`DIAODUID`（约束名 `KEYDIAODUID`）
- **用途备注**：远动/前置节点对上级调度主站的转发通道主表（如 IEC 101/104 调度从站通道），关联主备监控端口、主备站址及各类信号上送容量。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `DIAODUID` | `NUMBER` | 是 |  | PK | 调度标识，非空 |
| 2 | `SITEID` | `NUMBER` |  |  |  | 厂站标识 |
| 3 | `NODEALIAID` | `NUMBER` |  |  |  | 节点别名标识 |
| 4 | `DDNO` | `NUMBER` |  |  |  | 调度编号 |
| 5 | `SECTALIAID` | `NUMBER` |  |  |  | 板卡别名标识 |
| 6 | `MASTERPORTINSECTID` | `NUMBER` |  |  |  | 主端口板卡内序号 |
| 7 | `SLAVEPORTINSECTID` | `NUMBER` |  |  |  | 从端口序号：从端口板卡内序号 |
| 8 | `MASTERSTATIONID` | `NUMBER` |  |  |  | 主站标识 |
| 9 | `SLAVESTATIONID` | `NUMBER` |  |  |  | 备站标识 |
| 10 | `NUMYC_A` | `NUMBER` |  |  |  | A 类遥测点数 |
| 11 | `NUMYC_B` | `NUMBER` |  |  |  | B 类遥测点数 |
| 12 | `NUMYC_C` | `NUMBER` |  |  |  | C 类遥测点数 |
| 13 | `NUMYX_SP` | `NUMBER` |  |  |  | 单点遥信点数 |
| 14 | `NUMYX_DP` | `NUMBER` |  |  |  | 双点遥信点数 |
| 15 | `NUMYX_EV` | `NUMBER` |  |  |  | 事项遥信点数 |
| 16 | `ISUSED` | `NUMBER` |  |  |  | 是否启用 |
| 17 | `PROTOCOLID` | `NUMBER` |  |  |  | 调度规约标识 |
| 18 | `IFFROMHT` | `NUMBER` |  |  |  | 是否来自后台 |
| 19 | `RES` | `VARCHAR2(255)` |  |  |  | 保留字段 |

### `CFGDIAODUSIG` — 对上调度转发信号点表

- **列数**：25　｜　**主键**：`ID`（约束名 `CFGDIAODUSIGID`）
- **用途备注**：按转发通道号（`DDNO`）与转发点序号（`DDSEQID`）排列的上送/下行转发信号映射表；`SIGTYPE` 区分 `1` 遥测、`2` 遥信、`3` 遥脉、`4` 遥控、`5` 遥设（`ARPSET`），支持缩放系数、偏移、死区与 SOE 转发开关。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号：记录标识，非空 |
| 2 | `SITEID` | `NUMBER` |  |  |  | 厂站标识 |
| 3 | `NODEALIAID` | `NUMBER` |  |  |  | 节点别名标识 |
| 4 | `DDSEQID` | `NUMBER` |  |  |  | 调度点序号 |
| 5 | `HTSEQID` | `NUMBER` |  |  |  | 后台点序号 |
| 6 | `SIGTYPE` | `NUMBER` |  |  |  | 信号类型（`1` 遥测、`2` 遥信、`3` 遥脉、`4` 遥控、`5` 遥设（`ARPSET`）） |
| 7 | `DDNO` | `NUMBER` |  |  |  | 调度编号 |
| 8 | `UNITID` | `NUMBER` |  |  |  | 装置标识 |
| 9 | `CHANNELID` | `NUMBER` |  |  |  | 通道号 |
| 10 | `CHANNELNAME` | `VARCHAR2(80)` |  |  |  | 通道名称 |
| 11 | `UNITNAME` | `VARCHAR2(80)` |  |  |  | 装置名称 |
| 12 | `VALIDFLAG` | `NUMBER` |  |  |  | 有效标志 |
| 13 | `SCALE` | `NUMBER` |  |  |  | 标度系数 |
| 14 | `MMSVARNAME` | `VARCHAR2(80)` |  |  |  | MMS 变量名 |
| 15 | `DDFUN` | `NUMBER` |  | `0` |  | 调度功能码，可空，缺省 0 |
| 16 | `DDINF` | `NUMBER` |  | `0` |  | 调度信息体：调度信息序号，可空，缺省 0 |
| 17 | `UNITLOGICID` | `NUMBER` |  |  |  | 逻辑装置标识 |
| 18 | `SIGSUBTYPE` | `NUMBER` |  |  |  | 信号子类型 |
| 19 | `CPUADR` | `NUMBER` |  |  |  | 处理器序号 |
| 20 | `YCPTORCT` | `NUMBER` |  |  |  | 遥测变比 |
| 21 | `YCOFF` | `NUMBER` |  |  |  | 遥测偏移 |
| 22 | `YCRANGE` | `NUMBER` |  |  |  | 遥测量程 |
| 23 | `YCSCOPE` | `NUMBER` |  |  |  | 遥测上送范围 |
| 24 | `YXSOETRANSFER` | `NUMBER` |  |  |  | 遥信是否转事件 |
| 25 | `LOCKSVG` | `NUMBER` |  | `0` |  | 闭锁无功补偿：是否闭锁无功，可空，缺省 0 |

### `CFGHOST` — 对上主机转发配置表

- **列数**：24　｜　**主键**：`ID`（约束名 `KEYHOSTID`）
- **用途备注**：前置/子站向后台监控主机或上级集控中心进行整机/主机级数据转发的通道参数表。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号：记录标识，非空 |
| 2 | `SITEID` | `NUMBER` |  |  |  | 厂站标识 |
| 3 | `NODEALIAID` | `NUMBER` |  |  |  | 节点别名标识 |
| 4 | `HOSTNO` | `NUMBER` |  |  |  | 主机编号 |
| 5 | `ISUSED` | `NUMBER` |  |  |  | 是否启用 |
| 6 | `PROTOCOLID` | `NUMBER` |  |  |  | 调度规约标识 |
| 7 | `MASTERSTATIONID` | `NUMBER` |  |  |  | 主站标识 |
| 8 | `SLAVESTATIONID` | `NUMBER` |  |  |  | 备站标识 |
| 9 | `DDNO` | `NUMBER` |  |  |  | 调度编号 |
| 10 | `MASTERPORTINSECTID` | `NUMBER` |  |  |  | 主端口板卡内序号 |
| 11 | `SLAVEPORTINSECTID` | `NUMBER` |  |  |  | 从端口序号：从端口板卡内序号 |
| 12 | `RES` | `VARCHAR2(255)` |  |  |  | 保留字段 |
| 13 | `NETPORTPARAM` | `VARCHAR2(255)` |  |  |  | 网络端口参数 |
| 14 | `FULLSCALE` | `NUMBER` |  | `0` |  | 满度：满码值，可空，缺省 0 |
| 15 | `FILTERYXSTATE` | `NUMBER` |  | `1` |  | 过滤遥信状态：遥信过滤状态，可空，缺省 1 |
| 16 | `FILTERYX` | `VARCHAR2(1530)` |  |  |  | 过滤遥信列表 |
| 17 | `CHECKYKLOCK` | `NUMBER` |  | `0` |  | 遥控闭锁校验：是否检查遥控闭锁，可空，缺省 0 |
| 18 | `NEWRES` | `VARCHAR2(256)` |  |  |  | 保留扩展 |
| 19 | `SECTID` | `NUMBER` |  | `0` |  | 区段编号：板卡标识，可空，缺省 0 |
| 20 | `RESINFO` | `VARCHAR2(480)` |  |  |  | 保留信息 |
| 21 | `HOSTPORTDESCRIPTION` | `VARCHAR2(480)` |  |  |  | 主机端口描述 |
| 22 | `HOSTUPTYPE` | `NUMBER` |  |  |  | 上送类型 |
| 23 | `HOSTUPSUBTYPE` | `NUMBER` |  |  |  | 上送子类型 |
| 24 | `UNITFORWARDINFOFILEID` | `NUMBER` |  |  |  | 装置转发信息文件标识 |

### `YCDDSCOPEMODEL` — 遥测调度满度/死区范围模板表

- **列数**：4　｜　**主键**：无（原库未建主键约束）
- **用途备注**：按遥测属性名预置的调度转发满度范围与死区参考模板。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  |  | 记录标识 |
| 2 | `YCPROPERTYNAME` | `VARCHAR2(80)` |  |  |  | 遥测属性名称 |
| 3 | `DDSCOPE` | `NUMBER` | 是 |  |  | 调度范围 |
| 4 | `TAGINFO` | `VARCHAR2(80)` |  |  |  | 附加标记 |

---

## 六、人机画面、图元与安全挂牌（11 张表）

### `PICFILEINFO` — 监控画面文件主表

- **列数**：8　｜　**主键**：`PICID`（约束名 `KEYPICFILEINFO`）
- **用途备注**：存放单线图与监控画面元数据及内容：`QTCONTENT` 存放 `arp3000` 画布矢量文档（由 `arp_studio` 编辑、`arp_client` 渲染），`PICCONTENT` 保留原 NS3000 二进制画面不覆盖。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `PICID` | `NUMBER` | 是 |  | PK | 画面标识：画面编号 |
| 2 | `PICFILENAME` | `VARCHAR2(80)` |  |  |  | 画面文件名（关联 `SIGNDATA.PICNAME`） |
| 3 | `PICVERSIONINFO` | `VARCHAR2(80)` |  |  |  | 画面版本说明 |
| 4 | `LASTSAVETIME` | `DATE` | 是 |  |  | 最后保存时间 |
| 5 | `PICCONTENT` | `BLOB` |  |  |  | NS3000 原生格式画面二进制内容（保留不改写） |
| 6 | `SITEID` | `NUMBER` |  |  |  | 厂站编号 |
| 7 | `PICTYPE` | `NUMBER` |  |  |  | 画面类型 |
| 8 | `QTCONTENT` | `BLOB` |  |  |  | arp3000 Qt 画布场景序列化内容（`arp_client` 与 `arp_studio` 读写此列） |

### `SCENEFILEINFO` — 画面导航目录与归属表

- **列数**：6　｜　**主键**：`PICID`（约束名 `SCENEFILEINFOID`）
- **用途备注**：与 `PICFILEINFO` 按 `PICID` 左连接，记录画面中文显示名（`PICNAME`）、所属厂站（`SITEID`）与画面类别。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `PICID` | `NUMBER` | 是 |  | PK | 画面标识：画面编号 |
| 2 | `PICNAME` | `VARCHAR2(256)` |  |  |  | 画面名称：画面显示名称（运行与导航优先取 `SCENEFILEINFO.PICNAME`） |
| 3 | `REMARK` | `VARCHAR2(256)` |  |  |  | 备注 |
| 4 | `FILEID` | `NUMBER` |  |  |  | 文件标识：文件编号 |
| 5 | `PICTYPE` | `NUMBER` |  |  |  | 画面类型 |
| 6 | `SITEID` | `NUMBER` | 是 | `-1` |  | 厂站编号 |

### `PICCONTROLINFO` — 画面控件图库资源表

- **列数**：10　｜　**主键**：`NID`（约束名 `KEYPICCONTROLINFO`）
- **用途备注**：存放开关与图元控件位图/图库二进制资源。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `NID` | `NUMBER` | 是 |  | PK | 控件图库记录编号 |
| 2 | `SWITCHLIB` | `BLOB` |  |  |  | 原系统开关控件库二进制数据 |
| 3 | `SWITCHIMG` | `BLOB` |  |  |  | 原系统开关控件位图资源 |
| 4 | `EXTSWITCHLIB` | `BLOB` |  |  |  | 原系统扩展开关控件库二进制数据 |
| 5 | `EXTSWITCHIMG` | `BLOB` |  |  |  | 原系统扩展开关控件位图资源 |
| 6 | `ELEMENTLIB` | `BLOB` |  |  |  | 原系统普通图元库二进制数据 |
| 7 | `ELEMENTIMG` | `BLOB` |  |  |  | 原系统普通图元位图资源 |
| 8 | `SWITCHQT` | `BLOB` |  |  |  | Qt 格式开关控件资源 |
| 9 | `EXTSWITCHQT` | `BLOB` |  |  |  | Qt 格式扩展开关控件资源 |
| 10 | `ELEMENTQT` | `BLOB` |  |  |  | Qt 格式普通图元资源 |

### `PICENGINEERINFO` — 画面工程备份信息表

- **列数**：5　｜　**主键**：`PICID`（约束名 `KEYPICENGINERRINFO`）
- **用途备注**：存放工程态画面版本与二进制备份。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `PICID` | `NUMBER` | 是 |  | PK | 画面标识：画面编号 |
| 2 | `PICFILENAME` | `VARCHAR2(80)` |  |  |  | 画面文件名（关联 `SIGNDATA.PICNAME`） |
| 3 | `PICVERSIONINFO` | `VARCHAR2(80)` |  |  |  | 画面版本说明 |
| 4 | `LASTSAVETIME` | `VARCHAR2(80)` |  |  |  | 最后保存时间 |
| 5 | `PICCONTENT` | `BLOB` |  |  |  | NS3000 原生格式画面二进制内容（保留不改写） |

### `SYMBOLFILEINFO` — 图元符号定义表

- **列数**：6　｜　**主键**：`GRAID`（约束名 `SYMBOLFILEINFOID`）
- **用途备注**：主接线图标准电力图元符号（断路器、刀闸、变压器、仪表、光字牌等）定义，主键 `GRAID`。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `GRAID` | `NUMBER` | 是 |  | PK | 图元标识 |
| 2 | `GRANAME` | `VARCHAR2(256)` |  |  |  | 图元名称 |
| 3 | `REMARK` | `VARCHAR2(256)` |  |  |  | 备注 |
| 4 | `FILEID` | `NUMBER` |  |  |  | 文件标识：文件编号 |
| 5 | `GRATYPE` | `NUMBER` |  |  |  | 图形类型：图元类型；内置目录中与 STDEQUIPTYPE.EQUIPTYPEID 对齐 |
| 6 | `GRPID` | `NUMBER` |  |  |  | 分组标识：所属符号组标识 |

### `SYMBOLGRPINFO` — 图元符号分组表

- **列数**：3　｜　**主键**：`GRPID`（约束名 `SYMBOLGRPINFOID`）
- **用途备注**：图元库分类分组目录（如一次设备、测量仪表、标识控件），主键 `GRPID`。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `GRPID` | `NUMBER` | 是 |  | PK | 符号组标识 |
| 2 | `GRPNAME` | `VARCHAR2(256)` |  |  |  | 组名称 |
| 3 | `REMARK` | `VARCHAR2(256)` |  |  |  | 备注 |

### `SYMBOLGRPPOLICYINFO` — 图元分组显示策略关联表

- **列数**：4　｜　**主键**：`ID`（约束名 `SYMBOLGRPPOLICYINFOID`）
- **用途备注**：关联图元分组（`GRPID`）与动态着色/状态策略（`POLID`），`REMARK` 存放策略编码。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号 |
| 2 | `GRPID` | `NUMBER` |  |  |  | 符号组标识 |
| 3 | `POLID` | `NUMBER` |  |  |  | 图元显示决策策略编号 |
| 4 | `REMARK` | `VARCHAR2(256)` |  |  |  | 备注 |

### `POLICYFILEINFO` — 图元动态决策策略表

- **列数**：6　｜　**主键**：`POLID`（约束名 `POLICYFILEINFOID`）
- **用途备注**：定义图元颜色、闪烁、背景随测点品质或状态变化的决策策略元数据（严禁挪作非图元用途）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `POLID` | `NUMBER` | 是 |  | PK | 图元显示决策策略编号 |
| 2 | `POLNAME` | `VARCHAR2(256)` |  |  |  | 图元策略名称 |
| 3 | `REMARK` | `VARCHAR2(256)` |  |  |  | 备注 |
| 4 | `FILEID` | `NUMBER` |  |  |  | 文件标识：文件编号 |
| 5 | `POLTYPE` | `NUMBER` |  |  |  | 图元策略主类型 |
| 6 | `POLSUBTYPE` | `NUMBER` |  |  |  | 图元策略子类型 |

### `CFGSIGNMODEL` — 安全标示牌模板表

- **列数**：18　｜　**主键**：无（原库未建主键约束）
- **用途备注**：运行挂牌模板定义（运行名 `SIGNMODEL`），规定牌名、图标、配色、闭锁性质（`BANTYPE`：禁合/禁分/禁操/警示）及作用范围（`BANOBJECT`：本设备/本间隔/全站）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `SIGNID` | `NUMBER` | 是 |  |  | 挂牌序号 |
| 2 | `SIGNNAME` | `VARCHAR2(80)` | 是 |  |  | 标示牌模板名称（如「禁止合闸 有人工作」「在此工作」） |
| 3 | `BANOBJECT` | `NUMBER` | 是 |  |  | 挂牌作用范围（本设备、所属间隔、全站） |
| 4 | `BANTYPE` | `NUMBER` | 是 |  |  | 挂牌闭锁类别（禁合、禁分、禁操、纯警示） |
| 5 | `ORGSIZEX` | `NUMBER` | 是 |  |  | 标示牌原始宽度（像素） |
| 6 | `ORGSIZEY` | `NUMBER` | 是 |  |  | 标示牌原始高度（像素） |
| 7 | `SHOWTYPE` | `NUMBER` | 是 |  |  | 标示牌显示样式类别 |
| 8 | `BMPIMAGE` | `BLOB` |  |  |  | 标示牌图标位图数据（BLOB） |
| 9 | `SIGNDES` | `VARCHAR2(80)` |  |  |  | 标示牌用途与闭锁说明文字 |
| 10 | `COLOR` | `NUMBER` |  |  |  | 标示牌前景色/文字颜色（RGB 整数） |
| 11 | `BACKCOLOR` | `NUMBER` |  |  |  | 标示牌背景填充色（RGB 整数） |
| 12 | `TEXTPOS` | `NUMBER` |  |  |  | 文字相对图标的排版位置 |
| 13 | `FONTPOINTSIZE` | `NUMBER` |  |  |  | 标示牌字号（磅） |
| 14 | `FONTWEIGHT` | `NUMBER` |  |  |  | 字体粗细权重 |
| 15 | `FONTORIENTATION` | `NUMBER` |  |  |  | 文字旋转角度/方向 |
| 16 | `FONTITALIC` | `NUMBER` |  |  |  | 是否斜体（`0` 否、`1` 是） |
| 17 | `FONTUNDERLINE` | `NUMBER` |  |  |  | 是否带下划线（`0` 否、`1` 是） |
| 18 | `FONTFACENAME` | `VARCHAR2(80)` |  |  |  | 字体族名称 |

### `SIGNDATA` — 画面当前挂牌位置表

- **列数**：12　｜　**主键**：`LOCALID`（约束名 `KEYDIGNDATA`）
- **用途备注**：当前在挂标示牌在具体接线图画面（`PICNAME`）上的几何坐标与文字样式，`arp_client` 据此绘制主接线图挂牌角标。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `LOCALID` | `NUMBER` | 是 |  | PK | 本地序号，非空 |
| 2 | `REMOTEID` | `NUMBER` |  |  |  | 远端序号，非空 |
| 3 | `SIGNINDEX` | `NUMBER` |  |  |  | 画面挂牌记录序号（关联 `HISSIGNDATA.ID`） |
| 4 | `PICNAME` | `VARCHAR2(80)` |  |  |  | 画面名称：画面显示名称（运行与导航优先取 `SCENEFILEINFO.PICNAME`） |
| 5 | `SIGNTYPE` | `NUMBER` |  |  |  | 标示牌模板编号（关联 `CFGSIGNMODEL`） |
| 6 | `POINTX` | `NUMBER` |  |  |  | 挂牌在接线图画布上的 X 坐标 |
| 7 | `POINTY` | `NUMBER` |  |  |  | 挂牌在接线图画布上的 Y 坐标 |
| 8 | `TEXTCOLOR` | `NUMBER` |  |  |  | 挂牌文字颜色 |
| 9 | `BACKCOLOR` | `NUMBER` |  |  |  | 标示牌背景填充色（RGB 整数） |
| 10 | `TEXTNAME` | `VARCHAR2(80)` |  |  |  | 挂牌显示文本名称 |
| 11 | `SHOWTEXT` | `NUMBER` |  |  |  | 是否在画面上显示标示牌文字（`0` 否、`1` 是） |
| 12 | `NOACTIVE` | `NUMBER` | 是 |  |  | 失活/隐藏标志（`0` 在挂生效、`1` 不激活） |

### `HISSIGNDATA` — 安全挂牌与摘牌全生命周期记录表

- **列数**：12　｜　**主键**：无（原库未建主键约束）
- **用途备注**：记录每一次挂牌与摘牌的设备、间隔、牌型、挂牌人、挂牌时间、摘牌人（`OVERPERSON`）与当前在挂标志（`SIGNONLINE = 1` 时由 `arp_wf` 实施硬闭锁）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  |  | 编号 |
| 2 | `MODELID` | `NUMBER` | 是 |  |  | 型号标识 |
| 3 | `EQUIPID` | `NUMBER` | 是 |  |  | 设备编号 |
| 4 | `POINTX` | `NUMBER` | 是 |  |  | 挂牌在接线图画布上的 X 坐标 |
| 5 | `POINTY` | `NUMBER` | 是 |  |  | 挂牌在接线图画布上的 Y 坐标 |
| 6 | `SIZEX` | `NUMBER` | 是 |  |  | 挂牌显示宽度 |
| 7 | `SIZEY` | `NUMBER` | 是 |  |  | 挂牌显示高度 |
| 8 | `CREATEPERSON` | `VARCHAR2(80)` |  |  |  | 挂牌或创建操作人姓名 |
| 9 | `CREATETIME` | `DATE` |  |  |  | 记录创建时间（挂牌时间或拟票创建时间） |
| 10 | `OVERPERSON` | `VARCHAR2(80)` |  |  |  | 摘牌操作人姓名（在挂期间为空，摘牌归档时回填） |
| 11 | `OVERTIME` | `DATE` |  |  |  | 结束时间 |
| 12 | `SIGNONLINE` | `NUMBER` | 是 |  |  | 在挂有效标志（`1` 当前在挂生效硬闭锁、`0` 已摘除历史记录） |

---

## 七、报表系统与 Web 归档（14 张表）

### `REPORTINFOU` — 报表定义主表（现行）

- **列数**：17　｜　**主键**：无（原库未建主键约束）
- **用途备注**：`arp_report` 现行读写的主报表元数据表，记录报表编号、名称、所属厂站、周期类型（日报/月报/年报）、数据起始行列、查询时段格坐标与打印设置。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `REPORTID` | `NUMBER` | 是 |  |  | 所属报表编号（关联 `REPORTINFOU.REPORTID` 或 `REPORTMODEL.REPORTID`） |
| 2 | `REPORTNAME` | `VARCHAR2(480)` |  |  |  | 报表或报表模板名称 |
| 3 | `REPORTTYPE` | `NUMBER` |  |  |  | 报表周期与类别（日报 `17`、月报、年报；`REPORTTYPE & 0xF0 == 64` 为事件类报表） |
| 4 | `BASEDATE` | `NUMBER` |  |  |  | 报表基准日期 |
| 5 | `OFFSETTIME` | `NUMBER` |  |  |  | 时间偏移量或统计区段跨度（日报小时/15分钟槽、月报天、年报月） |
| 6 | `SITEID` | `NUMBER` |  |  |  | 厂站编号 |
| 7 | `ROWDATA` | `NUMBER` |  |  |  | 数据区起始行号（从 0 起） |
| 8 | `COLDATA` | `NUMBER` |  |  |  | 数据区起始列号（从 0 起） |
| 9 | `ROWCAPTION` | `NUMBER` |  |  |  | 标题所在行号 |
| 10 | `COLCAPTION` | `NUMBER` |  |  |  | 标题所在列号 |
| 11 | `ROWQUERY` | `NUMBER` |  |  |  | 查询时段展示格行号 |
| 12 | `COLQUERY` | `NUMBER` |  |  |  | 查询时段展示格列号 |
| 13 | `ISQUERYSHOW` | `NUMBER` |  |  |  | 是否显示查询起止时段（`0` 否、`1` 是） |
| 14 | `ISAUTOPRINT` | `NUMBER` |  |  |  | 是否启用定时自动打印（`0` 否、`1` 是） |
| 15 | `PRINTTIME` | `FLOAT(126)` |  |  |  | 自动打印触发时刻 |
| 16 | `PRINTCOPIES` | `NUMBER` |  |  |  | 自动打印份数 |
| 17 | `REFRESHSEQCOL` | `NUMBER` |  |  |  | 动态刷新序号列号 |

### `REPORTINFO` — 旧版报表定义表（兼容）

- **列数**：17　｜　**主键**：无（原库未建主键约束）
- **用途备注**：NS3000 旧版报表属性表；`arp_report` 对仅存在于旧表的报表自动以只读兼容方式识别并标记「旧版」。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `REPORTID` | `NUMBER` | 是 |  |  | 所属报表编号（关联 `REPORTINFOU.REPORTID` 或 `REPORTMODEL.REPORTID`） |
| 2 | `REPORTNAME` | `VARCHAR2(80)` |  |  |  | 报表或报表模板名称 |
| 3 | `REPORTTYPE` | `NUMBER` |  |  |  | 报表周期与类别（日报 `17`、月报、年报；`REPORTTYPE & 0xF0 == 64` 为事件类报表） |
| 4 | `BASEDATE` | `FLOAT(126)` |  |  |  | 报表基准日期 |
| 5 | `OFFSETTIME` | `NUMBER` |  |  |  | 时间偏移量或统计区段跨度（日报小时/15分钟槽、月报天、年报月） |
| 6 | `SITEID` | `NUMBER` |  |  |  | 厂站编号 |
| 7 | `ROWDATA` | `NUMBER` |  |  |  | 数据区起始行号（从 0 起） |
| 8 | `COLDATA` | `NUMBER` |  |  |  | 数据区起始列号（从 0 起） |
| 9 | `ROWCAPTION` | `NUMBER` |  |  |  | 标题所在行号 |
| 10 | `COLCAPTION` | `NUMBER` |  |  |  | 标题所在列号 |
| 11 | `ROWQUERY` | `NUMBER` |  |  |  | 查询时段展示格行号 |
| 12 | `COLQUERY` | `NUMBER` |  |  |  | 查询时段展示格列号 |
| 13 | `ISQUERYSHOW` | `NUMBER` |  |  |  | 是否显示查询起止时段（`0` 否、`1` 是） |
| 14 | `ISAUTOPRINT` | `NUMBER` |  |  |  | 是否启用定时自动打印（`0` 否、`1` 是） |
| 15 | `PRINTTIME` | `FLOAT(126)` |  |  |  | 自动打印触发时刻 |
| 16 | `PRINTCOPIES` | `NUMBER` |  |  |  | 自动打印份数 |
| 17 | `REFRESHSEQCOL` | `NUMBER` |  |  |  | 动态刷新序号列号 |

### `REPORTINFO1` — 旧版报表补充定义表（兼容）

- **列数**：17　｜　**主键**：无（原库未建主键约束）
- **用途备注**：原系统导出的旧版报表扩展表（保留兼容）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `REPORTID` | `NUMBER(*,0)` | 是 |  |  | 所属报表编号（关联 `REPORTINFOU.REPORTID` 或 `REPORTMODEL.REPORTID`） |
| 2 | `REPORTNAME` | `VARCHAR2(80)` |  |  |  | 报表或报表模板名称 |
| 3 | `REPORTTYPE` | `NUMBER(*,0)` |  |  |  | 报表周期与类别（日报 `17`、月报、年报；`REPORTTYPE & 0xF0 == 64` 为事件类报表） |
| 4 | `BASEDATE` | `FLOAT(126)` |  |  |  | 报表基准日期 |
| 5 | `OFFSETTIME` | `NUMBER(*,0)` |  |  |  | 时间偏移量或统计区段跨度（日报小时/15分钟槽、月报天、年报月） |
| 6 | `SITEID` | `NUMBER(*,0)` |  |  |  | 厂站编号 |
| 7 | `ROWDATA` | `NUMBER(*,0)` |  |  |  | 数据区起始行号（从 0 起） |
| 8 | `COLDATA` | `NUMBER(*,0)` |  |  |  | 数据区起始列号（从 0 起） |
| 9 | `ROWCAPTION` | `NUMBER(*,0)` |  |  |  | 标题所在行号 |
| 10 | `COLCAPTION` | `NUMBER(*,0)` |  |  |  | 标题所在列号 |
| 11 | `ROWQUERY` | `NUMBER(*,0)` |  |  |  | 查询时段展示格行号 |
| 12 | `COLQUERY` | `NUMBER(*,0)` |  |  |  | 查询时段展示格列号 |
| 13 | `ISQUERYSHOW` | `NUMBER(*,0)` |  |  |  | 是否显示查询起止时段（`0` 否、`1` 是） |
| 14 | `ISAUTOPRINT` | `NUMBER(*,0)` |  |  |  | 是否启用定时自动打印（`0` 否、`1` 是） |
| 15 | `PRINTTIME` | `FLOAT(126)` |  |  |  | 自动打印触发时刻 |
| 16 | `PRINTCOPIES` | `NUMBER(*,0)` |  |  |  | 自动打印份数 |
| 17 | `REFRESHSEQCOL` | `NUMBER(*,0)` |  |  |  | 动态刷新序号列号 |

### `REPORTMODEL` — 报表模板参数表

- **列数**：17　｜　**主键**：`REPORTID`（约束名 `KEYREPORTID`）
- **用途备注**：存放库内自定义报表模板的名称、周期及新建报表缺省参数；对应工作簿版面以负编号 `-REPORTID` 存入 `REPORTFILEINFOU`。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `REPORTID` | `NUMBER` | 是 |  | PK | 所属报表编号（关联 `REPORTINFOU.REPORTID` 或 `REPORTMODEL.REPORTID`） |
| 2 | `REPORTNAME` | `VARCHAR2(80)` |  |  |  | 报表或报表模板名称 |
| 3 | `REPORTTYPE` | `NUMBER` |  |  |  | 报表周期与类别（日报 `17`、月报、年报；`REPORTTYPE & 0xF0 == 64` 为事件类报表） |
| 4 | `BASEDATE` | `DATE` |  |  |  | 报表基准日期 |
| 5 | `OFFSETTIME` | `NUMBER` |  |  |  | 时间偏移量或统计区段跨度（日报小时/15分钟槽、月报天、年报月） |
| 6 | `SITEID` | `NUMBER` |  |  |  | 厂站编号 |
| 7 | `ROWDATA` | `NUMBER` |  |  |  | 数据区起始行号（从 0 起） |
| 8 | `COLDATA` | `NUMBER` |  |  |  | 数据区起始列号（从 0 起） |
| 9 | `ROWCAPTION` | `NUMBER` |  |  |  | 标题所在行号 |
| 10 | `COLCAPTION` | `NUMBER` |  |  |  | 标题所在列号 |
| 11 | `ROWQUERY` | `NUMBER` |  |  |  | 查询时段展示格行号 |
| 12 | `COLQUERY` | `NUMBER` |  |  |  | 查询时段展示格列号 |
| 13 | `ISQUERYSHOW` | `NUMBER` |  |  |  | 是否显示查询起止时段（`0` 否、`1` 是） |
| 14 | `ISAUTOPRINT` | `NUMBER` |  |  |  | 是否启用定时自动打印（`0` 否、`1` 是） |
| 15 | `PRINTTIME` | `DATE` |  |  |  | 自动打印触发时刻 |
| 16 | `PRINTCOPIES` | `NUMBER` |  |  |  | 自动打印份数 |
| 17 | `REFRESHSEQCOL` | `NUMBER` |  |  |  | 动态刷新序号列号 |

### `CELLINFOU` — 报表单元格信号与统计绑定表（现行）

- **列数**：21　｜　**主键**：无（原库未建主键约束）
- **用途备注**：`arp_report` 现行单元格数据绑定表，按 `(REPORTID, ROW1, COL)` 记录关联的历史存储登记号（`LINKID` → `HTDAYSTORE.ID`）、统计码、偏移、合格限值与小数位数（`XIAOSHUWEI`）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `CELLID` | `NUMBER` | 是 |  |  | 单元格编号 |
| 2 | `REPORTID` | `NUMBER` |  |  |  | 所属报表编号（关联 `REPORTINFOU.REPORTID` 或 `REPORTMODEL.REPORTID`） |
| 3 | `COL` | `NUMBER` |  |  |  | 单元格列坐标（从 0 起） |
| 4 | `ROW1` | `NUMBER` |  |  |  | 单元格行坐标（从 0 起，规避 SQL 保留字命名为 `ROW1`） |
| 5 | `LINKID` | `NUMBER` |  |  |  | 日数据关联标识，非空 |
| 6 | `CELLTYPE` | `NUMBER` |  |  |  | 单元格类型（静态文字、历史统计信号、公式等） |
| 7 | `OFFSETTIME` | `NUMBER` |  |  |  | 时间偏移量或统计区段跨度（日报小时/15分钟槽、月报天、年报月） |
| 8 | `CELLVALUE` | `NUMBER` |  |  |  | 单元格配置值或静态文本 |
| 9 | `VALUETYPE` | `NUMBER` |  |  |  | 取值类型 |
| 10 | `BAYID` | `NUMBER` |  |  |  | 间隔编号 |
| 11 | `EQUIPID` | `NUMBER` |  |  |  | 设备编号 |
| 12 | `SIGNALID` | `NUMBER` |  |  |  | 信号标识 |
| 13 | `SIGTYPE` | `NUMBER` |  |  |  | 信号类型 |
| 14 | `BAYNAME` | `NVARCHAR2(80)` |  |  |  | 间隔名称 |
| 15 | `EQUIPNAME` | `NVARCHAR2(80)` |  |  |  | 设备名称 |
| 16 | `SIGNALNAME` | `NVARCHAR2(80)` |  |  |  | 信号名称 |
| 17 | `COMMENT1` | `NVARCHAR2(50)` |  |  |  | 单元格公式、附加统计表达式或说明（50 字上限；新版长公式存 `REPORTFILEINFOU.CONTENT`） |
| 18 | `UP` | `NUMBER` |  |  |  | 合格率/越限率统计上限 |
| 19 | `LOW` | `NUMBER` |  |  |  | 合格率/越限率统计下限 |
| 20 | `ADDID` | `NUMBER(32, 0)` |  |  |  | 附加偏移或辅助关联编号 |
| 21 | `XIAOSHUWEI` | `NUMBER` |  | `1` |  | 数值显示小数位数（缺省 2） |

### `CELLINFO` — 旧版报表单元格关联表（兼容）

- **列数**：20　｜　**主键**：无（原库未建主键约束）
- **用途备注**：旧版报表单元格信号与公式绑定表（无 `XIAOSHUWEI` 小数位列）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `CELLID` | `NUMBER` | 是 |  |  | 单元格编号 |
| 2 | `REPORTID` | `NUMBER` |  |  |  | 所属报表编号（关联 `REPORTINFOU.REPORTID` 或 `REPORTMODEL.REPORTID`） |
| 3 | `COL` | `NUMBER` |  |  |  | 单元格列坐标（从 0 起） |
| 4 | `ROW1` | `NUMBER` |  |  |  | 单元格行坐标（从 0 起，规避 SQL 保留字命名为 `ROW1`） |
| 5 | `LINKID` | `NUMBER` |  |  |  | 日数据关联标识，非空 |
| 6 | `CELLTYPE` | `NUMBER` |  |  |  | 单元格类型（静态文字、历史统计信号、公式等） |
| 7 | `OFFSETTIME` | `NUMBER` |  |  |  | 时间偏移量或统计区段跨度（日报小时/15分钟槽、月报天、年报月） |
| 8 | `CELLVALUE` | `NUMBER` |  |  |  | 单元格配置值或静态文本 |
| 9 | `VALUETYPE` | `NUMBER` |  |  |  | 取值类型 |
| 10 | `BAYID` | `NUMBER` |  |  |  | 间隔编号 |
| 11 | `EQUIPID` | `NUMBER` |  |  |  | 设备编号 |
| 12 | `SIGNALID` | `NUMBER` |  |  |  | 信号标识 |
| 13 | `SIGTYPE` | `NUMBER` |  |  |  | 信号类型 |
| 14 | `BAYNAME` | `NVARCHAR2(80)` |  |  |  | 间隔名称 |
| 15 | `EQUIPNAME` | `NVARCHAR2(80)` |  |  |  | 设备名称 |
| 16 | `SIGNALNAME` | `NVARCHAR2(80)` |  |  |  | 信号名称 |
| 17 | `COMMENT1` | `NVARCHAR2(50)` |  |  |  | 单元格公式、附加统计表达式或说明（50 字上限；新版长公式存 `REPORTFILEINFOU.CONTENT`） |
| 18 | `UP` | `NUMBER` |  |  |  | 合格率/越限率统计上限 |
| 19 | `LOW` | `NUMBER` |  |  |  | 合格率/越限率统计下限 |
| 20 | `ADDID` | `NUMBER(32, 0)` |  |  |  | 附加偏移或辅助关联编号 |

### `REPORTFILEINFOU` — 报表工作簿版面文件表（现行）

- **列数**：5　｜　**主键**：无（原库未建主键约束）
- **用途备注**：`CONTENT` 存放 UTF-8 JSON 工作簿（网格尺寸、列宽行高、合并单元格、字体对齐样式、任意长度公式与静态文本）；正 `ID` 对应 `REPORTINFOU.REPORTID`，负 `ID` 对应 `-REPORTMODEL.REPORTID` 模板版面。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  |  | 编号 |
| 2 | `FILENAME` | `VARCHAR2(600)` |  |  |  | 文件名称 |
| 3 | `VERSION` | `NUMBER` |  |  |  | 版本 |
| 4 | `CONTENT` | `BLOB` |  |  |  | 工作簿版面内容（`REPORTFILEINFOU` 存 UTF-8 JSON 网格/合并格/样式/长公式） |
| 5 | `LASTSAVETIME` | `DATE` |  |  |  | 最后保存时间 |

### `REPORTFILEINFO` — 旧版报表版面文件表（兼容）

- **列数**：5　｜　**主键**：`ID`（约束名 `KEYREPORTFILEINFO`）
- **用途备注**：旧版 F1J 报表二进制版面文件表。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号 |
| 2 | `FILENAME` | `VARCHAR2(100)` |  |  |  | 文件名称 |
| 3 | `VERSION` | `NUMBER` |  |  |  | 版本 |
| 4 | `CONTENT` | `BLOB` |  |  |  | 工作簿版面内容（`REPORTFILEINFOU` 存 UTF-8 JSON 网格/合并格/样式/长公式） |
| 5 | `LASTSAVETIME` | `DATE` |  |  |  | 最后保存时间 |

### `RPTTIMECELLU` — 报表时间轴单元格表（现行）

- **列数**：5　｜　**主键**：无（原库未建主键约束）
- **用途备注**：记录报表时间轴各格行列坐标与相对报表周期起点的时段偏移（`OFFSETTIME`：日报 `<100` 为整点小时、`>=100` 为 15 分钟槽；月报为日；年报为月）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `TIMECELLID` | `NUMBER` |  |  |  | 时间轴单元格编号 |
| 2 | `REPORTID` | `NUMBER` |  |  |  | 所属报表编号（关联 `REPORTINFOU.REPORTID` 或 `REPORTMODEL.REPORTID`） |
| 3 | `CELLROW` | `NUMBER` |  |  |  | 时间轴单元格行坐标（从 0 起） |
| 4 | `CELLCOL` | `NUMBER` |  |  |  | 时间轴单元格列坐标（从 0 起） |
| 5 | `OFFSETTIME` | `NUMBER` |  |  |  | 时间偏移量或统计区段跨度（日报小时/15分钟槽、月报天、年报月） |

### `RPTTIMECELL` — 旧版报表时间轴单元格表（兼容）

- **列数**：5　｜　**主键**：无（原库未建主键约束）
- **用途备注**：旧版报表时间格坐标与时段偏移表。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `TIMECELLID` | `NUMBER` |  |  |  | 时间轴单元格编号 |
| 2 | `REPORTID` | `NUMBER` |  |  |  | 所属报表编号（关联 `REPORTINFOU.REPORTID` 或 `REPORTMODEL.REPORTID`） |
| 3 | `CELLROW` | `NUMBER` |  |  |  | 时间轴单元格行坐标（从 0 起） |
| 4 | `CELLCOL` | `NUMBER` |  |  |  | 时间轴单元格列坐标（从 0 起） |
| 5 | `OFFSETTIME` | `NUMBER` |  |  |  | 时间偏移量或统计区段跨度（日报小时/15分钟槽、月报天、年报月） |

### `RULEINFOU` — 事件报表过滤规则表（现行）

- **列数**：5　｜　**主键**：无（原库未建主键约束）
- **用途备注**：事件类报表（`REPORTTYPE & 0xF0 == 64`）的 SQL 与视图过滤条件表。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `RULEID` | `NUMBER` | 是 |  |  | 规则编号 |
| 2 | `REPORTID` | `NUMBER` |  |  |  | 所属报表编号（关联 `REPORTINFOU.REPORTID` 或 `REPORTMODEL.REPORTID`） |
| 3 | `SQLRULE` | `NVARCHAR2(80)` |  |  |  | 事件报表 SQL 过滤条件 |
| 4 | `VIEWRULE` | `NVARCHAR2(80)` |  |  |  | 事件报表界面展示过滤规则描述 |
| 5 | `LOGIC` | `NUMBER` |  |  |  | 多条过滤规则间的逻辑组合关系（与/或） |

### `RULEINFO` — 旧版事件报表过滤规则表（兼容）

- **列数**：5　｜　**主键**：无（原库未建主键约束）
- **用途备注**：旧版事件类报表的过滤条件表。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `RULEID` | `NUMBER` | 是 |  |  | 规则编号 |
| 2 | `REPORTID` | `NUMBER` |  |  |  | 所属报表编号（关联 `REPORTINFOU.REPORTID` 或 `REPORTMODEL.REPORTID`） |
| 3 | `SQLRULE` | `NVARCHAR2(80)` |  |  |  | 事件报表 SQL 过滤条件 |
| 4 | `VIEWRULE` | `NVARCHAR2(80)` |  |  |  | 事件报表界面展示过滤规则描述 |
| 5 | `LOGIC` | `NUMBER` |  |  |  | 多条过滤规则间的逻辑组合关系（与/或） |

### `WEBREPORT` — 报表运行结果 HTML 存档表

- **列数**：8　｜　**主键**：`ID`（约束名 `WEBREPORT_PK11154570911093`）
- **用途备注**：值班员在 `arp_client` 报表窗口点击「存档」生成的历史运行快照，保存统计起止时间、存档时刻、缺数格计数（`ERRCODE`）及完整 UTF-8 HTML 结果（`WEBFILE`）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号 |
| 2 | `REPORTID` | `NUMBER` |  |  |  | 所属报表编号（关联 `REPORTINFOU.REPORTID` 或 `REPORTMODEL.REPORTID`） |
| 3 | `DATE_OPER` | `DATE` |  |  |  | 报表结果存档操作时间 |
| 4 | `DATE_BEGIN` | `DATE` |  |  |  | 存档报表统计周期起始时间 |
| 5 | `DATE_END` | `DATE` |  |  |  | 存档报表统计周期结束时间 |
| 6 | `ERRCODE` | `NUMBER` |  |  |  | 缺数单元格计数（`0` 表示数据完整） |
| 7 | `WEBCREATED` | `NUMBER` |  |  |  | HTML 归档文件是否已生成（`1` 已生成） |
| 8 | `WEBFILE` | `BLOB` |  |  |  | 报表运行结果归档 HTML 内容（UTF-8 BLOB） |

### `WEBDATA` — Web 发布静态资源数据表

- **列数**：5　｜　**主键**：`ID`（约束名 `WEBDATA_PK11154570900187`）
- **用途备注**：存放 Web 浏览发布所需的辅助二进制数据文件。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号 |
| 2 | `FILENAME` | `VARCHAR2(50)` |  |  |  | 文件名称 |
| 3 | `DATA` | `BLOB` |  |  |  | Web 二进制资源内容 |
| 4 | `DATANUM` | `NUMBER` |  |  |  | Web 数据条目编号或字节计数 |
| 5 | `FILETYPE` | `NUMBER` |  |  |  | 文件用途类别（`7` 画布组合图元模板、`21` AGVC 加密策略包、`22` AGVC 冷启动运行态快照、`23` AGVC 日运行快照） |

---

## 八、用户权限与登录审计（4 张表）

### `CFGSYSUSER` — 系统用户表

- **列数**：14　｜　**主键**：`PERSONID`（约束名 `CFGSYSUSERID`）
- **用途备注**：组态工具、维护工具与监控客户端共用的用户账户表（操作人、监护人、值长、系统维护员），密码哈希存于 `PASSWORD`，绝不预置明文默认口令。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `PERSONID` | `NUMBER` | 是 |  | PK | 人员编号 |
| 2 | `PERSONNAME` | `VARCHAR2(80)` | 是 |  |  | 人员名称 |
| 3 | `USERGROUPID` | `NUMBER` | 是 |  |  | 用户组编号 |
| 4 | `USERAUTHORITY` | `NUMBER` | 是 |  |  | 用户权限 |
| 5 | `PASSWORD` | `VARCHAR2(80)` |  |  |  | 原系统按明文保存，源码不写口令值 |
| 6 | `EMPLOYEE` | `VARCHAR2(80)` |  |  |  | 工号 |
| 7 | `USERROLEID` | `NUMBER` |  | `0` |  | 用户角色 |
| 8 | `WFAUTHORITY` | `NUMBER` |  | `0` |  | 五防权限 |
| 9 | `ALLOWOPER` | `NUMBER` |  | `1` |  | 允许操作 |
| 10 | `ALLOWMON` | `NUMBER` |  | `1` |  | 允许监视 |
| 11 | `MONITORAUTHORITYBASE` | `NUMBER` | 是 | `-1` |  | 监视权限基值 |
| 12 | `WFAUTHORITYBASE` | `NUMBER` | 是 | `-1` |  | 五防权限基值 |
| 13 | `WFAUTHORITYEXPAND` | `NUMBER` | 是 | `-1` |  | 五防权限扩展 |
| 14 | `MONITORAUTHORITYEXPAND` | `NUMBER` | 是 | `-1` |  | 监视权限扩展 |

### `CFGSYSUSERGROUP` — 系统用户组（角色）表

- **列数**：13　｜　**主键**：`ID`（约束名 `CFGSYSUSERGROUPID`）
- **用途备注**：定义运行值班、监护、值长、系统维护等用户角色组及各项操作权限位。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号 |
| 2 | `USERGROUPNAME` | `VARCHAR2(200)` |  |  |  | 用户组名称 |
| 3 | `USERGROUPAUTHORITY` | `NUMBER` |  | `0` |  | 用户组权限 |
| 4 | `SAMEAUTHORITY` | `NUMBER` |  | `0` |  | 相同权限 |
| 5 | `SUPERUSERGROUP` | `NUMBER` |  | `0` |  | 超级用户组 |
| 6 | `USERROLEID` | `NUMBER` |  | `0` |  | 用户角色 |
| 7 | `WFAUTHORITY` | `NUMBER` |  | `0` |  | 五防权限 |
| 8 | `ALLOWOPER` | `NUMBER` |  | `1` |  | 允许操作 |
| 9 | `ALLOWMON` | `NUMBER` |  | `1` |  | 允许监视 |
| 10 | `MONITORAUTHORITYBASE` | `NUMBER` | 是 | `-1` |  | 监视权限基值 |
| 11 | `WFAUTHORITYBASE` | `NUMBER` | 是 | `-1` |  | 五防权限基值 |
| 12 | `WFAUTHORITYEXPAND` | `NUMBER` | 是 | `-1` |  | 五防权限扩展 |
| 13 | `MONITORAUTHORITYEXPAND` | `NUMBER` | 是 | `-1` |  | 监视权限扩展 |

### `STDUSERGROUPAUTHORITY` — 标准角色权限字典表

- **列数**：3　｜　**主键**：`USERGROUPID`（约束名 `STDUSERGROUPA_PK11154570736468`）
- **用途备注**：用户组权限项编码与权限说明字典。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `USERGROUPID` | `NUMBER` | 是 |  | PK | 用户组编号 |
| 2 | `USERGROUPNAME` | `VARCHAR2(80)` | 是 |  |  | 用户组名称 |
| 3 | `GROUPAUTHORITY` | `NUMBER` |  |  |  | 组权限 |

### `USERLOGINFO` — 用户登录状态表

- **列数**：5　｜　**主键**：无（原库未建主键约束）
- **用途备注**：记录用户会话登录/注销时间与状态信息。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `LOGID` | `NUMBER` | 是 |  |  | 用户登录日志编号 |
| 2 | `USERID` | `NUMBER` | 是 |  |  | 登录用户编号（关联 `CFGSYSUSER.PERSONID`） |
| 3 | `USERNAME` | `VARCHAR2(50)` |  |  |  | 用户名 |
| 4 | `LOGTIME` | `DATE` | 是 |  |  | 登录或注销发生时间 |
| 5 | `LOGSTATUS` | `NUMBER` | 是 |  |  | 登录状态或动作类别（登录/注销/鉴权失败） |

---

## 九、告警事件与运行历史日志（17 张表）

### `HTLOCALID` — 历史事件日志本地发号器表

- **列数**：13　｜　**主键**：无（原库未建主键约束）
- **用途备注**：保存各类历史告警/操作/VQC 日志的当前递增本地流水号（如 `COSID`、`SOEID`、`YKID`、`VQCID` 等）；各模块按单列原子递增更新，互不覆盖。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `FAULTCURVEID` | `NUMBER` | 是 |  |  | 故障曲线序号 |
| 2 | `OVERLIMITID` | `NUMBER` |  |  |  | 越限序号 |
| 3 | `SOEID` | `NUMBER` |  |  |  | 事件序号 |
| 4 | `RELAYSOEID` | `NUMBER` |  |  |  | 保护事件序号 |
| 5 | `SELFCHECKID` | `NUMBER` |  |  |  | 自检序号 |
| 6 | `OPERATIONID` | `NUMBER` |  |  |  | 操作序号 |
| 7 | `RELAYSETTINGID` | `NUMBER` |  |  |  | 定值序号 |
| 8 | `EQUIPCHECKID` | `NUMBER` |  |  |  | 检修序号 |
| 9 | `SYSERRORID` | `NUMBER` |  |  |  | 系统错误序号 |
| 10 | `FAULTREMID` | `NUMBER` |  |  |  | 录波序号 |
| 11 | `COSID` | `NUMBER` |  |  |  | 变位序号 |
| 12 | `VQCID` | `NUMBER` | 是 |  |  | 电压无功序号 |
| 13 | `SIGNID` | `NUMBER` |  |  |  | 挂牌序号 |

### `HTCOSLOG` — 遥信变位（COS）历史告警表

- **列数**：16　｜　**主键**：`LOCALID, REMOTEID`（约束名 `HTCOSLOG_PRIMARYKEY`）
- **用途备注**：SCADA 检出的遥信状态变位告警及人工确认状态（`FLAGACK`、`ACKPERSON`）。四套方言均建有 `IDX_HTCOSLOG_UNACK_YX` 与 `IDX_HTCOSLOG_UNACK_LOCAL` 二级索引支撑百万行级毫秒确认与未确认回溯。
- **二级索引**：`IDX_HTCOSLOG_UNACK_YX`（未确认遥信变位按 `YXID, REMOTEID` 检索确认）、`IDX_HTCOSLOG_UNACK_LOCAL`（未确认遥信变位按 `LOCALID DESC` 同步与回溯）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `LOCALID` | `NUMBER` | 是 |  | PK | 本地序号，非空 |
| 2 | `REMOTEID` | `NUMBER` | 是 |  | PK | 远端序号，非空 |
| 3 | `SITENAME` | `VARCHAR2(200)` |  |  |  | 厂站名称 |
| 4 | `BAYNAME` | `VARCHAR2(200)` |  |  |  | 间隔名称 |
| 5 | `EQUIPNAME` | `VARCHAR2(200)` |  |  |  | 设备名称 |
| 6 | `YXID` | `NUMBER` |  |  |  | 遥信标识 |
| 7 | `YXNAME` | `VARCHAR2(200)` |  |  |  | 遥信名称 |
| 8 | `OLDVALUE` | `NUMBER` |  |  |  | 旧值 |
| 9 | `NEWVALUE` | `NUMBER` |  |  |  | 新值 |
| 10 | `STARTTIME` | `DATE` |  |  |  | 起始时间 |
| 11 | `BAYID` | `NUMBER` |  |  |  | 间隔标识 |
| 12 | `EQUIPID` | `NUMBER` |  |  |  | 设备标识 |
| 13 | `MSEC` | `NUMBER` | 是 |  |  | 毫秒 |
| 14 | `SITEID` | `NUMBER` | 是 |  |  | 厂站标识 |
| 15 | `FLAGACK` | `NUMBER` | 是 |  |  | 确认标志（`0` 未确认、`1` 已确认（建有二级索引加速未确认告警查询与确认）） |
| 16 | `ACKPERSON` | `VARCHAR2(80)` |  |  |  | 确认人 |

### `HTSOELOG` — 事件顺序记录（SOE）历史表

- **列数**：18　｜　**主键**：`LOCALID, REMOTEID`（约束名 `HTSOELOG_PRIMARYKEY`）
- **用途备注**：间隔层装置上送的带毫秒级硬件时标遥信变位事件日志。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `LOCALID` | `NUMBER` | 是 |  | PK | 本地序号，非空 |
| 2 | `REMOTEID` | `NUMBER` |  |  | PK | 远端序号，非空 |
| 3 | `SITENAME` | `VARCHAR2(200)` |  |  |  | 厂站名称 |
| 4 | `BAYNAME` | `VARCHAR2(200)` |  |  |  | 间隔名称 |
| 5 | `EQUIPNAME` | `VARCHAR2(200)` |  |  |  | 设备名称 |
| 6 | `YXID` | `NUMBER` |  |  |  | 遥信标识 |
| 7 | `YXNAME` | `VARCHAR2(200)` |  |  |  | 遥信名称 |
| 8 | `VALUETYPE` | `NUMBER` |  |  |  | 取值类型 |
| 9 | `EVENTNAME` | `VARCHAR2(200)` |  |  |  | 事件名称 |
| 10 | `STARTTIME` | `DATE` |  |  |  | 起始时间 |
| 11 | `STARTMS` | `NUMBER` |  |  |  | 起始毫秒 |
| 12 | `FLAGACK` | `NUMBER` |  |  |  | 确认标志 |
| 13 | `SITEID` | `NUMBER` |  |  |  | 厂站标识 |
| 14 | `BAYID` | `NUMBER` |  |  |  | 间隔标识 |
| 15 | `EQUIPID` | `NUMBER` |  |  |  | 设备标识 |
| 16 | `PICTUREPOP` | `VARCHAR2(200)` |  |  |  | 推画面名 |
| 17 | `TIMEIN` | `DATE` |  |  |  | 入库时间 |
| 18 | `ACKPERSON` | `VARCHAR2(80)` |  |  |  | 确认人 |

### `HTBREAKLIMITLOG` — 遥测越限告警历史表

- **列数**：22　｜　**主键**：`LOCALID, REMOTEID`（约束名 `HTBREAKLIMITLOG_PRIMARYKEY`）
- **用途备注**：遥测越上限/上上限/下限/下下限及复归事件、极值与确认记录。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `LOCALID` | `NUMBER` | 是 |  | PK | 本地序号，非空 |
| 2 | `REMOTEID` | `NUMBER` |  |  | PK | 远端序号，非空 |
| 3 | `SITENAME` | `VARCHAR2(50)` |  |  |  | 厂站名称 |
| 4 | `BAYNAME` | `VARCHAR2(50)` |  |  |  | 间隔名称 |
| 5 | `EQUIPNAME` | `VARCHAR2(50)` |  |  |  | 设备名称 |
| 6 | `SIGTYPE` | `NUMBER` |  |  |  | 信号类型 |
| 7 | `SIGNALID` | `NUMBER` |  |  |  | 信号标识 |
| 8 | `SIGNALNAME` | `VARCHAR2(50)` |  |  |  | 信号名称 |
| 9 | `BREAKLIMITTYPE` | `NUMBER` |  |  |  | 越限类型 |
| 10 | `EVENTNAME` | `VARCHAR2(80)` |  |  |  | 事件名称 |
| 11 | `STARTTIME` | `DATE` |  |  |  | 起始时间 |
| 12 | `ENDTIME` | `DATE` |  |  |  | 结束时间 |
| 13 | `LIMITVALUE` | `NUMBER` |  |  |  | 限值 |
| 14 | `BREAKVALUE` | `NUMBER` |  |  |  | 越限值 |
| 15 | `RECOVERD` | `NUMBER` |  |  |  | 是否已恢复 |
| 16 | `FLAGACK` | `NUMBER` |  |  |  | 确认标志 |
| 17 | `SITEID` | `NUMBER` |  |  |  | 厂站标识 |
| 18 | `BAYID` | `NUMBER` |  |  |  | 间隔标识 |
| 19 | `EQUIPID` | `NUMBER` |  |  |  | 设备标识 |
| 20 | `PICTUREPOP` | `VARCHAR2(50)` |  |  |  | 推画面名 |
| 21 | `RECOVERVALUE` | `NUMBER` |  |  |  | 恢复值 |
| 22 | `ACKPERSON` | `VARCHAR2(80)` |  |  |  | 确认人 |

### `HTRLYSOELOG` — 继电保护动作事件历史表

- **列数**：25　｜　**主键**：`LOCALID, REMOTEID`（约束名 `HTRLYSOELOG_PRIMARYKEY`）
- **用途备注**：保护装置动作/告警事件及关联故障测距、动作元件参数日志。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `LOCALID` | `NUMBER` | 是 |  | PK | 本地序号，非空 |
| 2 | `REMOTEID` | `NUMBER` |  |  | PK | 远端序号，非空 |
| 3 | `SITENAME` | `VARCHAR2(50)` |  |  |  | 厂站名称 |
| 4 | `BAYNAME` | `VARCHAR2(50)` |  |  |  | 间隔名称 |
| 5 | `EQUIPNAME` | `VARCHAR2(50)` |  |  |  | 设备名称 |
| 6 | `UNITID` | `NUMBER` |  |  |  | 装置标识 |
| 7 | `UNITNAME` | `VARCHAR2(50)` |  |  |  | 装置名称 |
| 8 | `UNITMODELID` | `NUMBER` |  |  |  | 装置型号标识 |
| 9 | `UNITMODELNAME` | `VARCHAR2(50)` |  |  |  | 装置型号名称 |
| 10 | `EVENTPOINTID` | `NUMBER` |  |  |  | 事件点标识 |
| 11 | `EVENTNAME` | `VARCHAR2(50)` |  |  |  | 事件名称 |
| 12 | `FAULTID` | `NUMBER` |  |  |  | 故障量标识 |
| 13 | `FAULTNAME` | `VARCHAR2(50)` |  |  |  | 故障量名称 |
| 14 | `FAULTVALUE` | `NUMBER` |  |  |  | 故障量值 |
| 15 | `MEASURE` | `VARCHAR2(100)` |  |  |  | 测量描述 |
| 16 | `STARTTIME` | `DATE` |  |  |  | 起始时间 |
| 17 | `STARTMS` | `NUMBER` |  |  |  | 起始毫秒 |
| 18 | `DOSUM` | `NUMBER` |  |  |  | 动作次数 |
| 19 | `FLAGACK` | `NUMBER` |  |  |  | 确认标志 |
| 20 | `FRONTERALIAID` | `NUMBER` |  |  |  | 前置别名标识 |
| 21 | `EVENTSEQID` | `NUMBER` |  |  |  | 事件顺序号 |
| 22 | `EVENTKIND` | `NUMBER` |  |  |  | 事件类别 |
| 23 | `FAN` | `NUMBER` |  |  |  | 故障序号 |
| 24 | `RETTIME` | `NUMBER` |  |  |  | 相对时间 |
| 25 | `ACKPERSON` | `VARCHAR2(80)` |  |  |  | 确认人 |

### `HTRLYSELFCHECKLOG` — 保护装置自检异常历史表

- **列数**：17　｜　**主键**：`LOCALID, REMOTEID`（约束名 `HTRLYSELFCHECKLOG_PRIMARYKEY`）
- **用途备注**：保护及测控装置硬件/软件自检告警与恢复日志。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `LOCALID` | `NUMBER` | 是 |  | PK | 本地序号，非空 |
| 2 | `REMOTEID` | `NUMBER` |  |  | PK | 远端序号，非空 |
| 3 | `SITENAME` | `VARCHAR2(50)` |  |  |  | 厂站名称 |
| 4 | `BAYNAME` | `VARCHAR2(50)` |  |  |  | 间隔名称 |
| 5 | `EQUIPNAME` | `VARCHAR2(50)` |  |  |  | 设备名称 |
| 6 | `EVENTPOINTSID` | `NUMBER` |  |  |  | 事件点标识 |
| 7 | `UNITID` | `NUMBER` |  |  |  | 装置标识 |
| 8 | `UNITNAME` | `VARCHAR2(50)` |  |  |  | 装置名称 |
| 9 | `UNITMODELID` | `NUMBER` |  |  |  | 装置型号标识 |
| 10 | `UNITMODELNAME` | `VARCHAR2(50)` |  |  |  | 装置型号名称 |
| 11 | `CHECKPOINTID` | `NUMBER` |  |  |  | 自检点标识 |
| 12 | `CHECKNAME` | `VARCHAR2(50)` |  |  |  | 自检名称 |
| 13 | `STARTTIME` | `DATE` |  |  |  | 起始时间 |
| 14 | `STARTMS` | `NUMBER` |  |  |  | 起始毫秒 |
| 15 | `FLAGACK` | `NUMBER` |  |  |  | 确认标志 |
| 16 | `FRONTERALIAID` | `NUMBER` |  |  |  | 前置别名标识 |
| 17 | `ACKPERSON` | `VARCHAR2(80)` |  |  |  | 确认人 |

### `HTOPERATIONLOG` — 遥控/遥调/置数/挂牌操作审计日志表

- **列数**：18　｜　**主键**：`LOCALID, REMOTEID`（约束名 `HTOPERATIONLOG_PRIMARYKEY`）
- **用途备注**：全站控制与运行操作权威审计表：记录遥控、遥调、遥设（`CTRLTYPE 200..207`）、人工置数/封锁（`101..103`）、五防校验结论、操作人、监护人、关联操作票号与执行结果报文。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `LOCALID` | `NUMBER` | 是 |  | PK | 本地序号，非空 |
| 2 | `REMOTEID` | `NUMBER` |  |  | PK | 远端序号，非空 |
| 3 | `SITENAME` | `VARCHAR2(300)` |  |  |  | 厂站名称 |
| 4 | `BAYNAME` | `VARCHAR2(300)` |  |  |  | 间隔名称 |
| 5 | `EQUIPNAME` | `VARCHAR2(300)` |  |  |  | 设备名称 |
| 6 | `CTRLSIGID` | `NUMBER` |  |  |  | 控制信号标识 |
| 7 | `CTRLSIGNAME` | `VARCHAR2(300)` |  |  |  | 控制信号名称 |
| 8 | `ORIGSTATION` | `VARCHAR2(300)` |  |  |  | 发令来源 |
| 9 | `CTRLTYPE` | `NUMBER` |  |  |  | 控制类型（`0..7` 遥控、`101..103` 人工置数/封锁、`200..207` 遥设（`ARPSET`）） |
| 10 | `OPERTYPE` | `NUMBER` |  |  |  | 操作类型 |
| 11 | `OPERVALUE` | `NUMBER` |  |  |  | 操作值 |
| 12 | `STARTTIME` | `DATE` |  |  |  | 起始时间 |
| 13 | `OPERATORNAME` | `VARCHAR2(300)` |  |  |  | 操作人 |
| 14 | `SUPERVISORNAME` | `VARCHAR2(300)` |  |  |  | 监护人 |
| 15 | `OPERATIONMSG` | `VARCHAR2(300)` |  |  |  | 操作信息 |
| 16 | `OPERATIONRESULT` | `VARCHAR2(300)` |  |  |  | 操作结果 |
| 17 | `FLAGACK` | `NUMBER` |  |  |  | 确认标志 |
| 18 | `ACKPERSON` | `VARCHAR2(80)` |  |  |  | 确认人 |

### `SYSERRORINFO` — 系统平台异常与通信工况告警表

- **列数**：11　｜　**主键**：`LOCALID, REMOTEID`（约束名 `SYSERRORINFO_PRIMARYKEY`）
- **用途备注**：节点离线、双网切换、进程异常、配置校验告警等系统级故障日志。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `LOCALID` | `NUMBER` | 是 |  | PK | 本地序号，非空 |
| 2 | `REMOTEID` | `NUMBER` |  |  | PK | 远端序号，非空 |
| 3 | `SITENAME` | `VARCHAR2(50)` |  |  |  | 厂站名称 |
| 4 | `SOURCENAME` | `VARCHAR2(50)` |  |  |  | 来源名称 |
| 5 | `ERRORINFO` | `VARCHAR2(2048)` |  |  |  | 错误信息 |
| 6 | `STARTTIME` | `DATE` |  |  |  | 起始时间 |
| 7 | `FLAGACK` | `NUMBER` |  |  |  | 确认标志 |
| 8 | `ERROBJID` | `NUMBER` |  |  |  | 错误对象标识 |
| 9 | `ERRSTATE` | `NUMBER` |  |  |  | 错误状态 |
| 10 | `ERRTYPE` | `NUMBER` |  |  |  | 错误类型 |
| 11 | `ACKPERSON` | `VARCHAR2(80)` |  |  |  | 确认人 |

### `SERVEREXITLOG` — 核心服务进程退出日志表

- **列数**：2　｜　**主键**：无（原库未建主键约束）
- **用途备注**：记录后台服务进程退出名称与时间戳。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  |  | 记录标识 |
| 2 | `EXITDATE` | `DATE` |  |  |  | 退出时间 |

### `HTEQUIPCHECKLOG` — 一次设备巡检/检修记录日志表

- **列数**：11　｜　**主键**：`LOCALID, REMOTEID`（约束名 `HTEQUIPCHECKLOG_PRIMARYKEY`）
- **用途备注**：一次设备运行时间告警与检修维护历史记录。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `LOCALID` | `NUMBER` | 是 |  | PK | 本地序号，非空 |
| 2 | `REMOTEID` | `NUMBER` |  |  | PK | 远端序号，非空 |
| 3 | `SITENAME` | `VARCHAR2(50)` |  |  |  | 厂站名称 |
| 4 | `BAYNAME` | `VARCHAR2(50)` |  |  |  | 间隔名称 |
| 5 | `EQUIPNAME` | `VARCHAR2(50)` |  |  |  | 设备名称 |
| 6 | `CHECKCONTENT` | `VARCHAR2(80)` |  |  |  | 检修内容 |
| 7 | `STARTTIME` | `DATE` |  |  |  | 起始时间 |
| 8 | `ENDTIME` | `DATE` |  |  |  | 结束时间 |
| 9 | `PERSONNAME` | `VARCHAR2(50)` |  |  |  | 人员姓名 |
| 10 | `CHECKEND` | `NUMBER` |  |  |  | 检修是否结束 |
| 11 | `UNITNAME` | `VARCHAR2(50)` |  |  |  | 装置名称 |

### `HTFAULTCURVELOG` — 故障波形曲线摘要日志表

- **列数**：12　｜　**主键**：`LOCALID, REMOTEID`（约束名 `HTFAULTCURVELOG_PRIMARYKEY`）
- **用途备注**：故障时刻快速采样曲线索引与触发记录。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `LOCALID` | `NUMBER` | 是 |  | PK | 本地序号，非空 |
| 2 | `REMOTEID` | `NUMBER` |  |  | PK | 远端序号，非空 |
| 3 | `SITENAME` | `VARCHAR2(50)` |  |  |  | 厂站名称 |
| 4 | `BAYNAME` | `VARCHAR2(50)` |  |  |  | 间隔名称 |
| 5 | `EQUIPNAME` | `VARCHAR2(50)` |  |  |  | 设备名称 |
| 6 | `UNITID` | `NUMBER` |  |  |  | 装置标识 |
| 7 | `UNITNAME` | `VARCHAR2(50)` |  |  |  | 装置名称 |
| 8 | `STARTTIME` | `DATE` |  |  |  | 起始时间 |
| 9 | `STARTMS` | `NUMBER` |  |  |  | 起始毫秒 |
| 10 | `PERIOD` | `NUMBER` |  |  |  | 采样周期 |
| 11 | `FAULTMSG` | `VARCHAR2(50)` |  |  |  | 故障简述 |
| 12 | `DATA` | `BLOB` |  |  |  | Web 二进制资源内容 |

### `HTFAULTREMLOG` — 事故追忆（PDR）触发日志表

- **列数**：16　｜　**主键**：`LOCALID, REMOTEID`（约束名 `HTFAULTREMLOG_PRIMARYKEY`）
- **用途备注**：全站事故总触发前后的多断面遥测追忆索引记录（采样参数由 `SYSINFOTABLE.FAULTREMCFG` 配置）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  |  | 记录标识 |
| 2 | `NAME` | `VARCHAR2(50)` |  |  |  | 名称 |
| 3 | `SITEID` | `NUMBER` |  |  |  | 厂站标识 |
| 4 | `LOCALID` | `NUMBER` |  |  | PK | 本地序号，非空 |
| 5 | `REMOTEID` | `NUMBER` |  |  | PK | 远端序号，非空 |
| 6 | `STARTTIME` | `DATE` |  |  |  | 起始时间 |
| 7 | `FORE_POINTS` | `NUMBER` |  |  |  | 故障前点数 |
| 8 | `BACK_POINTS` | `NUMBER` |  |  |  | 故障后点数 |
| 9 | `INTERVALS` | `NUMBER` |  |  |  | 点间隔 |
| 10 | `COUNTYCSIGS` | `NUMBER` |  |  |  | 遥测路数 |
| 11 | `COUNTYXSIGS` | `NUMBER` |  |  |  | 遥信路数 |
| 12 | `ANALOG` | `BLOB` |  |  |  | 模拟量数据 |
| 13 | `DIGITAL` | `BLOB` |  |  |  | 状态量数据 |
| 14 | `HEADFILE` | `BLOB` |  |  |  | 头文件数据 |
| 15 | `CFGFILE` | `BLOB` |  |  |  | 配置文件数据 |
| 16 | `DATAFILE` | `BLOB` |  |  |  | 数据文件数据 |

### `HTRLYSETTINGLOG` — 保护定值修改与召唤历史日志表

- **列数**：20　｜　**主键**：无（原库未建主键约束）
- **用途备注**：保护装置定值区切换及定值项读写变更审计日志。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  |  | 记录标识 |
| 2 | `SITENAME` | `VARCHAR2(50)` |  |  |  | 厂站名称 |
| 3 | `BAYID` | `NUMBER` |  |  |  | 间隔标识 |
| 4 | `BAYNAME` | `VARCHAR2(50)` |  |  |  | 间隔名称 |
| 5 | `UNITID` | `NUMBER` |  |  |  | 装置标识 |
| 6 | `UNITNAME` | `VARCHAR2(50)` |  |  |  | 装置名称 |
| 7 | `UNITMODELID` | `NUMBER` |  |  |  | 装置型号标识 |
| 8 | `UNITMODELNAME` | `VARCHAR2(50)` |  |  |  | 装置型号名称 |
| 9 | `DEFGROUP` | `NUMBER` |  |  |  | 定值组号 |
| 10 | `DEFID` | `NUMBER` |  |  |  | 定值标识 |
| 11 | `DEFNAME` | `VARCHAR2(50)` |  |  |  | 定值名称 |
| 12 | `DEFTYPENAME` | `VARCHAR2(50)` |  |  |  | 定值类型名称 |
| 13 | `DEFDETAILNAME` | `VARCHAR2(50)` |  |  |  | 定值条目名称 |
| 14 | `DEFDETAILPOSITION` | `NUMBER` |  |  |  | 定值条目位置 |
| 15 | `DEFTYPEID` | `NUMBER` |  |  |  | 定值类型标识 |
| 16 | `SETTINGDEFVALUE` | `VARCHAR2(50)` |  |  |  | 当前定值 |
| 17 | `OLDDEFVALUE` | `VARCHAR2(50)` |  |  |  | 原定值 |
| 18 | `OPERATORNAME` | `VARCHAR2(50)` |  |  |  | 操作人 |
| 19 | `SUPERVISORNAME` | `VARCHAR2(50)` |  |  |  | 监护人 |
| 20 | `STARTTIME` | `DATE` |  |  |  | 起始时间 |

### `HTRLYSETTINGCONSISTLOG` — 保护定值一致性核对日志表

- **列数**：20　｜　**主键**：无（原库未建主键约束）
- **用途备注**：保护装置在线定值与基准定值单比对不一致告警记录。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  |  | 记录标识 |
| 2 | `SITENAME` | `VARCHAR2(50)` |  |  |  | 厂站名称 |
| 3 | `BAYID` | `NUMBER` |  |  |  | 间隔标识 |
| 4 | `BAYNAME` | `VARCHAR2(50)` |  |  |  | 间隔名称 |
| 5 | `UNITID` | `NUMBER` |  |  |  | 装置标识 |
| 6 | `UNITNAME` | `VARCHAR2(50)` |  |  |  | 装置名称 |
| 7 | `UNITMODELID` | `NUMBER` |  |  |  | 装置型号标识 |
| 8 | `UNITMODELNAME` | `VARCHAR2(50)` |  |  |  | 装置型号名称 |
| 9 | `DEFGROUP` | `NUMBER` |  |  |  | 定值组号 |
| 10 | `DEFID` | `NUMBER` |  |  |  | 定值标识 |
| 11 | `DEFNAME` | `VARCHAR2(50)` |  |  |  | 定值名称 |
| 12 | `DEFDETAILNAME` | `VARCHAR2(50)` |  |  |  | 定值条目名称 |
| 13 | `DEFDETAILPOSITION` | `NUMBER` |  |  |  | 定值条目位置 |
| 14 | `DEFTYPEID` | `NUMBER` |  |  |  | 定值类型标识 |
| 15 | `DEFTYPENAME` | `VARCHAR2(50)` |  |  |  | 定值类型名称 |
| 16 | `SETTINGDEFVALUE` | `VARCHAR2(50)` |  |  |  | 当前定值 |
| 17 | `OLDDEFVALUE` | `VARCHAR2(50)` |  |  |  | 原定值 |
| 18 | `OPERATORNAME` | `VARCHAR2(50)` |  |  |  | 操作人 |
| 19 | `SUPERVISORNAME` | `VARCHAR2(50)` |  |  |  | 监护人 |
| 20 | `STARTTIME` | `DATE` |  |  |  | 起始时间 |

### `HTRLYWAVEANDLOGICLOG` — 保护录波文件与软压板变位日志表

- **列数**：18　｜　**主键**：无（原库未建主键约束）
- **用途备注**：召唤到的 COMTRADE 故障录波文件索引及保护软压板投退记录。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  |  | 记录标识 |
| 2 | `SITEID` | `NUMBER` | 是 |  |  | 厂站标识 |
| 3 | `SITENAME` | `VARCHAR2(80)` | 是 |  |  | 厂站名称 |
| 4 | `BAYID` | `NUMBER` | 是 |  |  | 间隔标识 |
| 5 | `BAYNAME` | `VARCHAR2(80)` | 是 |  |  | 间隔名称 |
| 6 | `UNITID` | `NUMBER` | 是 |  |  | 装置标识 |
| 7 | `UNITNAME` | `VARCHAR2(80)` | 是 |  |  | 装置名称 |
| 8 | `FAN` | `NUMBER` | 是 |  |  | 故障序号 |
| 9 | `EVENTNAME` | `VARCHAR2(80)` |  |  |  | 事件名称 |
| 10 | `RECORDTIME` | `DATE` | 是 |  |  | 记录时间 |
| 11 | `RECORDMILLSECOND` | `NUMBER` |  |  |  | 记录毫秒 |
| 12 | `WAVEFILENAME` | `VARCHAR2(80)` |  |  |  | 录波文件名 |
| 13 | `LOGICFILENAME` | `VARCHAR2(80)` |  |  |  | 逻辑文件名 |
| 14 | `WAVEHDRFILE` | `BLOB` |  |  |  | 录波头 |
| 15 | `WAVECFGFILE` | `BLOB` |  |  |  | 录波配置 |
| 16 | `WAVEDATAFILE` | `BLOB` |  |  |  | 录波数据 |
| 17 | `LOGICDATAFILE` | `BLOB` |  |  |  | 逻辑数据 |
| 18 | `BZGDATAFILE` | `BLOB` |  |  |  | BZG 数据 |

### `HTUSERLOG` — 历史用户登录与权限变更审计表

- **列数**：6　｜　**主键**：`LOCALID, REMOTEID`（约束名 `HTUSERLOG_PRIMARYKEY`）
- **用途备注**：带双主键 `(LOCALID, REMOTEID)` 的用户登录、注销、交接班历史日志。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `LOCALID` | `NUMBER` |  |  | PK | 本地序号，非空 |
| 2 | `REMOTEID` | `NUMBER` |  |  | PK | 远端序号，非空 |
| 3 | `USERNAME` | `VARCHAR2(50)` |  |  |  | 用户名 |
| 4 | `STARTTIME` | `DATE` |  |  |  | 起始时间 |
| 5 | `LOGTYPE` | `NUMBER` |  |  |  | 日志类型 |
| 6 | `LOGTYPENAME` | `VARCHAR2(100)` |  |  |  | 日志类型名称 |

### `HTVQCLOG` — VQC 与 AGVC 自动控制动作审计日志表

- **列数**：20　｜　**主键**：`LOCALID, REMOTEID`（约束名 `HTVQCLOG_PRIMARYKEY`）
- **用途备注**：`arp_mod_agvc` 与 VQC 共用的边沿控制动作日志表，按 `RECTYPE`（目标受理/调节/离散/闭锁/模式/配置/异常）和 `ACTTACTIC`（AGC/AVC/一次调频等）记录自动闭环控制全过程。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `LOCALID` | `NUMBER` | 是 |  | PK | 本地序号，非空 |
| 2 | `REMOTEID` | `NUMBER` |  |  | PK | 远端序号，非空 |
| 3 | `ACTTIME` | `DATE` |  |  |  | 控制动作发生时间 |
| 4 | `SITEID` | `NUMBER` |  |  |  | 厂站编号 |
| 5 | `SITENAME` | `VARCHAR2(80)` |  |  |  | 厂站名称 |
| 6 | `ACTDEVICEID` | `NUMBER` |  |  |  | 动作目标设备或调节对象编号 |
| 7 | `ACTDEVICENAME` | `VARCHAR2(80)` |  |  |  | 动作目标设备或调节对象名称 |
| 8 | `TFUNITNAME` | `VARCHAR2(80)` |  |  |  | 关联主变或受控单元名称 |
| 9 | `ADJUSTSITE` | `NUMBER` |  |  |  | 调节作用部位/分接头或并网点标识 |
| 10 | `RECTYPE` | `NUMBER` |  |  |  | 记录类别（`1` 目标受理、`2` 调节输出、`3` 离散动作、`4` 闭锁/解锁、`5` 投退/模式切换、`6` 配置重载、`7` 异常） |
| 11 | `ACTTACTIC` | `NUMBER` |  |  |  | 触发策略域（`1` AGC、`2` AVC、`3` 一次调频、`4` 防逆流、`5` 需量、`6` 削峰填谷、`7` SOC 均衡、`8` 计划） |
| 12 | `ACTRESULT` | `VARCHAR2(80)` |  |  |  | 动作执行结论或状态码 |
| 13 | `ACTSET` | `VARCHAR2(512)` |  |  |  | 本次下发的目标设定值文本 |
| 14 | `ACTINFOBEFORE` | `VARCHAR2(512)` |  |  |  | 动作前工况断面摘要（有功/无功/电压/分接头等） |
| 15 | `ACTINFOAFTER` | `VARCHAR2(512)` |  |  |  | 动作后工况或预期目标摘要 |
| 16 | `ORIGSTATION` | `VARCHAR2(80)` |  |  |  | 发令来源 |
| 17 | `OPERATORNAME` | `VARCHAR2(80)` |  |  |  | 操作人 |
| 18 | `SUPERVISORNAME` | `VARCHAR2(80)` |  |  |  | 监护人 |
| 19 | `FLAGACK` | `NUMBER` |  |  |  | 确认标志 |
| 20 | `ACKPERSON` | `VARCHAR2(80)` |  |  |  | 确认人 |

---

## 十、历史采样存储与链接视图（2 张表 + 2 个视图）

### `HTDAYSTORE` — 历史曲线/电度采样登记表

- **列数**：9　｜　**主键**：`ID`（约束名 `HTDAYSTOREID`）
- **用途备注**：登记需要周期落盘的遥测（`SIGTYPE = 1`）与遥脉（`SIGTYPE = 3`）测点、存储粒度（`STOREMODE`：`1` 分钟级、`2` 秒级）与周期（`STOREPERIOD`）。主键 `ID` 即 `HTDAYSTORE_DATA.LINKID` 与报表 `CELLINFOU.LINKID`；在组态装置页保存时自动同步。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号：记录标识，非空 |
| 2 | `SIGTYPE` | `NUMBER` |  |  |  | 信号类型（`1` 遥测（关联 `RTANALOG.YCSIGNALID`）、`3` 遥脉（关联 `RTPOWER.YMSIGNALID`）） |
| 3 | `SIGID` | `NUMBER` |  |  |  | 信号标识 |
| 4 | `SIGNAME` | `VARCHAR2(50)` |  |  |  | 信号名称 |
| 5 | `STOREMODE` | `NUMBER` |  |  |  | 存储方式 |
| 6 | `STOREPERIOD` | `NUMBER` |  |  |  | 存储周期 |
| 7 | `SITENAME` | `VARCHAR2(50)` |  |  |  | 厂站名称 |
| 8 | `BAYNAME` | `VARCHAR2(50)` |  |  |  | 间隔名称 |
| 9 | `EQUIPNAME` | `VARCHAR2(50)` |  |  |  | 设备名称 |

### `HTDAYSTORE_DATA` — 历史曲线与表计日分区数据表

- **列数**：14　｜　**主键**：`LINKID, YMD`（约束名 `HTDAYSTORE_DATAPRIMARYKEY`）
- **用途备注**：按 `(LINKID, YMD)` 主键存放每个登记信号每一天的采样序列（BLOB/曲线槽）及日最大值、最小值、极值时刻、平均值与累计值；同时支持在 ClickHouse 中按 `ReplacingMergeTree` 引擎独立水平扩展存储。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  | `0` |  | 编号：记录标识，可空，缺省 0 |
| 2 | `LINKID` | `NUMBER` |  |  | PK | 日数据关联标识，非空 |
| 3 | `YMD` | `DATE` |  |  | PK | 统计日，非空 |
| 4 | `MAXVALUE` | `NUMBER` |  |  |  | 最大值 |
| 5 | `MINVALUE` | `NUMBER` |  |  |  | 最小值 |
| 6 | `MAXTIME` | `DATE` |  |  |  | 最大值时间 |
| 7 | `MINTIME` | `DATE` |  |  |  | 最小值时间 |
| 8 | `AVGVALUE` | `NUMBER` |  |  |  | 平均值 |
| 9 | `SUMVALUE` | `NUMBER` |  |  |  | 累计值 |
| 10 | `PEAKVALUE` | `NUMBER` |  |  |  | 峰值 |
| 11 | `VALLEYVALUE` | `NUMBER` |  |  |  | 谷值 |
| 12 | `CLOCKVALUE` | `BLOB` |  |  |  | 整点值数据 |
| 13 | `CLOCKMETER` | `BLOB` |  |  |  | 整点表底数据 |
| 14 | `CURVEVALUE` | `BLOB` |  |  |  | 曲线数据 |

### 视图 `ANALOGLINKVIEW` — 遥测历史采样关联只读视图

- **输出列（7 列）**：`LINKID`、`SITEID`、`BAYID`、`EQUIPID`、`SIGTYPE`、`SIGID`、`SIGNAME`
- **用途备注**：将 `HTDAYSTORE` 中 `SIGTYPE = 1` 的登记行按 `SIGID = RTANALOG.YCSIGNALID` 内连接至 `RTANALOG`，补齐厂站（`SITEID`）、间隔（`BAYID`）与一次设备（`EQUIPID`）归属。
- **视图定义**：
  ```sql
  SELECT HTDayStore.ID AS LinkID, RTAnalog.SiteID, RTAnalog.BayID, RTAnalog.EquipID, HTDayStore.SigType, HTDayStore.SigID, HTDayStore.SigName FROM RTAnalog INNER JOIN HTDayStore ON RTAnalog.YCSignalID = HTDayStore.SigID WHERE (HTDayStore.SigType = 1)
  ```

### 视图 `POWERLINKVIEW` — 遥脉历史采样关联只读视图

- **输出列（7 列）**：`LINKID`、`SITEID`、`BAYID`、`EQUIPID`、`SIGTYPE`、`SIGID`、`SIGNAME`
- **用途备注**：将 `HTDAYSTORE` 中 `SIGTYPE = 3` 的登记行按 `SIGID = RTPOWER.YMSIGNALID` 内连接至 `RTPOWER`，补齐厂站（`SITEID`）、间隔（`BAYID`）与一次设备（`EQUIPID`）归属。
- **视图定义**：
  ```sql
  SELECT HTDayStore.ID AS LinkID, RTPower.SiteID, RTPower.BayID, RTPower.EquipID, HTDayStore.SigType, HTDayStore.SigID, HTDayStore.SigName FROM RTPower INNER JOIN HTDayStore ON RTPower.YMSignalID = HTDayStore.SigID WHERE (HTDayStore.SigType = 3)
  ```

---

## 十一、在线改库与版本同步（6 张表）

### `CFGMODIFYINDEXLOG` — 在线改库版本头索引表

- **列数**：8　｜　**主键**：无（原库未建主键约束）
- **用途备注**：每次经 `OnlineModifyLog` 事务提交配置修改写入一行，`INDEXID` 为全局连续递增改库版本号，记录提交时间、修改人、保存人、来源模块与摘要说明。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  |  | 编号 |
| 2 | `INDEXID` | `NUMBER` | 是 |  |  | 在线改库版本号（从 1 起连续递增，与 `RTMODIFYONLINE.UPDATEDBVERSION` 对齐） |
| 3 | `MODIFYTIME` | `DATE` | 是 |  |  | 在线改库提交时间（精确到秒） |
| 4 | `MODIFYCONTENT` | `VARCHAR2(80)` |  |  |  | 本次改库摘要说明（如「画面保存：主接线图」「修改遥测点表」，最长 80 字） |
| 5 | `SAVEHISTORY` | `NUMBER` | 是 |  |  | 是否保留历史版本（`1` 保留，防止历史清理打断主备同步连续版本号） |
| 6 | `MODIFYUSER` | `VARCHAR2(80)` | 是 |  |  | 执行修改的登录用户名 |
| 7 | `SAVEUSER` | `VARCHAR2(80)` | 是 |  |  | 执行保存的登录用户名 |
| 8 | `INDEXTYPE` | `NUMBER` | 是 |  |  | 改库来源类别（`1` 数据库组态、`2` 画面组态、`3` 数据库维护） |

### `CFGMODIFYLOG` — 在线改库行级变更明细表

- **列数**：7　｜　**主键**：无（原库未建主键约束）
- **用途备注**：与 `RTMODIFYONLINE` 一一对应，按 `INDEXID` 记录该版本内每条增删改涉及的表序号、记录主键值与修改前后快照。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  |  | 编号 |
| 2 | `INDEXID` | `NUMBER` | 是 |  |  | 在线改库版本号（从 1 起连续递增，与 `RTMODIFYONLINE.UPDATEDBVERSION` 对齐） |
| 3 | `TABLETYPE` | `NUMBER` | 是 |  |  | 被修改表的类型序号（按建库结构表顺序从 1 编号） |
| 4 | `RECORDID` | `NUMBER` | 是 |  |  | 被修改记录的主键值（复合主键或整表操作写 `0`） |
| 5 | `CONTENTBEFORE` | `VARCHAR2(1024)` |  |  |  | 修改前行内容快照（预留，最长 1024 字） |
| 6 | `CONTENTAFTER` | `VARCHAR2(1024)` |  |  |  | 修改后行内容快照（预留，最长 1024 字） |
| 7 | `RES` | `VARCHAR2(80)` |  |  |  | 保留 |

### `RTMODIFYONLINE` — 在线改库实时通知与增量同步表

- **列数**：8　｜　**主键**：`ID`（约束名 `RTMODIFYONLINEID`）
- **用途备注**：`arp_rtdbmng` 周期轮询本表 `MAX(UPDATEDBVERSION)` 更新共享内存配置代数；各运行进程（`arp_scada`、`arp_front`、`arp_rtcalc`、`arp_client`、`arp_mod_agvc`）比对本表 `TABLENAME` 实现按表无扰热重载。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  |  | PK | 编号 |
| 2 | `TABLETYPE` | `NUMBER` | 是 |  |  | 被修改表的类型序号（按建库结构表顺序从 1 编号） |
| 3 | `TABLENAME` | `VARCHAR2(80)` |  |  |  | 被修改表的大写原表名 |
| 4 | `RECORDID` | `NUMBER` | 是 |  |  | 被修改记录的主键值（复合主键或整表操作写 `0`） |
| 5 | `MODIFYTIME` | `DATE` |  |  |  | 在线改库提交时间（精确到秒） |
| 6 | `UPDATEDBVERSION` | `NUMBER` | 是 |  |  | 在线改库版本号（`arp_rtdbmng` 轮询其最大值写入共享内存头驱动各进程按表无扰热重载） |
| 7 | `MODIFYTYPE` | `NUMBER` | 是 |  |  | 行变更动作类别（`1` 新增、`2` 修改、`3` 删除） |
| 8 | `DBTYPE` | `NUMBER` | 是 |  |  | 目标库类别标志（缺省 `0`） |

### `DBMODIFYVERSION` — 配置库当前版本状态表

- **列数**：4　｜　**主键**：无（原库未建主键约束）
- **用途备注**：单行状态表（`ID = 1`），记录当前配置库发布标志（`MODIFYFLAG = 1`）、最新版本号时间戳与执行结果。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  |  | 编号 |
| 2 | `MODIFYFLAG` | `NUMBER` |  |  |  | 版本发布状态标志（`1` 已发布） |
| 3 | `DBVERSION` | `DATE` |  |  |  | 当前配置库最新提交时间戳 |
| 4 | `MODIFYRESULT` | `NUMBER` |  |  |  | 最近一次改库执行结果（`1` 成功） |

### `TABLEMODIFYTIME` — 配置表最后修改时刻汇总表

- **列数**：3　｜　**主键**：无（原库未建主键约束）
- **用途备注**：按表记录每张配置表最近一次经在线改库提交的时间戳。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `TABLEID` | `NUMBER` | 是 |  |  | 表类型编号（同 `TABLETYPE`） |
| 2 | `TABLENAME` | `VARCHAR2(80)` |  |  |  | 被修改表的大写原表名 |
| 3 | `MODIFYTIME` | `DATE` |  |  |  | 在线改库提交时间（精确到秒） |

### `HTMODIFYINFO` — 历史人工改数/维护审计表

- **列数**：3　｜　**主键**：无（原库未建主键约束）
- **用途备注**：原系统导出的历史数据修改附加记录表。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `TABLEID` | `NUMBER` |  |  |  | 表类型编号（同 `TABLETYPE`） |
| 2 | `RECORDID` | `NUMBER` | 是 |  |  | 被修改记录的主键值（复合主键或整表操作写 `0`） |
| 3 | `ISACK` | `NUMBER` |  | `0` |  | 是否确认，可空，缺省 0 |

---

## 十二、五防、顺控、AGVC、VQC 与 CVT 控制子系统（42 张表）

### `CFGWFSYSPARAM` — 五防系统运行参数表

- **列数**：19　｜　**主键**：`ID`（约束名 `CFGWFSYSPARAMID`）
- **用途备注**：一体化/独立五防核心行为参数：执行前是否强制模拟预演（`ISNEEDREHEARSEBEFOREEXE`）、成票后是否强制审核（`ISNEEDCHECKAFTERTICKET`）、初始断面来源及提示选项。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  |  | PK | 编号 |
| 2 | `ISWFFORCEDINTO` | `NUMBER` |  |  |  | 是否强制进入五防 |
| 3 | `ISHAVEMONITORMODE` | `NUMBER` |  |  |  | 是否具备监护模式 |
| 4 | `WFINITIALSTATE` | `NUMBER` |  |  |  | 五防初始状态 |
| 5 | `ISNEEDINPUTTICKETINFO` | `NUMBER` |  |  |  | 是否需要输入操作票信息 |
| 6 | `ISUSEDXKMANAGE` | `NUMBER` |  |  |  | 是否使用操作票管理 |
| 7 | `ISPICINTEGRATIVE` | `NUMBER` |  |  |  | 画面是否一体化 |
| 8 | `WFLAYER` | `NUMBER` |  |  |  | 五防层 |
| 9 | `MONITORLAYER` | `NUMBER` |  |  |  | 监控层 |
| 10 | `INFOONENTERTICKET` | `VARCHAR2(255)` |  |  |  | 开票提示 |
| 11 | `INFOONENDTICKET` | `VARCHAR2(255)` |  |  |  | 结票提示 |
| 12 | `ISSENDTIPINFO` | `NUMBER` |  |  |  | 是否发送提示信息 |
| 13 | `ISUSEALARMVOICE` | `NUMBER` |  |  |  | 是否使用告警音响 |
| 14 | `VOICETYPE` | `NUMBER` |  |  |  | 音响类型 |
| 15 | `ISNEEDREHEARSEBEFOREEXE` | `NUMBER` |  |  |  | 执行前是否需要预演 |
| 16 | `ISNEEDCHECKAFTERTICKET` | `NUMBER` |  |  |  | 操作票后是否需要校验 |
| 17 | `TICKETNAMEPATTERN` | `VARCHAR2(255)` |  |  |  | 操作票名称格式 |
| 18 | `ISTIPINFOAUTOCOFIRM` | `NUMBER` |  |  |  | 提示是否自动确认 |
| 19 | `ISPOPUPCOFIRMDLG` | `NUMBER` |  |  |  | 是否弹出确认对话框 |

### `WFHOSTCFG` — 独立五防主机通讯配置表

- **列数**：15　｜　**主键**：`ID`（约束名 `WFHOSTCFGID`）
- **用途备注**：外接厂家独立五防主机时的通讯规约（优特/共创/东方/四方/XT9712/XTNew）、A/B 网 IP 端口、串口参数与关联五防虚装置（`RELATEDWFUNITID`）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ISWFHOSTEXIST` | `NUMBER(10, 0)` | 是 |  |  | 是否存在五防主机 |
| 2 | `PROTOCOLTYPE` | `NUMBER(10, 0)` | 是 |  |  | 规约类型 |
| 3 | `COMMTYPE` | `NUMBER(10, 0)` | 是 |  |  | 通讯类型 |
| 4 | `COMNO` | `NUMBER(10, 0)` | 是 |  |  | 串口号 |
| 5 | `BAUDRATE` | `NUMBER(10, 0)` | 是 |  |  | 波特率 |
| 6 | `DATABITS` | `NUMBER(10, 0)` | 是 |  |  | 数据位数 |
| 7 | `STOPBITS` | `NUMBER(10, 0)` | 是 |  |  | 停止位数 |
| 8 | `PARITY` | `NUMBER(10, 0)` | 是 |  |  | 奇偶校验 |
| 9 | `IP_A` | `VARCHAR2(20)` | 是 |  |  | A网地址 |
| 10 | `IP_B` | `VARCHAR2(20)` | 是 |  |  | B网地址 |
| 11 | `LOCALPORT` | `NUMBER(10, 0)` | 是 |  |  | 本地端口 |
| 12 | `WFHOSTPORT` | `NUMBER(10, 0)` | 是 |  |  | 五防主机端口 |
| 13 | `RELATEDWFUNITID` | `NUMBER(10, 0)` | 是 |  |  | 关联五防装置标识 |
| 14 | `ID` | `NUMBER` |  | `1` | PK | 主键 |
| 15 | `COMNAME` | `VARCHAR2(32)` |  |  |  | 串口名称 |

### `WFSYSINFO` — 五防工作站本地附加配置表

- **列数**：4　｜　**主键**：无（原库未建主键约束）
- **用途备注**：五防客户端默认票面打印模板、电脑钥匙串口及语音播报设置。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `TEMPLATID` | `NUMBER` | 是 | `-1` |  | 默认操作票打印模板编号 |
| 2 | `WFKEYCOMNO` | `NUMBER` | 是 |  |  | 电脑钥匙默认串口号 |
| 3 | `ALARMVOICE` | `NUMBER` | 是 | `0` |  | 五防语音提示开关标志 |
| 4 | `VOICEMALE` | `NUMBER` | 是 | `0` |  | 五防语音播报音色选择（男/女声） |

### `CFGWFKEYCOMMPARAM` — 五防电脑钥匙通讯参数表

- **列数**：9　｜　**主键**：`ID`（约束名 `CFGWFKEYCOMMPARAMID`）
- **用途备注**：电脑钥匙传票/回传工作站主机名、钥匙型号与串口通讯参数（`arp_wf` `KeyLink` 使用）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  |  | PK | 编号 |
| 2 | `KEYID` | `NUMBER` |  |  |  | 电脑钥匙编号 |
| 3 | `HOSTNAME` | `VARCHAR2(31)` |  |  |  | 电脑钥匙连接的工作站主机名或 IP |
| 4 | `KEYTYPEID` | `NUMBER` |  |  |  | 电脑钥匙型号编码 |
| 5 | `SERIALPORTNAME` | `VARCHAR2(31)` |  |  |  | 电脑钥匙通讯串口名称（如 `COM1` / `ttyS0`） |
| 6 | `BAUDRATE` | `NUMBER` |  |  |  | 波特率 |
| 7 | `STOPBIT` | `NUMBER` |  |  |  | 串口停止位 |
| 8 | `DATABIT` | `NUMBER` |  |  |  | 串口数据位 |
| 9 | `CHECKBIT` | `NUMBER` |  |  |  | 串口奇偶校验位（`0` 无、`1` 奇、`2` 偶） |

### `CFGWFRULE` — 一体化五防闭锁规则表

- **列数**：9　｜　**主键**：`ID`（约束名 `CFGWFRULEID`）
- **用途备注**：存放每台五防设备（`WFEQUIPSN`）分闸/合闸（`RULETYPE`）的布尔/Lua 防误闭锁公式（`WFEXP`），支持经 `RTCONTROL.TRIPRULEID / CLOSERULEID` 直接引用。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  |  | PK | 编号 |
| 2 | `RULEID` | `NUMBER` |  |  |  | 规则编号 |
| 3 | `SITEID` | `NUMBER` |  |  |  | 厂站编号 |
| 4 | `WFEQUIPSN` | `VARCHAR2(31)` |  |  |  | 五防设备编号 |
| 5 | `RULETYPE` | `NUMBER` |  |  |  | 五防规则动作类型（`0` 分闸条件、`1` 合闸条件） |
| 6 | `WFEXP` | `VARCHAR2(511)` |  |  |  | 五防闭锁逻辑表达式（支持经典布尔公式翻译与 Lua 沙箱求值） |
| 7 | `WFRULEMIDCODEFILEID` | `NUMBER` |  |  |  | 预编译规则中间码文件编号（关联 `FILECONF.FILEID`） |
| 8 | `VALID` | `NUMBER` |  |  |  | 规则启用有效标志（非 `0` 有效，`0` 停用） |
| 9 | `LASTMODIFYTIME` | `DATE` |  |  |  | 最后修改时间 |

### `CFGWFRULEWARNINGTYPE` — 五防闭锁失败提示语字典表

- **列数**：4　｜　**主键**：`ID`（约束名 `CFGWFRULEWARNINGTYPEID`）
- **用途备注**：按 `WARNINGCODE` 映射规则校验不通过时展示给值班员的中文禁止原因（如「带负荷拉合隔离开关」「带接地刀闸合断路器」）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  |  | PK | 编号 |
| 2 | `WARNINGTYPEID` | `NUMBER` |  |  |  | 五防告警提示类型编号 |
| 3 | `WARNINGCODE` | `NUMBER` |  |  |  | 五防规则违反提示编码（与五防公式 `NEED(条件, 编码)` 返回负编码对应） |
| 4 | `WARNINGINFO` | `VARCHAR2(255)` |  |  |  | 违反该类五防规则时向运行人员展示的闭锁告警原因文本 |

### `CFGWFEQUIPLOCK` — 五防设备编码锁台账表

- **列数**：10　｜　**主键**：`ID`（约束名 `CFGWFEQUIPLOCKID`）
- **用途备注**：一次设备挂载的电编码锁/机械锁具编号、锁具类型、锁码（`LOCKCODE`）、RFID 码及解锁遥控点关联。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号 |
| 2 | `EQUIPLOCKID` | `NUMBER` |  |  |  | 设备编码锁记录编号 |
| 3 | `EQUIPID` | `NUMBER` |  |  |  | 设备编号 |
| 4 | `OPERTYPE` | `NUMBER` |  |  |  | 操作类型 |
| 5 | `WFLOCKTYPEID` | `NUMBER` |  |  |  | 五防锁具类型编号（关联 `STDWFLOCKTYPE.WFLOCKTYPEID`） |
| 6 | `LOCKCODE` | `NUMBER` |  |  |  | 现场机械挂锁/电编码锁锁码 |
| 7 | `LOCKYKID` | `NUMBER` |  |  |  | 电编码锁解锁关联遥控点号（`RTCONTROL.CTRLSIGNALID`） |
| 8 | `RFIDCODE` | `VARCHAR2(255)` |  |  |  | 锁具射频识别码（RFID 电子标签码） |
| 9 | `REPEATOPERCONTROLTIMES` | `NUMBER` |  |  |  | 允许重复操作/重发解锁控制次数 |
| 10 | `TAGINFO` | `VARCHAR2(255)` |  |  |  | 挂牌信息 |

### `STDWFLOCKTYPE` — 标准五防锁具类型字典表

- **列数**：6　｜　**主键**：`ID`（约束名 `STDWFLOCKTYPEID`）
- **用途备注**：电编码锁、机械挂锁、走空程锁等锁具类型字典。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  |  | PK | 编号 |
| 2 | `WFLOCKTYPEID` | `NUMBER` |  |  |  | 五防锁具类型编号（关联 `STDWFLOCKTYPE.WFLOCKTYPEID`） |
| 3 | `WFLOCKTYPENAME` | `VARCHAR2(80)` |  |  |  | 五防锁具类型名称（如电编码锁、机械挂锁、虚锁） |
| 4 | `SHORTOFLOCKTYPE` | `VARCHAR2(31)` |  |  |  | 锁具类型简称或代号 |
| 5 | `WFLOCKTYPEVALUE` | `NUMBER` |  |  |  | 锁具类型规约编码值 |
| 6 | `TAGINFO` | `VARCHAR2(255)` |  |  |  | 挂牌信息 |

### `STDWFRUNMODE` — 标准系统运行方式字典表

- **列数**：4　｜　**主键**：`ID`（约束名 `WFRUNMODEID`）
- **用途备注**：操作票关联的电网/厂站运行方式字典。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  |  | PK | 编号 |
| 2 | `RUNMODEID` | `NUMBER` |  |  |  | 系统运行方式编号 |
| 3 | `RUNMODENAME` | `VARCHAR2(80)` |  |  |  | 运行方式名称（如正常运行方式、检修方式） |
| 4 | `RUNMODEINFO` | `VARCHAR2(255)` |  |  |  | 运行方式说明备注 |

### `CFGWFDEFAULTOPERTERM` — 五防通用标准操作术语表

- **列数**：17　｜　**主键**：`ID`（约束名 `CFGWFDEFAULTOPERTERMID`）
- **用途备注**：按设备类型与操作动作预置的标准倒闸操作票术语模板（含 `{EQUIPNAME}` 占位及操作前后检查语）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  |  | PK | 编号 |
| 2 | `OPERTERMID` | `NUMBER` |  |  |  | 五防标准操作术语编号 |
| 3 | `EQUIPTYPEID` | `NUMBER` |  |  |  | 设备类型标识 |
| 4 | `OPERTYPE` | `NUMBER` |  |  |  | 操作类型 |
| 5 | `SITEID` | `NUMBER` |  |  |  | 厂站编号 |
| 6 | `VOLTAGEID` | `NUMBER` |  |  |  | 电压等级标识 |
| 7 | `OPERTERMTYPE` | `NUMBER` |  |  |  | 操作术语适用动作类别（分闸/合闸/检查/挂摘牌等） |
| 8 | `STATUSBEFOREOPER` | `NUMBER` |  |  |  | 操作前状态 |
| 9 | `STATUSAFTEROPER` | `NUMBER` |  |  |  | 操作后状态 |
| 10 | `STATUSDESCBEFOREOPER` | `VARCHAR2(31)` |  |  |  | 操作前设备状态描述（如「合位」） |
| 11 | `STATUSDESCAFTEROPER` | `VARCHAR2(31)` |  |  |  | 操作后设备目标状态描述（如「分位」） |
| 12 | `OPERATEDESC` | `VARCHAR2(31)` |  |  |  | 动作动词描述（如「拉开」「合上」） |
| 13 | `OPERTERM` | `VARCHAR2(255)` |  |  |  | 完整操作术语模板或票项操作内容（支持 `{EQUIPNAME}` 占位替换） |
| 14 | `INFOBEFOREOPER` | `VARCHAR2(255)` |  |  |  | 操作前提示/核对信息 |
| 15 | `INFOAFTEROPER` | `VARCHAR2(255)` |  |  |  | 操作后检查确认提示信息 |
| 16 | `SELECTINFOBEFOREANDAFTEROPER` | `VARCHAR2(255)` |  |  |  | 前后提示信息启用选择掩码 |
| 17 | `OTHERTIPINFO` | `VARCHAR2(255)` |  |  |  | 其他补充安全提示文字 |

### `CFGWFEQUIPOPERTERM` — 五防特定设备专用操作术语表

- **列数**：9　｜　**主键**：`ID`（约束名 `CFGWFEQUIPOPERTERMID`）
- **用途备注**：针对特殊一次设备覆盖通用术语的设备级定制操作术语表。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  |  | PK | 编号 |
| 2 | `EQUIPOPERTERMID` | `NUMBER` |  |  |  | 设备专用操作术语记录编号 |
| 3 | `EQUIPID` | `NUMBER` |  |  |  | 设备编号 |
| 4 | `OPERTERMID` | `NUMBER` |  |  |  | 五防标准操作术语编号 |
| 5 | `EQUIPOPERTERM` | `VARCHAR2(255)` |  |  |  | 设备专用操作术语模板文本 |
| 6 | `INFOBEFOREOPER` | `VARCHAR2(255)` |  |  |  | 操作前提示/核对信息 |
| 7 | `INFOAFTEROPER` | `VARCHAR2(255)` |  |  |  | 操作后检查确认提示信息 |
| 8 | `SELECTINFOBEFOREANDAFTEROPER` | `VARCHAR2(255)` |  |  |  | 前后提示信息启用选择掩码 |
| 9 | `OTHERTIPINFO` | `VARCHAR2(255)` |  |  |  | 其他补充安全提示文字 |

### `CFGWFLINKDEFINE` — 五防操作前后自动插入关联项定义表

- **列数**：5　｜　**主键**：`ID`（约束名 `CFGWFLINKDEFINEID`）
- **用途备注**：定义点图开某项主操作时自动在前面/后面展开插入的辅助人工检查或投退压板步骤。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  |  | PK | 编号 |
| 2 | `EQUIPID` | `NUMBER` |  |  |  | 设备编号 |
| 3 | `OPERTERMID` | `NUMBER` |  |  |  | 五防标准操作术语编号 |
| 4 | `OPERINSERTBEFORE` | `VARCHAR2(255)` |  |  |  | 主操作项前自动插入的关联人工项文本（`;` 或 `；` 分隔） |
| 5 | `OPERINSERTAFTER` | `VARCHAR2(255)` |  |  |  | 主操作项后自动插入的关联人工项文本（`;` 或 `；` 分隔） |

### `CFGWFTICKETTEMPLATEPARA` — 操作票编号生成与打印页眉参数表

- **列数**：11　｜　**主键**：`ID`（约束名 `CFGWFTICKETTEMPLATEPARAID`）
- **用途备注**：管理操作票前缀（`PREFIXOFTICKETNO`）、流水号补零位数、当前最大票号（`TICKETNO`）及上下接页描述。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  |  | PK | 编号 |
| 2 | `TICKETNO` | `NUMBER` |  |  |  | 当前已分配的最新操作票流水号（开执行票时递增回写） |
| 3 | `TICKETNOLENGTH` | `NUMBER` |  |  |  | 操作票流水号补零总位数 |
| 4 | `PREFIXOFTICKETNO` | `VARCHAR2(63)` |  |  |  | 操作票编号前缀字符串 |
| 5 | `TICKETNOGROWMODE` | `NUMBER` |  |  |  | 操作票号递增与周期重置模式（连续递增/按月/按年重置） |
| 6 | `TASKNAMESHOW` | `NUMBER` |  |  |  | 票面操作任务名称显示格式标志 |
| 7 | `UPFOLLOWPROP` | `NUMBER` |  |  |  | 上接页提示启用属性 |
| 8 | `UPFOLLOWDESC` | `VARCHAR2(31)` |  |  |  | 分页上接页提示文字模板 |
| 9 | `DOWNFOLLOWPROP` | `NUMBER` |  |  |  | 下接页提示启用属性 |
| 10 | `DOWNFOLLOWDESC` | `VARCHAR2(31)` |  |  |  | 分页下接页提示文字模板 |
| 11 | `TICKETPRINTFILEID` | `NUMBER` |  |  |  | 票面打印样式模板文件编号（关联 `FILECONF.FILEID`） |

### `WFTICKET` — 操作票主表（票头）

- **列数**：8　｜　**主键**：`ID`（约束名 `WFTICKET_PK11154570966656`）
- **用途备注**：现行操作票、典型票、预存票、暂存票统一票头表（由 `TICKETTYPE` 区分类型，`OPERRESULT` 记录已开票/已审核/预演通过/执行中/完成/中止状态）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号 |
| 2 | `DIRID` | `NUMBER` | 是 |  |  | 所属操作票分类目录编号 |
| 3 | `NODETYPE` | `NUMBER` | 是 |  |  | 节点类型（`0` 目录节点、`1` 操作票记录） |
| 4 | `TICKETTYPE` | `NUMBER` | 是 |  |  | 操作票类型（`1` 操作票、`2` 典型票、`3` 预存票、`4` 暂存票） |
| 5 | `NAME` | `VARCHAR2(50)` | 是 |  |  | 名称 |
| 6 | `CREATETIME` | `DATE` |  |  |  | 记录创建时间（挂牌时间或拟票创建时间） |
| 7 | `OPERTIME` | `DATE` |  |  |  | 操作票或票项实际执行完成时间 |
| 8 | `OPERRESULT` | `NUMBER` |  |  |  | 状态码（票头：`0` 已开票、`1` 预演通过、`2` 执行中、`3` 已完成、`4` 已中止；票项：`0` 未执行、`1` 已执行、`2` 失败）（`0` 已开票、`1` 预演通过、`2` 执行中、`3` 已完成、`4` 已中止（另支持待审核/已审核态）） |

### `WFTICKETITEM` — 操作票步骤明细表（票项）

- **列数**：9　｜　**主键**：`ID`（约束名 `WFTICKETITEM_PK11154570977421`）
- **用途备注**：按 `TICKETID` 关联票头、`ITEMINDEX`（1 起）排序的操作步骤表，记录步骤类型（遥控/人工/提示/检查/挂牌/摘牌）、关联设备与遥控号、展开术语及逐项预演/执行结果。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  | `-1` | PK | 主键 |
| 2 | `TICKETID` | `NUMBER` |  |  |  | 所属操作票编号（关联 `WFTICKET.ID`） |
| 3 | `ITEMINDEX` | `NUMBER` |  |  |  | 票内步骤顺序号（从 1 起连续编号） |
| 4 | `OPERTERM` | `VARCHAR2(50)` |  |  |  | 完整操作术语模板或票项操作内容（支持 `{EQUIPNAME}` 占位替换） |
| 5 | `YXID` | `NUMBER` |  |  |  | 遥信标识 |
| 6 | `OPERTYPE` | `NUMBER` |  |  |  | 操作类型（`0` 分闸、`1` 合闸） |
| 7 | `OPERRESULT` | `NUMBER` |  |  |  | 状态码（票头：`0` 已开票、`1` 预演通过、`2` 执行中、`3` 已完成、`4` 已中止；票项：`0` 未执行、`1` 已执行、`2` 失败） |
| 8 | `EXECUTETYPE` | `NUMBER` |  |  |  | 票项执行类型（`1` 遥控操作项、`2` 人工操作项、`3` 提示项、`4` 状态检查项；另含挂牌/摘牌扩展项） |
| 9 | `OPERTIME` | `DATE` |  |  |  | 操作票或票项实际执行完成时间 |

### `WFEXECUTETICKET` — 正在执行的操作票运行态表

- **列数**：20　｜　**主键**：`ID`（约束名 `WFEXECUTETICKETID`）
- **用途备注**：操作票进入执行态时创建（`ID` 与 `WFTICKET.ID` 相同），记录正式票号、操作人、监护人、值长、逐项/连续模式与当前执行步号（`CURRENTEXEITEMNO`，支撑断点恢复），执行完毕或中止后移入 `WFHISTORYTICKET`。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  |  | PK | 编号 |
| 2 | `WFEXECUTETICKETNAME` | `VARCHAR2(128)` |  |  |  | 正在执行的操作票任务名称 |
| 3 | `SITEID` | `NUMBER` |  |  |  | 厂站编号 |
| 4 | `BAYID` | `NUMBER` |  |  |  | 间隔编号 |
| 5 | `VOLTAGEID` | `NUMBER` |  |  |  | 电压等级标识 |
| 6 | `RUNMODEID` | `NUMBER` |  |  |  | 系统运行方式编号 |
| 7 | `RUNMODE` | `VARCHAR2(256)` |  |  |  | 操作票关联的运行方式名称 |
| 8 | `OPERATOR` | `VARCHAR2(64)` |  |  |  | 操作人姓名 |
| 9 | `SUPERVISOR` | `VARCHAR2(64)` |  |  |  | 监护人姓名 |
| 10 | `WATCH` | `VARCHAR2(64)` |  |  |  | 值班负责人（值长）姓名 |
| 11 | `STARTTIME` | `DATE` |  |  |  | 起始时间 |
| 12 | `ENDTIME` | `DATE` |  |  |  | 结束时间 |
| 13 | `CREATETICKETMODE` | `NUMBER` |  |  |  | 成票方式（`1` 点图开票、`2` 典型票调用、`3` 预存票调用、`4` 手工拟票） |
| 14 | `TICKETITEMFILEID` | `NUMBER` |  |  |  | 外部票项存储文件编号（当前票项统一存 `WFTICKETITEM`） |
| 15 | `CLIENTNODEID` | `NUMBER` |  |  |  | 开票或执行所在客户端节点编号（`RTNODEINFO.NODEID`） |
| 16 | `TICKETNO` | `NUMBER` |  |  |  | 当前已分配的最新操作票流水号（开执行票时递增回写） |
| 17 | `CURRENTEXEITEMNO` | `NUMBER` |  |  |  | 当前执行到的票项序号（从 1 起，支持断点续执） |
| 18 | `EXECUTEMODE` | `NUMBER` |  |  |  | 操作票执行推进方式（`0` 逐项确认执行、`1` 连续自动执行） |
| 19 | `EXECUTERESULT` | `NUMBER` |  |  |  | 操作票执行终态结论（`0` 执行中、`1` 已完成、`2` 已中止） |
| 20 | `GUID` | `VARCHAR2(32)` |  |  |  | 操作票全局唯一标识字符串 |

### `WFHISTORYTICKET` — 历史已归档操作票表

- **列数**：18　｜　**主键**：`ID`（约束名 `WFWFHISTORYTICKETID`）
- **用途备注**：已完成或已中止归档的操作票完整审计记录（起止时间、正式票号、三类人员、终态结论）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  |  | PK | 编号 |
| 2 | `WFHISTORYTICKETNAME` | `VARCHAR2(128)` |  |  |  | 已归档历史操作票任务名称 |
| 3 | `SITEID` | `NUMBER` |  |  |  | 厂站编号 |
| 4 | `BAYID` | `NUMBER` |  |  |  | 间隔编号 |
| 5 | `VOLTAGEID` | `NUMBER` |  |  |  | 电压等级标识 |
| 6 | `RUNMODEID` | `NUMBER` |  |  |  | 系统运行方式编号 |
| 7 | `RUNMODE` | `VARCHAR2(256)` |  |  |  | 操作票关联的运行方式名称 |
| 8 | `OPERATOR` | `VARCHAR2(64)` |  |  |  | 操作人姓名 |
| 9 | `SUPERVISOR` | `VARCHAR2(64)` |  |  |  | 监护人姓名 |
| 10 | `WATCH` | `VARCHAR2(64)` |  |  |  | 值班负责人（值长）姓名 |
| 11 | `STARTTIME` | `DATE` |  |  |  | 起始时间 |
| 12 | `ENDTIME` | `DATE` |  |  |  | 结束时间 |
| 13 | `CREATETICKETMODE` | `NUMBER` |  |  |  | 成票方式（`1` 点图开票、`2` 典型票调用、`3` 预存票调用、`4` 手工拟票） |
| 14 | `TICKETITEMFILEID` | `NUMBER` |  |  |  | 外部票项存储文件编号（当前票项统一存 `WFTICKETITEM`） |
| 15 | `CLIENTNODEID` | `NUMBER` |  |  |  | 开票或执行所在客户端节点编号（`RTNODEINFO.NODEID`） |
| 16 | `TICKETNO` | `NUMBER` |  |  |  | 当前已分配的最新操作票流水号（开执行票时递增回写） |
| 17 | `EXECUTEMODE` | `NUMBER` |  |  |  | 操作票执行推进方式（`0` 逐项确认执行、`1` 连续自动执行） |
| 18 | `EXECUTERESULT` | `NUMBER` |  |  |  | 操作票执行终态结论（`0` 执行中、`1` 已完成、`2` 已中止） |

### `WFPRESAVEDTICKET` — 预存操作票独立目录表

- **列数**：16　｜　**主键**：`ID`（约束名 `WFPRESAVEDTICKETID`）
- **用途备注**：原系统预存票目录与元数据表（保留兼容，现行统一由 `WFTICKET` `TICKETTYPE = 3` 承载）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  |  | PK | 编号 |
| 2 | `WFPRESAVEDTICKETNAME` | `VARCHAR2(128)` |  |  |  | 预存操作票任务名称 |
| 3 | `SITEID` | `NUMBER` |  |  |  | 厂站编号 |
| 4 | `BAYID` | `NUMBER` |  |  |  | 间隔编号 |
| 5 | `VOLTAGEID` | `NUMBER` |  |  |  | 电压等级标识 |
| 6 | `RUNMODEID` | `NUMBER` |  |  |  | 系统运行方式编号 |
| 7 | `RUNMODE` | `VARCHAR2(256)` |  |  |  | 操作票关联的运行方式名称 |
| 8 | `OPERATOR` | `VARCHAR2(64)` |  |  |  | 操作人姓名 |
| 9 | `SUPERVISOR` | `VARCHAR2(64)` |  |  |  | 监护人姓名 |
| 10 | `WATCH` | `VARCHAR2(64)` |  |  |  | 值班负责人（值长）姓名 |
| 11 | `CREATETIME` | `DATE` |  |  |  | 记录创建时间（挂牌时间或拟票创建时间） |
| 12 | `CREATETICKETMODE` | `NUMBER` |  |  |  | 成票方式（`1` 点图开票、`2` 典型票调用、`3` 预存票调用、`4` 手工拟票） |
| 13 | `TICKETITEMFILEID` | `NUMBER` |  |  |  | 外部票项存储文件编号（当前票项统一存 `WFTICKETITEM`） |
| 14 | `CLIENTNODEID` | `NUMBER` |  |  |  | 开票或执行所在客户端节点编号（`RTNODEINFO.NODEID`） |
| 15 | `NODETYPE` | `NUMBER` |  |  |  | 节点类型 |
| 16 | `PARENTID` | `NUMBER` |  |  |  | 上级目录节点编号 |

### `WFTEMPSAVEDTICKET` — 暂存操作票独立目录表

- **列数**：13　｜　**主键**：`ID`（约束名 `WFTEMPSAVEDTICKETID`）
- **用途备注**：原系统暂存票元数据表（保留兼容，现行由 `WFTICKET` `TICKETTYPE = 4` 承载）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  |  | PK | 编号 |
| 2 | `WFTEMPSAVEDTICKETNAME` | `VARCHAR2(128)` |  |  |  | 暂存操作票任务名称 |
| 3 | `SITEID` | `NUMBER` |  |  |  | 厂站编号 |
| 4 | `BAYID` | `NUMBER` |  |  |  | 间隔编号 |
| 5 | `VOLTAGEID` | `NUMBER` |  |  |  | 电压等级标识 |
| 6 | `RUNMODEID` | `NUMBER` |  |  |  | 系统运行方式编号 |
| 7 | `RUNMODE` | `VARCHAR2(256)` |  |  |  | 操作票关联的运行方式名称 |
| 8 | `OPERATOR` | `VARCHAR2(64)` |  |  |  | 操作人姓名 |
| 9 | `SUPERVISOR` | `VARCHAR2(64)` |  |  |  | 监护人姓名 |
| 10 | `WATCH` | `VARCHAR2(64)` |  |  |  | 值班负责人（值长）姓名 |
| 11 | `CREATETIME` | `DATE` |  |  |  | 记录创建时间（挂牌时间或拟票创建时间） |
| 12 | `TICKETITEMFILEID` | `NUMBER` |  |  |  | 外部票项存储文件编号（当前票项统一存 `WFTICKETITEM`） |
| 13 | `CLIENTNODEID` | `NUMBER` |  |  |  | 开票或执行所在客户端节点编号（`RTNODEINFO.NODEID`） |

### `WFTYPICALTICKET` — 典型操作票独立目录表

- **列数**：14　｜　**主键**：`ID`（约束名 `WFTYPICALTICKETID`）
- **用途备注**：原系统典型票目录与元数据表（保留兼容，现行统一由 `WFTICKET` `TICKETTYPE = 2` 承载）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` |  |  | PK | 编号 |
| 2 | `WFTYPICALTICKETNAME` | `VARCHAR2(128)` |  |  |  | 典型操作票任务名称 |
| 3 | `SITEID` | `NUMBER` |  |  |  | 厂站编号 |
| 4 | `BAYID` | `NUMBER` |  |  |  | 间隔编号 |
| 5 | `VOLTAGEID` | `NUMBER` |  |  |  | 电压等级标识 |
| 6 | `RUNMODEID` | `NUMBER` |  |  |  | 系统运行方式编号 |
| 7 | `RUNMODE` | `VARCHAR2(256)` |  |  |  | 操作票关联的运行方式名称 |
| 8 | `OPERATOR` | `VARCHAR2(64)` |  |  |  | 操作人姓名 |
| 9 | `SUPERVISOR` | `VARCHAR2(64)` |  |  |  | 监护人姓名 |
| 10 | `WATCH` | `VARCHAR2(64)` |  |  |  | 值班负责人（值长）姓名 |
| 11 | `CREATETIME` | `DATE` |  |  |  | 记录创建时间（挂牌时间或拟票创建时间） |
| 12 | `CREATETICKETMODE` | `NUMBER` |  |  |  | 成票方式（`1` 点图开票、`2` 典型票调用、`3` 预存票调用、`4` 手工拟票） |
| 13 | `TICKETITEMFILEID` | `NUMBER` |  |  |  | 外部票项存储文件编号（当前票项统一存 `WFTICKETITEM`） |
| 14 | `CLIENTNODEID` | `NUMBER` |  |  |  | 开票或执行所在客户端节点编号（`RTNODEINFO.NODEID`） |

### `WFTICKETTEMPLATEPARA` — 操作票打印版面坐标模板表

- **列数**：30　｜　**主键**：`ID`
- **用途备注**：定义票面打印各区域（页码、票号、任务名、票项正文、备注栏、上下接页）的网格行列坐标参数。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 | `-1` | PK | 编号 |
| 2 | `TEMPLATENAME` | `VARCHAR2(200)` | 是 |  |  | 票面打印版式模板名称 |
| 3 | `TEMPLATEDIR` | `VARCHAR2(200)` |  |  |  | 票面模板文件所在目录路径 |
| 4 | `PAGENOBEGINX` | `NUMBER(10, 0)` | 是 |  |  | 页码打印起始列/X 坐标 |
| 5 | `PAGENOBEGINY` | `NUMBER` | 是 |  |  | 页码打印起始行/Y 坐标 |
| 6 | `ITEMNOBEGINX` | `NUMBER` | 是 |  |  | 票项序号区起始列/X 坐标 |
| 7 | `ITEMNOBEGINY` | `NUMBER` | 是 |  |  | 票项序号区起始行/Y 坐标 |
| 8 | `PAGEROWS` | `NUMBER` | 是 |  |  | 单页最大总行数 |
| 9 | `PAGECOLS` | `NUMBER(10, 0)` | 是 |  |  | 单页最大总列数 |
| 10 | `TASKNAMEBEGINX` | `NUMBER(10, 0)` | 是 |  |  | 操作任务名称起始列/X 坐标 |
| 11 | `TASKNAMEBEGINY` | `NUMBER(10, 0)` | 是 |  |  | 操作任务名称起始行/Y 坐标 |
| 12 | `TASKNAMEROWS` | `NUMBER(10, 0)` | 是 |  |  | 操作任务名称占行数 |
| 13 | `TASKNAMECOLS` | `NUMBER(10, 0)` | 是 |  |  | 操作任务名称占列数 |
| 14 | `ITEMBEGINX` | `NUMBER(10, 0)` | 是 |  |  | 操作项目正文起始列/X 坐标 |
| 15 | `ITEMBEGINY` | `NUMBER(10, 0)` | 是 |  |  | 操作项目正文起始行/Y 坐标 |
| 16 | `ITEMROWS` | `NUMBER(10, 0)` | 是 |  |  | 单页容纳操作项目行数 |
| 17 | `ITEMCOLS` | `NUMBER(10, 0)` | 是 |  |  | 操作项目正文占列数 |
| 18 | `REMARKBEGINX` | `NUMBER(10, 0)` | 是 |  |  | 备注栏起始列/X 坐标 |
| 19 | `REMARKBEGINY` | `NUMBER(10, 0)` | 是 |  |  | 备注栏起始行/Y 坐标 |
| 20 | `REMARKROWS` | `NUMBER(10, 0)` | 是 |  |  | 备注栏占行数 |
| 21 | `REMARKCOLS` | `NUMBER(10, 0)` | 是 |  |  | 备注栏占列数 |
| 22 | `TASKNAMEPARA` | `NUMBER(10, 0)` | 是 |  |  | 任务栏排版附加参数 |
| 23 | `PAGENOBEGIN` | `NUMBER(10, 0)` | 是 |  |  | 页码起始编号 |
| 24 | `PAGENOADDPARA` | `NUMBER(10, 0)` | 是 |  |  | 页码格式附加修饰参数 |
| 25 | `PAGENOPREFIX` | `VARCHAR2(200)` |  |  |  | 页码前缀文本 |
| 26 | `PAGENODIGIT` | `NUMBER(10, 0)` | 是 |  |  | 页码数字补零位数 |
| 27 | `UPFOLLOW` | `VARCHAR2(200)` |  |  |  | 分页上接标志文本 |
| 28 | `UPFOLLOWPOSPARA` | `NUMBER(10, 0)` | 是 |  |  | 上接标志打印坐标参数 |
| 29 | `DOWNFOLLOW` | `VARCHAR2(200)` |  |  |  | 分页下接标志文本 |
| 30 | `DOWNFOLLOWPOSPARA` | `NUMBER(10, 0)` | 是 |  |  | 下接标志打印坐标参数 |

### `WFDEFAULTOPERTERM` — 运行时默认操作术语镜像表

- **列数**：7　｜　**主键**：`ID`（约束名 `WFDEFAULTOPER_PK11154570921093`）
- **用途备注**：原系统五防运行库默认操作术语表（与 `CFGWFDEFAULTOPERTERM` 对应）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号 |
| 2 | `EQUIPTYPEID` | `NUMBER` | 是 |  |  | 设备类型标识 |
| 3 | `OPERTYPE` | `NUMBER` | 是 |  |  | 操作类型 |
| 4 | `OPERTERM` | `VARCHAR2(80)` |  |  |  | 完整操作术语模板或票项操作内容（支持 `{EQUIPNAME}` 占位替换） |
| 5 | `INSERTBEFORE` | `VARCHAR2(80)` |  |  |  | 操作前联动插入项内容 |
| 6 | `INSERTAFTER` | `VARCHAR2(80)` |  |  |  | 操作后联动插入项内容 |
| 7 | `YD` | `VARCHAR2(80)` |  |  |  | 远动/远方操作适用标志 |

### `WFEQUIPLOCK` — 运行时设备锁具镜像表

- **列数**：5　｜　**主键**：`ID`（约束名 `WFEQUIPLOCK_PK11154570931062`）
- **用途备注**：原系统五防运行库设备锁码表（与 `CFGWFEQUIPLOCK` 对应）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号 |
| 2 | `EQUIPID` | `NUMBER` | 是 |  |  | 设备编号 |
| 3 | `OPERTYPE` | `NUMBER` | 是 |  |  | 操作类型 |
| 4 | `LOCKTYPE` | `NUMBER` | 是 |  |  | 五防锁具类型码 |
| 5 | `LOCKCODE` | `NUMBER` | 是 |  |  | 现场机械挂锁/电编码锁锁码 |

### `WFEQUIPOPERTERM` — 运行时设备专用术语镜像表

- **列数**：7　｜　**主键**：`ID`（约束名 `WFEQUIPOPERTE_PK11154570941437`）
- **用途备注**：原系统五防运行库设备操作术语表（与 `CFGWFEQUIPOPERTERM` 对应）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号 |
| 2 | `EQUIPID` | `NUMBER` | 是 |  |  | 设备编号 |
| 3 | `OPERTYPE` | `NUMBER` | 是 |  |  | 操作类型 |
| 4 | `OPERTERM` | `VARCHAR2(80)` |  |  |  | 完整操作术语模板或票项操作内容（支持 `{EQUIPNAME}` 占位替换） |
| 5 | `INSERTBEFORE` | `VARCHAR2(80)` |  |  |  | 操作前联动插入项内容 |
| 6 | `INSERTAFTER` | `VARCHAR2(80)` |  |  |  | 操作后联动插入项内容 |
| 7 | `YD` | `VARCHAR2(80)` |  |  |  | 远动/远方操作适用标志 |

### `WFSIGMAP` — 独立五防主机遥信对位映射表

- **列数**：7　｜　**主键**：`WFKEY`
- **用途备注**：本站遥信点（`YXID`）与外接独立五防主机通讯点号/锁位键（`WFKEY`）之间的对位映射表。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `WFKEY` | `NUMBER` |  |  | PK | 外接独立五防主机侧信号点号或锁位标识键（主键） |
| 2 | `SEQNUM` | `NUMBER` |  |  |  | 独立五防主机遥信对位点表顺序号 |
| 3 | `UNITID` | `NUMBER` |  |  |  | 装置编号 |
| 4 | `CHANNELID` | `NUMBER` |  |  |  | 通道标识 |
| 5 | `MMSVARNAME` | `VARCHAR2(256)` |  |  |  | 变量名 |
| 6 | `POINTTYPE` | `NUMBER` |  | `0` |  | 点类型 |
| 7 | `UNITLOGICID` | `NUMBER` | 是 | `-1` |  | 装置逻辑编号 |

### `WFKEYVIEW` — 五防钥匙视图辅助表

- **列数**：3　｜　**主键**：`BASTX2LINE7`（约束名 `WFKEYVIEW_PK11154570956343`）
- **用途备注**：原库导出的 3 列五防钥匙辅助映射表（保留原列名）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `BASTX2LINE7` | `VARCHAR2(80)` | 是 |  | PK | 五防钥匙视图映射主键列（原库导出列名） |
| 2 | `BASTX2LINE8` | `VARCHAR2(80)` |  |  |  | 五防钥匙视图映射关联列一 |
| 3 | `BASTX2LINE9` | `VARCHAR2(80)` |  |  |  | 五防钥匙视图映射关联列二 |

### `SEQCTRLTICKET` — 程序化顺控操作票主表

- **列数**：14　｜　**主键**：`SEQCTRLTICKETID`（约束名 `SEQCTRLTICKETID`）
- **用途备注**：`arp_seqctrl` 程序化一键顺控票定义主表，记录票名、所属厂站/间隔、目标态前态/后态设备状态组及总超时。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `SEQCTRLTICKETID` | `NUMBER` | 是 |  | PK | 顺控票标识 |
| 2 | `SEQCTRLTICKETNAME` | `VARCHAR2(480)` | 是 |  |  | 顺控票名称 |
| 3 | `DEVSTATUSGROUPID` | `NUMBER` | 是 |  |  | 设备态组标识 |
| 4 | `SOURCEDEVSTATEID` | `NUMBER` | 是 |  |  | 源设备态标识 |
| 5 | `TARGETDEVSTATEID` | `NUMBER` | 是 |  |  | 目标设备态标识 |
| 6 | `ERROREXPID` | `NUMBER` |  |  |  | 错误表达式标识 |
| 7 | `DEALERRORTYPE` | `NUMBER` |  |  |  | 错误处理类型 |
| 8 | `TICKETTYPE` | `NUMBER` | 是 |  |  | 操作票类型 |
| 9 | `OVERTIME` | `NUMBER` |  |  |  | 结束时间 |
| 10 | `SITEID` | `NUMBER` |  |  |  | 厂站编号 |
| 11 | `BAYID` | `NUMBER` |  |  |  | 间隔编号 |
| 12 | `LINKSEQYKID` | `NUMBER` |  |  |  | 关联顺控遥控标识 |
| 13 | `MULTISRCTICKETPROPERTY` | `NUMBER` |  |  |  | 多源操作票属性 |
| 14 | `TICKETUSERPROPERTY` | `NUMBER` |  |  |  | 操作票用户属性 |

### `SEQCTRLTICKETITEM` — 程序化顺控步骤明细表

- **列数**：16　｜　**主键**：`SEQCTRLTICKETITEMID`（约束名 `SEQCTRLTICKETITEMID`）
- **用途备注**：顺控票内的分步控制/遥信判据/延时等待步骤明细，定义关联遥控或校验条件、单步超时及失败处置策略。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `SEQCTRLTICKETITEMID` | `NUMBER` | 是 |  | PK | 顺控票项标识 |
| 2 | `SEQCTRLTICKETITEMDESC` | `VARCHAR2(480)` | 是 |  |  | 顺控票项描述 |
| 3 | `SEQCTRLTICKETID` | `NUMBER` | 是 |  |  | 顺控票标识 |
| 4 | `SEQCTRLTICKETITEMNO` | `NUMBER` | 是 |  |  | 顺控票项序号 |
| 5 | `EXECUTECONDITIONID` | `NUMBER` |  |  |  | 执行条件标识 |
| 6 | `CONFIRMCONDITIONID` | `NUMBER` |  |  |  | 确认条件标识 |
| 7 | `DELAYTIME` | `NUMBER` |  |  |  | 延时 |
| 8 | `DEALERRORTYPE` | `NUMBER` |  |  |  | 错误处理类型 |
| 9 | `DEVICEID` | `NUMBER` |  |  |  | 设备标识 |
| 10 | `OPERTYPE` | `NUMBER` |  |  |  | 操作类型 |
| 11 | `STATUSBEFOREOPER` | `NUMBER` |  |  |  | 操作前状态 |
| 12 | `STATUSAFTEROPER` | `NUMBER` |  |  |  | 操作后状态 |
| 13 | `ADDITIONALINFO` | `VARCHAR2(300)` |  |  |  | 附加信息 |
| 14 | `ADDITIONALTYPE` | `NUMBER` |  |  |  | 附加类型 |
| 15 | `AFFIRMTIME` | `NUMBER` |  |  |  | 确认时间 |
| 16 | `ORIGNOPERTERM` | `VARCHAR2(255)` |  |  |  | 原始操作术语 |

### `SEQDEVSTATUSGROUP` — 顺控一次设备目标状态组表

- **列数**：10　｜　**主键**：`DEVSTATUSGROUPID`（约束名 `SEQDEVSTATUSGROUPID`）
- **用途备注**：定义间隔典型电气态（如「运行态」「热备用」「冷备用」「检修态」）的状态组主表。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `DEVSTATUSGROUPID` | `NUMBER` | 是 |  | PK | 设备态组标识 |
| 2 | `DEVSTATUSGROUPNAME` | `VARCHAR2(480)` | 是 |  |  | 设备态组名称 |
| 3 | `LINKUNITID` | `NUMBER` | 是 |  |  | 关联装置 |
| 4 | `SITEID` | `NUMBER` | 是 |  |  | 厂站编号 |
| 5 | `LINKYSID` | `NUMBER` |  |  |  | 关联遥设 |
| 6 | `FILECRCCODE` | `NUMBER` |  |  |  | 文件校验码 |
| 7 | `BAYID` | `NUMBER` |  |  |  | 间隔编号 |
| 8 | `LINKVIRTUALSEQUNITID` | `NUMBER` |  |  |  | 关联虚拟顺控装置标识 |
| 9 | `LINKVIRTUALSEQYSID` | `NUMBER` |  |  |  | 关联虚拟顺控遥设标识 |
| 10 | `DEVSTATUSGROUPTYPE` | `NUMBER` |  |  |  | 设备态组类型 |

### `SEQDEVSTATUS` — 顺控设备状态组判据明细表

- **列数**：5　｜　**主键**：`DEVSTATUSID`（约束名 `SEQDEVSTATUSID`）
- **用途备注**：状态组内各台设备或遥信/遥测应满足的目标值判据明细。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `DEVSTATUSID` | `NUMBER` | 是 |  | PK | 设备态标识 |
| 2 | `DEVSTATUSNAME` | `VARCHAR2(480)` | 是 |  |  | 设备态名称 |
| 3 | `DEVSTATUSGROUPID` | `NUMBER` | 是 |  |  | 设备态组标识 |
| 4 | `DEVSTATUSINGROUPNO` | `NUMBER` | 是 |  |  | 组内设备态序号 |
| 5 | `DEVSTATUSFORMULAID` | `NUMBER` |  |  |  | 设备态公式标识 |

### `AGVCADJUSTOBJ` — AGVC 调节对象（并网点/场站）主表

- **列数**：10　｜　**主键**：`AGVCADJUSTOBJID`（约束名 `AGVCADJUSTOBJID`）
- **用途备注**：定义新能源场站 AGC/AVC 或储能 EMS 调节对象（主键 `AGVCADJUSTOBJID`）、所属厂站、AGC/AVC 投退标志、调试演练模式（`AGVCISDEBUG = 1` 时零物理发令）及策略包文件引用。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `AGVCADJUSTOBJID` | `NUMBER` | 是 |  | PK | 调节对象编号 |
| 2 | `AGVCADJUSTOBJNAME` | `VARCHAR2(128)` |  |  |  | 调节对象名称 |
| 3 | `AGVCADJUSTOBJTYPE` | `NUMBER` |  |  |  | 调节对象类型（`1` 新能源场站 AGC/AVC、`2` 储能/微网 EMS、`3` 风光储混合） |
| 4 | `FILECFGINFOID` | `NUMBER` |  |  |  | 策略包文件号 |
| 5 | `FILERUNSTATEID` | `NUMBER` |  |  |  | 运行态快照号 |
| 6 | `FILERUNDATAID` | `NUMBER` |  |  |  | 日数据文件号 |
| 7 | `AGCISON` | `NUMBER` |  |  |  | AGC 投入 |
| 8 | `AVCISON` | `NUMBER` |  |  |  | AVC 投入 |
| 9 | `AGVCISDEBUG` | `NUMBER` |  |  |  | 调试演练模式 |
| 10 | `AGVCSITEID` | `NUMBER` | 是 | `-1` |  | 所属厂站 |

### `CFGAGVCPARAM` — AGVC 站级控制与安全整定参数表（豁免新增）

- **列数**：52　｜　**主键**：`AGVCADJUSTOBJID`（约束名 `CFGAGVCPARAMID`）
- **用途备注**：经豁免并入四方言建库脚本的 AGVC 关系配置主表（主键 `AGVCADJUSTOBJID`）：集中配置并网点 P/Q/V/f 遥测、主开关/急停/五防闭锁遥信、采样新鲜度门限、AGC PI/斜坡/分配策略、AVC 电压/无功/功率因数模式与 SVG 裕度置换参数、一次调频模式与下垂参数。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `AGVCADJUSTOBJID` | `NUMBER` | 是 |  | PK | 调节对象编号 |
| 2 | `SITENAME` | `VARCHAR2(128)` |  |  |  | 厂站名称 |
| 3 | `REMOTEMODE` | `NUMBER` | 是 | `1` |  | 远方调度模式 |
| 4 | `GRIDPYCID` | `NUMBER` |  |  |  | 并网点有功遥测 |
| 5 | `GRIDQYCID` | `NUMBER` |  |  |  | 并网点无功遥测 |
| 6 | `GRIDVYCID` | `NUMBER` |  |  |  | 并网点电压遥测 |
| 7 | `GRIDFREQYCID` | `NUMBER` |  |  |  | 并网点频率遥测 |
| 8 | `GRIDBREAKERYXID` | `NUMBER` |  |  |  | 并网主开关遥信 |
| 9 | `EMERGENCYSTOPYXID` | `NUMBER` |  |  |  | 急停联锁遥信 |
| 10 | `BAYWFLOCKYXID` | `NUMBER` |  |  |  | 间隔五防闭锁遥信 |
| 11 | `DATABEATTIMEOUTMS` | `NUMBER` |  |  |  | 前置心跳超时 |
| 12 | `SAMPLEMAXAGEMS` | `NUMBER` |  |  |  | 采样新鲜度上限 |
| 13 | `SETPOINTTTLMS` | `NUMBER` |  |  |  | 自动遥调有效时长 |
| 14 | `AGCTARGETSOURCE` | `NUMBER` |  |  |  | AGC 目标来源 |
| 15 | `AGCALLOCPOLICY` | `NUMBER` |  |  |  | AGC 分配策略 |
| 16 | `AGCSCHEDULETARGETMW` | `FLOAT(126)` |  |  |  | AGC 本站计划目标 |
| 17 | `AGCPMINSTATIONMW` | `FLOAT(126)` |  |  |  | 全站有功下限 |
| 18 | `AGCPMAXSTATIONMW` | `FLOAT(126)` |  |  |  | 全站有功上限 |
| 19 | `AGCDEADBANDMW` | `FLOAT(126)` |  |  |  | AGC 调节死区 |
| 20 | `AGCRAMPMWPERMIN` | `FLOAT(126)` |  |  |  | AGC 斜坡速率 |
| 21 | `AGCKP` | `FLOAT(126)` |  |  |  | AGC 比例系数 |
| 22 | `AGCKI` | `FLOAT(126)` |  |  |  | AGC 积分系数 |
| 23 | `AGCINTEGRALLIMITMW` | `FLOAT(126)` |  |  |  | AGC 积分限幅 |
| 24 | `AGCPERIODMS` | `NUMBER` |  |  |  | AGC 调节周期 |
| 25 | `AVCMODE` | `NUMBER` |  |  |  | AVC 控制模式 |
| 26 | `AVCPQPOLICY` | `NUMBER` |  |  |  | 有功无功冲突策略 |
| 27 | `AVCTARGETVOLTAGEKV` | `FLOAT(126)` |  |  |  | 目标母线电压 |
| 28 | `AVCTARGETREACTIVEMVAR` | `FLOAT(126)` |  |  |  | 目标并网点无功 |
| 29 | `AVCTARGETPOWERFACTOR` | `FLOAT(126)` |  |  |  | 目标功率因数 |
| 30 | `AVCVMINKV` | `FLOAT(126)` |  |  |  | 母线电压下限 |
| 31 | `AVCVMAXKV` | `FLOAT(126)` |  |  |  | 母线电压上限 |
| 32 | `AVCVEMERGLOWKV` | `FLOAT(126)` |  |  |  | 紧急电压下限 |
| 33 | `AVCVEMERGHIGHKV` | `FLOAT(126)` |  |  |  | 紧急电压上限 |
| 34 | `AVCQMINSTATIONMVAR` | `FLOAT(126)` |  |  |  | 全站无功下限 |
| 35 | `AVCQMAXSTATIONMVAR` | `FLOAT(126)` |  |  |  | 全站无功上限 |
| 36 | `AVCVDEADBANDKV` | `FLOAT(126)` |  |  |  | 母线电压死区 |
| 37 | `AVCQDEADBANDMVAR` | `FLOAT(126)` |  |  |  | 无功调节死区 |
| 38 | `AVCPFDEADBAND` | `FLOAT(126)` |  |  |  | 功率因数死区 |
| 39 | `AVCVGAINMVARPERKV` | `FLOAT(126)` |  |  |  | 电压无功换算增益 |
| 40 | `AVCKP` | `FLOAT(126)` |  |  |  | AVC 比例系数 |
| 41 | `AVCKI` | `FLOAT(126)` |  |  |  | AVC 积分系数 |
| 42 | `AVCINTEGRALLIMITMVAR` | `FLOAT(126)` |  |  |  | AVC 积分限幅 |
| 43 | `AVCSVGRESERVERATIO` | `FLOAT(126)` |  |  |  | SVG 裕度置换阈值 |
| 44 | `AVCSVGTRANSFERSTEPMVAR` | `FLOAT(126)` |  |  |  | SVG 置换单步量 |
| 45 | `AVCPERIODMS` | `NUMBER` |  |  |  | AVC 调节周期 |
| 46 | `PFRMODE` | `NUMBER` |  |  |  | 一次调频模式 |
| 47 | `PFRNOMINALFREQHZ` | `FLOAT(126)` |  |  |  | 额定电网频率 |
| 48 | `PFRDEADBANDHZ` | `FLOAT(126)` |  |  |  | 一次调频死区 |
| 49 | `PFRDROOPRATIO` | `FLOAT(126)` |  |  |  | 一次调频调差系数 |
| 50 | `PFRMAXDELTAPMW` | `FLOAT(126)` |  |  |  | 一次调频最大调节量 |
| 51 | `PFREXTERNALACTIVEYXID` | `NUMBER` |  |  |  | 外部快频动作遥信 |
| 52 | `PFRSOFTWAREPERIODMS` | `NUMBER` |  |  |  | 软件快环周期 |

### `CFGAGVCVIRTUAL` — AGVC 虚装置命令与返送测点映射表（豁免新增）

- **列数**：26　｜　**主键**：`AGVCADJUSTOBJID`（约束名 `CFGAGVCVIRTUALID`）
- **用途备注**：经豁免并入四方言建库脚本的虚装置点映射表（主键 `AGVCADJUSTOBJID`）：绑定调度/人机下发给 AGVC 虚装置的有功/无功目标设点与投退遥控点，以及控制引擎回写实时库（并同步备机无扰跟踪）的可调上下限、PI 积分、四级闭锁位字与策略 CRC32 返送点。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `AGVCADJUSTOBJID` | `NUMBER` | 是 |  | PK | 调节对象编号 |
| 2 | `VIRTUALUNITID` | `NUMBER` |  |  |  | 虚装置编号 |
| 3 | `AGCTARGETKIND` | `NUMBER` |  |  |  | AGC 调度目标表类 |
| 4 | `AGCTARGETCMDID` | `NUMBER` |  |  |  | AGC 调度目标命令点 |
| 5 | `AVCTARGETKIND` | `NUMBER` |  |  |  | AVC 调度目标表类 |
| 6 | `AVCTARGETCMDID` | `NUMBER` |  |  |  | AVC 调度目标命令点 |
| 7 | `AGCENABLECMDID` | `NUMBER` |  |  |  | AGC 投退命令点 |
| 8 | `AVCENABLECMDID` | `NUMBER` |  |  |  | AVC 投退命令点 |
| 9 | `DEBUGMODECMDID` | `NUMBER` |  |  |  | 调试模式命令点 |
| 10 | `REMOTEMODECMDID` | `NUMBER` |  |  |  | 远方就地命令点 |
| 11 | `ACTIVEPTARGETYCID` | `NUMBER` |  |  |  | 生效有功目标遥测 |
| 12 | `ACTIVEQTARGETYCID` | `NUMBER` |  |  |  | 生效无功目标遥测 |
| 13 | `PCAPMAXYCID` | `NUMBER` |  |  |  | 可调有功上限遥测 |
| 14 | `PCAPMINYCID` | `NUMBER` |  |  |  | 可调有功下限遥测 |
| 15 | `QCAPMAXYCID` | `NUMBER` |  |  |  | 可调无功上限遥测 |
| 16 | `QCAPMINYCID` | `NUMBER` |  |  |  | 可调无功下限遥测 |
| 17 | `AGCINTEGRALYCID` | `NUMBER` |  |  |  | AGC 积分返送遥测 |
| 18 | `AVCINTEGRALYCID` | `NUMBER` |  |  |  | AVC 积分返送遥测 |
| 19 | `AGCRAMPEDYCID` | `NUMBER` |  |  |  | AGC 斜坡返送遥测 |
| 20 | `LOCKMASKYCID` | `NUMBER` |  |  |  | 闭锁诊断位字遥测 |
| 21 | `PACKAGECRCYCID` | `NUMBER` |  |  |  | 策略 CRC32 返送遥测 |
| 22 | `AGCONYXID` | `NUMBER` |  |  |  | AGC 投入返送遥信 |
| 23 | `AVCONYXID` | `NUMBER` |  |  |  | AVC 投入返送遥信 |
| 24 | `REMOTEYXID` | `NUMBER` |  |  |  | 远方模式返送遥信 |
| 25 | `DEBUGYXID` | `NUMBER` |  |  |  | 调试状态返送遥信 |
| 26 | `LOCKEDYXID` | `NUMBER` |  |  |  | 闭锁状态返送遥信 |

### `CFGAGVCUNIT` — AGVC 可控机组（逆变器/风机/PCS/SVG）配置表（豁免新增）

- **列数**：31　｜　**主键**：`ID`（约束名 `CFGAGVCUNITID`）
- **用途备注**：经豁免并入四方言建库脚本的单机控制清单表（主键 `ID`）：按 `AGVCADJUSTOBJID` 归属调节对象，配置每台逆变器/风机/储能 PCS/SVG 的实测 P/Q 遥测、在线/通信故障/就地闭锁遥信、有功/无功下行设点目标（`RTCONTROL` 或 `ARPSET`）及额定容量、PQ 限值与单机下发死区。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号 |
| 2 | `AGVCADJUSTOBJID` | `NUMBER` | 是 |  |  | 调节对象编号 |
| 3 | `SEQNO` | `NUMBER` | 是 | `0` |  | 排序序号 |
| 4 | `UNITID` | `NUMBER` | 是 |  |  | 装置编号 |
| 5 | `EQUIPID` | `NUMBER` |  |  |  | 设备编号 |
| 6 | `BAYID` | `NUMBER` |  |  |  | 间隔编号 |
| 7 | `SITEID` | `NUMBER` |  |  |  | 厂站编号 |
| 8 | `UNITNAME` | `VARCHAR2(128)` |  |  |  | 装置名称 |
| 9 | `UNITKIND` | `NUMBER` | 是 | `1` |  | 机组类型（`1` 逆变器/风机、`2` 储能变流器 PCS、`3` 静止无功发生器 SVG） |
| 10 | `PRIORITY` | `NUMBER` | 是 | `100` |  | 分配优先级 |
| 11 | `ENABLED` | `NUMBER` | 是 | `1` |  | 参与调节 |
| 12 | `FASTETHERNETPCS` | `NUMBER` | 是 | `0` |  | 高速以太网 PCS |
| 13 | `PMEASYCID` | `NUMBER` |  |  |  | 实测有功遥测 |
| 14 | `QMEASYCID` | `NUMBER` |  |  |  | 实测无功遥测 |
| 15 | `ONLINEYXID` | `NUMBER` |  |  |  | 并网运行遥信 |
| 16 | `COMMFAULTYXID` | `NUMBER` |  |  |  | 通信故障遥信 |
| 17 | `LOCALLOCKYXID` | `NUMBER` |  |  |  | 装置就地闭锁遥信 |
| 18 | `PSETTARGETKIND` | `NUMBER` |  |  |  | 有功设点目标表（`0` `RTCONTROL` 遥调、`1` `ARPSET` 遥设） |
| 19 | `PSETTARGETID` | `NUMBER` |  |  |  | 有功设点目标号 |
| 20 | `PSETCONTROLTYPE` | `NUMBER` |  |  |  | 有功设点控制类型 |
| 21 | `QSETTARGETKIND` | `NUMBER` |  |  |  | 无功设点目标表（`0` `RTCONTROL` 遥调、`1` `ARPSET` 遥设） |
| 22 | `QSETTARGETID` | `NUMBER` |  |  |  | 无功设点目标号 |
| 23 | `QSETCONTROLTYPE` | `NUMBER` |  |  |  | 无功设点控制类型 |
| 24 | `PRATED` | `FLOAT(126)` |  |  |  | 额定有功 |
| 25 | `PMIN` | `FLOAT(126)` |  |  |  | 有功下限 |
| 26 | `PMAX` | `FLOAT(126)` |  |  |  | 有功上限 |
| 27 | `QMIN` | `FLOAT(126)` |  |  |  | 无功下限 |
| 28 | `QMAX` | `FLOAT(126)` |  |  |  | 无功上限 |
| 29 | `SRATED` | `FLOAT(126)` |  |  |  | 额定视在功率 |
| 30 | `PDEADBAND` | `FLOAT(126)` |  |  |  | 单机有功死区 |
| 31 | `QDEADBAND` | `FLOAT(126)` |  |  |  | 单机无功死区 |

### `HTAGVCFILE` — AGVC 策略发布快照与日 KPI 归档表

- **列数**：6　｜　**主键**：`AGVCADJUSTOBJID, HTAGVCFILEDATE, HTAGVCFILETYPE`（约束名 `HTAGVCFILE_PRIMARYKEY`）
- **用途备注**：复合主键 `(AGVCADJUSTOBJID, HTAGVCFILEDATE, HTAGVCFILETYPE)`，按日期归档已发布的策略包历史版本（`1`）、两个细则日考核 KPI（`2`）与运行状态归档（`3`）。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `AGVCADJUSTOBJID` | `NUMBER` |  |  | PK | 调节对象编号 |
| 2 | `HTAGVCFILEDATE` | `DATE` |  |  | PK | AGVC 归档日期（复合主键之一） |
| 3 | `HTAGVCFILETYPE` | `NUMBER` |  |  | PK | AGVC 归档文件类别（`1` 策略包发布历史快照、`2` 两个细则日 KPI 归档、`3` 运行状态归档） |
| 4 | `HTAGVCFILENAME` | `VARCHAR2(128)` |  |  |  | AGVC 归档文件名称 |
| 5 | `HTAGVCFILECONTENT` | `BLOB` |  |  |  | AGVC 归档二进制内容（策略发布快照 / 日 KPI 归档） |
| 6 | `ID` | `NUMBER` |  |  |  | 编号 |

### `VQCSYS` — 变电站 VQC 系统级参数表

- **列数**：10　｜　**主键**：`ID`（约束名 `VQCSYS_PK11154570866437`）
- **用途备注**：传统变电站九区图/十七区图电压无功自动控制（VQC）全局服务与策略参数表。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号 |
| 2 | `DIAODUID` | `NUMBER` |  |  |  | 调度标识 |
| 3 | `IP` | `VARCHAR2(50)` |  |  |  | VQC 服务绑定节点 IP 地址 |
| 4 | `BASIC` | `BLOB` |  |  |  | VQC 基础整定参数串或编码包 |
| 5 | `LOCKYX` | `BLOB` |  |  |  | 闭锁遥信内容 |
| 6 | `SPECIAL` | `BLOB` |  |  |  | VQC 特殊策略附加参数串 |
| 7 | `CTRL` | `BLOB` |  |  |  | VQC 控制输出整定参数串 |
| 8 | `XDL` | `BLOB` |  |  |  | 小电流接地选线联动配置串 |
| 9 | `SITEID` | `NUMBER` |  |  |  | 厂站编号 |
| 10 | `RELATEDUNITID` | `NUMBER` |  |  |  | 关联装置编号 |

### `VQCADJUSTOBJ` — VQC 调节对象（主变/母线）表

- **列数**：7　｜　**主键**：`ID`（约束名 `VQCADJUSTOBJID`）
- **用途备注**：定义受 VQC 控制的主变/母线调节对象及其投退（`ISON`）、调试（`ISDEBUG`）状态。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号 |
| 2 | `SITEID` | `NUMBER` |  |  |  | 厂站编号 |
| 3 | `FILECFGINFOID` | `NUMBER` |  |  |  | 策略包文件号 |
| 4 | `FILERUNSTATEID` | `NUMBER` |  |  |  | 运行态快照号 |
| 5 | `FILERUNDATAID` | `NUMBER` |  |  |  | 日数据文件号 |
| 6 | `ISON` | `NUMBER` |  |  |  | VQC 调节对象投入标志（`0` 退出、`1` 投入） |
| 7 | `ISDEBUG` | `NUMBER` |  |  |  | VQC 调试闭环标志（`0` 正常发令、`1` 仅演练不发令） |

### `VQCACTCUSTOM` — VQC 分区动作策略定制表

- **列数**：5　｜　**主键**：无（原库未建主键约束）
- **用途备注**：九区图/十七区图各电压无功越限分区的首选与备选调节动作（调分接头/投切电容电抗）定义表。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER(10, 0)` | 是 |  |  | 编号 |
| 2 | `ZONETYPE` | `NUMBER(10, 0)` | 是 |  |  | VQC 九区图/十七区图分区方案类型 |
| 3 | `ZONENUMBER` | `NUMBER(10, 0)` | 是 |  |  | VQC 电压无功动作区编号 |
| 4 | `ACTION1` | `NUMBER(10, 0)` | 是 |  |  | 该分区首选调节动作编码（如调主变分接头） |
| 5 | `ACTION2` | `NUMBER(10, 0)` | 是 |  |  | 该分区备选调节动作编码（如投切电容器） |

### `VQCOTHER` — VQC 附加整定参数表

- **列数**：6　｜　**主键**：`ID`（约束名 `VQCOTHER_PK11154570854859`）
- **用途备注**：VQC 辅助闭锁与动作次数限值等附加参数表。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号 |
| 2 | `VQCID` | `NUMBER` |  |  |  | 电压无功序号 |
| 3 | `TYPE` | `NUMBER` |  |  |  | 类型 |
| 4 | `BASIC` | `BLOB` |  |  |  | VQC 基础整定参数串或编码包 |
| 5 | `LOCKYX` | `BLOB` |  |  |  | 闭锁遥信内容 |
| 6 | `SEQID` | `NUMBER` |  |  |  | 分量序号 |

### `VQCXDL_BUS` — 小电流接地选线母线配置表

- **列数**：6　｜　**主键**：`ID`（约束名 `VQCXDL_BUS_PK11154570877046`）
- **用途备注**：配置母线类别及零序电压 `3U0` 遥测/越限遥信关联。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号 |
| 2 | `VQCID` | `NUMBER` |  |  |  | 电压无功序号 |
| 3 | `BUSTYPE` | `NUMBER` |  |  |  | 小电流选线母线类别 |
| 4 | `SEQID` | `NUMBER` |  |  |  | 分量序号 |
| 5 | `YCSIG3UO` | `NUMBER` |  |  |  | 母线零序电压 3U0 关联遥测点号（`RTANALOG.YCSIGNALID`） |
| 6 | `SIG3UO` | `BLOB` |  |  |  | 母线零序电压越限告警关联遥信点号（`RTDIGITAL.YXSIGNALID`） |

### `VQCXDL_FEED` — 小电流接地选线馈线配置表

- **列数**：5　｜　**主键**：`ID`（约束名 `VQCXDL_FEED_PK11154570886546`）
- **用途备注**：挂载在选线母线下，配置各出线零序电流 `3I0` 遥测与选线跳闸/告警遥信关联。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `ID` | `NUMBER` | 是 |  | PK | 编号 |
| 2 | `XDLBUSID` | `NUMBER` |  |  |  | 所属小电流选线母线记录编号（关联 `VQCXDL_BUS.ID`） |
| 3 | `SEQID` | `NUMBER` |  |  |  | 分量序号 |
| 4 | `YCSIG3IO` | `NUMBER` |  |  |  | 馈线零序电流 3I0 关联遥测点号（`RTANALOG.YCSIGNALID`） |
| 5 | `SIG3IO` | `BLOB` |  |  |  | 馈线零序电流选线动作关联遥信点号（`RTDIGITAL.YXSIGNALID`） |

### `CFGCVT` — 电容式电压互感器（CVT）在线监测配置表

- **列数**：23　｜　**主键**：无（原库未建主键约束）
- **用途备注**：当 `SYSINFOTABLE.ISCVTEXIST = 1` 时使用，配置三相 CVT 一次电压遥测对比、异常偏差越限判据与告警关联。

| # | 列名 | Oracle 类型 | 非空 | 默认值 | 主键 | 中文名称与业务备注 |
| ---: | --- | --- | :---: | :---: | :---: | --- |
| 1 | `UNITID` | `NUMBER` | 是 |  |  | 装置标识 |
| 2 | `UAID` | `VARCHAR2(256)` |  |  |  | A 相电压标识串 |
| 3 | `UBID` | `VARCHAR2(256)` |  |  |  | B 相电压标识串 |
| 4 | `UCID` | `VARCHAR2(256)` |  |  |  | C 相电压标识串 |
| 5 | `U0ID` | `VARCHAR2(256)` |  |  |  | 零序电压标识串 |
| 6 | `UMID` | `VARCHAR2(256)` |  |  |  | UM 电压标识串 |
| 7 | `U1ID` | `VARCHAR2(256)` |  |  |  | U1 电压标识串 |
| 8 | `SWID` | `VARCHAR2(256)` |  |  |  | 开关位置标识串 |
| 9 | `USET1` | `NUMBER` |  |  |  | 电压定值一。连续量，用 double |
| 10 | `USET2` | `NUMBER` |  |  |  | 电压定值二。连续量，用 double |
| 11 | `KL` | `NUMBER` |  |  |  | 低值系数。连续量，用 double |
| 12 | `KH` | `NUMBER` |  |  |  | 高值系数。连续量，用 double |
| 13 | `PU1` | `NUMBER` |  |  |  | 标幺值一。连续量，用 double |
| 14 | `PU2` | `NUMBER` |  |  |  | 标幺值二。连续量，用 double |
| 15 | `T1` | `NUMBER` |  |  |  | 延时一。连续量，用 double |
| 16 | `T2` | `NUMBER` |  |  |  | 延时二。连续量，用 double |
| 17 | `T3` | `NUMBER` |  |  |  | 延时三。连续量，用 double |
| 18 | `T4` | `NUMBER` |  |  |  | 延时四。连续量，用 double |
| 19 | `TT_ALL` | `NUMBER` |  |  |  | 总投退 |
| 20 | `TT_3U0` | `NUMBER` |  |  |  | 零序电压投退 |
| 21 | `TT_PH` | `NUMBER` |  |  |  | 相电压投退 |
| 22 | `TT_YX` | `NUMBER` |  |  |  | 遥信投退 |
| 23 | `CVTTYPE` | `NUMBER` |  |  |  | CVT 类型 |

