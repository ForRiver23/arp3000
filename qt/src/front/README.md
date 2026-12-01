# 前置通讯（front）

本模块把规约会话（`arp_protocol`）跑在真实的 TCP 上，把结果写进共享实时库，并提供产品程序 `arp_front`。
`Session` 只做编解码、超时、重发和链路状态，不碰套接字；这里负责字节收发、双网切换、会话重建，以及写实时库。

命名空间 `arp::front`，对外头文件在 `include/arp/front/`。

## 结构

| 文件 | 作用 |
| --- | --- |
| `byte_transport.h` | 字节传输抽象：打开、关闭、写字节，收字节、断开、错误文本。 |
| `tcp_client_transport.h` | TCP 客户端传输，断线后按重连间隔重连。 |
| `serial_transport.h` | 串口传输，参数从 `SerialLink` 带入。Modbus RTU 端口使用它：A 侧设备名取 `DEVICENAME`，双串口时 B 侧取 `DEVICENAMEB`。 |
| `memory_byte_transport.h` | 进程内成对的内存传输，写入的字节异步送到另一端。只供自检替代串口和网口。 |
| `session_driver.h` | 驱动基类：每侧一条传输，定时 `onTick`，按网侧写帧，双网时通知会话 `notePathUp` / `notePathDown`。 |
| `iec104_front_driver.h` | IEC 104 主站驱动：传输打开即 STARTDT，APDU 逐个发出，总召唤。 |
| `modbus_tcp_front_driver.h`、`modbus_rtu_front_driver.h` | Modbus 主站驱动，`sendRequest` 发请求，响应以 `messageReceived` 发出。 |
| `port_config.h` | 端口配置结构：`PortConfig`（CFGCOMMPORT 一行、RTUNITINFO 双网列、点绑定、本机参数）。 |
| `port_config_source.h` | 端口配置来源接口。`memory_port_config_source.h` 是内存实现，`ini_port_config_source.h` 读 `front.ini`。 |
| `port_channel.h` | 端口通道基类：A/B 两侧 TCP 传输，驱动，YX 回写入库，日志，会话重建。 |
| `iec104_port_channel.h` | IEC 104 端口：链路建立后总召唤；遥信、遥测入库，带时标的遥信变位同时进 SOE 队列。 |
| `modbus_tcp_port_channel.h` | Modbus TCP 端口：按 POLLINGINTV 逐点轮询，遥信读离散输入，遥测读保持寄存器。应答处理见「Modbus 应答超时与重发」。 |
| `modbus_rtu_port_channel.h` | Modbus RTU 端口（串口）：轮询方式与 Modbus TCP 相同，传输是串口。每帧发出前线路静默满 3.5 个字符（`modbusRtuSilenceMs`）；写命令遇到轮询在等应答时排队，应答收完后优先发；会话重建时未发出的排队写命令回报拒绝，已发出的回报超时。应答处理见「Modbus 应答超时与重发」。 |
| `can_front_driver.h`、`can_port_channel.h` | CAN 端口（经串口或以太网 CAN 网关，规约编号 5 待现场确认）：按 POLLINGINTV 发远程帧（RTR）轮询，并接收主动上送的 11/29 位数据帧（遥信首字节、遥测 4 字节大端浮点或 2 字节大端整数、遥脉 4 字节大端无符号整数）；遥控下发数据帧并等同标识确认。 |
| `iec103_front_driver.h` | IEC 60870-5-103 主站驱动：字节交给会话解帧，每帧发 frameReceived；复位链路、总召唤、一级和二级数据召唤。 |
| `iec103_port_channel.h` | IEC 103 串口端口（非平衡方式）：先复位链路，再总召唤，之后按 GIPERIOD（与 IEC 104 同一套键，缺省 15 分钟，0 不发）周期总召唤；每个轮询周期召唤二级数据，应答 ACD=1 时立即召唤一级数据；遥信（类型 1、2）按 FUN*256+INF 找点，自发和操作引起的带时标遥信进 SOE 队列（时标取 CP32）；被测值（类型 3、9）一帧多个，第 i 个对 FUN*256+(INF+i)。 |
| `iec104_forward_channel.h` | 调度转发：IEC 104 子站（服务端）。监听 PARANETPORT，每个主站连接一个生产子站会话；遥测按短浮点、归一化或标度化编码，断面值或品质变化以 COT 3 上送，站召唤回全部点，组召唤否定确认，遥控写入实时库命令队列。 |
| `dispatch_forward_config.h` | 调度转发的装配：按 CFGHOST（对上通道实例）、CFGDIAODU/CFGDIAODUSIG（可多通道共享的转发表）、YCDDSCOPEMODEL 和点表为每个启用的对上通道建一份 `PortConfig`，并给出监控口（PORTUSAGE=0）与已占用端口（这些端口不再按采集端口启动）。 |
| `dispatch_convention.h` | 调度转发的取值约定，集中一处：SIGTYPE、SIGSUBTYPE 的取值，满度值与满码值（CFGHOST.FULLSCALE）的来源，码值编码，NETPORTPARAM 主站白名单解析，品质位与置数标识。 |
| `rtdb_sink.h` | 写实时库的出口：遥测写 RTANALOG 断面和队列，遥信写 RTDIGITAL 断面和队列，SOE 只写队列。因容量被拒时写错误日志，说明实时库容量不够或队列满（同一种问题每分钟一条，见 `qt/src/rtdb/README.md`「容量」）。 |
| `control_dispatcher.h` | 遥控下行：取实时库的遥控下行队列（scada 通过状态机后写入），按遥控信号号交给端口通道下发。命令队列里的操作员请求归 scada 取，前置不碰。 |
| `frame_note.h` | 报文监视的切帧和归类：IEC 104、Modbus TCP、IEC 103 按帧头和长度切帧，Modbus RTU 整段一帧；每帧给出类别（遥测、遥信、变位、SOE、命令、自检……）和一行规约助记符解析。 |
| `front_monitor.h` | 报文监视的前置一侧：各端口通道收发的报文封成 `proto_debug::DebugRecord`，经监视通道推给报文监视页，没有订阅方时不拼记录；另推各端口的状态（通断、断开起始时刻、累计收发帧数）。 |
| `port_status_tracker.h` | 报文监视的端口状态账本：按端口通道报来的链路状态和收发帧数记通断、断开起始时刻和累计收发帧数，记下哪些端口变了，由 `front_monitor` 推出。 |
| `front_runtime.h` | 装配：附着实时库，读配置，为每个支持的端口建通道并启动，为每个调度通道建调度转发通道并接上各端口的遥控结果；各端口通道的收发接到报文监视通道。运行期间每秒往实时库段头写一次现场数据心跳（`RtdbMng::beatData`），停止时先停心跳。 |
| `front_log.h` | 日志：一行一条，带毫秒时间，UTF-8。信息写 stdout，错误写 stderr。 |
| `src/front_main.cpp` | 产品程序 `arp_front` 的入口。 |

## 本机配置 front.ini

仓库只提交 `conf/front.ini.example`。真实的网口地址、串口设备名写在本机的 `conf/front.ini`，该文件已被 `.gitignore` 忽略。

- 段名 `CFGCOMMPORT.<PORTID>`，键名与 CFGCOMMPORT、RTUNITINFO 的列名相同（大写）。
- 本机独有的键：`DEVICENAME`（串口设备名，`PORTNAME` 只是库里的逻辑名）、`COMMONADDRESS`（IEC 104 公共地址）、`SLAVEADDRESS`（Modbus 从站地址）。
- 点的绑定：`YX.<点号>=<YXSIGNALID>`、`YC.<点号>=<YCSIGNALID>`。IEC 104 的点号是信息体地址，Modbus 的点号是通道号，IEC 103 的点号是 FUN*256+INF。
- 调度转发通道（只在 `--db` 从库装载时有）的本机键在段 `[CFGHOST.<ID>]`，见下文「调度转发」。

L1-3 会把端口配置换成 `arp_config` 的实现，届时 `front.ini` 只留本机独有的键。

## 对应的表和列

| 表 | 列 | 用途 |
| --- | --- | --- |
| CFGCOMMPORT | PORTID、PORTPROTOCOLID、PORTTYPE、IFOPENED、POLLINGINTV、PARANETPORT、PARANETADDR、PARANETADDRB、PARAASYNBAUD、PARAASYNDATABIT、PARAASYNSTOPBIT、PARAASYNCHECKBIT | 端口和网口、串口参数。 |
| RTUNITINFO | DOUBLENET、DOUBLEMAINORMAINSLAVE、AYXID、BYXID、ACHANNELUSINGYXID、BCHANNELUSINGYXID、PORTA、PORTB | 双网语义和 A/B 链路状态遥信。 |
| RTDIGITAL | YXSIGNALID、REALVALUE、STATUS、CURRENTTIMETAG | 遥信断面、遥信队列、SOE 队列。 |
| RTANALOG | YCSIGNALID、REALVALUE、STATUS、CURRENTTIMETAG | 遥测断面、遥测队列。 |
| CFGHOST | ID、NODEALIAID、SECTID、MASTERPORTINSECTID、DDNO、SLAVESTATIONID、ISUSED、PROTOCOLID、NETPORTPARAM、FULLSCALE、FILTERYX、FILTERYXSTATE、RESINFO、HOSTPORTDESCRIPTION | 对上转发通道实例：挂接监控口、引用转发表 DDNO、主站白名单、满码值、遥控使能闭锁遥信、规约参数。 |
| CFGDIAODU | DIAODUID、NODEALIAID、DDNO、ISUSED、PROTOCOLID | 转发表头（多个 CFGHOST 可共享同一 DDNO）。 |
| CFGDIAODUSIG | NODEALIAID、DDNO、DDSEQID、SIGTYPE、UNITID、CHANNELID、VALIDFLAG、SIGSUBTYPE、YCSCOPE、YCRANGE、SCALE、YXSOETRANSFER、CHANNELNAME（只用于日志） | 转发表：信息体地址、实时库点、上送形式与比例、变化死区（YCRANGE）、SOE 转发。 |
| YCDDSCOPEMODEL | YCPROPERTYNAME、DDSCOPE | 遥测调度范围：按遥测属性名（RTANALOG.YCPROPERTYNAME）取归一化满度值。 |
| CFGSECTION | SECTID、SECTALIAID、NODEALIAID | 按板卡别名找调度通道挂接的端口。 |

`STATUS` 为 0 表示品质有效。IEC 104 的品质取 SIQ 的 BL、SB、NT、IV 位，或 QDS 的 OV、BL、SB、NT、IV 位。

## 报文监视

`arp_front` 启动时在本地套接字 `proto_debug::monitorChannelName(实例名)`（即 `arp_monitor_<实例名>`）上监听，
客户端「调试工具 → 报文监视」按 `--instance` 给的同一实例名订阅。会话驱动每写出一帧、每收到一段字节都发
`trafficObserved`，端口通道原样转出，`FrontMonitor` 切帧、归类后推送。一条记录带：

| 字段 | 取值 |
| --- | --- |
| 端口 | CFGCOMMPORT.PORTID；另带 PORTLOGICID、NODEALIAID、PORTPROTOCOLID，A 侧的板内端口号取 PORTINSECTID，B 侧取 SLAVEPORTINSECTID |
| 端口绑定（boundNet） | 报文走的网侧：1 为 A 网，2 为 B 网，与 BOUNDNET 的取值一致 |
| A网通道、B网通道（card1Status、card2Status） | 本端口 A、B 两侧传输的通断：1 连上，0 断开，没有这一侧为未上报 |
| A/B网（bDoubleNet） | 端口装置的双网配置（DualNetBinding.bDoubleNet） |
| 端口打开（ifOpened） | CFGCOMMPORT.IFOPENED |
| 主备标志（abFlag） | 取通讯节点 `RTNODEINFO.ABFLAG`（未配置节点时为 `-1` 未上报） |

监视通道打不开只写日志，前置照常运行。订阅方读得慢、积压超过 4 MB 时这一路暂时丢记录，且全部订阅方均积压超限时前置跳过切帧解析，不拖慢规约收发。

端口状态（`proto_debug::PortStatus`，线格式见 `qt/src/proto_debug/README.md`「端口状态」）：前置为每个
接进监视的端口（`FrontRuntime` 建了通道的采集端口与调度转发监控口）记一份，订阅方连上时先收到全部端口的，之后某个端口
通断一变就推这个端口的，收发计数变了的端口每秒推一次。

| 项 | 怎么定 |
| --- | --- |
| 通断 | 端口通道的链路状态（`PortChannel::linkStateChanged`，即会话的 `LinkState`）或调度转发通道链路状态（`Iec104ForwardChannel::linkStateChanged`，任一主站 STARTDT 后）为 `LinkStateUp` 算通：IEC 104 收到 STARTDT 确认，Modbus 收到对上请求的应答（含异常应答和格式不对的应答：装置在应答，坏的只是那个点，见「Modbus 应答超时与重发」），IEC 103 链路复位得到确认，IEC 61850 至少一侧完成关联与 RCB 使能。其余都算断：连接中（TCP 没连上、STARTDT 没确认）、STOPDT 确认后的停止、超时、所有侧断开、会话重建中。双网时看的是端口会话的链路状态，不看单侧（两侧各自的通断在每条报文的 A网通道、B网通道里）。通道起不来被删掉的端口一直算断。 |
| 断开起始 | 端口刚接进来还没通时，从接进来的时刻（前置启动时）算；通了以后再断，从断的时刻算，之后再报连接中、超时等不后移。通的时候没有断开起始。时刻是前置所在机器的 UTC。 |
| 累计收、累计发 | 前置启动以来这个端口收到、发出的帧数，按报文监视的切帧（`frame_note.h`）数，一帧对一条报文记录（切不开的尾部也算一条），两侧合计。没有订阅方时也数（`countFrames` 只数不拷贝），所以订阅方中途连上拿到的是启动以来的数。前置重启从 0 算。 |
调度转发（`iec104_forward_channel.h`）已通过 `FrontMonitor::watch(Iec104ForwardChannel*)` 接入报文监视，可实时上报监控口通断与主站收发报文。

## 目标清单

| 目标 | 类别 | ctest 名 | 说明 |
| --- | --- | --- | --- |
| `arp_front_transport` | 库 | | 字节传输：TCP 客户端、TCP 服务端、串口、进程内内存传输。链 `arp_protocol`、Qt5 Core、Network、SerialPort。只要一条链路的模块（如五防装置链路 `arp_wf`）只链它。 |
| `arp_front_io` | 库 | | 驱动、端口通道、写实时库、报文监视推送、调度遥控的五防。公开链接 `arp_front_transport`、`arp_wf`（`arp_wf` 只依赖 `arp_front_transport`，不成环），另链 `arp_protocol`、`arp_rtdb`、`arp_proto_debug`。 |
| `arp_front` | 产品程序 | | 前置进程。`--instance` 必填，`--config` 缺省 `conf/front.ini`，`--run-for-ms` 缺省 0（一直运行），`--help`、`--version`。 |
| `arp_front_loopback_check` | 自检 | `front_loopback` | 回环自检：IEC 104 STARTDT、总召唤、遥信遥测核对；Modbus TCP 读寄存器。 |
| `arp_front_capacity_check` | 自检 | `front_capacity` | 写实时库因容量被拒时的日志：子进程经 RtdbSink 写满一个只有 2 个遥测点的进程内实时库，核对「实时库容量不够」带上限和点号、一分钟内只报一次、拒绝计数。 |
| `arp_front_control_check` | 自检 | `front_control` | 遥控下行：阶段命令写进遥控下行队列，核对选择、执行、超时、撤销的结果，以及命令队列里的操作员请求不被前置取走。 |
| `arp_front_process_check` | 自检 | `front_process` | 端到端：起 `arp_rtdbmng` 和 `arp_front`，核对断面、SOE、现场数据心跳（数据到了时心跳是最近的），断开工作侧后数据经另一侧到达；订阅报文监视通道，核对 104 端口两侧收发、SOE 帧、Modbus 请求和应答都推了过来；两个端口的状态都推来且为通、累计收发帧数大于 0 且从不倒退，关掉 Modbus 对端后 Modbus 端口变为断、断开起始不早于关的时刻、累计收发帧数不少于收到的它的报文条数，104 端口仍通。总超时 60 秒。 |
| `arp_front_monitor_check` | 自检 | `front_monitor` | 报文监视的切帧和归类：IEC 104 的 I、S、U 帧和各类 ASDU，Modbus TCP、RTU 的请求、应答和异常，IEC 103 的 E5、定长帧、变长帧；只数帧与切帧数一致；端口状态账本的通断、断开起始和累计收发帧数。 |
| `arp_front_serial_check` | 自检 | `front_serial` | 串口自检：Modbus RTU 经内存传输对仿真 RTU 对端，核对读值，对端静默后超时重发、通道重建，再核对恢复。 |
| `arp_front_can_check` | 自检 | `front_can` | CAN 通道自检：经内存传输对仿真 CAN 节点，核对标准帧轮询遥信/遥测/遥脉、遥控下发与确认、静默超时重建与恢复、29 位扩展帧主动上送。 |
| `arp_front_link_quality_check` | 自检 | `front_link_quality` | 通讯中断与异常应答时点的品质、Modbus RTU 写命令的时机：Modbus 遥信值不变时不入遥信队列、变位入一条；Modbus RTU、TCP 异常应答和格式不对的应答（01 03 00）时只置该点无效、同端口的遥信照常轮询、不重建会话，正常应答恢复；Modbus RTU、TCP 对端静默时按配置的应答超时（200 毫秒、重发 1 次）在 1.5 秒内判中断；轮询等应答时下发的写命令排队，应答收完再静默 3.5 个字符才发，会话重建时排队中的写命令回报拒绝；对端静默到重试耗尽、IEC 104 子站断开后，端口下的点置无效（IV）、值保持；对端恢复后回到有效；端口启动时断面上留着的旧值（子站不在）马上置无效，端口停止后点置无效。 |
| `arp_front_iec103_link_check` | 自检 | `front_iec103_link` | 103 链路：通道对严格的 103 子站（复位后 FCB 从 1 开始交替、非平衡方式的一级/二级数据与 ACD），核对总召唤遥信、DPI 不确定置 IV、二级数据三个被测值（ER 置 IV、OV 置 OV）、自发变位的 SOE 时标，按端口周期再次总召唤，全程没有重复帧。 |
| `arp_front_iec103_check` | 自检 | `front_iec103` | 103 串口自检：经内存传输对仿真 103 对端，核对复位、总召唤后的遥信遥测，静默后超时重发、通道重建，再核对恢复。 |
| `arp_front_dispatch_check` | 自检 | `front_dispatch` | 调度转发装配与端到端：临时 SQLite 库装调度合成夹具，核对装配（调度口不当采集口、停用通道、公共地址、上送形式、满度值、系数、跳过的行）；起实时库宿主和 FrontRuntime，两个测试主站核对短浮点、归一化、标度化码值，置数标识开关两种，组召唤否定，越过满度置 OV，品质变化上送，电能召唤；遥控经五防（一体化、闭锁投入）：规则满足时选择写入命令队列，带五防结果 1 与操作人「调度：通道名」，没有设备结果时超时否定，规则不满足时立即否定确认、命令队列没有新命令；起 arp_scada，经人工操作队列真实置数一个遥测和一个遥信、封锁一个遥信，核对调度一收到 SB 或 BL、调度二（SBFLAG=0）不带 SB，值对且不置 IV；再起 arp_scada，另一请求已选择遥控 7102 时调度选择 7102 被 scada 拒绝，前置按 scada 的结论立即回否定确认。 |
| `arp_front_reload_check` | 自检 | `front_reload` | 运行中按端口重装：起 `arp_rtdbmng`，临时 SQLite 库，按统一入口的写法记版本并发布到段头，核对段头没变不重装、改 2 号端口只重建 2 号（按新的轮询间隔）且 1 号还是同一个通道、改画面表不重装、删 1 号端口只停 1 号、新加 3 号端口起来且 2 号不动。 |
| `arp_front_forward_check` | 自检 | `front_forward` | 调度转发自检：104 主站连子站，核对 STARTDT、总召唤、变化上送（COT 3）、遥控选择和执行写入命令队列、未配置点否定确认。 |

`arp_front_io` 这个库名是因为 `arp_front` 留给前置进程。

## 已知限制

- 端口下的点置无效（品质 IV、值保持，`PortChannel::invalidatePoints`，只动遥测、遥信、遥脉点）有三种时候，日志里写明原因：
  - 端口启动时，链路建立（总召唤或第一轮轮询有应答）之前：断面上的值是上次运行留下的，或者根本没有，不当现场值；链路通了、收到新数据后写回有效。前置崩溃重启、装置一开始就不应答时都不留死数据。
  - 端口停止（`PortChannel::stop`，前置停了就没人刷新这些点）。
  - 通讯中断（会话超时或重试耗尽、所有侧断开、正向接收方太久收不到帧）。一次中断只置一次；恢复后靠总召唤、轮询写回有效值。界面的「通讯中断」显示靠这个品质。
- 心跳停了（前置停了、崩了）人机在 10 秒后按断开显示，历史存储按无效记；心跳的写法和读法见 qt/src/rtdb/README.md「配置版本与现场数据心跳」。
- Modbus 轮询一个周期只读一个点（每个 POLLINGINTV 发一条请求，点多时一轮要「点数 × 间隔」）；保持寄存器按无符号 16 位入库，
  没有比例系数。都是现状，2026-11-23 的 Modbus 修正没有改。
- Modbus 遥信只在值或品质变了时写断面并入遥信队列（与 IEC 104 只在变位时上送一致，用户 2026-11-23「修modebus」）：值不变的轮询
  不写，所以断面上遥信的时标是最近一次变化（或置无效、恢复有效）的时刻，不是最近一次轮询的时刻。不变时也不重写断面，免得盖掉
  scada 回写的品质和变位未确认标志。遥测仍每轮写断面、入队。
- Modbus 端口现在一个端口只轮询一个从站地址（`SLAVEADDRESS`，一根串口只挂一台）。以后做多点挂接（一根串口挂多台装置）时，超时和重试要按装置分开算：否则一台不应答会让同口其他装置的点都被置无效。
- 只读 `front.ini`（不带 `--db`）时运行中不重装：改了 ini 要重启前置。`--db` 从库装载时见下文「运行中重装配置」。
- OPERTYPE 为 oper_type::Stop（急停）时，当前按分处理，未确认。待 scada 与 L1 确认急停的下发方式后再改。
- IEC 103 串口已驱动，点号为 FUN*256+INF；本端口不做遥控下行。Modbus RTU 已驱动。
- PORTPROTOCOLID 取值 3（Modbus RTU）和 103（IEC 103）没有在仓库里核对过（仓库不含 STDPROTOCOL 行数据），待与现场库核对。
- 103 双串口切换有自检：A 侧断开后经 B 侧重新复位、总召唤，数据经 B 侧更新。
- 103 点的绑定函数 `pointBindingOf` 有自检覆盖（经通道取到遥测、遥信）；RTANALOG、RTDIGITAL 的 FUN、INF 列装入配置来源还没有自检，前置测试库里没有 103 端口。
- 调度转发只做 IEC 104（CFGHOST.PROTOCOLID 为 104）；其他调度规约的通道跳过并写日志。前置只用 `--config` 读 ini（不带 `--db`）时没有调度转发。
- 调度转发只发单点遥信（M_SP），双点遥信、遥设（YS）、DDFUN/DDINF（103 调度）、HTSEQID、LOCKSVG、CFGDIAODU 的 NUMYC_*/NUMYX_* 点数都还不用；YCRANGE 用于遥测工程值变化死区抑制（品质变化不受死区抑制）。
- 遥脉上送只带 IV：BCR 没有 SB、BL 位，而 STATUS 的 0x20 在遥脉上是置数（不是进位 CY）。
- 调度遥控：选择等设备结果后回 ACTCON；执行写入命令队列即回 ACTCON，设备结果到达后回 ACTTERM；结果或超时为否定时回否定 ACTTERM。成功、拒绝、超时都从结果队列的只读游标读（`source` 为 scada 的结论，装置的结果经 scada 确认后给），按命令里的请求编号对上等待项。
- 对时命令（C_CS_NA_1）按否定确认处理，不改本机时钟。
- 双网的工作侧按先连上的一侧确定。双网切换、会话重建都在自检里验证过；重建只在所有侧断开或会话超时后发生。
- 一侧断开走另一侧，两侧都断开后，驱动丢弃会话并用新会话重连，序号复位。
- 实时库队列满时整笔拒绝，前置进程只计数，不重试。消费者（L2 的 scada）需要及时取走队列。
- `CFGCOMMPORT` 等参数结构的字段仍是 camelCase（如 `paraAsynBaud`），按规范应改成原列名大写，计划在 L1-3 切到 `arp_config` 的结构时一起做。

## 待现场确认的假定

以下取值或映射在仓库里没有行数据可核对，集中标出，现场确认后只改这些地方。

| 项目 | 现在的取值 | 位置 | 证据 |
| --- | --- | --- | --- |
| Modbus RTU 的 PORTPROTOCOLID | 3 | `kProtocolIdModbusRtu`（port_config.h） | 假定。仓库无 STDPROTOCOL 行数据，NS3000 的 oradbupdate.xml 只有建表。 |
| IEC 103 的 PORTPROTOCOLID | 103 | `kProtocolIdIec103`（port_config.h） | 假定，同上。 |
| CAN 的 PORTPROTOCOLID | 5 | `kProtocolIdCan`（port_config.h） | 假定，同上，与 `protocol` 回环自检一致。 |
| 转发行到实时库点（c） | (UNITID, CHANNELID) 对应 RTANALOG、RTDIGITAL、RTPOWER 的 (UNITID, SEQINNODE)，RTCONTROL 的 (UNITID, CLOSESEQINNODE) | `dispatch_forward_config.cpp` | 假定，与 Modbus 点绑定用 SEQINNODE 一致；RTCONTROL 没有 SEQINNODE，取合闸的节点内序号。原系统字符串里没有直接证据。 |
| 调度侧信息体地址（b） | DDSEQID；ini 的 YXADDRBASE 等基数（缺省 0）加在前面 | `dispatch_forward_config.cpp`、`ini_port_config_source.cpp` | 字段名 `fYCDdSq`（遥测的调度序号）和界面文字「信息序号」。若现场的 DDSEQID 是分类型的序号，按调度约定的起始地址配基数。HTSEQID 不用。DDFUN、DDINF 只给 103 调度用，104 不用。 |
| 信号类型 SIGTYPE（a） | 1 遥测、2 遥信、3 遥脉、4 遥控；其他取值（含 0）按 (UNITID, CHANNELID) 在四张表里找，只有一张表有才转发 | `dispatch_convention.h` | 1、3 有原库视图为证：ANALOGLINKVIEW 用 SIGTYPE = 1 连 RTANALOG，POWERLINKVIEW 用 SIGTYPE = 3 连 RTPOWER（HTDAYSTORE 与报表单元格同此取值）。2、4 是推断。 |
| 遥测上送形式 SIGSUBTYPE | 0 短浮点（M_ME_NC_1）、1 归一化（M_ME_NA_1）、2 标度化（M_ME_NB_1），其他按短浮点 | `dispatch_convention.h` | 假定。CFGDIAODU 的 NUMYC_A/B/C 暗示 SIGSUBTYPE 也可能是遥测分类，现场核对。 |
| 归一化满度值 | 转发表 YCSCOPE 大于 0 时取它，否则按 RTANALOG.YCPROPERTYNAME 取 YCDDSCOPEMODEL 同名行的 DDSCOPE；码值 = 工程值 / 满度值 × 32767（满码值），超出截到边界并置 OV | `dispatch_convention.h` | 两张表都有 YCPROPERTYNAME 列。满码值 32767 是国内调度常用值（CFGHOST 有满码值列 FULLSCALE，CFGDIAODU 没有）。都没有满度值时按 1 并写日志。 |
| 标度化系数 | 码值 = 工程值 × SCALE（SCALE 为 0 按 1），超出 16 位截到边界并置 OV | `dispatch_convention.h` | 界面标签「遥测标度」。乘还是除待确认。 |
| 换算列（d） | YCPTORCT、YCOFF 不用：工程值取 scada 处理后的断面，前置总是从后台取数 | `dispatch_convention.h` | 界面标签：遥测变比（YCPTORCT）、遥测偏移（YCOFF）、遥测量程、遥测死区；EditYCSCOPE 与 EditYCRANGEEDIT 两者的标签在字符串里的位置互换。YCSCOPE 与 YCDDSCOPEMODEL.DDSCOPE 同名「范围」，按满度值用；YCRANGE 疑为死区，未用。 |
| 子站监听口（e） | 同一节点下板卡别名为 SECTALIAID 的板卡里，PORTINSECTID 等于 CFGDIAODU.SLAVEPORTINSECTID 的 CFGCOMMPORT 行的 PARANETPORT；SECTALIAID 没填只按节点和板内序号，必须唯一。MASTERPORTINSECTID 不用 | `dispatch_forward_config.cpp` | 界面「挂接的从端口」「连接的从端口」「网络端口号」，字段名 `nSlavePortSeqInSect`。找不到时 ini 的 PARANETPORT 可以给出。 |
| 调度公共地址 | CFGDIAODU.SLAVESTATIONID（子站地址），没填按 1；ini 的 COMMONADDRESS 覆盖 | `dispatch_forward_config.cpp` | 列注释「从站标识」。国内 101/104 配置习惯写「主站地址」「子站地址」。 |
| 启用与有效 | CFGDIAODU.ISUSED、CFGDIAODUSIG.VALIDFLAG 为 0 才算停用；没填（NULL）按启用 | `dispatch_forward_config.cpp` | 假定。 |
| 103 一帧多个被测值的点号 | 类型 3、9 的第 i 个被测值对 FUN*256+(INF+i) | `iec103_port_channel.cpp` | 标准里类型 9 的 INF 标识一组，元素按位置排；RTANALOG 每点只有一对 FUN、INF，按 INF 递增对应是国内常见做法，待现场确认。 |
| 103 带时标遥信的日期 | CP32 只有时、分、毫秒，日期取本机当天的本地时间，比现在晚一小时以上的算前一天 | `iec103_port_channel.cpp` | 装置多按北京时间对时。 |
| SOE 转发 YXSOETRANSFER | 为真的遥信经 SOE 队列（只读游标）以 M_SP_TB_1、COT 3 带时标上送；游标落后则写日志并补发断面 | `PointBinding.soeTransfer` | 界面「SOE转发标志」（CYxSOEFlagDialog）；`QueueCursor` 与 `readSoeSince`。 |

证据来自原系统 libCommCfg 的字符串扫描（只读，不执行），没有把站名、地址、二进制放进仓库。

## 运行中重装配置

`arp_front --db` 跟库的配置版本（`arp/operate/config_watch.h`，与 scada、人机同一个门铃）：每秒随现场数据心跳看实时库段头，
版本变了且改到前置用的表（`ConfigPortSource::watchedTables`：端口、分区、装置、四遥点、系统参数、调度转发、五防的表）时，
`FrontRuntime::reload` 重读配置，按端口号比较各端口配置的指纹（`port_config_diff.h`）：

- 改了的端口：停掉（点置无效并写明原因），按新配置重建通道、重绑点；
- 删掉的端口：停掉；新加的端口：起来；起不来过、配置没改的端口再试一次；
- 没改的端口：照常运行，链路不断、点不跳；
- 调度转发通道按 CFGHOST.ID（hostId）同样比较；五防配置重新读，换一个新的五防入口给全部转发通道（旧的留到前置退出，在途的校验还用得上）。

配置读不出时正在运行的端口不动，写日志，下一次版本再变时再试。每次重装写一行日志：哪个版本、改了哪些表、
各端口停、重建、新起、照常各几个。改的表前置不用（画面、符号等）时不重装。

## 调度转发

`arp_front --db` 从库装载时，每个启用的对上通道（CFGHOST）建一条 IEC 104 子站（可多通道共享同一 CFGDIAODU/CFGDIAODUSIG 的 DDNO），规则见 `dispatch_forward_config.h`，
取值约定见 `dispatch_convention.h` 和上表。监控口（PORTUSAGE=0）与已挂接对上通道的端口不再按采集端口启动。

- 上送形式：遥测按 SIGSUBTYPE 选短浮点、归一化、标度化；遥信单点；遥脉只在电能召唤里回。
- 品质：断面 STATUS 的 IV、NT、SB、BL、OV 原样上送（STATUS 低字节与 IEC 104 品质位同义，见 scada 的 `quality.h`）；
  码值越界置 OV；工程值不是有限数时按无效上送。
- 人工置数的置数标识：本机键或 `CFGHOST.RESINFO` 里的 `SBFLAG`（`[CFGHOST.<ID>]` 段，1 带、0 不带，缺省 1）。为 0 时上送前去掉 SB，
  调度看到的是正常值；断面和本站显示不受影响。SOE 转发同样按这个开关。
- 站召唤回全部点；组召唤（QOI 21..36）否定确认：转发表没有分组列。
- 变化上送比较码值、工程值死区（YCRANGE）和品质：工程值变化幅度未达死区（且品质未变）时不送；品质变了（如封锁、置数）即使值不变也送。
- 主站白名单：`CFGHOST.NETPORTPARAM` 配置了允许连接的主站 IP 时，非白名单来源连接立即拒绝。
- 遥控使能闭锁：`CFGHOST.FILTERYX` 配置了允许遥控遥信时，仅当该遥信实时值等于 `FILTERYXSTATE` 才允许主站下发遥控。
- 遥控：选择、执行先经五防（见下节「调度遥控与五防」），允许下发的与撤销一起写进实时库命令队列
  （操作员请求同一条路），每条命令带自己取的请求编号（实时库布局 12 的 `requestId`），经 scada 状态机后由前置的遥控下行
  送到装置。调度转发通道读 scada 写的结论（结果队列的只读游标 `readControlResultSince`，不出队），按请求编号对上等待项：
  选择、执行的成功是 scada 收到装置回执后给的，选择回 ACTCON、执行回 ACTTERM；scada 拒绝的立即回否定（选择、撤销回否定
  ACTCON / DEACTCON，执行回否定 ACTTERM）；撤销在 scada 接受时就有结论；没有结论的按遥控超时否定。
- 遥控命令带来源（实时库布局 13）：`source` 为调度，`sourcePort` 是通道挂接端口的 CFGCOMMPORT.PORTID，`sourceChannel` 是 CFGHOST.ID，`sourceName` 是通道名（优先 `HOSTPORTDESCRIPTION`，否则端口名或「调度通道 N」）。远方/就地不由前置判，由 scada 按 REMOTELOCALLOCK 和位置信号判（见 qt/src/scada/README.md「遥控约定」），被拒的照上一条的原流程回否定确认。
- 子站会话的端口参数按连接本身填（地址取对端、端口打开）：库里子站端口的 PARANETADDR 常常是空的。

本机键（`[CFGHOST.<ID>]`）：

| 键 | 缺省 | 含义 |
| --- | --- | --- |
| `SBFLAG` | 1 | 人工置数的点是否带置数标识上送 |
| `YXADDRBASE`、`YCADDRBASE`、`YMADDRBASE`、`YKADDRBASE` | 0 | 信息体地址 = 基数 + DDSEQID |
| `COMMONADDRESS` | 库里的 SLAVESTATIONID | 覆盖公共地址 |
| `PARANETPORT`、`PARANETADDR` | 库里挂接端口的取值 | 覆盖监听端口（正向隔离时是隔离装置的映射端口和地址） |
| `ISOLATION`、`GIPERIOD`、`CP56TIMEBASE` 等 | 见下文 | 与采集端口同义 |

## 调度遥控与五防

用户 2026-11-14 定：调度经 IEC 104 转发下来的遥控要经五防，规则与客户端、scada 相同（`arp_wf` 的
`wf_convention.h`：五防闭锁 SYSINFOTABLE.WFLOCK 是总开关，WFINVALIDYK 非 0 时闭锁投入下五防不可用仍允许）。

- 装配：`FrontRuntime` 有调度转发通道时，经端口配置的同一来源（`PortConfigSource::loadWfTables`，读库的来源用
  `arp_wf` 的 `WfConfigLoader`）装五防配置，建 `arp_wf` 的五防入口 `Gate`，实时断面读本进程附着的实时库
  （`RtdbStateView`），交给每条调度转发通道（`Iec104ForwardChannel::setWf`）。启动日志写一句当前方式。
  - 一体化：按 CFGWFRULE 校验。
  - 独立五防装置：前置要自己连五防机，厂家规约驱动还没有，按「没有接入五防装置」处理，即五防不可用
    （闭锁投入时只有 WFINVALIDYK 非 0 的遥控允许，闭锁退出时都允许）。
  - 五防配置读不出：调度遥控一律按五防不可用拒绝。
- 选择、执行：按遥控信号号和操作经 `Gate` 校验。不允许下发的不写命令，回否定确认（P/N=1），原因写日志；
  允许的照实带五防结果（`wfResult`、`wfRuleId`，用 `controlOrderOf` 填）写进命令队列，操作人写
  「调度：<调度通道挂接端口的 CFGCOMMPORT.PORTNAME>」，没有监护人，票号、项号为 0。按设置允许、闭锁退出时仍允许的，
  日志里照实记一句。撤销不经五防。
- **待确认**：独立五防装置方式下前置与客户端会各连五防机一次（各有自己的五防入口），厂家装置是否允许多个连接未知；
  不允许时要改成由一处连五防机、另一处经它转问。
- 结论按请求编号对：同一遥控同时有客户端和调度两路请求时，各自拿到自己的结论（`front_dispatch` 自检）。

## Modbus 应答超时与重发

用户 2026-11-23「修modebus」。以前 Modbus 端口的应答超时与重发次数一律是会话缺省（15 秒、重发 3 次），ini 和库都不读，TCP 端口
甚至没有把配置交给会话：装置不答要 4 × 15 = 60 秒才判通讯中断；RTU 重发后收到应答，还要再等 15 秒才轮询下一个点。

| 键 | 单位 | 缺省 | 含义 |
| --- | --- | --- | --- |
| `RESPONSETIMEOUT` | 毫秒，大于 0 | TCP 1000；RTU 按波特率算，不少于 500（9600 波特约 503，1200 波特约 2620） | 一次请求等应答的时间 |
| `RETRYCOUNT` | 次，不小于 0 | 3 | 超时后重发的次数；共发 1 + RETRYCOUNT 次，都没应答才判通讯中断、端口的点置无效、重建会话 |

- RTU 的缺省：请求 8 字节加最长应答 256 字节、每字节 11 位的线路时间，加装置处理余量 200 毫秒（`modbusRtuResponseTimeoutMs`，port_config.h）。
- 来源与优先级同下文「规约参数的来源与优先级」：`--db` 时先取 `CFGCOMMPORT.RESINFO` 里的同名键（库里没有应答超时的列，不新建），
  再用本机 `front.ini` 的 `[CFGCOMMPORT.<PORTID>]` 同名键覆盖；只读 ini 时直接取 ini 的键。只对 Modbus 端口生效，IEC 104、103 不变。
- 缺省下装置不答：TCP 约 4 秒、RTU（9600）约 2 秒判中断。RTU 重发过的请求收到应答后，只等到最后一次发出后满一个应答超时
  （缺省约半秒）就轮询下一个点。
- 对上请求、内容却不对的应答（字节数 0、字节数与请求不符、单元标识或功能码不对）和异常应答（功能码 | 0x80）只算这一个点读失败：
  这个点置无效（值保持）、轮询马上转到下一个点，同端口别的点照常刷新，端口不判中断、报文监视里端口仍是通（装置在应答）。
  以前坏应答不算应答，一直重发到重试耗尽，整个端口每分钟判一次中断。
- 读失败的日志带端口、信号号、点号、功能码、地址和原因（异常码及含义，或会话错误码），同一个点每分钟最多一条，压下的次数并在下一条里；
  恢复时记一条「读取恢复」。以前写的是「读取信号 0 失败」，信号号丢了。

## 规约参数的来源与优先级

端口从库装载（`--db`）时，IEC 104 等规约参数（`ISOLATION`、`GIPERIOD`、`CIPERIOD`、`CSPERIOD`、`QCC`、`CP56TIMEBASE`、
`ONEWAYTIMEOUT`）先取库里端口的保留信息列 `CFGCOMMPORT.RESINFO`（「键=值」用分号隔开，组态工具「通讯组态 → 端口 → 规约参数」
编辑，随库主备同步），再用本机 `front.ini` 的 `[CFGCOMMPORT.<PORTID>]` 同名键覆盖：**本机 ini 优先**，ini 里没写的键不覆盖库里的值。
RESINFO 里不认识的内容原样保留。装置挂哪个端口按 `arp_config` 的 `comm_mount.h`：先认 PORTLOGICID，对不上再按
(NODEALIAID, SECTID, MAINPORTINSECTID)，与组态工具一致。

## IEC 104 正向隔离、周期召唤与对时、CP56 时基（设计已经用户确认）

下面「主站」指 `Iec104PortChannel`（前置采集，收数据、发召唤），「子站」指 `Iec104ForwardChannel`
（调度转发 / 向其他系统送数，发数据、收召唤）。

### 一、国内工程惯例

按《电力监控系统安全防护规定》（发改委 14 号令）和国能安全〔2015〕36 号文的总体方案，生产控制大区（I/II 区）
与管理信息大区（III 区）之间装电力专用横向单向安全隔离装置：

1. **正向型**（I/II → III）：只许数据从高安全区流向低安全区；反方向只回 TCP 层应答（反向应答不超过 1 比特），
   应用层报文一个字节也过不去。TCP 连接只能由高安全区一侧（发送方）发起：发送方是客户端，连到装置内侧的
   映射地址，装置再连到外侧的接收方服务端。
2. **反向型**（III → I/II）：**不支持**。通用反向装置只放行经签名校验的纯文本（E 语言文件），不透传二进制的
   104 报文；36 号文也禁止 III 区向 I/II 区下发控制命令。III 区要数据只能靠正向模式的周期上送，召唤、对时命令
   无法从 III 区发进来。

### 二、配置（每个端口一组，front.ini 本机键）

`oracle_structure.sql` 里没有对应的列：CFGCOMMPORT、PORTMODEL、CFGDIAODU、RTUNITINFO 都没有隔离方式或召唤
周期；CFGCOMMPORT.PARANETRUNMODE（网络运行方式）的取值含义导出里没有，POLLINGINTV 没有单位，都不挪用。
因此用 `[CFGCOMMPORT.<PORTID>]` 段里的本机键（与 `DEVICENAME`、`COMMONADDRESS` 同类）。端口配置从数据库装载
（`--db`）时，这些键仍从 `--config` 给的 front.ini 同名段里读出叠加上去。

| 键 | 取值 | 缺省 | 含义 |
| --- | --- | --- | --- |
| `ISOLATION` | `NONE` / `FORWARD` | `NONE` | 无隔离 / 正向单向 |
| `GIPERIOD` | 秒，0 不发 | 主站 900，正向子站 60 | 主站：周期总召（链路建立和子站初始化结束后照常先召一次）。正向子站：周期全数据上送 |
| `CIPERIOD` | 秒，0 不发 | 900 | 主站：周期电能召唤（链路建立后先召一次） |
| `CSPERIOD` | 秒，0 不发 | 3600 | 主站：周期对时，用本机当前时间（链路建立后先对一次） |
| `QCC` | 0..255 | 5 | 主站电能召唤的限定词（5 总请求；需要冻结的装置配 0x45 等） |
| `CP56TIMEBASE` | `UTC` / `LOCAL` | `UTC` | CP56Time2a 按 UTC 还是本机时间（北京时间）填写和解释 |
| `ONEWAYTIMEOUT` | 秒 | 180 | 正向接收方多久收不到数据判通信中断 |

`SYSINFOTABLE.CHECKTIMEALIAFRONTER`（对时别名前置机）的含义待现场确认，不使用。

### 三、各模式下的收发行为

**无隔离（NONE）**：双向。主站链路建立后发总召（QOI 20）、电能召唤（QCC）、对时（本机当前时间，COT 6），之后按
`GIPERIOD`、`CIPERIOD`、`CSPERIOD` 周期再发。子站应答总召（COT 7、20、10）、电能召唤（COT 7、37、10），
对时否定确认（本端不改系统时钟）。

**正向单向（FORWARD）**：

| | 子站（高安全区，发送方） | 主站（低安全区，接收方） |
| --- | --- | --- |
| TCP | 客户端，连 `PARANETADDR:PARANETPORT`（隔离装置内侧映射地址），断开后按间隔重连 | 服务端，监听 `PARANETPORT`，新连接来了替换旧连接 |
| STARTDT/STOPDT/TESTFR | 不发，不等 | 不发；收到也不回 |
| I 帧序号 | N(S) 照常递增，N(R) 恒为 0 | 不检查 N(S)，跳号只计数，不断链 |
| k、t1、t2、t3 | 都不用：不等 S 帧、不因没有确认断链 | 不发 S 帧、不发 TESTFR |
| 总召数据 | 连上立即送一轮，之后每 `GIPERIOD` 一轮：C_IC 激活确认（COT 7）、全部点（COT 20，按类型分组、SQ 压缩）、激活终止（COT 10） | 收 COT 20 的数据写实时库 |
| 变化、SOE | 照常 COT 3 主动上送 | 照常写实时库、SOE 队列 |
| 电能量 | 转发表没有累计量点（实时库没有 RTPOWER 入口），不送 | 收到 COT 37 的累计量，待 rtdb 提供入口后写入 |
| 召唤、对时命令 | 收不到；收到的任何字节丢弃 | 不发 |
| 链路监视 | 只看 TCP：断开就重连 | `ONEWAYTIMEOUT` 内没收到任何帧判通信中断（链路状态「断开」），连接不主动断；再收到帧恢复 |
| 对时 | 无法经正向链路完成：站内由 GPS/北斗时钟同步装置（IRIG-B 或 SNTP/NTP）对时，SOE 时标用站内时间 | 同左 |

正向模式只用 A 网一侧，不做双网。

### 五、IEC 104 双网

- 切换方式（主备）：工作侧收发数据；备用侧连接保持，只按 t3 发 TESTFR 监视，t1 内没有确认就判备用侧
  故障，回写该侧的通道状态遥信（RTUNITINFO 的 AYXID / BYXID 等现有列），断开重连。工作侧出故障时切到
  备用侧重新 STARTDT 并总召。
- 并行方式（两侧同发同收）**不支持**：104 规定一条连接一套 I 帧序号，两条连接同发同一套 I 帧，任何一侧
  丢帧或重连都会让两侧序号错开，对端判序号错断链。配成并行的端口按切换方式运行，并写日志。

### 四、CP56 时基

缺省 UTC，与现有行为一致。国内装置和调度多按北京时间填 CP56Time2a，与这类对端通信的端口配 `LOCAL`。
只影响时标的编码和解释，不影响内部存储（实时库一律存 Unix 纪元毫秒）。
