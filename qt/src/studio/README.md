# arp_studio（组态工具）

一个程序完成全部组态，外框和页面接口见 [docs/ui/studio-frame.md](../../../docs/ui/studio-frame.md)。窗口标题「组态工具」：左边配置导航（`QToolBox`，五个分区：数据库组态、图形组态、报表组态、通讯组态、程序化操作组态；系统维护是单独的程序 `arp_maint`，见 `qt/src/maint/README.md`），中间文档页签（占满导航右侧，不设右侧属性停靠窗），下面信息输出，最下面状态栏。白底黑字（`arp::ui::Palette::paperPalette`），画面编辑器的画布是黑底。零 QSS。

## 目标清单

| 目标 | 说明 |
| --- | --- |
| `arp_studio_core` | 共享库：页面接口（`ConfigPage`、`NavigatorSection`、`StudioRegistry`、`StudioContext`、`MessageLog`）、外框 `StudioWindow` 与程序装配 `StudioApp`（按 `StudioProduct` 区分组态工具、系统维护）、截图和版面检查的共用部分（`studio_snapshot.h`）、配置库缓存 `StudioStore` 与通用数据页（`RecordPage`、`RecordGrid`、`ParamForm`、`NavigatorTree`），以及本库的分区：`registerStudio`（数据库组态、程序化操作组态）、`registerMaintenance`（系统维护，给 `arp_maint`） |
| `arp_studio` | 产品程序。`src/studio_modules.cpp` 的 `studioProduct()` 显式调用各模块的 `registerStudio` |
| ctest `studio_frame` | `arp_studio --check`：外框、工具条只显示图标且悬停有文字、每类页面、只读与登录、撤销、关闭询问、保存、信息输出定位、画面编辑、模板文件、二次设备模板列表（只列四列、双击打开）与模板页（按种类分页签，每页只列本模板该类的点）、任务栏登录共享 |
| ctest `studio_layout_1k100 … studio_layout_2k150` | `arp_studio --layout-check <宽x高>`：1920x1080、2560x1440 在 100%、125%、150% 缩放下打开各类页，逐页做版面检查（`arp_ui::LayoutAudit`：文字放得下、工具条不溢出、表格格子不截短） |
| ctest `studio_sqlite` | `arp_studio --check-db <arp_db_sqlite> <01_schema.sql>`：临时库上接库、读回、增删改、点表页写回、模板点表不建表；示例数据与三张合成示例画面逐点核对（见下） |
| `arp_studio_iec61850_e2e_check`（ctest `studio_iec61850_e2e`） | 多 IED `.scd` 指定装置导入 → 装置实例化 → `validateDatabaseConfig` → `SeqStore`/`FepBundle` → `ConfigPortSource` → `Iec61850PortChannel` 实收报告/遥控/步调节/设点/遥脉/定值区切换端到端回归自检 |

各模块的注册函数（库名）：组态工具用 `arp::studio::registerStudio`（`arp_studio_core`）、`arp::canvas::registerStudio`（`arp_canvas_studio`）、`arp::report::registerStudio`（`arp_report_studio`）、`arp::commcfg::registerStudio`（`arp_commcfg_studio`）、`arp::agvc::registerStudio`（`arp_agvc_studio`）；系统维护 `arp_maint` 用 `arp::studio::registerMaintenance`（`arp_studio_core`）、`arp::dbmaint::registerStudio`（`arp_dbmaint_studio`）。

## 命令行

`arp_studio [--db-config <ini>] [--session-channel <名字>] [--check] [--check-db <驱动库> <建表脚本>] [--snap <文件> --snap-size <宽x高>] [--layout-check <宽x高>] [--help] [--version]`

- 不给 `--db-config` 时自动接入本地可写示例 SQLite 配置库（位于用户数据目录 `arp3000/sample.sqlite`，首次自动建表并写入合成数据与三张示例画面：合成主接线图、全站运行监视总览、新能源与站控监视，修改会持久化写库；若缺少驱动或建表脚本则退回内存合成数据并在信息输出提示）。
  - 合成数据（`src/synthetic_fixture.cpp`）厂站名为「测试站」（示例光伏电站结构），与图形组态的三张示例画面（`arp::canvas::MockData`）同一套编号：厂站 1、间隔 1～11、设备 1～37、一个间隔一台测控装置（`UNITID` 与 `BAYID` 同号）、遥测 55 点（间隔设备 49 点 + 站级新能源/气象 6 点）、遥信 45 点（间隔与事故总 28 点 + 站级双网/站控 17 点）、遥控 10 点、遥脉和遥设各 1 点，量纲 11 项（`STDVALUNIT` 1～11）、标准电压等级 21 档（`STDVOLTAGETYPE` 1～21），`POINTID` 与信号号同值。所以属性窗按关联点查得到厂站、间隔、设备和装置。
  - 示例画面的设备、量测或编号改了，这里要一起改；`studio_sqlite` 的 `src/sample_alignment_check.cpp` 逐点核对两边的编号、行数和三张画面上每个关联，不一致就失败并写出第一处不同。
  - 名称都是合成的，不对应任何现场站。
- 身份：启动即订阅任务栏的登录共享通道（`arp::ui::SessionSubscriber`）；启动后 0.8 秒还没收到任务栏的登录就弹出登录框（取消则只读）；也可以「文件 → 登录」自己登录（接库时用 `DbUserDirectory`，合成数据时用 `StoreUserDirectory`，规则相同）。维护角色才能编辑，其余只读。
- `--snap`：窗口不上屏，整窗存为 `<文件>`，每个打开的页另存 `<文件>-page-<序号>.png`；画面页上断路器（设备）、遥测文本框（数值量）、信号灯的属性窗、断路器名称的文字属性窗和画面属性窗另存 `<文件>-dialog-<device|analog|lamp|label|picture>.png`，属性窗的其余页签另存 `<文件>-dialog-<名字>-<页签序号>.png`。
- `--layout-check <宽x高>`：同 `--snap` 打开各类页和上面几种属性窗，逐个做版面检查，问题写到 stderr，通过返回 0。缩放用 `QT_SCALE_FACTOR` 给，同时设 `QT_ENABLE_HIGHDPI_SCALING=0`、`QT_FONT_DPI=96`。

## 对应的表

`src/schema_tables.inc` 的 36 张表，列名、类型、非空、缺省值逐列抄自 `db/ghlxagc-scada/source/oracle_structure.sql`：

- 数据库组态：`CFGSITE` `CFGBAY` `CFGEQUIP` `RTUNITINFO` `RTANALOG` `RTDIGITAL` `RTCONTROL` `RTPOWER` `ARPSET` `CFGUNITMODEL`（模板点表以 `UNITMODELNAME` 为表名）`SYSINFOTABLE` `WFHOSTCFG` `CFGWFSYSPARAM` `RTNODEINFO`
- 通讯组态：`CFGCOMMPORT` `PROTOCOLS` `CFGHOST` `CFGDIAODU` `CFGDIAODUSIG`
- 程序化操作：`SEQCTRLTICKET` `SEQCTRLTICKETITEM` `SEQDEVSTATUSGROUP` `SEQDEVSTATUS`
- 系统维护：`CFGSYSUSER` `CFGSYSUSERGROUP` `STDUSERGROUPAUTHORITY`
- 图形组态的导航：`SCENEFILEINFO` `STDEQUIPTYPE` `SYMBOLFILEINFO` `SYMBOLGRPINFO`（画面内容 `PICFILEINFO` 由 `arp_canvas_studio` 直接读写，不进缓存）
- 画面关联用的量纲：`STDVALUNIT`（遥测拖进信号表格时按 `RTANALOG.SIGUNITNAMEID` 带出单位，用户 2026-11-23；只读，组态里不改）
- 一次设备的电压等级：`STDVOLTAGETYPE`（`CFGEQUIP.VOLTID` 的下拉；只读）
- 历史存储登记：`HTDAYSTORE`（间隔页改了遥测、遥脉的存储方式、周期，保存时在同一个事务里增删改登记行，arp_hisstore 按它采样）

写库一律绑定参数。BLOB 列和 `CFGSYSUSER.PASSWORD` 不写回。删除前在缓存里查引用（不建外键）。
一次保存（`beginBatch` 到 `endBatch`，或批量以外的单次增删改）是一个 arp_db 事务，结束时经在线修改统一入口
`arp_operate_modify` 记一个版本（来源「数据库组态」，修改人是当前登录用户，docs/data/online-modify.md）；
中途任何一步失败整次回滚、不记版本，缓存从库里重读。合成数据不记版本。模板点表（每个模板一张表）记成
`CFGUNITMODEL` 这个模板一行的修改。

## 页面键

| 前缀 | 页 |
| --- | --- |
| `db.models` | 二次设备模板列表（导航「二次设备模板配置」）：一个模板一行，只列装置型号 `UNITMODELNAME`、装置型号id `UNITMODELID`、单元类型 `UNITTYPE`、装置厂家 `COMPANYNAME`（用户 2026-11-17），其余列在记录详情里；双击不能编辑的格子打开模板页 |
| `db.model:<UNITMODELID>` | 二次设备模板：模板参数、按种类分页签的只读模板点表（见下）、导出模板、从文件替换点表 |
| `db.sys:<which>` | 系统参数表单：`system` `server` `client` `relay` `wf` `wfcomm`、`wfrun`（五防运行参数） |
| `db.network` | 网络配置总览（`RTNODEINFO` 12 列，名称、别名、厂站、类型、IP 在表里改；右键「修改…」弹节点配置框） |
| `db.bays:<SITEID>` `db.units:<SITEID>` | 厂站下「间隔配置」「二次设备配置」两个节点的总览：本站全部间隔（只列间隔自己的参数，在表里改；不再混入信号导入与一次设备）、本站全部装置（13 列核心参数，7 列通讯参数可以 Ctrl/Shift 多选后就地成批改，`unitListEditableColumns`，工具条与右键提供「五遥信号导入…」「添加一次设备…」，`src/bay_actions.h`）；改动保存时一个事务写库。网络配置、厂站、间隔都不各建页（`src/overview_page.h`） |
| `db.sites` `db.unit:<UNITID>` | 厂站配置总览（名称、类型、供电局名称在表里改）；装置页（`src/unit_page.cpp`，精简为 21 项核心装置参数、五张点表、一次设备（弹窗编辑，开关连带位置遥信与遥控）；信号导入、间隔变比、历史存储、批量关联一次设备；厂站、模板只读，换间隔时点和一次设备一起移）。见 docs/ui/studio-frame.md 4.1 |
| `seq.tickets` `seq.ticket:<id>` `seq.groups` `seq.group:<id>` | 操作票、票项、设备状态组、状态 |
| `maint.users` `maint.connection` | 用户与权限、连接配置（库类型、主机、端口、库名、账号，测试、切换、读入和另存连接配置文件，口令只从 `ARP_DB_PASSWORD` 读）；`maint.dbmaint` 由 dbmaint 注册，导航里它下面的六项带定位键打开同一页 |
| `picture:<PICID>` | 画面编辑（`arp_canvas_studio`） |
| `report:<REPORTID>` `report:model:<REPORTID>` `report:builtin:<REPORTTYPE>` | 报表组态（`arp_report_studio`）：报表设计、库中模板与内置模板 |
| `comm.node:<NODEALIAID>` `comm.port` `comm.board` `comm.host` `comm.dd` | 通讯组态（`arp_commcfg_studio`）：通讯节点页按逻辑通讯节点开（主备前置合一，只认通讯类节点），`comm.host` 是主机转发 |

信息输出的对象键：`表名:主键` 定位点表的行，`表名#列名` 定位参数表单的一项，画面页用图元 id。

## 二次设备模板页的页签

模板点表是以模板名为表名的一张宽表（结构见 `src/schema_tables.inc` 的 `kUNITMODELPOINTS`，导出里的
`后台AGVC_1`、`升压站数据`、`通讯机虚装置模板`、`虚装置模版`、`远景风机scada数据` 五张同结构），每个模板一张，
表里只有本模板的点，所以「按模板过滤」就是读这个模板自己的表。结构里没有按 `UNITMODELID` 分种类的模型表。
一行是一个点号 `ID`，同一行可以同时定义几类点；页签按列名前缀分（`src/unit_model.cpp` 的 `modelPointKinds()`），
判断列不空的行才列进该页。61850 映射和扩展信息这类列只在有内容时列出。

| 页签 | 判断列 | 列 |
| --- | --- | --- |
| 五遥配置 | `YCTYPE`、`YXTYPE`、`YKTYPE`、`YSTYPE`、`YMTYPE` 任一 | `YC*`（含 `YCZFB1SCALE`～`YCZFB4SCALE`、`YCDDSQ`、`YCEXTINFO`）、`YX*`、`ALWAYSONOFF`、`YK*`、`YS*`（遥调，生成到 `ARPSET`）、`YM*`，一行一个点号 |
| 事件 | `EVENTTYPENAME` | `EVENT*` |
| 保护测量值 | `MEASURETYPENAME` | `MEASURE*`、`BHYCEXTINFO` |
| 软压板 | `SOFTSWITCHNAME` | `SOFTSWITCH*` |
| 定值 | `DEFTYPENAME` | `DEF*`、`DZEXTINFO` |
| 录波通道 | `ACCNAME` | `ACC*` |
| CPU地址 | `CPUADR` 或 `CPUNAME` | `CPUADR`、`CPUNAME` |
| 谐波系数 | — | 模板记录 `CFGUNITMODEL.COMPENSATE`（见「推断」） |
| 保留参数 | — | 模板记录 `CFGUNITMODEL.RES1`～`RES5`（见「推断」） |
| 装置信息 | `UNITINFONAME61850` 或 `UNITINFOREF61850` | `UNITINFO*61850` |

页签次序照 NS3000 模板页（用户 2026-11-25 截图）。五遥配置的判断列与「按模板生成点表」相同，页签里列的正是新建装置时会生成的点。其余几类取该类的名称列
（`VARCHAR2(480)`）判断，不拿数字列判断。

## 二次设备模板文件

UTF-8 文本，导出和导入共用：

```
# arp_studio unit model 1
[CFGUNITMODEL]
<CFGUNITMODEL 的列名，CSV>
<一行取值，CSV>
[POINTS]
<模板点表的列名，CSV>
<每个点一行，CSV>
```

列名都是原列名，导入时按列名对位，不认识的列报错。模板号在本库重新编。

## ICD、CID、SCD 导入（`src/unit_model.cpp`）

按 NS3000-S 7 张 61850 表双生命周期契约实现：
- **模板导入期**（键 `MODELID`）：写 `CFGUNITMODEL`（`UNITTYPE = 6`、`SERVERNAME61850 = <IED name>`、`ICDFILE` 原始字节）、`LDTABLE61850`、`RCBTABLE61850`（`BR`/`RP` 及 `<RptEnabled max>` 实例展开）、`SGCBTABLE61850`（`DEVICEID = 0`）、`GOCBTABLE61850` 及同名 147 列 `<UNITMODELNAME>` 模板点表（表不存在时按标准 147 列模板点表结构建表）；不写入假 `DEVICEID`/`SCADALINKID` 的变量关联。
- **装置实例期**（键 `DEVICEID` + `SCADALINKID`）：新建装置、信号导入、修改装置 `IEDNAME` 或点表保存时，调用 `StudioStore::syncUnit61850Assoc` 仅对 `UNITTYPE = 6` 装置按真实 `RTANALOG.YCSIGNALID`（`APPDATATYPE = 1`）、`RTDIGITAL.YXSIGNALID`（`APPDATATYPE = 2`）与 `RTPOWER.YMSIGNALID`（`APPDATATYPE = 3`）同步 `VARASSOCTABLE61850` 与 `SOEASSOCTABLE61850`（仅当 `YXSOETLEVEL61850 != "-1"`），并用 `RTUNITINFO.IEDNAME` 替换模板前缀 `SERVERNAME61850`；从 CID/SCD `<Communication>` 自动预填 A/B 双网 `IPA`/`IPB`/`PORTA`/`PORTB`/`DOUBLENET` 及非缺省 OSI Selector / AP-Title 到 `RESINFO`；存在 `SGCBTABLE61850` 时自动在 `ARPSET` 补齐「定值区切换」（`$ActSG`）。
- **编码与契约**：支持多 IED `.scd` 交互选择目标装置、GB18030/GB2312（含 `Ⅰ/Ⅱ/～`）、UTF-8 BOM 伪头容错、命名空间前缀属性（如 `esg:sAddr`）、UTF-8 字节安全截断、递归 `SDO`/`DAType`/`BDA`（含 `count` 数组与 `<FCDA ix>`/`<SDI ix>` 下标）叶子路径展开、原版 `MMSDATATYPE` `0..16` 枚举（`Dbpos/Quality/Tcmd -> 16`，`Check -> 12`）、原版 16 位 FCDA 拆分 `*LEVEL61850`（`L0,L1[,M1,...]`，缺失可选属性写 `"-1"`）、完整 `DATASETNAME`（`<IED><LD>/<LN>$<DataSet>`，无数据集留空不造 `"ds1"`）、保护测量双写 `YC*`（`YCISRLYYC=1`）、保护动作事件双写 `YX*`（`YX61850SHOWASEVENT=1`）、软压板同时进遥信与遥控（不掉黑洞）、`ATCC`/`BSC` 合并虚拟急停至 `RTCONTROL.YTSTOPMMSVARNAME`（`CONTROLTYPE=7`）、`LPHD.PhyNam` 展开 4 项装置铭牌、`BCR` 取 `actVal` 与 `pulsQty` 写入 `RTPOWER` 与 `YMEXTINFO`。
- 合成的对照自检夹具在 `arp_studio --check`（`checkIcdParsingRules`）、`arp_studio --check-db`（`checkIcdImport`）与 `arp_studio_iec61850_e2e_check`。

## 推断（待查证）

- **按模板生成点表**：模板点表一行是一个点号（`ID`），某类点的类型列不空就生成该类的一个点：`YCTYPE` → `RTANALOG`、`YXTYPE` → `RTDIGITAL`、`YKTYPE` → `RTCONTROL`、`YSTYPE` → `ARPSET`、`YMTYPE` → `RTPOWER`；点号写 `POINTID`；名称是「前缀 属性名」（遥测取 `YCPROPERTYNAME`，遥设取 `YSNAME`，其余用「遥信 3」之类），前缀是装置所属间隔的名称，不属于间隔的公用装置用装置名（用户 2026-11-25「描述自动携带间隔名称」；`unitPointPrefix`）。装置上空着的列（还没挂端口时的 `NODEALIAID`）不覆盖点表的空白值（不许空的数值列是 0）。另外按同前缀的列照抄：`YCSCOPE`→`SCOPE`、`YCSCALE`→`SCALE`、`YCFUN`/`YCINF`/`YCCPUADR`→`FUN`/`INF`/`CPUADR`，遥信同理。新建装置前在对话框里预览生成的点数。
- **模板点表的分组**：各类点占哪些列按列名前缀整理（上节的表）。`ACC*` 是录波通道（IEC 60870-5-103 扰动数据里
  `ACC` 是实际通道号，另有 `ACCPHASE` 相别），`DEF*` 是定值（与 `HTRLYSETTINGLOG` 的 `DEFGROUP`、`DEFTYPENAME`
  同名），`DZEXTINFO` 是定值扩展、`BHYCEXTINFO` 是保护遥测扩展；`MEASUREUNITID`、`DEFUNITID`、`ACCUNITID`
  与同组的系数列成对，按量纲单位理解，界面上叫「单位」。
- 系统参数各项的名称、单位、取值范围按 NS3000 组态工具的对话框整理（`src/param_spec.cpp`）；下拉框的取值按下拉顺序取 0、1、2……。
- **模板的谐波系数、保留参数**：按 NS3000 libDatabaseCfg 里模板文件格式的说明，[谐波补偿系数] 段是「序号 浮点数」（1 是基波），
  [保留参数] 段是「序号 数值(Hex) 含义说明」（DWORD，没有填 0）。前者对应 `CFGUNITMODEL.COMPENSATE`（按空白、逗号、分号分开），
  后者对应 `RES1`～`RES5`；含义说明存在哪一列没有查到，页签里不列。
- **厂站类型**：NS3000 厂站表的「厂站类型」显示「35kV」这样的电压等级，`CFGSITE.SITETYPE` 按 `STDVOLTAGETYPE.VOLTAGEID` 理解。
- **录波文件调取方式**：`RTUNITINFO.GETWAVEWAY` 缺省 -1，NS3000 装置表的三项按 -1 未配置、0 按照时间段调取、1 按照目录调取对应。
- 角色映射与 `arp::operate::DbUserDirectory` 相同（见 `qt/src/operate/users/README.md`）。

## 缺口

- `WFSYSINFO` 没有主键，`StudioStore` 按主键读写，五防系统参数里这张表没有做成表单。
- `CFGSIGNMODEL`、`YCDDSCOPEMODEL` 是否属于二次设备模板没有查证，模板页不列它们。
- 模板点表里不属于各页签的列不在页签里显示：自检 `SELFCHECK*`、`ZJEXTINFO`，故障类型 `FAULTTYPEID`、
  `FAULTTYPENAME`，顺控 `SEQOPRESULT*61850`、`SEQRWOBJECT*`，`CMDERRORCODEREF61850`，`SJEXTINFO`。导出、
  导入的模板文件仍带全部 147 列。
- 模板点表在页上只读（改点表走导出、改好后从文件替换）。同一行可以同时定义几类点，在某一类的页签里增删行
  要先定下按类清列还是删整行，还没做。
- 导入模板时，库里必须已经有以模板名为名的点表：按「不新建表」的规定，没有就报错、不建表。新建空模板也一样，点表要在库里另行建好。
- 通讯组态里 `CFGHOST` 按 `NODEALIAID` 挂在节点下（列上看不出别的归属）。
- 装置挂到端口时只改 `RTUNITINFO` 的挂接列，点表的 `NODEALIAID` 不跟着改（还没挂端口时建的点是 0）；前置按装置取点（`UNITID`），不读点表的这一列。
- 后台校时设置 `SYSINFOTABLE.CHECKTIMEALIAFRONTER` 的 0 当作「不接受校时」（前置逻辑号从 1 编起），取值待现场确认。
- **ICD、CID 导入**（核对真实文件时记下的，不编列）：
  - 装置信息、录波通道两组列里没有短地址列，这两类点的 `sAddr` 不落表（实测约 3600 个）。
  - 不在任何 MMS 数据集里的点（含仅在 GOOSE 专用数据集里的信号），模板点表里对应 `*DATASETNAME61850` 留空、不伪造占位数据集名，实例同步时也不写入 `VARASSOCTABLE61850`。
  - 只在类型模板（LNodeType）里、实例下没有 DOI 也不在数据集里的数据对象不生成点（实测每个装置几十到两千多个，
    多是 Mod/Beh 和保护定值、动作信号）：没有实例描述和短地址，NS3000 的点表也只取实例和数据集里的。
  - 定值区号（`dsSetGrpNum` 里的 `ActSGST`、`SetNo`，INS/MV）按定值归类，没有改成遥测或遥信。
  - 导入向导库（`qt/src/import`）另有一个 SCL 解析，写进 `VARASSOCTABLE61850` 的变量名格式不同：这里是
    MMS 的 `LD/LN$FC$DO`，导入向导是 `LD/LN.DO`，也不分类、不取数据集。系统维护原先嵌着这个向导（「数据导入」页），
    用户 2026-11-26 要求不与组态工具重复，已去掉；导入以组态工具的这套解析为准。

## 源码

- `include/arp/studio/`：对外头文件。
- `src/`：实现；`studio_app`、`studio_check`、`studio_snap`、`db_self_check`、`main` 只编进 `arp_studio`。
