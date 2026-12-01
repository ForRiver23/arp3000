# 交接：剩余工作总表（2026-11-13，额度暂停时）

> 归档说明（2026-12-01）：本目录为 2026 年 11 月中旬分道协作期间的历史交接快照，其中提及的临时分道分支（`lane/*` 等）已清理，待办项多已落地或变更，**请勿将其视为当前工程现状**。当前界面规范以 [docs/ui/](../ui/) 为准，各模块当前实现、命令行与缺口以 `qt/src/<模块>/README.md` 为准。

额度恢复后从这里接着做。各分道的细节在同目录的分道文件里：

| 分道 | 文件 | 分支 | 负责的目录 | 模型（用户指定） |
| --- | --- | --- | --- | --- |
| 界面 L6 | [l6-ui.md](l6-ui.md) | `lane/l6-ui-dev` | ui、studio 外框、canvas、symbols、client、realtime 的视觉部分，docs/ui | Opus 5.5，effort xhigh |
| 性能 / 平台 | [perf.md](perf.md) | `lane/perf` | rtdb、scada、hisstore、netbus、standby | Opus 5.5，effort xhigh |
| 协议 | [protocol.md](protocol.md) | `lane/protocol` | protocol、front、proto_debug、commcfg（本轮另可在 config 里只增不改） | Opus |
| 报表 / 计算 | 见下文「报表与计算」 | `lane/report` | report、calc、third_party | Opus |
| 简单修改 | [cleanup.md](cleanup.md) | `lane/cleanup` | 按任务指定 | Haiku 5.5，effort xhigh |

## 〇‴、图形组态与运行画面：本轮暂停时的待办（2026-11-17 晚，用户要求先记下待办再休息）

- 基线 `lane/l6-ui` = `main`，整树 146 项 ctest 全过（Linux）。本轮提交（只列最后几笔）：编辑时开关类按分位画（e224078）、
  装置模板页与 CMake 预设（cfc46dc、02a295d，助手代理做的，已审已合）、曲线与统计图整图和「曲线配置」页（d6b3b6e，格式 16）、
  控件的动态数据连接与运行画面画基本图形（de1da59，格式 17）、字体下拉框的版面检查（666d800）、变压器接线方式与无源设备不关联
  数据（2c88870，格式 18）。0702261 那一轮 Windows CI 只坏在字体下拉框的版面检查，666d800 已修；最新一轮 CI 结果没看到，
  恢复后先看 `gh run list --branch main`。
- **待办（按用户提出的先后）**：
  1. （已做，2026-11-19）A/B 双网元件：5006 双网装置、5007 双网交换机、5008 双网计算机，画面内容第 19 版；遥信值 1 为正常
     仍待现场确认（docs/ui/sld-runtime.md 5.2）。
  2. （已做，2026-11-19）新能源动态元件：2001 储能SOC、2002 光伏出力、2003 风机出力、2004 风向、2005 日照，画面内容
     第 20 版。储能功率为负是充电、为正是放电，按发电为正的习惯，待现场确认（docs/ui/sld-style.md 第 12 节）。
  3. （已做，2026-11-19）用基本图形自己组合图元：画面上选中后右键「存为模板…」，出现在导航「模板」页签，拖到画面上整组
     放下；存在 SYMBOLFILEINFO（GRPID 7）和 FILECONF（FILETYPE 7）。FILETYPE 7、GRPID 7 是本程序的约定，现场的
     NS3000 是否另有占用待确认。
  4. （已做，2026-11-19）单线图编辑器的快捷键：见 docs/ui/studio-frame.md 4.2「快捷键」一行，「画面」菜单「快捷键一览…」。
  5. （已做，2026-11-19）前置运行中重装配置：`--db` 时跟库的配置版本，按端口只停、重建改了的端口，见
     `qt/src/front/README.md`「运行中重装配置」，自检 `front_reload`。
- **本轮留下的小尾巴**：
  - （已做）历史曲线、统计图在运行画面上已接入历史存储（`HTDAYSTORE_DATA` / `HistoryBackend`，`ChartHistoryLoader`）。
  - 控件的「遥控性质」按本系统的遥控方式显示（监护遥控 / 禁止遥控），NS3000 原意待现场确认（docs/ui/sld-runtime.md 8.2）。
  - `canvas_palette` 自检在整树并行跑时失败过一次，单独重跑 4 次都过，没查到原因，再出现时取输出看。

## 〇⁗、重复实现的检查（2026-11-19，用户「检查代码质量是否可以将部分重复实现方法改造成公共方法或者库文件」）

按函数体在 `qt/src` 里找跨文件完全相同的实现（5 行以上），再看同名的文件内小工具。

- **已经并成公共的**：
  - 图元摆放几何（旋转、翻转、缩放的变换和端子位置）：编辑场景、运行场景、电压识别三份 → `arp_canvas` 的 `element_geometry.h`。
  - 按 id 找图元：画布模块 5 个文件各一个 `findElement` → `CanvasSceneData::findElement`。
  - 数据库结果值读整数：历史存储、计算、主备同步（两处）、五防各一个 `integerOf`，历史查询的 `longOf` → `DbValue::toInteger`、`readInteger`。
  - 导出用的 CSV 字段：历史查询、报表、点核对、通讯监视记录、组态 5 份 → `arp_ui` 的 `csv_text.h`（组态原来的 `csv_text` 搬过去）。
  - 守护进程的退出信号：arp_rtdbmng、arp_scada、arp_rtcalc、arp_hisstore 各一份 → `arp_core` 的 `stop_signal.h`。
  - 选择窗的树筛选：选点窗、选设备窗 → `arp::ui::TreeFilter`。
- **看过、留着不并的**：
  - `scrubPassword` 两份：一份在 `arp_db`，一份在驱动插件（单独的动态库，经 C 接口），跨了插件边界。
  - 表格模型的 `rowCount`、`columnCount`、`flags`：Qt 模型的样板，各模型的列不同。
  - 导入的 `CsvParser::splitCsvLine`：会去掉字段两端空白，语义与导出的不同。
  - 历史查询、报表的选点窗筛选：还按类型、勾选状态筛，不是同一个逻辑。
- **还可以并、没做的**（量大或跨多个分道，等用户定）：
  - 自检的小工具：`expect`、`errorStream`、`pumpUntil`、`expectTrue`、`expectEq`、`waitUntil` 在四十多个自检程序里各写一份；性能自检的 `steadyNs`、`formatNs`、`percentiles` 在实时库和 SCADA 两份。可以做一个只给自检用的头文件库（如 `arp/test/check.h`）。
  - 几个 Qt 产品程序 `main` 里的 `printUtf8`、`printError`、`takeValue`、`parseSize`：可以并进 `arp_core_runtime`，与 `arp_core` 的 `Cli` 对齐。
  - Modbus RTU、TCP 两套会话的 `stamp`、端口通道的 `onControlTimer`；主备同步的 `putU64` 两份；通讯监视与登录通道的 `channelName`。
  - 粘贴时的新号 `nextIdWithPrefix` 每次扫全部 id，粘贴几千个图元是平方级。

## 〇″、当前状态与剩余工作（2026-11-17）

- 基线 `lane/l6-ui` = `main`，整树 145 项 ctest 全过；CI 三个作业（Linux、Linux 演示、Windows MSVC）全绿，Linux 作业另连
  ClickHouse 与 MySQL 容器核对。rtdb 布局 14。不再启动开发子代理；注释与文档同步交给 Haiku 5.5 子代理（CLAUDE.md）。
- 已做完（不再是遗留）：arp_db 按配置对象装载、导入（只写目标表的列、校验必填、映射生效、示例能导入）、组态合成库与示例画面同一套点、
  通讯组态树、数据库维护导入导出备份恢复、历史与曲线查询、报表保存走事务、实时计算进程 arp_rtcalc、客户端接报表。
- 2026-11-17 已做：运行画面读库（4f4b0a6）、主备节点产品程序 arp_standby（6c307fd）、安装清单与启动器样例（7cb9af3）、
  全部程序 -v 与「关于」（18086c9）、崩溃报告与运行日志（a5bc160）、遥控来源与远方/就地（9001c7b，实时库布局 13）、
  历史数据支持 ClickHouse（924e58a）、SQL 方言统一（ae895fc）、Windows CI 修好（b13f7b4、700fd22、9e2fda5）、实时库按配置库定容量（e24bfda）。
- 2026-11-17 第二批已做（c16e076、0d997bf、6822316、87d641e、316bf89、761ba55、953aa27、05c9b07、ecdd041）：scada 启动和升主时按断面接续值、品质、越限状态、未确认标志（c16e076），冷启动的无效点不再记 0→1 变位，重启后第一次真实变位照常记（953aa27）；scada 运行中按配置版本原地重装（953aa27），rtcalc 运行中换计算器（05c9b07）；人机 arp_client 运行中按配置版本重装运行目录和画面，改了画面类的表时当前画面整幅重载，只改点名等时不收起信息卡（ecdd041）；rtcalc 启动和升主时预热，引用后面计算量或自己的点不再因头一轮写成无效（0d997bf）；前置端口启动、停止时点置无效并写明原因（6822316）；现场数据心跳（761ba55）：前置每秒写，人机 10 秒无心跳按断开，分钟、秒级历史按无效存，备机同步写心跳；实时库布局 14（头 168 字节），arp_rtdbmng `--config-poll-ms` 定时发布配置版本，`arp/operate/config_watch.h` 给各进程判断改了哪些表；数据浏览器不再用库里的 REALVALUE 冒充现场值（316bf89）；主接线图的可信度不再按时标远近判，只看品质位（87d641e）。整树 145 项 ctest 全过（Linux）。说明见各模块 README 与 docs/data/online-modify.md 第 8 节。
- 重启的效果（2026-11-17 核对）：只重启 `arp_rtdbmng` 时数据不断、不跳。全部进程重启时段是新的、空的：点在前置的链路建立、召唤数据到达前是无效或无值，冷启动不记假变位；人工置数、封锁和未确认标志由 scada 恢复；配置、事件、历史留在数据库，`arp_hisstore` 没运行的时段历史有缺口。
- 2026-11-17 第三批已做（0ae1bdc、ce739e0、2189db5、600d0a0、885f029、3e46c69、783b221、a9a3b0e）：
  - 导入（0ae1bdc）：ICD、CID 的编号接在库里现有的最大号后面（`ImportSession::renumberSclKeys`），不再从 1001 起覆盖已有模板；数据对象名按所在 LN / LN0 命名；`ICDFILE` 存原文件的字节；厂家写 `COMPANYNAME`；预览显示 desc、dU；每次导入在同一个事务里记一个在线修改版本，操作人取组态工具的登录名；校验查同一装置内重复的 POINTID、SEQINNODE 和 CPUADR+FUN+INF。
  - 启动图标（ce739e0）：一套代码画的图标（`qt/src/ui/tests/app_icon_painter.cpp`），有界面的程序亮色底、白色图形，后台程序共用石墨底、彩色图形；`cmake/products.cmake` 的 `ARP_PRODUCT_ICONS` 给每个产品程序设图标；`--generate-app-png` 重画 PNG，`--export-ico` 生成 `.ico`，自检核对两者。
  - Qt 自带对话框的中文（2189db5）：`arp::ui::QtTranslation` 装 `qtbase_zh_CN.qm`，安装到 `bin/translations`；Linux 需要 `qttranslations5-l10n`；自检 `ui_qt_translation`。
  - 树与表格（600d0a0、885f029）：树形视图的展开改为小方框里的 + / −，分支是点线，导航不画节点图标，行高为字高 + 2；表格列宽按内容展开、多余宽度留空（`arp::ui::DataTable::fitColumns`）。
  - 画布与图元（3e46c69、783b221）：非开关指示（光字牌、信号灯、压板、远方就地、网络状态等）变位后闪烁直到确认，并按值给出合、分、不定的位置；曲线、二次、运行状态、四遥图元重画；新增 5003 五防、5004 投入退出、5005 时间（GRPID 5，GRATYPE 0）；`SymbolColors` 新增仪表、曲线和数码管颜色；`--snap` 另出黑底样张。
  - 横向开关（a9a3b0e）：断路器、隔离开关、接地刀闸各加横向一种（GRAID 101～103），设备类型同竖向。
  - 文档：`qt/src/import/README.md`（新建）、`qt/src/ui/README.md`、`qt/src/symbols/README.md`、`qt/i18n/README.md`、`qt/BUILD.md`、`docs/ui/studio-frame.md`、`docs/ui/sld-style.md`、`docs/ui/sld-runtime.md` 已按上面的改动同步。
- **第二批的遗留（待做或待定）**：
  1. （已做，2026-11-19）前置运行中按端口重装配置（`--db` 时）。只读 `front.ini` 时仍要重启前置。
  2. scada 的变化死区（`SENSITY`）：`ScadaRuntime::applyAnalog` 判变化小于死区时不更新运行库的值，但回写断面时把旧值写回去（`scada_process.cpp` 取 `result.row.REALVALUE`），前置刚写进的新值被换回旧值，断面在新旧两个值之间闪。没改，要先定死区对显示的含义（只挡变位和越限，断面也不跟，还是断面照跟），定了再改。
  3. （已做）重启 `arp_rtdbmng` 接管仍在用的段（85997b2）：断面、队列不动，各进程不断开，启动器不再因此停掉依赖进程；只有没人挂接的残留段才重建成空段。scada 全部重启后未确认标志从库里补回（c9a0542）。Linux CI 构建的并行数限制为 CPU 数，`ARP_JOBS` 可覆盖（ae73d81）。
- **剩余工作（2026-11-17 核对过，不等用户就能做，按建议的先后）**：
  1. **实时库容量（e24bfda，已做）**：`arp_rtdbmng --db-config` 按配置库 RTANALOG、RTDIGITAL、RTPOWER 的行数定点数上限
     （1.5 倍，有下限），连不上库退回 20000、40000、5000；队列深度随点数定；建段前打印容量来源和全部容量。写不进时前置、
     scada、rtcalc、备机报「实时库容量不够」或队列满（每类每分钟一条）。`launcher.ini.example` 的 arp_rtdbmng 传 `--db-config`，
     就绪超时放宽到 30 秒。自检 `rtdb_capacity`、`front_capacity`；整树 145 项 ctest 全过。说明见 qt/src/rtdb/README.md「容量」。
  2. Windows 上 scada_process 偶发超时（见下面 CI 一条）。
  3. （已做）MySQL 上整段流程验证：新增 `arp_mysql_flow_check`（ctest `mysql_flow`），CI 设 `ARP_MYSQL_HOST` 时在隔离临时 MySQL 8.0 库套用 `mysql/01_schema.sql` 跑组态保存、画面保存、导入、scada 事件入库、报表五条主流程，并修复 `DECIMAL(38,10)` 与 `DATETIME` 兼容问题。Oracle、达梦这里没条件验证。
  4. （已做）翻译 `.ts` / `.qm` 已按组态工具及其链接的界面模块重新 `lupdate`、补齐英文译文并 `lrelease`。
  5. 编译告警 13 条：scada process_check 8 条缺字段初始化；Qt 过时接口 5 条（netbus 的 QAbstractSocket::error、
     canvas 的 decision_policy_codec、dbcfg_schema 的 QString::split）。
  6. 性能没做的：scada 事件入库每条语句一次提交、告警风暴未测；10 万遥测时 scada 常驻约 630 MB 没查；arp_rtcalc 逐点读断面；
     arp_rtcalc 的 FUNCTABLE 仍在 `calc_config_source.cpp` 里直接查（arp_config 已有 RTCALCULATION 的装载，没有 FUNCTABLE）。
  7. （已做）协议小遗留：Modbus RTU/TCP 会话重建时排队写命令回反馈；新增 `CanPortChannel` 与 `proto_debug` CAN 解析；通讯组态撤销栈接入 `StudioWindow` 的编辑菜单；端口页装置表按 `CommTreeEditor::portOfUnit` 兼容只靠 `(NODEALIAID, SECTID, MAINPORTINSECTID)` 挂接的旧装置。
  8. （已做）整理：ROADMAP 的勾已更新；`qt/src/draw`（`arp_draw`）已退役移出代码树与顶层 CMake。system_flow 收尾挂起只出现过一次。
  9. （已做，2026-11-26）远端旧分支已全部清理：删除 `product/integration`（`cd4f56b7`，已合入）、`lane/l6-ui`（`4e409e3e`，已合入）、`hark/sld-table-modbus-autofill`（`ee351fba`，已合入）、`cursor/ui-login-realtime-studio-taskbar-e843`（`dacbb5a3`，PR #35 已关闭不合）与 `cursor/minute-level-perf-62b1`（`62e9e3c4`，PR #34 已关闭不合）；远端与本地仅保留 `main` 和 `dev` 并保持同步一致。
- **第 6 项 ClickHouse（924e58a，已做）**：hisstore 的第三个 `HistoryBackend`，表和列不变（HTDAYSTORE_DATA），
  段与行的换算与关系库共用（`src/segment_row.*`），HTTP + RowBinary，读用 FINAL、边收边解，清理按配置库 HTDAYSTORE
  的存储方式取登记号后 ALTER DELETE；`conf/history.ini`（与 database.ini 同目录，没有就是关系库）选后端，arp_hisstore、
  客户端的历史查询、曲线、报表都按它；建表脚本 `db/ghlxagc-scada/clickhouse/01_schema.sql`。本机装不了 ClickHouse
  （下载站被网络策略拦，嵌入式 chdb 的安装运行被权限拦下），本机对自检里的替身核对；CI Linux 作业起 ClickHouse 24.8
  容器跑同一套一致性核对，9e2fda5 那一轮在真 ClickHouse 上通过。
- **第 7 项 SQL 方言统一（ae895fc，已做；原先查实的情况如下）**：连库是统一的（arp_db C 接口 v3 +
  按名加载的驱动 + `arp::db::Database`，没有模块绕过它用 QtSql），但各库写法不同的地方散在 10 多处各写一份：日期参数
  `TO_DATE`（history、wf、report、operate/modify、standby、hisstore、studio_store、canvas picture_repository、dbmaint）、
  标识符引号、分页、开事务语句。规则不一致，**MySQL 上多半跑不通**：studio_store 和 picture_repository 把「不是 SQLite」
  都当 Oracle 写 `TO_DATE`，studio_store 和 import 一律用双引号（MySQL 不开 ANSI_QUOTES 时是字符串）；import 自己发
  BEGIN 不用 `arp::db::Transaction`。CI 只跑 SQLite，所以没暴露。做法：arp_db 加公共 `SqlDialect`（种类、引号、日期参数与
  读取、分页、当前时间、IN 上限），`Database` 给出它，各模块换掉自己的副本，加方言自检和 CI 的 MySQL 服务容器。
  **做法（ae895fc）**：`arp/db/sql_dialect.h` 的 `SqlDialect` 是唯一一份；MySQL 驱动连上后把会话设成 ANSI_QUOTES，各模块统一写
  标准 SQL（标识符双引号）；上面几处 MySQL 问题和 import 的事务都改了；dbmaint 数据库维护的日期字面量也补了 MySQL。
  自检 db_dialect（SQLite 真跑，CI 的 mysql:8.0 容器上再跑）。CLAUDE.md 加了规则。Oracle、达梦这里没有库可连，
  写法沿用原来已在用的 TO_DATE / TO_CHAR / ROWNUM，没有新变化；MySQL 上其他模块的整段流程（组态、画面保存、导入）
  还没在真库上跑过，CI 只核对方言这一层。
- **CI**：9e2fda5 第一次三个作业全绿（Linux、Linux 演示、Windows MSVC），真 ClickHouse 容器上的一致性核对通过（hisstore_query，
  40 秒），Windows 上崩溃报告（minidump、launcher 的 crash 事件）、正常停止、Symbols (PDB) 都实测通过。72219f3 两个 Linux 作业
  全绿，MySQL 8.0 容器上 db_dialect 通过（ANSI_QUOTES、日期参数、分页）；Windows 上 scada_process 一次超时（重启 scada 之后写库
  的核对全部等不到，前一轮同样代码通过），重跑后三个作业全绿，按偶发记：Windows 上 scada 被强制结束再起来之后，偶尔写库
  15 秒内看不到（scenarioManualRestart 往后连锁超时）。还没查原因，候选是 SQLite 热日志恢复或与校验连接的锁。
- system_flow 只挂过一次；d3a08fd 后停进程前先分离实时库、总结行立即刷出；整树跑时用 scratchpad `fd/watch.sh` 取栈。
- **等用户答复**（另有：报表聚合格是否改走按时段聚合；导入的数据包是否记在线修改）：
  1. 五防：闭锁退出或按设置允许时是否要二次确认「五防未通过仍要下发？」；闭锁退出时预演是否放行违规票项（现放行）；
     独立五防装置是否允许前置和客户端各连一次；WFTYPE 取值；WFEXP 样例、RULETYPE/VALID、规则与提示对应、CLOSERULEID/
     TRIPRULEID、SITEID；串口还是 WFHOSTCFG 及厂家规约；TICKETITEMFILEID；各票取值（qt/src/wf/README.md）。
     界面：已登录仍输口令、监护人规则、预选反向操作、值班负责人只记名、票编辑即存、操作票列表只列未完成。
  2. 计算：RTCALCULATION/FUNCTABLE.EXPRESSION 原文样例，SIGNALTYPE/SIGNALID，RTSCRIPTEXPRESSINFO，结果品质是否继承输入标志。
  3. scada 是否读 SYSINFOTABLE 其余参数（OPERTIMEOUT、YKOPERCHECK 等）。
  4. 在线修改：CONTENTBEFORE/AFTER 格式、表号、MODIFYTYPE/DBTYPE/INDEXTYPE、SAVEHISTORY；包导入是否记修改；删建装置按点记还是按表记。
  5. 界面：四份设计稿末节的问题；主变低压侧电压原系统怎么存；非标电压就近着色；逆变器分两侧；溢出、检修位不算通讯中断。
  6. 远方/就地（按默认做了）：位置信号合（1）为远方、分（0）为就地；急停也按远方/就地拦；本站不区分工作站。
  7. 现场取值：HTOPERATIONLOG.CTRLTYPE 101–103（人工置数、封锁）、RTDIGITAL.ALARMSIGNALTYPE（暂 0 事故 1 预告 2 告知）、
     MAINSLAVESTATUS、MODIFYRESULT、通讯组态与调度转发的取值（comm_conventions.h、dispatch_convention.h）。
  8. 报表：REPORTFILEINFO(U) 格式、REPORTINFO1/REPORTMODEL/RULEINFO(U) 用途、PRINTTIME、WEBREPORT、OFFSETTIME。
  9. 系统维护是否要比超级用户组更细的权限位。

## 〇′、第二次恢复（2026-11-14）

- `front_dispatch` 偶发失败查清：与 e016f58 无关，是附着方在 arp_rtdbmng 建段前轮询 `QSharedMemory::attach()`，
  创建又删除 Qt 内部锁信号量，宿主恰好拿到它时建段失败退出（基线上也约三次一败）。c59cb02（rtdb，键文件出现前不 attach）、
  474a972（front 自检先 SIGTERM 宿主，不留残留段）。之后单跑 30 次 0 失败。
- 基线 `lane/l6-ui` = 964bd7f（含 e016f58、上面两处修复），整树 110 项 ctest -j3 全过，已推送。
- 分道重新开工：界面（调色板补丁 → 电压等级自动识别 → 通讯中断显示核对品质位 → 9～12 设计稿）、
  性能（事件同步补丁 → hisstore 午夜写库不阻塞采样 → 实时计算进程接 arp_calc）、
  数据（dbmaint 页补丁收尾 → 实时窗口接真实数据路径 → 对点页 → 统一在线修改提交入口）、
  简单修改（编译警告、死代码、两处界面文字）。协议分道等五防资料，暂不开。

## 〇、第二次暂停时的状态（2026-11-14）

- 基线 `lane/l6-ui` = 26a6d85（GitHub 上），整树 110 项 ctest 全过。
- **已提交但未合入基线的分道成果**（续做时主线先验收合入）：
  - `lane/l6-ui-dev` e016f58（主接线图右键人工置数/封锁）：合入后整树 ctest 里 `front_dispatch` 失败一次，未推送。续做第一步：merge 基线后单跑和 `-j3` 全跑 `front_dispatch`，查是否与 e016f58 有关（也可能是该自检偶发）。
  - `lane/cleanup` 20419e2（实时数据窗口人工置数，分支上自测 111/111）。注意：实时六页仍是样例数据，没接实时库断面——是否接 LiveDataSource 待定。
  - 其余分道以各自 docs/handoff/<分道>.md 为准（暂停前各自停在干净提交）。
- **等用户的事项**：五防资料（若拿不到，是否先用模拟五防机和合成规则做框架）；程序启动图标是否也改朴素；第三节其余各项。
- ~~远端旧分支 `cursor/*` 两个仍在，需用户删或放开权限。~~（已于 2026-11-26 在远端删除）

## 一、基线与流程

- **基线是 `lane/l6-ui`**（用户指定）。各分道在自己的分支上做，主线（Opus）验收、整树构建、跑全部 ctest，通过后合入 `lane/l6-ui` 并推送。各分道不 push。
- 合入时用「失败即停」的做法：合并冲突、构建失败或任何一项 ctest 失败都不推送。
- 构建：`cmake -S qt -B <构建目录> -DCMAKE_CXX_COMPILER=g++`，`cmake --build <构建目录> -j3`，`QT_QPA_PLATFORM=offscreen ctest -j2 --timeout 400`。暂停时 `lane/l6-ui` 整树 92 项 ctest 全部通过。
- 工作树：`/home/user/arp3000`（lane/l6-ui），`/home/user/arp3000-wt/{ui,perf,protocol,report,cleanup}`。容器回收后从 GitHub 重新克隆 `lane/l6-ui`，各分道从它重新开分支，按分道文件续做。
- 2026-11-17 分支清理（用户要求）：`main` 快进到 `lane/l6-ui`，以后与基线一致；`product/integration`（cd4f56b，已全部并入基线）本地和
  GitHub 都删；GitHub 上两条旧分支删除——`cursor/ui-login-realtime-studio-taskbar-e843`（dacbb5a3fc8576ce5bdd1585ab5e02016a7237ff，
  10 个提交未并入基线）、`cursor/minute-level-perf-62b1`（62e9e3c459fc90f9f7426dbfac3926e56b3373ff，用户定的「不合」）；需要时按这两个
  提交号找回。六个分道工作树和本地分支（全部已并入基线）移除，此后不再用子代理。

## 二、用户已拍板的决定（按时间）

- 冲突时以 product/integration 为准（客户端任务栏、登录框、实时窗口保持浅色纸面）；性能分支 minute-level-perf 不合；之后改为 **lane/l6-ui 是基线**。
- 不频繁开子代理，用常驻代理续发消息；界面和性能用 Opus 5.5 xhigh，简单修改用 Haiku 5.5 xhigh。
- 元件属性：双击打开，**模态**；按元件种类显示不同属性（「设备」「数值量」照 NS3000 截图）。
- IEC 104：主站和子站都要产品可用；**正向隔离做，反向隔离不做**；正向周期上送用 COT 20；CP56 时标缺省 **UTC**；主站周期缺省总召 15 分、电能召唤 15 分、对时 1 小时；CHECKTIMEALIAFRONTER 不用。
- 数据中断显示：开关和状态信号白底，数值量 `***`，画面提示加「定位」按钮（主接线图唯一的按钮）。
- 分级告警：声音由独立进程 `arp_soundplay` 播放；事故长鸣到确认、预告和越限响 3 次、告知只闪不响。
- 报表公式与计算量**共用 arp_calc，内核 Lua 5.4**（已入库，与官方源码逐字节一致）。
- **放开 Qt PrintSupport**（报表、告警打印）；报表定时自动打印由 arp_client 承载。
- 双机同步排给性能分道（①已完成）。
- 五防：两种方式都支持（一体化 + 独立装置），校验加操作票全套；**安全兜底暂不改**（scada_process.cpp 把五防结果和操作人/监护人写死为通过，五防模块完成时一并换成真实结果）。
- 界面只写给运行和维护人员看的话（已写进 CLAUDE.md）。
- 系统维护拆成独立程序 `arp_maint`；悬停信息卡要做；界面任务顺序不变。
- 人工置数：是否产生告警、转发调度是否带置数标识、重启/切换后是否保持，**三项都做成可配置**。
- 元件与文字描述要分离。
- 通讯组态树：通讯板卡下挂可增减的虚拟串口、虚拟网卡；串口配参数、规约、挂装置；网口配规约、端口、规约参数；采集为对下，监控为对上。
- 2026-11-14：数据库维护的导入、导出、备份、恢复排进计划；备份设计 D1–D10 全部按建议（docs/data/backup-design.md）。
- 2026-11-14：通讯组态树 Q6 规约参数写进 CFGCOMMPORT.RESINFO（键=值，front.ini 可覆盖），其余 Q1–Q5、Q7、Q8 按协议分道的假定。
- 2026-11-14：五防先用**模拟五防装置和合成规则**做框架（协议分道 arp_wf；取值约定集中一处，真实 WFEXP 语法与装置规约等资料到了再接）。命令字段由性能分道加，scada 放行的切换单独一个提交，等客户端（界面分道）把五防结果填进命令后一起合。
- 2026-11-14：`RTCONTROL.WFINVALIDYK` 非 0 = **五防不可用（五防机超时、断线）时仍允许该遥控**，不是免校验；平时照样要五防通过。
- 2026-11-14：**调度经 IEC 104 转发的遥控要经五防**：前置转发通道先调五防校验，结果填进命令；五防或 scada 拒绝时回调度否定确认。
- 2026-11-14：**五防闭锁 WFLOCK 是总开关**：投入时 NEEDWFCHECK 非 0 的遥控必须五防通过（不可用时按 WFINVALIDYK 放行），其余遥控不查；
  退出时都不拦，只记五防结果；ISWFEXIST 为 0（站里没有五防）时都不查。客户端、前置、scada 按同一规则。
- 2026-11-15：界面 L6 实现报表窗口、报文监视、历史数据查询、曲线查询；设计稿末节的问题**按默认做**：报表设计留在客户端（维护角色可改）、
  换日期点「运行」、暂不合并单元格、手动存档 + 自动打印时存档；报文监视双网六列缺省隐藏、只在界面过滤、自有 UTF-8 文本格式、
  收发深蓝深绿；历史查询 14 类事件、一页 500 条、导出 10 万、最多 8 点、越限按 scada 记录、含义不明显示原值；曲线遥脉与遥测
  同一层级加类型筛选、缺省阶梯可切折线、最多 8 条、实时窗口 10 分钟/1/4/24 小时、电量回零或换表段不计并标出。
- 2026-11-17：导入向导的**列映射要生效**（校验和导入都按映射改过的行做；目标列写 SIGNALID、SIGNALNAME 时按行所去的表换成该表的
  编号列、名称列；清空目标列 = 不导入）；**导入工具的映射页和校验结论可以写库的列名**（已写进 CLAUDE.md）。
- 2026-11-17：**不再启动子代理**，后续工作由主线自己做。
- 2026-11-17：遥控、遥调要能区分来源（本站人机、操作票、调度转发……），写进 HTOPERATIONLOG.ORIGSTATION；
  **按来源的限制用「远方/就地」投入/退出实现**：就地时拒调度来的遥控遥调、本站照常（本站在远方时是否也拦，做第 5 项时再确认）。
- 2026-11-17：运行出错要自动转储（崩溃 dump/调用栈、运行日志），排在第 4 项。已做（a5bc160）。
- 2026-11-17：历史数据考虑支持 ClickHouse，排为第 6 项（方案见〇″）。已做（924e58a），只存历史数据，配置表仍在配置库。
- 2026-11-17：检查数据库连接设计，要求以后扩展不同数据库尽量走统一接口、便于维护升级；查实结果和做法见〇″第 7 项。
- 2026-11-17：**远方时本站也拦**（第 5 项，9001c7b）：SYSINFOTABLE.REMOTELOCALLOCK 是远方/就地闭锁的投入/退出，退出不拦；
  投入时按 REMOTELOCALYXID 的遥信，远方只收调度来的，就地只收本站的（人机、操作票），位置不明全拒；执行、撤销要与选择同一来源；
  HTOPERATIONLOG.ORIGSTATION 写发令来源。按默认做、待现场确认的：位置信号合（1）为远方、分（0）为就地；急停也按远方/就地拦；
  本站不区分工作站（工作站名只记进 ORIGSTATION）。
- 2026-11-17：注释与文档同步用 Haiku 5.5 子代理（已写进 CLAUDE.md）。
- 2026-11-14：系统维护程序 arp_maint 的维护权限按超级用户组（CFGSYSUSERGROUP.SUPERUSERGROUP 非零），不另设权限位。
- 2026-11-27：**报表的运行态与编辑态分开**：客户端的报表窗口只看、运行、打印、存档，改报表挪到组态工具的「报表组态」
  （维护角色），同原报表工具的 run-view / run-edit；**编辑态新建报表按模板**（内置日报、月报、年报照原工具 bin/model 的
  版式；库里的模板一行一个存 REPORTMODEL，版面存 REPORTFILEINFOU 的负 ID）。见 docs/ui/rpt-window.md 第 2、3、9 节。

## 三、等用户提供或确认

1. 五防（qt/src/wf/README.md）：WFTYPE 取值与 WFINVALIDYK 含义；RULETYPE、WFEQUIPSN 与设备的对应、**WFEXP 规则原文样例**；独立五防装置用 SYSINFOTABLE 的 WF* 串口参数还是 WFHOSTCFG，**厂家与规约资料**；TICKETITEMFILEID 指向的文件表和格式；TICKETTYPE、EXECUTETYPE、OPERRESULT 取值。
2. 原 NS3000 的取值约定：RTNODEINFO.MAINSLAVESTATUS（主备）、DBMODIFYVERSION.MODIFYRESULT（改库结果）——现场库几行数据即可（不含地址、站名）。
3. 计算量：现场库 RTCALCULATION.EXPRESSION 原文样例（写 NS3000 语法到 Lua 的转换器用）。
4. 主变低压侧电压等级原系统怎么存（CFGEQUIP 每台设备只有一个 VOLTID）。
5. 属性对话框：遥控/遥设关联路径末段（暂「控制」「设定值」）、隐藏关联取值（暂 1 隐藏）、显示格式补 0 还是补空格、开关颜色决策只设显隐；其余元件对话框清单见 docs/ui/studio-frame.md 4.2（有原版截图可发来）。
6. 通讯组态树的设计（协议分道写好后转用户确认）。
7. ~~数据库维护的导入、导出、备份、恢复是空壳~~（已做，数据分道）。

## 四、报表与计算（报表分道已全部完成，代理空闲）

已合入：目录整理、公式引擎重写（循环引用保护等 21 项问题已修）、存取走 arp_db、读真历史（日/月/年报）、报表页功能、导出 CSV/HTML/PDF、存档 WEBREPORT、打印与定时自动打印、arp_calc（Lua 沙箱、公共函数库、Excel 翻译）、报表公式改走 arp_calc。

剩余与缺口：
- 报表界面重新设计归界面分道（排在界面任务清单里）。
- ~~客户端接报表~~、~~报表保存不是原子的~~：都已做（客户端 attachReportDatabase；arp_db 第 3 版事务，报表保存与存档走事务）。
- REPORTFILEINFO(U) 格式未知，列宽、合并单元格不保存；REPORTINFO1、REPORTMODEL、RULEINFO(U) 用途未查证。
- PRINTTIME 按 OLE 日期取一天内时刻、WEBREPORT 各列用法、信号单元格 OFFSETTIME 当附加偏移：待现场确认。
- hisstore 查询层建议拆成不链 rtdb、scada_run 的小库（性能分道）。
- ~~实时计算进程接 arp_calc~~：已做（arp_rtcalc，9cdb23d）。

## 五、其他遗留

- ~~删除远端旧分支见〇″剩余工作第 9 条。~~（已于 2026-11-26 清理完毕，仅保留并同步 `main` 与 `dev`）
- 中英文翻译见〇″剩余工作第 4 条；组态合成库与示例画面的点、历史与曲线查询都已做完。
