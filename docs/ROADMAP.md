# arp3000 产品路线

主干分支：`main`，开发分支：`dev`（本地与远端保持同步一致）。旧集成分支与历史分支（`product/integration` @ `cd4f56b7`、`lane/l6-ui` @ `4e409e3e`、`hark/sld-table-modbus-autofill` @ `ee351fba`，以及已关闭 PR 的 `cursor/ui-login-realtime-studio-taskbar-e843` @ `dacbb5a3`、`cursor/minute-level-perf-62b1` @ `62e9e3c4`）已于 2026-11-26 在本地与远端清理完毕。

分工：Opus 负责规划、派发、验收（审代码、整树构建、跑自检、合入集成分支）。五个常驻 Haiku 分道各管一块，同一分道的后续任务和返工都交给同一个分道。

## 分道与目录归属

| 分道 | 拥有的目录 | 目标 |
| --- | --- | --- |
| L1 前置通讯 | `qt/src/protocol` `qt/src/proto_debug` `qt/src/proto_page` `qt/src/commcfg`，新建 `qt/src/front` | 规约会话跑在真实 TCP / 串口上，`arp_front` 前置进程 |
| L2 平台运行 | `qt/src/netbus` `qt/src/rtdb` `qt/src/scada` `qt/src/standby` `qt/src/dbsync` `qt/src/dbmodify` | 跨进程实时库、真实网络总线、SCADA 进程、主备与改库同步 |
| L3 数据配置 | `qt/src/operate` `qt/src/model` `qt/src/acquire` `qt/src/import` `qt/src/dbcfg` `qt/src/dbmaint` `qt/src/studio` `db/`，新建 `qt/src/config` | 真实库读写、配置装载库、维护工具接真库 |
| L4 人机界面 | `qt/src/client` `qt/src/canvas` `qt/src/symbols` `qt/src/realtime` `qt/src/report` `qt/src/ui` 的非视觉部分 | 实时数据源、挂页与权限机制、进程状态、样例站数据；**界面与显示（配色、版面、图元画法、观感）由 Opus 设计和实现**，规范见 `docs/ui/sld-style.md` |
| L5 工程化 | `qt/CMakeLists.txt` `qt/cmake/` `qt/tools/` `qt/src/main.cpp` `qt/tests/` 仓库根的 `.clang-format` `.editorconfig` `.gitattributes`，新建 `qt/src/core` `qt/src/launcher` | CTest、安装布局、产品目标命名、进程拉起与守护 |

## 界面框架决定（2026-11-10 用户确认，同日调整）

- **运行与组态分成两个程序**：
  - `arp_client` 只做运行监视，由三个顶层窗口组成：
    - **底部任务栏**是程序主窗口，停靠在屏幕底部，管登录/注销、系统菜单、进程状态、告警灯、时钟。系统菜单打开主接线图、告警窗、实时数据，并启动组态工具。
    - **主接线图窗口**只显示图元和实时动画，不放菜单、按钮、状态栏。单击图元只用于变位确认。唯一例外：有点通讯中断时顶部出现「本画面 N 个点通讯中断」提示和「定位」按钮，全部恢复后收起（用户 2026-11-13 要求）。
    - **告警窗**是独立弹窗。
  - `arp_studio`「组态工具」在一个程序里完成全部组态，统一框架见 [docs/ui/studio-frame.md](ui/studio-frame.md)：
    - 配置导航：数据库组态、图形组态、通讯组态、程序化操作组态、系统维护；
    - 文档页签、信息输出、状态栏。
    - 图形编辑只保留 `arp_canvas` 一套，`arp_draw` 已退役并移出代码树。
    - `arp_client` 不再内嵌画面编辑。
- **零 QSS**：
  - 全部模块改用 Fusion、共享 QPalette、统一字号和间距，去掉各模块自己的 `.qss` 和 `setStyleSheet`。
  - 公共样式和公共控件放在 `qt/src/ui`（库 `arp_ui`）。
- **纸面配色**（原定深色监控风，2026-11-10 用户改为白底黑字）：
  - 运行和组态共用同一套纸面 QPalette（`arp_ui::Palette::applyPaper`），画布都是黑底。
- **统一组件、统一方法**（2026-11-13 用户要求）：
  - 颜色、字体、图标、工具条、状态提示、按钮角色、标题与说明文字只从 `arp_ui` 取，各模块不再各写一套样式（清单见 `qt/src/ui/README.md`「统一方法」）。
  - 工具条按钮只显示图标，悬停显示文字和快捷键；图标由 `arp_ui::Icons` 用 QPainter 现画，不用 `QStyle` 标准图标。
  - 正常、告警、检修、越限、通讯中断等状态色在 `arp_ui` 统一定义。
  - 告警色只在未复归时使用。
- **屏幕与缩放**（2026-11-13 用户要求核对 1k/2k）：
  - 目标屏幕 1920x1080 和 2560x1440，系统缩放 100%、125%、150% 都要放得下：文字不截短、工具条不溢出、窗口不超出屏幕。
  - 界面程序在建 `QApplication` 前调 `arp_ui::Metrics::prepareHighDpi()`，按系统缩放原样缩放（不取整：150% 不按 200% 画）。
  - 尺寸按字体量（`fontMetrics`、`Metrics`），不给文字控件写死像素宽度。
  - 由 ctest `client_layout_*`、`studio_layout_*` 守住（`--layout-check`，`arp_ui::LayoutAudit`）。
- **分工**：外框、版面、配色、图元画法由 Opus 设计实现。各模块的页面仍归原分道，按 Opus 定义的页面接口挂入。

## 历史存储决定（2026-11-10 用户确认）

- **登记**：`HTDAYSTORE.STOREMODE` 区分存储粒度。`STOREMODE=1` 分钟级，`STOREPERIOD` 单位为分钟；`STOREMODE=2` 秒级，`STOREPERIOD` 单位为秒。同一个点可以同时有分钟级和秒级两条登记（各自的 `ID` 就是 `HTDAYSTORE_DATA.LINKID`）。
- **都写数据库**，以后可能迁到时序数据库：存储后端做成接口（现在是经 `arp_db` 的关系库实现），查询层与后端无关；每个后端都要通过同一套一致性测试。
- **查询必须准确**：缺省无损——秒级按采样周期取实时库断面，值或品质变化就记一个变化点（毫秒时标、原值、品质），不做死区过滤；查询按「阶梯保持」语义还原，范围查询、某时刻取值、最大/最小/首/末/时间加权平均都可与原始数据逐点核对。
- **清理**：提供按存储粒度和截止时间清理的接口；秒级缺省保留 3 年（可配置），分钟级缺省长期保留。

## 里程碑

### M1 各分道独立打底（互不依赖，可并行）

- ✅ **L1-1** 传输适配：`QTcpSocket` / `QTcpServer` 与 `QSerialPort` 驱动现有 `Session`（onTick、收发、超时重发）。IEC 104 主站与 Modbus TCP 主站在回环 TCP 上对 `tests/sim_peer` 跑通。
- ✅ **L2-1** 跨进程实时库：在 `rtdb_mng.h` 现有接口下增加 `QSharedMemory` + `QSystemSemaphore` 实现，`rtdbmng` 进程建段，另一进程读写断面与四条队列。
- ✅ **L3-1** 本地开发库：新增 SQLite 方言脚本 `db/ghlxagc-scada/sqlite/01_schema.sql`（只做类型翻译，表列与导出一致）和 `arp_db_sqlite` 驱动（同一 C ABI，内部用 `QSQLITE`）；合成测试夹具放测试目录，明确是合成数据。
- ✅ **L4-1** 主程序入树：`qt/src/client` 去掉沙箱绝对路径，链树内 `arp_canvas` / `arp_realtime`，目标改名 `arp_client`，MSVC 可编，`--check` 通过。
- ✅ **L5-1** 测试与脚本：顶层把现有自检可执行文件和 `--check` 注册成 CTest，`ctest` 在 MSVC 上全绿或列出失败原因。

- ✅ **L5-1b** 规范与编码基础设施：`.clang-format`、`.editorconfig`、`.gitattributes`（核对 `git add --renormalize .` 不产生改动）；公共库 `arp_core`（`arp/core/text.h` 用 C++11 `std::wstring_convert` 做 UTF-8 与宽字符互转、Windows 控制台 UTF-8；`arp/core/cli.h` 按 GNU 约定处理 `--help`、`--version` 和错误输出）；`check-conventions.py` 加编码检查（非 UTF-8、BOM、CRLF、`fromLocal8Bit`、`QTextCodec`）。

### M2 接口打通

- ✅ L3-2 配置装载库 `arp_config`：经 `arp_db` C ABI 把厂站、间隔、设备、装置、四遥、端口表装成 `arp_model` 结构。
- ✅ **L3-3 历史存储进程 `arp_hisstore`**（对应 NS3000 的 `hisdatatodbserver`）：附着实时库，按 `HTDAYSTORE` 登记（`SIGTYPE` 1 遥测、3 遥脉，`STOREPERIOD` 周期）采样，按日统计写 `HTDAYSTORE_DATA`（主键 `LINKID`+`YMD`，最大/最小及其时间、平均、累计、峰谷、整点值、曲线），与报表读历史用同一套曲线编码。
- ✅ L2-2 网络总线真实传输（TCP/UDP，A/B 双平面，保活与切网）。
- ✅ L1-2 `arp_front` 进程：按 `CFGCOMMPORT` 起会话，四遥写入实时库队列。
- ✅ L4-2 界面框架：`arp_ui`（纸面 QPalette、字号间距、状态色、图标、公共表格/工具条/对话框）+ `arp_client` 运行框架（底部任务栏、主接线图窗口、告警窗）；组态工具 `arp_studio` 统一框架见 docs/ui/studio-frame.md，各分道的页面去 QSS 后挂入。
- ✅ L4-3 人机数据源接口：内存实现 + 实时库实现，主接线图、实时六页、告警窗口都走它。
- ✅ L5-2 安装布局与产品目标命名（演示目标放进 `ARP_BUILD_DEMOS` 开关）。

- **各分道规范化整理**（M1 交付后、在本分道没有进行中的功能改动时做，只改结构和名字，不改行为）：命名空间统一为 `arp::<模块>`，头文件守卫、成员变量 `m_`、目标名 `arp_<模块>_<内容>_check`，对外头文件移到 `include/arp/<模块>/`；产品和自检程序改用 `arp_core` 的命令行与编码工具，去掉 `fromLocal8Bit`。每个模块整理完自检全部照常通过。

### M3 运行闭环

- ✅ L2-3 `arp_scada` 进程：消费实时库队列，更新断面；变位、SOE、越限、操作事件写 `HTCOSLOG` `HTSOELOG` `HTBREAKLIMITLOG` `HTOPERATIONLOG`（本地序号走 `HTLOCALID`）；遥控经命令队列。
- ✅ L4-4 画面从 `PICFILEINFO` / `SYMBOLFILEINFO` 装载；遥控选择/执行从主接线图下发；登录查 `CFGSYSUSER`。
- ✅ L5-2/L5-3 `arp_launcher`：先总线、再实时库、再按 autostart 配置拉起其余进程，崩溃重启。
- ✅ L3-3 维护工具（dbcfg、dbmaint、studio、import）接真库。

### M4 历史与报表、主备

- ✅ 历史存储写 `HTDAYSTORE_DATA`，报表运行读真历史。
- ✅ 主备与改库同步走真实网络总线。
