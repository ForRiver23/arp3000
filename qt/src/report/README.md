# arp_report 报表

报表的设计（编辑）与运行：日报、月报、年报，单元格可以是文字、数值、公式、信号（取历史）和时间。
设计存进配置库，运行时读历史库算出数值，可导出。数据库只经 `arp::db::Database`（`qt/src/operate/db`）读写，
全部用绑定参数；口令只从环境变量 `ARP_DB_PASSWORD` 读（由 ini 的 `password_env` 指定）。

## 目录

- `include/arp/report/`：对外头文件，别的模块用 `#include "arp/report/xxx.h"`。
- `src/`：实现（`db_values.h` 是内部工具）。`tests/`：自检。`demo/`：演示程序，只在 `ARP_BUILD_DEMOS` 下编。
- `studio/`：组态工具的「报表组态」分区（库 `arp_report_studio`），对外头文件 `studio/include/arp/report/register_studio.h`。

外观：零 QSS，跟随 `arp_ui` 的共享调色板、`CommandButton` 角色、`StatusColors`、`TextRoles` 和 `Icons`，不自定颜色。

## 目标

| 目标 | 类别 | 说明 |
|------|------|------|
| `arp_report` | 库 | 文档、公式、存取、模板、运行、导出、报表页 `ReportPage`。链 `arp_ui`、`arp_db`、`arp_operate_hmi`、`arp_hisstore_query`（只读查询层）、`arp_calc`（公式） |
| `arp_report_studio` | 库 | 组态工具的「报表组态」分区：导航树、新建报表对话框、编辑页 `ReportDesignPage`。链 `arp_report`、`arp_studio_core`；只有 `arp_studio` 链，`arp_client` 不链 |
| `arp_report_demo` | 演示 | `arp_report_demo [--design] [--db-config <ini>]`，独立窗口打开报表页（缺省运行态，`--design` 编辑态） |
| `arp_report_formula_check` | 自检 | ctest `report_formula` |
| `arp_report_store_check` | 自检 | ctest `report_store` |
| `arp_report_run_check` | 自检 | ctest `report_run`；`--bench` 打印 20 个信号一年数据上日报、月报、年报的运行耗时 |
| `arp_report_export_check` | 自检 | ctest `report_export` |
| `arp_report_print_check` | 自检 | ctest `report_print` |
| `arp_report_page_check` | 自检 | ctest `report_page`（`--check`）；不给 `--check` 时用合成库打开报表页窗口供手工查看（`--design` 编辑态） |
| `arp_report_studio_check` | 自检 | ctest `report_studio` |

## 对应的表

| 表 | 用法 |
|----|------|
| `REPORTINFOU` | 报表定义，读写。`REPORTTYPE` 按 NS3000-S 位域编码保存（`17` 日报、`18` 月报、`19` 年报；读出兼容旧版 `1/2/3` 及 `20`）；运行后同步 `BASEDATE`（Unix 秒）与 `OFFSETTIME`（查询跨度）；其余列原样保留 |
| `CELLINFOU` | 单元格，读写。支持 NS3000-S 全部 47 种 16 位位域统计码（`4352～8966`，同时回填 `VALUETYPE` 与 `UP`/`LOW` 限值），并兼容旧版 `CELLTYPE = 0～4` + `VALUETYPE = 0～5`；超出 50 字符的公式/文字在 `COMMENT1` 存前 50 字摘要，完整内容存 `REPORTFILEINFOU` |
| `RPTTIMECELLU` | 时间单元格，读写。日报 `OFFSETTIME < 100` 为小时偏移，`>= 100` 为 15 分钟格 `(offset - 100) * 15` 分钟 |
| `REPORTFILEINFOU` | 工作簿版面表，读写（报表 `ID = REPORTID`，模板 `ID = -REPORTMODEL.REPORTID`，`CONTENT` 存 UTF-8 JSON 工作簿：网格行列数、时间轴方向、合并单元格、单元格样式、列宽行高、统计口径、整点分钟偏移、查询范围格与任意长度公式/文本）；旧表 `REPORTFILEINFO` 只读回退，非 JSON 二进制内容自动忽略 |
| `REPORTMODEL` | 新建报表用的模板，读写：一行一个模板（名称、周期和新报表的缺省参数 `OFFSETTIME`、`ROWDATA`/`COLDATA`（数据区左上格）、`ROWQUERY`/`COLQUERY`（查询时段格）、`ISQUERYSHOW`、`ISAUTOPRINT`、`PRINTCOPIES`；类型 20 是原工具的日报(时刻)），版面存 `REPORTFILEINFOU` 的 `ID = -REPORTID`（见下「模板」）。`BASEDATE`、`PRINTTIME`、`SITEID`、`ROWCAPTION`、`COLCAPTION`、`REFRESHSEQCOL` 不写 |
| `RULEINFOU`、`RULEINFO` | 事件报表过滤规则表（`REPORTTYPE & 0xF0 == 64`）：本轮定义结构并在删除报表时一并清理 |
| `REPORTINFO`、`CELLINFO`、`RPTTIMECELL` | 旧表，只读：U 表里没有的报表从这里读入，保存时以原编号写进 U 表；删除报表时一起删 |
| `WEBREPORT` | 运行结果存档，写和读：每次存档一行，`DATE_BEGIN`/`DATE_END` 是周期，`DATE_OPER` 是存档时间，`WEBFILE` 是运行结果的 HTML，`WEBCREATED=1`，`ERRCODE` 是缺数单元格个数 |
| `HTDAYSTORE` | 历史登记，只读：信号单元格的 `LINKID` 就是它的 `ID`；读法、选信号的树、按信号找用 hisstore 的 `RegistrationList`，与历史查询、曲线查询共用一份（只有遥测、遥脉，按厂站、间隔、设备、点名排） |
| `HTDAYSTORE_DATA` | 历史数据，只读，经 hisstore 的 `RelationalBackend` 与 `HistoryQuery` 读（`CURVEVALUE` 用 `CurveCodec` 解码），不另写解码 |

编号：三张 U 表都没有主键约束。新报表的 `REPORTID` 取 `REPORTINFOU`、`REPORTINFO` 的最大值加一；新单元格的 `CELLID`、新时间单元格的 `TIMECELLID` 取各自表的最大值加一，全表唯一。读入时同一编号有两行的，保存时第二行换新号。

保存：先校验，`REPORTNAME` 为空或超过 480 字节（`VARCHAR2(480)`）、`SIGNALNAME`/`BAYNAME`/`EQUIPNAME` 超过 80 个字符时一行都不写；超过 50 字符的公式和文本完整写进 `REPORTFILEINFOU`，不再被 `COMMENT1` 50 字符限制拦住。定义、工作簿、单元格、时间单元格在支持事务的驱动下置于同一事务原子提交。

## 单元格与统计码

- **周期编码 `REPORTTYPE`**：`17` 日报、`18` 月报、`19` 年报（读入兼容旧 `1/2/3`），事件报表常量 `65～73、80` 保留编码。
- **NS3000-S 47 种统计码（`CELLINFOU.CELLTYPE`）**：`(信号类 << 12) | (周期 << 8) | 子类型`（`4352～4361` 日报遥测、`4608～4620` 月报遥测、`4864～4876` 年报遥测、`8448～8459` 日报电度、`8704～8716` 月报电度、`8960～8966` 年报电度），覆盖整点值、15 分钟值、日/月/年极值及精确发生时刻、均值、合格率/越上限率/越下限率、电度表底、整点时段电度量与累计电度量。
- **统计口径**：支持 `MaxMinValueMode = 0`（全量有效采样点聚合，默认）与 `1`（仅按 24 个整点值统计），以及整点分钟偏移（0～59 分）和自定义查询起始时分与跨度。
- **小数显示**：按 NS3000-S 原行为**向零截断**到 `XIAOSHUWEI` 位（先按 15 位有效数字消除二进制浮点误差，避免 `45.8` 截成 `45.79`）；Excel 公式内的 `ROUND(...)` 仍保持标准半数远离零四舍五入。

## 运行

`ReportRunEngine::run(date)` 运行 `date` 所在的周期，按本地时间：日报是那一天，月报是那一月，年报是那一年。

- **时段**：时间单元格的 `OFFSETTIME` 是相对周期起点的偏移，单位日报为小时、月报为天、年报为月。偏移可以超出周期：日报的 24 是次日 0 时（常用于表底）。月报里超出本月天数的日子（2 月 29～31 日）不显示，对应的数据也为空。时间单元格显示 `08:00`、`5日`、`3月`。
- **对齐**：时间轴纵向时，信号单元格取同一行的时间单元格；横向时取同一列的（先找左边或上边最近的）。时段偏移 = 时间单元格的 `OFFSETTIME` + 信号单元格自己的 `CELLINFOU.OFFSETTIME`（附加偏移，如 -24 表示前一天同一时刻）。没有对齐的时间单元格时，时段是整个周期（用于汇总行），自己的 `OFFSETTIME` 不用。
- **登记**：`LINKID` 不为 0 时按 `HTDAYSTORE.ID`；为 0 时按 `SIGID`、`SIGTYPE` 找，同一个点有分钟级和秒级两条登记时用分钟级。
- **取值**（`VALUETYPE`），语义与 hisstore 的查询一致（阶梯保持，只统计品质可用的时间）：

  | `VALUETYPE` | 含义 |
  |------|------|
  | 0 时刻值、5 曲线点 | 时段起点的值，即起点之前最后一个点 |
  | 1 最大、2 最小 | 时段内可用数据的最大、最小 |
  | 3 平均 | 时段内的时间加权平均 |
  | 4 累计 | 遥脉（`SIGTYPE=3`）是电量：时段终点与起点的表底之差；遥测是时间积分，单位为 值·小时 |

- **现在**：晚于现在的时段不取数，显示为空（不是 `*`）；包含现在的时段只统计到现在。
- **缺数**：没有登记、没有数据、品质不可用时显示 `*`，格的悬停提示和状态条写出原因。数据库出错时其余单元格照常算完，`run` 返回假并给出第一条错误。
- **读库次数**：每个登记按全部单元格的时段范围预读一次（`PrefetchBackend`），之后的查询在内存里做。
- **耗时**（`arp_report_run_check --bench`，本机 MSVC，20 个遥测分钟级、SQLite）：日报 24 行 480 格约 50 ms，月报 31 行 620 格约 120 ms，年报 12 行 240 格约 1.1 s；年报的时间几乎都在读一年的历史（同样 20 个登记一年的原始点用 `rawRanges` 读要 1.8 s），报表本身的统计不是瓶颈。报表页的「运行」因此放在后台线程（见下）。

## REPORTINFOU 几列的意思

同原报表工具（`ReportDocument::syncLayoutColumns`，存库前填，行列从 0 起）：`ROWQUERY`/`COLQUERY` 是查询时段格，不写时都是 0；`ROWDATA`/`COLDATA` 是数据区左上格（信号格里最上一行、最左一列，没有信号格时沿用原值，新建时 B6）；`ROWCAPTION`/`COLCAPTION` 不解释、原样保留（新建时 A3）。网格行列数和时间轴方向存在工作簿里，时间轴方向在时间单元格排成一列或一行时按它们的排法。原工具建的报表没有工作簿，按 `ROWQUERY`/`COLQUERY` 定查询时段格。

## 行列和剪贴板

`ReportDocument::insertRows`/`removeRows`/`insertColumns`/`removeColumns`：后面的格子、合并格、列宽行高、查询时段格跟着挪，公式里的单格和区域引用跟着改（插在区域中间撑大，删掉一部分缩小，整个删掉写 `#REF!`，引号里的字不动）。`copyArea`/`pasteArea`：整块复制粘贴，贴出来的是新行（库里的编号去掉），公式里不带 `$` 的引用挪同样的行列数。编辑页的网格右键和 Ctrl+X/C/V 用它们。

## 模板

`ReportTemplateStore`：新建报表用的模板，同原报表工具 `bin/model` 下的日报、月报、年报模板。界面见 `docs/ui/rpt-window.md` 第 3 节。

- 内置模板（`builtInLayout`）：日报、月报、年报、日报(时刻)（类型 20，96 行 15 分钟一格，存成日报 17）各一套，A～J 十列：第 1 行合并写标题（报表名），第 2 行合并是查询时段格（`ISQUERYSHOW` 打开），第 3～5 行表头（「时间」占三行，三个间隔各三列，Ia、P、Q），第 6 行起 A 列是一个周期的时间单元格，下面留 4 行写统计。
- 库里的模板：`REPORTMODEL` 一行一个，版面存 `REPORTFILEINFOU`，`ID` 取 `-REPORTID`（报表编号都是正数，不会撞），`FILENAME` 空着（原报表工具按 `FILENAME` 取、改、删报表文件，写了模板名会被同名报表改掉、删掉），内容同报表的 JSON 工作簿，另带时间单元格（`"times"`）；不写 `CELLINFOU`、`RPTTIMECELLU`。存模板时 `REPORTMODEL` 与版面在支持事务的驱动下一起提交。编号新建时取 `REPORTMODEL` 的最大值加一。
- 旧系统的 `REPORTMODEL` 行只有缺省参数、没有版面：用同周期的内置版面加它的参数。编号不是正数的行和事件报表的行不列。
- `createReport`：按模板生成还没存的报表，名称写进 `REPORTNAME` 和标题格 A1（同原工具），厂站写 `SITEID`。`templateOf`：报表做成模板，信号格清空（样式留着），厂站、上次查询的起点去掉。
- 校验：模板名为空或超过 `REPORTMODEL.REPORTNAME` 的 80 字节（`VARCHAR2(80)`）时不存。

## 报表页

`ReportPage`：报表窗口，版面与交互见 `docs/ui/rpt-window.md`。运行态和编辑态分开（第 2 节），建页时给角色，之后不变，同原报表工具分 `run-view`、`run-edit` 两种启动。

- 运行态 `Role::Viewer`（`arp_client` 的报表窗口）：左边报表清单（厂站 → 日报、月报、年报 → 报表，`groupReportsBySite`；可搜索，只在旧表里的标「旧版」；点开报表就运行一次，同原工具的运行程序）和所选报表的存档（`WEBREPORT`）；中间标题、只读的结果网格和一行运行情况。前后翻一个周期、选日期、「时段…」（起始时分、时间区段）、「运行」（F5，换日期不自动运行）；打印（Ctrl+P）、导出、存档。网格是整张的（行号列号都在，同现场报表工具；只有打印、导出不带）。点存档把存档的 HTML 用 `QTextDocument` 解析，按格摆回同样的网格只读显示（没有表格的旧存档原样显示 HTML）。没有设计的按钮，格改不了。
- 「运行」和 F5：先从库里重读报表定义（编辑态存的修改这一次就生效），再走 `startRun`：文档副本交给 hisstore 的 `QueryWorker`，在查询线程里按这条连接的配置另开连接运行引擎，跑完换上结果、写查询起点和时间区段（`saveQueryParams`）；窗口不卡。期间再运行以新的为准，换报表时作废。`runReport` 仍就地运行（宿主、自检、自动打印用）。
- 编辑态 `Role::Designer`（组态工具的报表组态，见下）：一页一张报表或一个模板。保存、另存为、另存为模板（`saveAsTemplate`）；改名称、周期、时间轴方向；「报表设置…」（行数列数、统计口径、整点分钟偏移、打印份数与自动打印）；公式栏（`fx`）；撤销、重做（整份快照，保存或换报表时清空）；「信号关联…」弹选信号窗（厂站 → 间隔 → 设备 → 点的树，按遥测或遥脉、分钟或秒级过滤，已选列表定顺序，统计类别、偏移、小数位、限值对这一批生效）；「时间关联…」（日报选小时或 15 分钟，时间偏移量）；「清除关联」；「查询时段格」（`toggleQueryRangeCell`）；合并、拆分；「运行试算」（在副本上运行，结论写在状态条和格的悬停提示，不改设计内容）。打开模板（`openTemplate`）时信号关联和另存为模板不能用。`setEditable(false)` 只读；`setFrameCommands(true)` 把保存、撤销、重做交给宿主的外框；`cellBar` 是网格上方的「格式与统计」条（原来右侧属性栏的内容，2026-11-30 收回页里，没有右侧属性栏）。
- 格式与统计条（`cellBar()`，对象名 `ReportCellBar`）：当前格、类型、信号名、统计（统计码或旧版取值）、小数位（`XIAOSHUWEI`）、偏移（时间单元格是时段偏移，信号单元格是附加偏移）、合格限值、粗、左、中、右，不适用的项收起；试算值和缺数原因在状态条和悬停提示。多选时只留统计和小数位，一次改到选中的每个适用的格。选信号窗（`SignalPickerDialog`）和数据面板拖出的信号缺省都是 2 位小数。
- 用了大字号的行（模板的标题）按字加高，存档网格也一样。

宿主接口：`new ReportPage(role)` 后 `setDatabase`。`newReport`、`openReport`、`openTemplate`、`saveReport`、`saveReportAs`、`saveAsTemplate`、`runReport`、`trialRun`、`archiveRun`、`openArchive`、`mapSignals`、`fillTimeAxis`、`toggleQueryRangeCell`、`refreshReportList`、`registrations` 不弹对话框，供宿主和自检调用；`isModified`、`modifiedChanged`、`pageTitle`、`titleChanged`、`undoStack` 与 `docs/ui/studio-frame.md` 第 3 节 `ConfigPage` 的同名接口一致（`pageTitle` 不带修改记号，由外框加）。

## 报表组态（组态工具）

`arp_report_studio`（`studio/`）：`registerStudio` 注册「报表组态」分区（排在图形组态后面）和页工厂（前缀 `report`），由 `arp_studio` 调用。

- 导航：「模板」下是内置模板和库里的模板，下面厂站 → 日报、月报、年报 → 报表。右键：新建报表…（厂站、类型、模板、名称，名称缺省厂站名加类型；按模板生成后马上存进库再打开，同原工具）、新建模板…、另存为模板…、删除报表、删除模板、刷新。删除先确认、先关开着的页。
- 页键：报表 `report:<REPORTID>`，库里的模板 `report:model:<编号>`，内置模板 `report:builtin:<REPORTTYPE>`。内置模板改了保存就存成库里的模板，页键跟着变。没有接库时只有内置模板能打开来看。
- 编辑页 `ReportDesignPage`：编辑态的 `ReportPage` 挂成 `ConfigPage`，保存、撤销、重做用外框的，格式与统计条在页里（组态工具没有右侧属性栏），登录的不是维护角色时只读；存了以后通知导航刷新。

## 导出与存档

`ReportExporter`：运行模式导出运行结果（缺数为 `*`），编辑模式导出设计内容（公式原文、信号名·取值类型、时段）。

- CSV：UTF-8 带 BOM（中文 Windows 的 Excel 靠它认出 UTF-8），行尾 CRLF，含逗号、引号、换行的字段按 RFC 4180 加引号。
- HTML：整页，标题是「报表名 周期」，文字全部转义。标题和表格居中，细线（`border-collapse`），只排用到的范围（`ReportDocument::usedRange`，后面空着的行列不画），中间的空格写一个空格占住宽高；没设对齐的格同屏幕上的运行结果（时段和文字结果居中，数值靠右）；存档、PDF、打印用同一份。
- PDF：同一份 HTML 经 `QTextDocument` 画到 `QPdfWriter`（Qt Gui），A4 纵向。
- 打印：见下一节。
- 存档：`ReportArchive` 把运行结果写进 `WEBREPORT`，可按报表列出、按编号读回。

## 打印

`ReportPrinter`（Qt PrintSupport）：内容与导出 HTML 相同，按打印机的可打印区域分页（字号按打印机分辨率换算）。

- 运行态的「打印」菜单：打印预览、打印（选打印机）、页面设置；份数与自动打印在编辑态的「报表设置…」里改。
- 份数取 `REPORTINFOU.PRINTCOPIES`（空或小于 1 按 1 份）。打印机自己支持多份时交给打印机；不支持时（如输出到 PDF）逐份重复。Qt 5.15 的 `QTextDocument::print` 在 PDF 上不重复份数，所以分页与重复由本模块自己画（`src/paged_render.cpp`，导出 PDF 也用它）。
- 页面设置（纸张、方向、边距）是本机的版面习惯，按报表编号存在 `QSettings`（`report/print/<编号>/…`），工作簿单元格版面（合并格、样式、列宽行高）则存进 `REPORTFILEINFOU`。

### 定时自动打印

`ReportAutoPrinter` 按 `REPORTINFOU.ISAUTOPRINT`（1 为打开）和 `PRINTTIME` 定时打印：

- **时刻**：`PRINTTIME` 是 `FLOAT`，按 OLE 日期解读（自 1899-12-30 起的天数，小数部分是一天里的时刻），只用小数部分；在界面上改时刻时保留整数部分。这是按列的类型和原系统的习惯推断的，待现场确认。
- **打哪一期**：上一个完整周期。日报每天到时刻打前一天，月报每月 1 日到时刻打上个月，年报 1 月 1 日到时刻打上一年。程序晚于时刻启动时补打这一期（只补最近一期）。
- **做法**：运行上一期（「现在」取检查时刻），按本机页面设置和份数打印，打完再把运行结果存进报表存档（`WEBREPORT`）。
- **不重打**：同一进程里打过的不再打；重启后看报表存档，本期已有打印时刻之后的存档就算打过。打印失败不算打过，下次检查（缺省每分钟）再试。
- **清单读不出来**：`reportFailed` 发一次，编号为 0（不属于某一张报表）；连续失败不重复发，读成功后复位，恢复后再失败再发。
- **数据有错不打**：运行报表时登记表读不出、历史读失败（`ReportRunEngine::run` 返回错误），这一期不打、不存档，下次检查再试；界面只给「自动打印失败：计算出错」，底层原文写进日志。

**由哪个进程触发：`arp_client`。** 理由：

1. 打印机接在值班工作站上，打印要走工作站的桌面会话和打印队列（Windows 的后台打印、用户的打印机设置）；`arp_client` 在这些机器上常驻（底部任务栏就是它的主窗口）。
2. 后台进程（`arp_scada`、`arp_hisstore`、`arp_front`、`arp_launcher`）可能跑在没有打印机、没有桌面会话的服务器上，常以服务方式运行，没法弹打印机或访问用户的打印队列；它们也不应链接界面和打印模块。
3. 多台工作站同时开着 `arp_client` 时，只让一台承担自动打印，避免重复打印：本机设置 `report/autoPrint`（`ReportAutoPrinter::isEnabledOnThisMachine`），缺省关闭，在接打印机的那台值班机上打开。两台都打开时可能在同一分钟各打一份。

`arp_client` 接入（归界面分道，本模块只提供类）：

```cpp
if (arp::report::ReportAutoPrinter::isEnabledOnThisMachine()) {
    m_autoPrinter = new arp::report::ReportAutoPrinter(database, this);  // 配置库连接，客户端持有
    connect(m_autoPrinter, &ReportAutoPrinter::reportFailed, ...);         // 写进告警或状态栏
    m_autoPrinter->start();                                               // 每分钟检查一次
}
```

## 公式

Excel 97 风格的子集，写在单元格里以 `=` 开头，存 `CELLINFOU.COMMENT1`（`CELLTYPE=1`）。

由计算引擎 `arp_calc`（`qt/src/calc`，Lua 5.4 沙箱）执行：公式先翻译成 Lua，函数库与计算量共用一份。每个不同的公式在一次运行里只编译一次；求值前先取齐它引用的单元格和区域（引用其他公式单元格时在这里递归，带缓存和循环引用检测），再执行一次，Lua 执行不嵌套。

- 运算符，优先级从高到低：百分号 `%`、负号、`^`、`* /`、`+ -`、字符串拼接 `&`、比较 `= <> < > <= >=`（结果 1 或 0）。支持双引号文字字面量与 `TRUE`/`FALSE`。
- 引用：`A1`、`$A$1`；区域 `A1:B3` 只能作函数参数。
- 函数：经 `arp_calc` 支持约 66 个 Excel 97 函数，含统计汇总（`SUM AVERAGE MAX MIN COUNT COUNTA COUNTBLANK PRODUCT MEDIAN STDEV VAR SUBTOTAL COUNTIF SUMIF SUMPRODUCT`）、逻辑信息（`IF AND OR NOT TRUE FALSE ISERROR ISNUMBER ISBLANK ISTEXT ERROR.TYPE`）、数学三角（`ROUND ROUNDUP ROUNDDOWN INT TRUNC CEILING FLOOR EVEN ODD ABS SIGN SQRT POWER MOD PI EXP LN LOG LOG10 SIN COS TAN ASIN ACOS ATAN ATAN2 RADIANS DEGREES FACT COMBIN`）、查找引用（`VLOOKUP INDEX MATCH ROWS COLUMNS`）与文本（`TEXT LEN LEFT RIGHT MID CONCATENATE TRIM`）。
- 取值：
  - 信号单元格取运行结果的原值（不经小数位截断）；没有历史数据是缺数。
  - 文本、数值单元格的内容能解析成数字就是数字；公式引擎开启 `setAllowTextResult(true)` 后，支持文字公式和文字单元格直通显示。
  - 直接引用空单元格或非数字文字（算术运算时）得到缺数。区域里的空单元格和文字被统计函数跳过，与 Excel 一致。
- 缺数与错误：任一参与运算的值缺数，结果缺数；语法错、除数为零、循环引用是错误。两者运行时都显示 `*`，属性栏写出原因。`ISERROR` 对两者都为真，`IF(ISERROR(B2), 0, B2)` 可把缺数换成 0。
- `ROUND` 按 Excel 舍入（半数远离零，先按 15 位有效数字规整，2.675 保留两位得 2.68）；单元格最终显示的小数位按 NS3000-S 原行为向零截断。`MOD` 结果与除数同号，不截成整数。
- 每个公式单元格只算一次；循环引用（`A1=B1`、`B1=A1`）和超过 256 层的引用链得到错误，不会无限递归。

不支持（Excel 2007 以后）：

| 函数 | 替代写法 |
|------|----------|
| `IFERROR` | `IF(ISERROR(表达式), 替代值, 表达式)` |
| `SUMIFS` | 多段 `SUM`/`IF` 组合 |
| `COUNTIFS` | `COUNT` 加 `IF` 条件 |
| `AVERAGEIFS` | 辅助列再 `AVERAGE` |

## 自检

| 目标 | ctest 名 | 内容 |
|------|----------|------|
| `arp_report_formula_check` | `report_formula` | 公式（经 `arp_calc` 执行）与整表求值：优先级与比较、文本数字、区域、缺数与错误、舍入、引用写法、碰不到沙箱内部、循环引用与长引用链 |
| `arp_report_run_check` | `report_run` | 用 hisstore 的 `RelationalBackend` 写入已知曲线，运行日报、月报、年报逐格核对：时刻值、最大、最小、时间加权平均、电量、遥测积分、附加偏移、秒级登记、按 `SIGID` 找登记、无效品质与没有登记、晚于现在为空、月报超出本月为空、公式引用信号、没有数据库。参数同 `report_store` |
| `arp_report_page_check` | `report_page` | `--check`：临时 SQLite 库上走一遍报表页后退出——编辑态新建日报、读登记、信号关联与时间关联、格里写公式、保存、打开、另存为、长公式与合并格、超长拒绝、没有配置库时不崩；运行态清单、运行读历史、存档；两态分开（运行态改不了格、没有设计的按钮，编辑态没有运行打印存档，编辑态存的修改运行态下一次运行就生效，只读，外框接管保存撤销）；模板（内置模板的版面、存成库里的模板、报表另存为模板、按模板建的报表运行后标题和查询时段）；报表窗口——换日期不自动运行、翻周期、存档清单与打开存档、公式栏、撤销重做、试算不改设计、多选改小数位、列宽、查询时段格、左栏收起、选信号窗。`--snap <目录>` 另存五张截图 |
| `arp_report_studio_check` | `report_studio` | 临时 SQLite 库上核对报表组态分区：注册、导航列内置模板、内置模板改了存成库里的模板（页键跟着变）、按模板建的报表列进导航、编辑页的属性和保存撤销交给外框、只读、打不开的键写信息输出、没有接库时只有内置模板能看。参数同 `report_store` |
| `arp_report_export_check` | `report_export` | CSV（BOM、CRLF、加引号）、HTML（转义、标题、缺数）、PDF 文件头、写不了的路径报错；临时 SQLite 库上存档进 `WEBREPORT`、列出、读回 |
| `arp_report_print_check` | `report_print` | 不用真实打印机，打到 PDF：打印设置的存取与 OLE 日期换算、本机页面设置、两份的页数是一份的两倍、报表页的打印接口；定时自动打印——不到时间不打、到时间打上一期（日报、月报补打）、同一进程与重启后都不重打、第二天再打、没打开的不打、本机开关 |
| `arp_report_store_check` | `report_store` | 临时 SQLite 库上的存取：新建、读回、按行同步、`RPTTIMECELLU`、不解释的列原样保留（含 NULL）、超长拒绝且库不变、模板（旧系统的行、存模板、读回、按模板新建、另存为模板、删模板）、另存为、清单、旧表读入、坏行处理、删除。参数：`<arp_db_sqlite> <01_schema.sql>` |
