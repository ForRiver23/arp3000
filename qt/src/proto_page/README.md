# proto_page：报文监视窗口

调试和维护人员看前置收发的报文：哪个端口、什么方向、什么类别，原文和解析；暂停下来逐条看，按端口、类别筛，存下来交给厂家分析。版面与交互见 [docs/ui/protocol-monitor.md](../../../docs/ui/protocol-monitor.md)。报文记录、监视通道和过滤语义来自 `proto_debug`，本模块只做显示。

## 目标

| 目标 | 类型 | 说明 |
|------|------|------|
| `arp_proto_page` | 库 | 报文监视页 `ProtoMonitorPage` 及其部件。链 `arp_ui`、`arp_proto_debug` |
| `arp_proto_page_check` | 自检 | ctest `proto_page_check`（`--check`）、`proto_page_layout_*`（`--layout-check`）；`--snap <目录>` 存截图 |
| `arp_proto_page_demo` | 演示 | 只在 `ARP_BUILD_DEMOS` 下编，独立窗口打开装了演示记录的页面 |

## 对应的表

报文记录（`proto_debug::DebugRecord`）只带编号和原值，本模块不读库：

- 端口编号 `CFGCOMMPORT.PORTID`。组态里的端口和它们的名字、所属节点和板卡由宿主经 `PortDirectory` 给，写法同组态工具的通讯组态树；客户端从配置库读（`qt/src/client/src/port_names.cpp`）：
  - 端口名：`PORTTYPE` 定种类（COM、ETH、CAN）加板内序号 `PORTINSECTID`，`PORTNAME` 不是这个短名时接在后面；规约名 `PROTOCOLS.PROTOCOLNAME`（按 `PORTPROTOCOLID`）；用途 `PORTUSAGE`（0 监控，其余和空为采集）；启用 `IFOPENED`（1 为启用，空和 0 前置都不起）。物理网口模板（`PORTTYPE` 为 0）不列。
  - 板卡 `CFGSECTION`（按端口的 `SECTID`）：`SECTNAME`、`SEQINNODE`，节点取板卡的 `NODEALIAID`；不归板卡的端口取端口自己的 `NODEALIAID`。
  - 节点名 `RTNODEINFO`（同一个 `NODEALIAID` 的各台）：`NODEALIANAME` 都一样时用它，否则 `NODENAME` 用「/」连。
  - 没挂通讯口的 61850 装置：`RTUNITINFO`（`UNITNAME`、`NODEALIAID`、`POWERON`）、`CFGUNITMODEL.UNITTYPE`，挂没挂口按 `arp_config` 的 `portIndexOfUnit`；前置给它编的通道号 -(UNITID + 1) 作为端口编号（装置 1 是 -2，不和「没有端口」`kNoPortId` -1 撞，2026-12-01 与前置一起定）。
- 双网通道六项（`RTNODEINFO.BDOUBLENET`、`ABFLAG`、`CARD1STATUS`、`CARD2STATUS`，`CFGCOMMPORT.BOUNDNET`、`IFOPENED`）存原值，报文表、解析树和过滤条按列写成文字（`ProtoPageUi::doubleNetText`、`abFlagText`、`channelStateText`、`boundNetText`、`portOpenedText`）：单网 / 双网、A机 / B机、断开 / 连通、A网 / B网、关闭 / 打开；没带上的写「未上报」，约定以外的取值照写原值。

## 部件

| 类 | 文件 | 用途 |
|----|------|------|
| `ProtoMonitorPage` | `proto_monitor_page.h` | 整页：工具栏、端口树、过滤条、报文表、解析与原文、最下一行提示 |
| `MonitorPortTree` | `monitor_port_tree.h` | 左栏：按模块分组、前置规约下照组态分节点和板卡的端口树，状态灯、收发条数、断开时长，没在跑的口灰显写原因，合计 |
| `MonitorFilterBar` | `monitor_filter_bar.h` | 过滤条：方向、类别（多选）、模块、网、只看解析失败；「更多条件」里是双网通道各项（A网通道、B网通道、A/B网、主备标志、端口打开，选项写成文字） |
| `MonitorTableModel` | `monitor_table_model.h` | 报文表：时间、方向、端口、类别、解析、长度；模块和双网通道六列缺省隐藏 |
| `MonitorRecordDetail` | `monitor_record_detail.h` | 一条报文的解析树和十六进制原文，选中解析项时原文对应字节加底色 |
| `MonitorRecordFile` | `monitor_record_file.h` | 保存文本（可读回）和 CSV，读回文本 |
| `MonitorViewFilter` | `monitor_view_filter.h` | 显示过滤，只影响显示 |
| `PortDirectory`、`PortTable` | `port_directory.h` | 端口信息的来源（适配层：组态里的全部端口、名字、所属节点和板卡、是否启用）和放在内存里的实现 |
| `RecordFieldParser` | `record_field_parser.h` | 字段级解析的来源（适配层）；没有时用 `basicFields` |

## 约定

- **全部接收，只在界面过滤**：监视通道推来的报文都收；过滤只影响显示，「保存全部」不受过滤影响。
- **缓冲**：接收的和暂停时的各最多 `ProtoMonitorPage::kRecordLimit`（10 万）条，超出时一次丢掉最早的十分之一；暂停时丢了会在最下一行提示。
- **按组态列端口**：前置规约下照组态工具的通讯组态树分「通讯节点 → 板卡 → 端口」，组态里的端口全部列出；组态里没有的端口（只见于报文或状态）挂在前置规约下。报文表的端口列在端口名前加板卡名。端口编号只有 -1（`kNoPortId`）表示没有端口，别的负数是前置给没挂通讯口的 61850 装置编的通道号。
- **没在跑的口**：窗口打开以后没有报文的口，组态里没启用的灰显写「未启用」；连着前置而前置这一回连上以后没报过它的状态的，灰显写「前置未报」；没连上前置时不知道，不灰显。
- **端口状态**：监视通道报来的端口状态（`MonitorSubscriber::portStatusReceived`：通断、断开起始时刻、前置启动以来的累计收发帧数）由页面叠到宿主给的端口信息上（宿主的端口表只读，页面自己记一份）；报来状态但还没有报文的端口也列进端口树。通道断了时前置那边的状态全改为不知道，状态灯随之熄掉。
- **收发计数**：前置给了累计计数时端口一行写累计数；没给时写窗口打开以后自己数的（含被过滤掉的）。模块那一行和下面的合计总是窗口打开以后自己数的。
- **通断**：不知道（前置没报、或通道断了）时不画状态灯、不写断开时长。
- **逐字段解析**：`basicFields` 按记录的规约编号调 `proto_debug::parseRecordFields`（前置通讯分道），解析树挂各字段，选中时原文对应字节加底色。
- **保存格式**：文本是自己的格式（UTF-8；每条两行：时间、方向、模块、端口编号、端口名、类别、解析状态、解析，下一行十六进制原文），方向、模块、类别写 `proto_debug` 的固定名称，只有它能用「打开文件」读回；CSV 是 UTF-8 带 BOM、CRLF，给表格软件看。
- **本机记住**：过滤条件和显示的列存在宿主给的 `QSettings` 里（客户端是 `conf/proto_monitor.ini`），键在 `protoMonitor/` 下。

## 自检

| 目标 | ctest 名 | 内容 |
|------|----------|------|
| `arp_proto_page_check` | `proto_page_check` | 演示记录上：过滤（方向、类别、只看解析失败、端口树单击端口、板卡、节点和多选）、报文表（行高、双网通道六列缺省隐藏和勾出、收发字色、板卡加端口名）、解析失败的标记、端口树按节点和板卡分、没启用的口灰显、计数与断开时长、暂停与继续、自动滚动的取消与恢复、查找文字和十六进制串（按字节边界）、解析与原文（字节加底色）、双击小窗、保存文本与 CSV 再读回、打开文件与回到接收、条件记在本机、窄窗口、清空、版面；再接一个本地监视通道（名字每次运行唯一）看实时报文进表；装上组态里的端口再接通道，看前置没报的口灰显「前置未报」、断开后不再灰显、61850 装置挂在节点下 |
| `arp_proto_page_check` | `proto_page_layout_*` | 1920x1080、2560x1440 各缩放下的版面检查（选中一条，解析与原文展开） |
