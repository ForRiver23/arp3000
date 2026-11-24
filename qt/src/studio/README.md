# arp_studio（组态工具）

一个程序完成全部组态，外框和页面接口见 [docs/ui/studio-frame.md](../../../docs/ui/studio-frame.md)。窗口标题「组态工具」：左边配置导航（`QToolBox`，四个分区：数据库组态、图形组态、通讯组态、程序化操作组态；系统维护是单独的程序 `arp_maint`，见 `qt/src/maint/README.md`），中间文档页签，右边属性，下面信息输出，最下面状态栏。白底黑字（`arp::ui::Palette::paperPalette`），画面编辑器的画布是黑底。零 QSS。

## 目标清单

| 目标 | 说明 |
| --- | --- |
| `arp_studio_core` | 静态库：页面接口（`ConfigPage`、`NavigatorSection`、`StudioRegistry`、`StudioContext`、`MessageLog`）、外框 `StudioWindow` 与程序装配 `StudioApp`（按 `StudioProduct` 区分组态工具、系统维护）、截图和版面检查的共用部分（`studio_snapshot.h`）、配置库缓存 `StudioStore` 与通用数据页（`RecordPage`、`RecordGrid`、`ParamForm`、`NavigatorTree`），以及本库的分区：`registerStudio`（数据库组态、程序化操作组态）、`registerMaintenance`（系统维护，给 `arp_maint`） |
| `arp_studio` | 产品程序。`src/studio_modules.cpp` 的 `studioProduct()` 显式调用各模块的 `registerStudio` |
| ctest `studio_frame` | `arp_studio --check`：外框、工具条只显示图标且悬停有文字、每类页面、只读与登录、撤销、关闭询问、保存、信息输出定位、画面编辑、模板文件、二次设备模板列表（只列四列、双击打开）与模板页（按种类分页签，每页只列本模板该类的点）、任务栏登录共享 |
| ctest `studio_layout_1k100 … studio_layout_2k150` | `arp_studio --layout-check <宽x高>`：1920x1080、2560x1440 在 100%、125%、150% 缩放下打开各类页，逐页做版面检查（`arp_ui::LayoutAudit`：文字放得下、工具条不溢出、表格格子不截短） |
| ctest `studio_sqlite` | `arp_studio --check-db <arp_db_sqlite> <01_schema.sql>`：临时库上接库、读回、增删改、点表页写回、模板点表不建表；示例数据与合成主接线图逐点核对（见下） |

各模块的注册函数（库名）：组态工具用 `arp::studio::registerStudio`（`arp_studio_core`）、`arp::canvas::registerStudio`（`arp_canvas_studio`）、`arp::commcfg::registerStudio`（`arp_commcfg_studio`）；系统维护 `arp_maint` 用 `arp::studio::registerMaintenance`（`arp_studio_core`）、`arp::import::registerStudio`（`arp_import_studio`）、`arp::dbmaint::registerStudio`（`arp_dbmaint_studio`）。

## 命令行

`arp_studio [--db-config <ini>] [--session-channel <名字>] [--check] [--check-db <驱动库> <建表脚本>] [--snap <文件> --snap-size <宽x高>] [--layout-check <宽x高>] [--help] [--version]`

- 不给 `--db-config` 时自动接入本地可写示例 SQLite 配置库（位于用户数据目录 `arp3000/sample.sqlite`，首次自动建表并写入合成数据和合成主接线图，修改会持久化写库；若缺少驱动或建表脚本则退回内存合成数据并在信息输出提示）。
  - 合成数据（`src/synthetic_fixture.cpp`）是「示例光伏电站」，与图形组态的合成主接线图（`arp::canvas::MockCanvasData`）同一套编号：厂站 1、间隔 1～11、设备 1～37、一个间隔一台测控装置（`UNITID` 与 `BAYID` 同号）、遥测 49 点、遥信 28 点、遥控 10 点、遥脉和遥设各 1 点，`POINTID` 与信号号同值。所以属性窗按关联点查得到厂站、间隔、设备和装置。
  - 主接线图样例的设备、量测或编号改了，这里要一起改；`studio_sqlite` 的 `src/sample_alignment_check.cpp` 逐点核对两边的编号、行数和画面上每个关联，不一致就失败并写出第一处不同。
  - 名称都是合成的，不对应任何现场站。
- 身份：启动即订阅任务栏的登录共享通道（`arp::ui::SessionSubscriber`）；启动后 0.8 秒还没收到任务栏的登录就弹出登录框（取消则只读）；也可以「文件 → 登录」自己登录（接库时用 `DbUserDirectory`，合成数据时用 `StoreUserDirectory`，规则相同）。维护角色才能编辑，其余只读。
- `--snap`：窗口不上屏，整窗存为 `<文件>`，每个打开的页另存 `<文件>-page-<序号>.png`；画面页上断路器（设备）、遥测文本框（数值量）、信号灯的属性窗、断路器名称的文字属性窗和画面属性窗另存 `<文件>-dialog-<device|analog|lamp|label|picture>.png`，属性窗的其余页签另存 `<文件>-dialog-<名字>-<页签序号>.png`。
- `--layout-check <宽x高>`：同 `--snap` 打开各类页和上面几种属性窗，逐个做版面检查，问题写到 stderr，通过返回 0。缩放用 `QT_SCALE_FACTOR` 给，同时设 `QT_ENABLE_HIGHDPI_SCALING=0`、`QT_FONT_DPI=96`。

## 对应的表

`src/schema_tables.inc` 的 34 张表，列名、类型、非空、缺省值逐列抄自 `db/ghlxagc-scada/source/oracle_structure.sql`：

- 数据库组态：`CFGSITE` `CFGBAY` `CFGEQUIP` `RTUNITINFO` `RTANALOG` `RTDIGITAL` `RTCONTROL` `RTPOWER` `ARPSET` `CFGUNITMODEL`（模板点表以 `UNITMODELNAME` 为表名）`SYSINFOTABLE` `WFHOSTCFG` `CFGWFSYSPARAM` `RTNODEINFO`
- 通讯组态：`CFGCOMMPORT` `PROTOCOLS` `CFGHOST` `CFGDIAODU` `CFGDIAODUSIG`
- 程序化操作：`SEQCTRLTICKET` `SEQCTRLTICKETITEM` `SEQDEVSTATUSGROUP` `SEQDEVSTATUS`
- 系统维护：`CFGSYSUSER` `CFGSYSUSERGROUP` `STDUSERGROUPAUTHORITY`
- 图形组态的导航：`SCENEFILEINFO` `STDEQUIPTYPE` `SYMBOLFILEINFO` `SYMBOLGRPINFO`（画面内容 `PICFILEINFO` 由 `arp_canvas_studio` 直接读写，不进缓存）
- 画面关联用的量纲：`STDVALUNIT`（遥测拖进信号表格时按 `RTANALOG.SIGUNITNAMEID` 带出单位，用户 2026-11-23；只读，组态里不改）

写库一律绑定参数。BLOB 列和 `CFGSYSUSER.PASSWORD` 不写回。删除前在缓存里查引用（不建外键）。
一次保存（`beginBatch` 到 `endBatch`，或批量以外的单次增删改）是一个 arp_db 事务，结束时经在线修改统一入口
`arp_operate_modify` 记一个版本（来源「数据库组态」，修改人是当前登录用户，docs/data/online-modify.md）；
中途任何一步失败整次回滚、不记版本，缓存从库里重读。合成数据不记版本。模板点表（每个模板一张表）记成
`CFGUNITMODEL` 这个模板一行的修改。

## 页面键

| 前缀 | 页 |
| --- | --- |
| `db.models` | 二次设备模板列表（导航「二次设备模板配置」）：一个模板一行，只列装置型号 `UNITMODELNAME`、装置型号id `UNITMODELID`、单元类型 `UNITTYPE`、装置厂家 `COMPANYNAME`（用户 2026-11-17），其余列在记录详情和右侧属性里；双击不能编辑的格子打开模板页 |
| `db.model:<UNITMODELID>` | 二次设备模板：模板参数、按种类分页签的只读模板点表（见下）、导出模板、从文件替换点表 |
| `db.sys:<which>` | 系统参数表单：`system` `server` `client` `relay` `wf` `wfcomm`、`wfrun`（五防运行参数） |
| `db.node:<NODEID>` | 网络配置的节点参数 |
| `db.site:<SITEID>` `db.bay:<BAYID>` `db.unit:<UNITID>` | 厂站、间隔、装置（装置参数与遥测、遥信、遥控、遥脉、遥设五张点表） |
| `seq.tickets` `seq.ticket:<id>` `seq.groups` `seq.group:<id>` | 操作票、票项、设备状态组、状态 |
| `maint.users` `maint.connection` | 用户与权限、连接配置；`maint.import`、`maint.dbmaint` 由 import、dbmaint 注册 |
| `picture:<PICID>` | 画面编辑（`arp_canvas_studio`） |
| `comm.node` `comm.port` `comm.host` `comm.dd` | 通讯组态（`arp_commcfg_studio`） |

信息输出的对象键：`表名:主键` 定位点表的行，`表名#列名` 定位参数表单的一项，画面页用图元 id。

## 二次设备模板页的页签

模板点表是以模板名为表名的一张宽表（结构见 `src/schema_tables.inc` 的 `kUNITMODELPOINTS`，导出里的
`后台AGVC_1`、`升压站数据`、`通讯机虚装置模板`、`虚装置模版`、`远景风机scada数据` 五张同结构），每个模板一张，
表里只有本模板的点，所以「按模板过滤」就是读这个模板自己的表。结构里没有按 `UNITMODELID` 分种类的模型表。
一行是一个点号 `ID`，同一行可以同时定义几类点；页签按列名前缀分（`src/unit_model.cpp` 的 `modelPointKinds()`），
判断列不空的行才列进该页。61850 映射和扩展信息这类列只在有内容时列出。

| 页签 | 判断列 | 列 |
| --- | --- | --- |
| 遥测 | `YCTYPE` | `YC*`（含 `YCZFB1SCALE`～`YCZFB4SCALE`、`YCDDSQ`、`YCEXTINFO`） |
| 遥信 | `YXTYPE` | `YX*`、`ALWAYSONOFF` |
| 遥控 | `YKTYPE` | `YK*` |
| 遥调 | `YSTYPE` | `YS*`（遥设，生成到 `ARPSET`） |
| 遥脉 | `YMTYPE` | `YM*` |
| 事件 | `EVENTTYPENAME` | `EVENT*` |
| 保护测量值 | `MEASURETYPENAME` | `MEASURE*`、`BHYCEXTINFO` |
| 软压板 | `SOFTSWITCHNAME` | `SOFTSWITCH*` |
| 定值 | `DEFTYPENAME` | `DEF*`、`DZEXTINFO` |
| 录波通道 | `ACCNAME` | `ACC*` |
| CPU 地址 | `CPUADR` 或 `CPUNAME` | `CPUADR`、`CPUNAME` |
| 装置信息 | `UNITINFONAME61850` 或 `UNITINFOREF61850` | `UNITINFO*61850` |

五类遥测遥信等的判断列与「按模板生成点表」相同，页签里列的正是新建装置时会生成的点。其余几类取该类的名称列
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

## ICD、CID 导入（`src/unit_model.cpp`）

从 `.icd` / `.cid` 生成模板：`CFGUNITMODEL` 一行、`LDTABLE61850`、`VARASSOCTABLE61850` 和按类填好的模板点表。
下面的规则用一批真实的 CID/ICD（多家厂家的保护、测控、直流屏、电能质量、油色谱等装置共 58 个，含厂家改前
改后的对照）逐点核对过；文件不进仓库，合成的对照样例在 `arp_studio --check` 的 `checkIcdParsingRules`。

- **只取 MMS 服务端**：带报告、定值或日志控制块的接入点（通常 S1）下的逻辑设备和数据对象才进点表和
  `LDTABLE61850`。GOOSE（G1）、采样值（M1）接入点下的 Server（PIGO、MU 之类）MMS 客户端读不到；实测一份
  因「通讯中断恢复」被厂家改过的 CID，改前的文件按这条规则解析出的点与厂家删掉这些 LD 后的文件完全相同。
  一个这样的接入点都没有时全部保留。数据集只引用到别的接入点或文件里没有的 LD 时，不补点。
- **描述**：实例上的（`dU`、DOI 的 `desc`）优先，其中带汉字的优先；跳过占位词（实测有 `undefine`）和只把
  对象名再写一遍的（`desc="Mod"`、`dU` 为 `TotHyd`），这时取类型模板里 DO 的 `desc`（「模式」「总烃」）。
  实例上的英文缩写（开入的 `TWJ`）比模板里的通用名（「开入4」）具体，照用。
- **分相描述**：相别节点自己的描述带汉字就用它；否则对象的中文描述接相别节点的英文标签（「相电压 Ua1」）；
  再没有就取幅值节点上的中文描述（「Ua幅值」）。
- **四遥分类**的先后：装置信息（Mod、Beh、NamPlt 这类和 DPL/LPL）→ 定值组（功能约束 SG、SE，包括 PTOC 的
  `Enable` 投退控制字）→ 软压板（压板数据集；不在开入、告警数据集里而名称是 `Ena…`、`…Ena1`、`…Strp`，或描述
  写压板而不是硬压板）→ 定值（定值类 CDC 与定值数据集）→ 遥调 → 遥控 → 遥脉 → 录波 → 事件 → 遥测 → 遥信。
  遥测按功能约束 MX 或测量类 CDC 判；只凭 LN 类（MMXU、ZBAT、SIML……）判遥测时，ST 功能约束和状态类 CDC
  不算（油色谱的 H2Alm、蓄电池的单体故障、MMXU 的外部健康是遥信）。`ctlModel` 为 status-only 的可控 CDC
  （SPC、DPC……）按遥信，出口压板 `TrStrp` 这类按软压板。
- **可控对象**：遥控、遥调的变量名一律用 CO（`LN$CO$DO`，层级 `Oper$ctlVal`）。同一个对象又在报告数据集里
  （如 CSWI 的 `Pos` 在开入数据集）时，另起一行遥信（遥调对应遥测）按数据集读状态。
- 实测没有遥脉（BCR 类）的装置；规则照旧按 MMTR 和 BCR 判。

## 推断（待查证）

- **按模板生成点表**：模板点表一行是一个点号（`ID`），某类点的类型列不空就生成该类的一个点：`YCTYPE` → `RTANALOG`、`YXTYPE` → `RTDIGITAL`、`YKTYPE` → `RTCONTROL`、`YSTYPE` → `ARPSET`、`YMTYPE` → `RTPOWER`；点号写 `POINTID`；名称是「装置名 + 属性名」（遥测取 `YCPROPERTYNAME`，遥设取 `YSNAME`，其余用「遥信 3」之类）。另外按同前缀的列照抄：`YCSCOPE`→`SCOPE`、`YCSCALE`→`SCALE`、`YCFUN`/`YCINF`/`YCCPUADR`→`FUN`/`INF`/`CPUADR`，遥信同理。新建装置前在对话框里预览生成的点数。
- **模板点表的分组**：各类点占哪些列按列名前缀整理（上节的表）。`ACC*` 是录波通道（IEC 60870-5-103 扰动数据里
  `ACC` 是实际通道号，另有 `ACCPHASE` 相别），`DEF*` 是定值（与 `HTRLYSETTINGLOG` 的 `DEFGROUP`、`DEFTYPENAME`
  同名），`DZEXTINFO` 是定值扩展、`BHYCEXTINFO` 是保护遥测扩展；`MEASUREUNITID`、`DEFUNITID`、`ACCUNITID`
  与同组的系数列成对，按量纲单位理解，界面上叫「单位」。
- 系统参数各项的名称、单位、取值范围按 NS3000 组态工具的对话框整理（`src/param_spec.cpp`）；下拉框的取值按下拉顺序取 0、1、2……。
- 角色映射与 `arp::operate::DbUserDirectory` 相同（见 `qt/src/operate/users/README.md`）。

## 缺口

- `WFSYSINFO` 没有主键，`StudioStore` 按主键读写，五防系统参数里这张表没有做成表单。
- `CFGSIGNMODEL`、`YCDDSCOPEMODEL` 是否属于二次设备模板没有查证，模板页不列它们。
- 模板页要的十四类里，**谐波系数**、**保留参数**在模板点表里没有对应的列，不列这两个页签、不编列。
  模板本身的备用列 `CFGUNITMODEL.RES1`～`RES5`、`RES`、`RESINFO` 在「模板参数」里。
- 模板点表里不属于这十二个页签的列不在页签里显示：自检 `SELFCHECK*`、`ZJEXTINFO`，故障类型 `FAULTTYPEID`、
  `FAULTTYPENAME`，顺控 `SEQOPRESULT*61850`、`SEQRWOBJECT*`，`CMDERRORCODEREF61850`，`SJEXTINFO`。导出、
  导入的模板文件仍带全部 147 列。
- 模板点表在页上只读（改点表走导出、改好后从文件替换）。同一行可以同时定义几类点，在某一类的页签里增删行
  要先定下按类清列还是删整行，还没做。
- 导入模板时，库里必须已经有以模板名为名的点表：按「不新建表」的规定，没有就报错、不建表。新建空模板也一样，点表要在库里另行建好。
- 通讯组态里 `CFGHOST` 按 `NODEALIAID` 挂在节点下（列上看不出别的归属）；转发表拖入信号时 `SIGTYPE` 留空（数值约定没有查到，见 `qt/src/front/README.md`）。
- **ICD、CID 导入**（核对真实文件时记下的，不编列）：
  - 装置信息、录波通道两组列里没有短地址列，这两类点的 `sAddr` 不落表（实测约 3600 个）。
  - 不在任何数据集里的点，`VARASSOCTABLE61850.DATASETNAME`（非空）写占位的 `ds1`；GOOSE 专用数据集里的信号也是。
  - 只在类型模板（LNodeType）里、实例下没有 DOI 也不在数据集里的数据对象不生成点（实测每个装置几十到两千多个，
    多是 Mod/Beh 和保护定值、动作信号）：没有实例描述和短地址，NS3000 的点表也只取实例和数据集里的。
  - 定值区号（`dsSetGrpNum` 里的 `ActSGST`、`SetNo`，INS/MV）按定值归类，没有改成遥测或遥信。
  - 组态工具的 ICD 导入和系统维护的数据导入（`qt/src/import`）各有一个 SCL 解析，写进 `VARASSOCTABLE61850`
    的变量名格式不同：这里是 MMS 的 `LD/LN$FC$DO`，数据导入是 `LD/LN.DO`，也不分类、不取数据集。
    库里还没有读这张表的 61850 进程；接进程前要定下一种格式，数据导入改用这里的解析。

## 源码

- `include/arp/studio/`：对外头文件。
- `src/`：实现；`studio_app`、`studio_check`、`studio_snap`、`db_self_check`、`main` 只编进 `arp_studio`。
