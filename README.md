# arp3000

厂站监控系统（SCADA）的 Qt 5 / C++11 重写，面向变电站和新能源场站（光伏、风电、储能）。数据模型沿用 NS3000-S V2.01beta 的 `GHLXAGC` 库结构，表和列与导出逐一对应，不新建表、不新造列。

- **运行**：前置规约采集与调度转发（IEC 103/104 主站与子站、Modbus RTU/TCP、CAN，A/B 双网）→ 跨进程实时库 → SCADA 处理（变位、SOE、越限、遥控、人工置数与封锁、五防）→ 实时计算（Lua）→ 历史存储（分钟级、秒级）→ 人机界面；双机主备。
- **维护**：组态工具（画面、数据库组态、通讯组态、外部工程导入）、系统维护（数据库维护、备份恢复、导入导出）、报表。
- **平台**：Windows（MSVC 2022）与 Linux（g++）；数据库 Oracle、达梦 DM8、MySQL 8，本地开发和测试用 SQLite；历史数据可选存 ClickHouse。

> 当前状态：按产品开发，基线分支 `lane/l6-ui`，整树 143 项自检全部通过。剩余工作、已定决策和等现场确认的事项见 [docs/handoff/README.md](docs/handoff/README.md)；分道与里程碑见 [docs/ROADMAP.md](docs/ROADMAP.md)。

## 产品程序

安装到 `bin/`（`cmake --install`，清单在 `qt/cmake/products.cmake`）。全部程序支持 `--help`，`-v` / `--version` 显示版本、提交号和编译时间；界面程序的「关于」显示同样的内容。全部产品程序崩溃时自动留报告，运行日志按大小轮换，见 [docs/deploy.md](docs/deploy.md)。

| 程序 | 用途 |
| --- | --- |
| `arp_client` | 运行主程序：底部任务栏、主接线图（读配置库里的画面）、告警窗、实时数据、报表、历史与曲线查询、报文监视、遥控与操作票 |
| `arp_studio` | 组态工具：画面、数据库组态、通讯组态、外部工程导入 |
| `arp_maint` | 系统维护：数据库维护、备份恢复、导入导出（超级用户组） |
| `arp_launcher` | 进程守护：按 `conf/launcher.ini` 依赖启动、崩溃重启、状态查询 |
| `arp_rtdbmng` | 实时库宿主：建跨进程共享段并常驻 |
| `arp_front` | 前置通讯：规约采集写实时库、遥控下行、调度转发（经五防） |
| `arp_scada` | SCADA：变位、SOE、越限、遥控、人工置数与封锁、五防放行，写事件表 |
| `arp_rtcalc` | 实时计算：按 RTCALCULATION 的表达式（Lua）周期求计算量 |
| `arp_hisstore` | 历史存储：按 HTDAYSTORE 登记写 HTDAYSTORE_DATA |
| `arp_soundplay` | 告警声音：按级别放声音 |
| `arp_standby` | 主备节点：双机判定、断面与事件同步、改库同步；地址从节点表 RTNODEINFO 读 |
| `arp_dbarchive` | 命令行备份、恢复、导入、导出 |

## 目录结构

```text
arp3000/
├── db/ghlxagc-scada/        库结构：Oracle 导出原文、Oracle/达梦/MySQL/SQLite 建表脚本、生成与核对工具
├── docs/
│   ├── ROADMAP.md           分道、目录归属、里程碑、已定决策
│   ├── handoff/             剩余工作总表与各分道交接
│   ├── ui/                  界面规范：主接线图画法与运行、组态外框、告警窗、报表、报文监视、历史与曲线查询、五防客户端
│   ├── data/                备份设计、在线修改统一入口
│   └── deploy.md            部署说明
├── qt/
│   ├── CMakeLists.txt       整树构建入口（有 CMakeLists.txt 的模块才纳入）
│   ├── BUILD.md             构建、测试、安装、版本与编译时间
│   ├── cmake/               C++11 锁定、编译选项、产品清单与安装布局、编译时间
│   ├── i18n/                界面译文（中文源串，zh_CN / en_US）
│   ├── third_party/         Lua 5.4（实时计算与报表公式共用）
│   ├── tools/               构建、测试、打包脚本（Windows / Linux），规范检查
│   └── src/                 各模块，见下表
├── CLAUDE.md                协作规则与代码规范
└── .github/workflows/       CI：Linux g++ 与 Windows MSVC 构建 + ctest
```

### 模块（`qt/src/`）

| 子系统 | 模块 | 说明 |
| --- | --- | --- |
| 基础 | `core` | UTF-8 转换、Windows 控制台编码、GNU 风格命令行、版本与编译时间、崩溃报告、运行日志 |
| | `model` `acquire` | 一次设备、装置、四遥、前置与历史表的内存结构 |
| | `operate` | 数据库 C ABI（v3：参数绑定、事务、受影响行数）与 Oracle/达梦/MySQL/SQLite 驱动；各库写法差别统一在 SqlDialect；在线修改统一提交入口；用户目录 |
| | `config` | 配置装载：厂站、间隔、设备、装置、四遥、遥设、计算量、端口、系统参数 |
| 前置通讯 | `protocol` | 规约会话：IEC 103/104、Modbus RTU/TCP、CAN |
| | `front` | 前置进程 `arp_front`：TCP/串口传输、双网通道、写实时库、遥控下行、IEC 104 调度转发 |
| | `proto_debug` `proto_page` `commcfg` | 报文监视（逐字段解析、端口通断与收发计数）、通讯组态 |
| 平台运行 | `rtdb` | 跨进程共享内存实时库与宿主进程 `arp_rtdbmng` |
| | `netbus` | 节点间总线：TCP/UDP，A/B 双平面，保活与切网 |
| | `scada` | SCADA 进程 `arp_scada`、实时计算进程 `arp_rtcalc` |
| | `calc` | Lua 5.4 沙箱计算引擎（报表公式与计算量共用） |
| | `wf` | 五防：一体化规则校验、独立五防装置（目前是模拟装置）、操作票 |
| | `standby` `dbsync` `dbmodify` | 主备节点 `arp_standby`、配置库同步、在线改库 |
| | `hisstore` | 历史存储进程 `arp_hisstore`，存放在关系库或 ClickHouse 后端，查询层（按时段聚合、电量增量、后台查询） |
| | `launcher` | 进程守护 `arp_launcher` |
| 人机界面 | `client` | 运行主程序 `arp_client` |
| | `ui` `symbols` | 公共样式（零 QSS，主接线图黑底、窗口浅色纸面）、图标、「关于」，矢量图元库 |
| | `canvas` `realtime` `report` `history` `trend` | 接线画布与画面读取、实时数据与对点、报表、历史数据查询、曲线查询 |
| | `soundplay` | 告警声音进程 `arp_soundplay` |
| 维护工具 | `studio` `maint` `dbcfg` `dbmaint` `import` | 组态工具外框、系统维护、数据库组态、数据库维护与备份、外部工程导入 |
| 退役中 | `draw` | 旧的图形组态，按 ROADMAP 退役，不再改动 |

## 构建与测试

需要 CMake 3.16+（安装规则和编译时间需要 3.19+）、C++11 编译器、Qt 5（Core、Gui、Widgets、Sql、Network、SerialPort、Test、PrintSupport）。详细说明见 [qt/BUILD.md](qt/BUILD.md)。

Windows（本机路径只放环境变量，不写进仓库）：

```bat
set ARP_QT_DIR=<Qt 5 msvc2019_64 前缀>
set ARP_VCVARS=<vcvars64.bat 路径>
qt\tools\build-msvc.bat
qt\tools\test-msvc.bat
qt\tools\package-msvc.bat
```

Linux：

```bash
sh qt/tools/build-linux.sh
sh qt/tools/test-linux.sh
```

数据库口令只从环境变量 `ARP_DB_PASSWORD` 读取；仓库里不出现口令、主机地址、节点 IP 和现场站名。节点地址、端口、站名都由现场在配置库和 `conf/` 下的配置文件里给。
