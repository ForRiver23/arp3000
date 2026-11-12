# arp_client（运行主程序）

厂站运行主程序，由三个顶层窗口组成（docs/ROADMAP.md「界面框架决定」）：

- **底部任务栏**（`TaskBar`，程序主窗口，外观见 [docs/ui/runtime-shell.md](../../../docs/ui/runtime-shell.md) 第 2 节）：停靠在屏幕底部，从左到右是「系统」开始按钮（菜单：主接线图、告警窗、实时数据、组态工具、退出）、主接线图和实时数据两个窗口按钮（打开时有指示线）、当前用户（头像、用户名、角色）和登录或注销、进程状态灯（读 `arp_launcher` 的状态套接字，取不到就显示原因）、告警灯（写明未确认条数，未确认时闪烁）、两行时钟。登录后才能用「组态工具」（启动同目录的 `arp_studio`）和「退出」。按钮由 `TaskButton` 自绘。
- **登录框**：`arp_ui` 的共享 `LoginDialog`（runtime-shell.md 第 3 节），放在主接线图中央；核对失败的原因写在框内。
- **主接线图窗口**（`SldView`）：无边框，占满任务栏上方；只显示图元和实时动画。单击图元只用于变位确认。
- **告警窗**（`AlarmWindow`）：独立弹窗，有未复归告警时自动弹出。

## 对应的表

当前界面数据全部来自内存样例，尚未读取任何表。规划：

- `CFGSYSUSER`、`CFGSYSUSERGROUP`：给了 `--db-config` 时登录按库里的用户核对（`arp::operate::DbUserDirectory`）；没连库时只有内存样例用户（开发和自检用）。
- `PICFILEINFO`、`SYMBOLFILEINFO`：画面装载（L4-4）。
- 实时数据不直接读表，经 `arp_realtime` 的实时库接入（L4-3）。

## 目标清单

- `arp_client`：运行主程序。
- `client_check`（ctest，运行 `arp_client --check`）：离屏核对以下内容：
  - 主接线图是独立窗口、只含图元，任务栏和主接线图的摆放；
  - 任务栏外观：系统菜单、窗口按钮标出已打开的窗口、告警灯写明条数并闪烁、进程灯、两行时钟、控件不被挤小；
  - 告警窗与告警灯；
  - 组态工具的登录门槛；
  - 登录框：口令框按是否设置口令置灰、失败原因写在框内并清空口令、成功后任务栏换成用户名和「注销」；
  - 实时六页、零样式表、单击变位确认、进程状态不显示假状态。

## 命令行

- `--check`：离屏自检，通过返回 0。ctest 中设置 `QT_QPA_PLATFORM=offscreen`。
- `--help`、`--version`：输出到 stdout，返回 0。未知选项输出到 stderr，格式 `arp_client: 内容`，返回 2。
- `--instance <实例名>`：接入实时库。`--db-config <ini>`：运行目录从库装入，告警窗从事件表取数（`--alarm-poll-ms` 设周期，缺省 2000）。
- `--status-name <名字>`：进程守护的状态套接字名，缺省 `arp_launcher_status`。
- `--snap <文件> --snap-size <宽x高>`：后台静默截图。所有窗口设 `WA_DontShowOnScreen`，不上屏、不抢焦点，尺寸也不受屏幕限制。
  - 主接线图和任务栏按屏幕位置拼成一张图，尺寸等于 snap-size（物理像素，允许差 1 像素）；
  - 告警窗开着时另存 `<文件>-alarm.png`；
  - 再打开登录框和实时数据窗口，另存 `<文件>-login.png`、`<文件>-realtime.png`；
  - 缩放比例用 `QT_SCALE_FACTOR` 给，同时设 `QT_ENABLE_HIGHDPI_SCALING=0`。

## 环境变量

- `ARP_CLIENT_SAMPLE_PASSWORD`：内存样例中值班员的口令。未设置时值班员无法登录。M3 接入 `CFGSYSUSER` 后删除。

## 界面约定

- 零 QSS：只用 Fusion、QPalette、字体与边距。颜色、字号、间距转接 `arp_ui` 的共享定义（深色监控风，`src/palette.cpp` 只做转接）；告警窗按 NS3000 的告警框用浅色。
- 主接线图只读展示（关闭拖放）。画面编辑在组态工具 `arp_studio` 里，运行程序不内嵌任何组态页面。
- 中文 `tr()` 源串，C++11。

## 告警流

`alarm_feed` 增量读取事件表，把新行交给告警模型（`AlarmModel::addEvent`，事件 id 原样保留）。游标：HTCOSLOG、HTSOELOG、HTBREAKLIMITLOG、HTOPERATIONLOG、HTRLYSOELOG、HTVQCLOG、SYSERRORINFO 用 `LOCALID`，WFEXECUTETICKET、WFHISTORYTICKET 用 `ID`。

| 页签 | 来源 |
| --- | --- |
| 事故、预告、告知 | HTCOSLOG 的遥信，信号类型取 `RTDIGITAL.ALARMSIGNALTYPE`（0 事故、1 预告、2 告知，待现场确认） |
| COS | HTCOSLOG，信号类型为空或不在三者之内 |
| SOE | HTSOELOG |
| 越限告警 | HTBREAKLIMITLOG |
| 操作记录 | HTOPERATIONLOG |
| 保护 | HTRLYSOELOG |
| VQC | HTVQCLOG |
| 系统通讯 | SYSERRORINFO |
| 五防 | WFEXECUTETICKET（执行中）、WFHISTORYTICKET（完成） |

确认写回：只有 COS 写确认队列（`DbAlarmFeed::acknowledgeCos`，与主接线图的单击确认同一条路）。其它表的确认只改告警模型，不写回。

尚未接入：「系统通讯」的节点与装置通讯状态变化（实时库的单元状态，不在事件表里）；五防「设备闭锁、解锁状态变化」（`RTDIGITAL.WFSTATUS` 是点值，要靠实时库比较变化，待做）。

## 源码

- `src/`：全部源码。本模块是程序，不对外提供头文件，没有 `include/`。
- 后续框架（L4-2）将把公共样式与控件移入 `arp_ui`，挂页接口由本模块定义。
