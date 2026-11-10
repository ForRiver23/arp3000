# arp3000

厂站监控系统（SCADA）的 Qt 5 / C++11 重写，面向变电站和新能源场站（光伏、风电、储能）。数据模型沿用 NS3000-S V2.01beta 的 `GHLXAGC` 库结构，表和列与导出逐一对应，不新建表、不新造列。

- **运行**：前置规约采集（IEC 103/104、Modbus RTU/TCP、CAN，A/B 双网）→ 跨进程实时库 → SCADA 处理（变位、SOE、越限、遥控）→ 历史存储（分钟级、秒级）→ 人机界面。
- **维护**：库配置、库维护、外部工程导入、通讯配置、画面与报表编辑。
- **平台**：Windows（MSVC 2022）与 Linux（g++）；数据库 Oracle、达梦 DM8、MySQL 8，本地开发和测试用 SQLite。

> 当前状态：从各模块演示转向产品，集成分支 `product/integration`（PR #32）。分道分工和里程碑见 [docs/ROADMAP.md](docs/ROADMAP.md)。

## 目录结构

```text
arp3000/
├── db/ghlxagc-scada/        库结构：Oracle 导出原文、Oracle/达梦/MySQL/SQLite 建表脚本、生成与核对工具
├── docs/
│   ├── ROADMAP.md           分道、目录归属、里程碑、已定决策
│   └── ui/sld-style.md      主接线图视觉规范
├── qt/
│   ├── CMakeLists.txt       整树构建入口（有 CMakeLists.txt 的模块才纳入）
│   ├── cmake/               C++11 锁定、编译选项、产品清单与安装布局
│   ├── i18n/                界面译文（中文源串，zh_CN / en_US）
│   ├── tools/               构建、测试、打包脚本（Windows / Linux），规范检查
│   └── src/                 各模块，见下表
├── CLAUDE.md                协作规则与代码规范
└── .github/workflows/       CI：Linux g++ 与 Windows MSVC 构建 + ctest
```

### 模块（`qt/src/`）

| 子系统 | 模块 | 说明 |
| --- | --- | --- |
| 基础 | `core` | UTF-8 转换、Windows 控制台编码、GNU 风格命令行 |
| | `model` `acquire` | 一次设备、装置、四遥、前置与历史表的内存结构 |
| | `operate` | 数据库 C ABI（v2，二进制安全、参数绑定）与 Oracle/达梦/MySQL/SQLite 驱动 |
| | `config` | 配置装载：厂站、间隔、设备、装置、四遥、端口、系统参数 |
| 前置通讯 | `protocol` | 规约会话：IEC 103/104、Modbus RTU/TCP、CAN |
| | `front` | 前置进程 `arp_front`：TCP/串口传输、双网通道、写实时库、遥控下行 |
| | `proto_debug` `proto_page` `commcfg` | 报文监视、通讯配置 |
| 平台运行 | `rtdb` | 跨进程共享内存实时库与宿主进程 `arp_rtdbmng` |
| | `netbus` | 进程间总线：TCP/UDP，A/B 双平面，保活与切网 |
| | `scada` | 变位、SOE、越限、品质、遥控选择/执行/撤销 |
| | `standby` `dbsync` `dbmodify` | 主备、配置库同步、在线改库 |
| | `hisstore` | 历史存储进程 `arp_hisstore`：按 `HTDAYSTORE` 登记写 `HTDAYSTORE_DATA` |
| | `launcher` | 进程守护 `arp_launcher`：按依赖启动、崩溃重启、状态查询 |
| 人机界面 | `client` | 运行主程序 `arp_client`（底部任务栏管登录和菜单，主接线图窗口只显示） |
| | `ui` `symbols` | 公共样式（零 QSS、深色）与矢量图元库 |
| | `canvas` `draw` `realtime` `report` | 接线画布、图形组态、实时数据、报表 |
| 维护工具 | `studio` `dbcfg` `dbmaint` `import` | 维护配置、库配置、库维护、外部工程导入 |

## 构建与测试

需要 CMake 3.16+、C++11 编译器、Qt 5（Core、Gui、Widgets、Sql、Network、SerialPort）。详细说明见 [qt/BUILD.md](qt/BUILD.md)。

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

数据库口令只从环境变量 `ARP_DB_PASSWORD` 读取；仓库里不出现口令、主机地址、节点 IP 和现场站名。
