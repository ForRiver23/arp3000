# arp_client（运行主程序）

厂站运行主程序。启动即进入主接线图；登录后从「菜单」打开画面编辑；「实时数据」打开实时六页；有未复归告警时自动打开告警窗口。

## 对应的表

当前界面数据全部来自内存样例，尚未读取任何表。规划：

- `CFGSYSUSER`：登录核对（L4-4 接入，替换内存用户）。
- `PICFILEINFO`、`SYMBOLFILEINFO`：画面装载（L4-4）。
- 实时数据不直接读表，经 `arp_realtime` 的实时库接入（L4-3）。

## 目标清单

- `arp_client`：运行主程序。
- `client_check`（ctest，运行 `arp_client --check`）：离屏核对主窗口、图元、告警窗口、登录门禁、实时六页与零样式表。

## 命令行

- `--check`：离屏自检，通过返回 0。ctest 中设置 `QT_QPA_PLATFORM=offscreen`。
- `--help`、`--version`：输出到 stdout，返回 0。未知选项输出到 stderr，格式 `arp_client: 内容`，返回 2。

## 环境变量

- `ARP_CLIENT_SAMPLE_PASSWORD`：内存样例中值班员的口令。未设置时值班员无法登录。M3 接入 `CFGSYSUSER` 后删除。

## 界面约定

- 零 QSS：只用 Fusion、QPalette、字体与边距。颜色和字号只在 `src/palette.cpp` 定义。
- 主接线图只读展示（关闭拖放），编辑进独立的画面编辑窗口。
- 底栏「历史存储」「计算引擎」标明「后台运行」，不作为界面入口。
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
