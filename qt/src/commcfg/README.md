# 通讯组态（commcfg）

本目录放组态工具 `arp_studio` 的「通讯组态」分区（库 `arp_commcfg_studio`，`studio/`），以及早期的独立通讯组态页
（库 `arp_commcfg`，演示用的合成数据，只在 `ARP_BUILD_DEMOS` 下编演示程序）。命名空间 `arp::commcfg`。

## 目标

| 目标 | 类别 | 说明 |
| --- | --- | --- |
| `arp_commcfg_studio` | 库 | 组态工具的通讯组态分区：导航树、通讯节点页、通讯口页、主机转发页、调度转发页（转发表可从「信号」拖入）。链 `arp_studio_core`。 |
| `arp_commcfg` | 库 | 早期的独立通讯组态页（节点面板、端口表、装置表），数据是合成的。 |
| `arp_commcfg_demo` | 演示 | 独立页的演示程序，只在 `ARP_BUILD_DEMOS` 下编。 |
| `arp_commcfg_tree_check` | 自检 | ctest `commcfg_tree`：临时 SQLite 库上新建板卡生成缺省端口、增删端口、挂装置（单台与批量，批量一次撤销，监控口与不存在的端口拒绝）、挂调度通道、RESINFO 往返且保留未知内容、超长拒绝、全部撤销，每步从库里重读核对写回列。转发表批量加信号在 `arp_studio --check`（`appendForwardSignals`）。 |

## 对应的表

`RTNODEINFO`（节点）、`CFGSECTION`（通讯板卡）、`SECTMODEL`（板卡型号）、`CFGCOMMPORT`（端口）、`PORTMODEL`（板卡型号的缺省端口）、
`PROTOCOLS`（规约目录）、`RTUNITINFO`（装置）、`CFGDIAODU`（调度通道）、`CFGDIAODUSIG`（转发表）、`CFGHOST`（主机转发）。

## 通讯组态树（已实现，2026-11-14）

用户要求：通讯板卡下挂可增减的虚拟串口、虚拟网卡；串口配参数、规约、挂装置；网口配规约、端口、规约参数；
采集为对下，监控为对上。用户答复：Q6 写进 CFGCOMMPORT.RESINFO（本机 front.ini 同名键优先，未知内容原样保留，超长拒绝）；
Q1–Q5、Q7、Q8 按下面的假定先做，取值集中在 `studio/src/comm_conventions.h`，待现场确认。

实现：数据操作在 `CommTreeEditor`（`studio/include/arp/commcfg/comm_tree_editor.h`），每个操作一条撤销命令，直接写库，
撤销按原值写回；撤销栈通过 `NavigatorSection::undoStack` 并入组态工具外框的「编辑 → 撤销/重做」；树、右键菜单、拖放、板卡页、端口页（按种类列参数，装置表按与前置、树一致的 `portIndexOfUnit` 规则过滤以兼容老库，「规约参数」页签写 RESINFO）在 `studio/src/comm_section.cpp`。
装置挂接规则放在 `arp_config` 的 `comm_mount.h`，与前置共用。自检 `commcfg_tree`（`arp_commcfg_tree_check`）。
组态工具的表清单里加了 CFGSECTION、SECTMODEL、PORTMODEL（`qt/src/studio/src/schema_tables.inc`），合成数据加了一块示例板卡。

通讯节点与网络配置的分工（已对齐 NS3000-S 枚举）：「通讯节点」只为对上、对下的规约配置，只列通讯类节点
（`arp::studio::isCommNodeType`：1 通信前置机、9 通信节点/总控、11 规约转换器、12 保信子站、13 保护工程师站、14 智能接口/远动），主备物理机
按 `NODEALIAID` 合成一项，页面键 `comm.node:<NODEALIAID>`；节点页不改 `RTNODEINFO`（名称、IP、服务器类型在「数据库组态 →
网络配置」里维护），只读列出关联主机、通讯板卡、对下采集口、对上监控口、对上调度转发、对上主机转发。服务器、客户端、
配置客户端、网关、WEB、五防等不进通讯组态。通讯口统一写 COM、ETH、CAN（`PORTTYPE`：0 物理网卡模板、1 CAN、2..5 COM、6 ETH；`PORTUSAGE`：0 监控、1 采集；`PARAASYNSTOPBIT`：0=1位/1=1.5位/2=2位；`PARACANSPEED` 单位 Kbps），`CFGHOST` 统一叫「主机转发」。下面的设计原文里
「串口」「网卡」「CAN 口」「节点页沿用 nodeParamSpecs」等写法已经按这一条改过。

下面是设计原文。

### 一、树

```
通讯组态
├─ 通讯节点 <别名>                       RTNODEINFO 里的通讯类节点；同一 NODEALIAID 的主备节点合成一项（Q8）
│  ├─ 板卡 <板卡名>（<型号名>）           CFGSECTION.NODEALIAID = 节点 NODEALIAID，按 SEQINNODE 排；型号名 SECTMODEL.SECTTYPENAME
│  │  ├─ COM<板内序号> [端口名] · <规约> · 采集      CFGCOMMPORT.SECTID = 板卡 SECTID，PORTTYPE = COM（Q1），PORTUSAGE = 采集（Q2）；端口名与短名相同时不写
│  │  │  ├─ 装置 <装置名>                RTUNITINFO 挂在这个端口（Q3）
│  │  │  └─ …
│  │  ├─ ETH<板内序号> [端口名] · <规约> · 采集
│  │  │  └─ 装置 …
│  │  ├─ ETH<板内序号> [端口名] · <规约> · 监控
│  │  │  ├─ 调度 <调度名>                CFGDIAODU 挂在这个端口（Q4），页里是转发参数和转发表
│  │  │  └─ 主机转发 <描述>              CFGHOST 挂在这个端口（Q4）
│  │  └─ CAN<板内序号> …                 PORTTYPE = CAN（Q1）
│  └─ 未归板卡的端口                       SECTID 为空或找不到板卡的 CFGCOMMPORT（兼容旧库，可拖到板卡下）
├─ 未挂端口的装置                          RTUNITINFO 找不到端口的（可拖到采集口上）
└─ 未挂端口的调度与主机转发                CFGDIAODU、CFGHOST 找不到端口的（可拖到监控口上）
```

- 采集（对下）的口下面只挂装置；监控（对上）的口下面只挂调度通道和主机转发。用途在端口页切换，口下已经挂了东西时不让切。
- 节点名、板卡名、端口名、装置名都取库里的名字；规约名取 `PROTOCOLS.PROTOCOLNAME`（端口的 `PORTPROTOCOLID` 对 `PROTOCOLS.PROTOCOLID`）。
- 界面上只出现业务名称（「板卡」「COM」「ETH」「CAN」「波特率」「规约」「采集」「监控」），不出现表名和列名。

### 二、增删（都进撤销栈，保存前可撤销）

| 操作 | 位置 | 写库 |
| --- | --- | --- |
| 增加板卡 | 节点右键，选型号 | CFGSECTION 一行：SECTID、SECTALIAID 取最大值加一，SECTMODELID = SECTMODEL.ID，SECTTYPE、SECTPARA 照型号，SECTNAME = 型号名加序号，NODEALIAID、SITEID 照节点，SEQINNODE 取本节点最大值加一。再按型号补缺省端口（下一行）。 |
| 按型号补缺省端口 | 新建板卡时自动；板卡右键也能补 | PORTMODEL 里 SECTTYPE 等于板卡 SECTTYPE 的每一行生成一个端口（板内序号已有的跳过）：PORTINSECTID、PORTNAME、PORTTYPE、PORTPROTOCOLID、PARAASYN*、PARANET*、PARACAN* 照抄；PORTID、PORTLOGICID 取最大值加一；SECTID、NODEALIAID、SITEID 照板卡；IFOPENED = 1；PORTUSAGE = 采集。 |
| 增加 COM / 增加 ETH / 增加 CAN | 板卡右键 | CFGCOMMPORT 一行：PORTINSECTID 取本板最大值加一，PORTTYPE 按种类（Q1），PORTNAME「COMn」「ETHn」「CANn」，串口缺省 9600、8、1、无校验，网口缺省端口号 2404，其余同上。 |
| 删除端口 | 端口右键 | 删 CFGCOMMPORT 这一行。挂在上面的装置、调度通道、主机转发不删，只清掉挂接列（Q3、Q4），归到「未挂端口」。 |
| 删除板卡 | 板卡右键 | 删板卡和它的端口，挂接的东西同上处理。删前列出受影响的装置和调度通道，确认后执行。 |
| 挂装置 / 移动装置 | 从「数据库组态 → 装置」或别的端口拖到采集口；或采集口右键「挂装置…」：还没挂端口的装置清单，可按间隔筛选、多选（对齐 libCommCfg 的批量挂接） | 写装置的挂接列（Q3）；一批是一条撤销命令（`CommTreeEditor::mountUnits`）。 |
| 卸下装置 | 装置右键 | 清装置的挂接列，装置本身不删。 |
| 新建调度通道 / 新建主机转发 | 监控口右键 | CFGDIAODU 或 CFGHOST 一行，挂接列指向这个口（Q4）；DIAODUID / ID、DDNO 取最大值加一，ISUSED = 1，PROTOCOLID 照端口规约。 |
| 移动调度通道、主机转发 | 拖到别的监控口 | 改挂接列。 |

转发表的编辑沿用现在的页：从「图形组态 → 信号」拖入，或工具条「批量添加信号…」按厂站 → 间隔 → 装置 → 遥测 / 遥信 /
遥控 / 遥脉多选（可搜索、全选），调度序号接着现有最大值往下编，一批一次撤销（`appendForwardSignals`，见
`include/arp/commcfg/register_studio.h`）；按点表写 SIGTYPE（1 遥测、2 遥信、3 遥脉、4 遥控，约定在
`qt/src/front/include/arp/front/dispatch_convention.h`），CHANNELID 取点的 SEQINNODE（遥控取 CLOSESEQINNODE），
与前置的调度转发装配一致。转发表里 SIGTYPE、VALIDFLAG 是下拉。

### 三、页

| 页 | 内容 |
| --- | --- |
| 通讯节点 | 不改站控层设备。关联主机（只读：名称、服务器类型、主备、A/B/C 网 IP，「在网络配置中编辑」）、通讯板卡（名称、型号、序号、端口数）、对下采集口、对上监控口（端口、COM/ETH/CAN、板卡、规约、状态、挂接数）、对上调度转发、对上主机转发；双击打开对应的页。 |
| 板卡 | 名称、型号（只读）、板内序号；端口表（序号、名称、种类、规约、用途、是否打开）；「增加 COM」「增加 ETH」「增加 CAN」「按型号补缺省端口」。 |
| COM | 端口名、是否打开、用途；参数：波特率（1200 … 115200）、数据位（7、8）、停止位（1、2）、校验（Q7）、COM 模式（Q7）；规约（规约目录下拉）；规约参数（四）；采集口下的装置表（名称、装置地址 COMMADDR、型号）。 |
| ETH | 端口名、是否打开、用途；规约；A 网地址、B 网地址、端口号、掩码、网关、速率、运行方式（Q7）、是否用浮动地址；规约参数（四）；采集口：装置表；监控口：调度通道表和主机转发表。 |
| CAN | 端口名、是否打开、用途、规约、CAN 模式（11 位 / 29 位标识）、速率；装置表。 |
| 调度通道 | 转发参数：规约是规约目录下拉，是否启用、是否来自后台是「否 / 是」；挂接列（NODEALIAID、SECTALIAID、SLAVEPORTINSECTID）只读，说明里写挂在哪个口（「ETH2 · IEC 104 · 监控」，改挂接用拖放）。转发表与「批量添加信号…」。 |
| 主机转发 | 主机转发参数（页标题「主机转发 <描述>」）：规约下拉、是否启用「否 / 是」；挂接列（NODEALIAID、SECTID、MASTERPORTINSECTID）只读，说明里写挂接的端口。 |
| 采集口的装置表 | 只列采集要配的列：装置名称、所属间隔、通讯地址、规约、双网、A/B 网 IP 与端口、IED 名；不在这里直接加行（直接加的装置没有点表，新建装置在数据库组态里）。 |

### 四、规约参数

表里有列的规约参数直接编辑：轮询间隔 POLLINGINTV、空闲间隔 IDLEINTV、装置地址 RTUNITINFO.COMMADDR、双网 RTUNITINFO.DOUBLENET 等。
IEC 104 的隔离方式、周期召唤与对时周期、CP56 时基、k/w/t1/t2/t3，调度通道的置数标识、信息体地址基数，表里没有列，
现在写在前置机的本机 `front.ini`（见 `qt/src/front/README.md`）。两种做法请用户选（Q6）：

- **甲（现状）**：仍放本机 ini，组态工具只读显示「在前置机本机配置」；不同前置机可以不同。
- **乙**：写进端口的保留信息列 `CFGCOMMPORT.RESINFO`（480 字节文本，`键=值;` 形式），组态工具编辑，前置读库后本机 ini 再覆盖。
  前提是现场库这列没有在用，需要现场确认。

### 五、待确认（确认前不实现）

| 编号 | 问题 | 本设计的假定 |
| --- | --- | --- |
| Q1 | `CFGCOMMPORT.PORTTYPE` 的取值 | 1 COM、2 ETH（组态工具合成库和前置 ini 的缺省都这么用），CAN 取 3（无证据） |
| Q2 | `CFGCOMMPORT.PORTUSAGE` 是否区分采集与监控，取值 | 0 采集（对下）、1 监控（对上）。不对的话改为按「口上挂的是装置还是调度/主机」推出用途，PORTUSAGE 不写 |
| Q3 | 装置挂端口用哪几列 | 挂接时同时写 NODEALIAID、SECTID、MAINPORTINSECTID（= 端口板内序号）、PORTLOGICID（= 端口 PORTLOGICID）；双通道装置的 B 通道写 SLAVEPORTINSECTID。读时先按 PORTLOGICID，对不上再按 (NODEALIAID, SECTID, MAINPORTINSECTID)。现在前置只认 PORTLOGICID、组态工具只认 (NODEALIAID, MAINPORTINSECTID)，两边不一致，确认后统一成同一条规则（放在 `arp_config` 的查找函数里，前置和组态工具共用） |
| Q4 | 调度通道、主机转发挂端口用哪几列 | 调度：SECTALIAID（= 板卡 SECTALIAID）加 SLAVEPORTINSECTID（= 端口板内序号），与前置的调度转发装配一致；MASTERPORTINSECTID 不写。主机转发：SECTID 加 MASTERPORTINSECTID |
| Q5 | 板卡缺省端口取 `PORTMODEL` 还是 `PORTMODEL1` | PORTMODEL（PORTMODEL1 多一列 EVENTTYPELEVEL，用途不明） |
| Q6 | 规约参数放哪 | 见第四节，甲或乙 |
| Q7 | 校验位、COM 模式、ETH 运行方式的取值 | 校验 0 无、1 奇、2 偶；COM 模式、运行方式只显示原值不给下拉，直到确认取值 |
| Q8 | 主备两台前置机是否共用 NODEALIAID | 共用：树上按 NODEALIAID 合成一个节点，节点页列出两台机器；端口、板卡按 NODEALIAID 归属 |

### 六、自检（实现时一起做）

组态工具自检在临时 SQLite 库上：通讯节点只列通讯类节点（服务器、客户端不列）；增加板卡后按 PORTMODEL 生成的端口与列值；增加 COM、ETH、CAN 的序号、缺省名（COM3、ETH3、CAN4）与缺省参数；挂装置、移动、卸下后
装置挂接列的值；删除端口后装置留在「未挂端口」且挂接列已清；撤销后全部复原；保存后从库里读回核对；页面上所有标签和提示里没有表名、列名。
