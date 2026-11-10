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
| `modbus_tcp_port_channel.h` | Modbus TCP 端口：按 POLLINGINTV 逐点轮询，遥信读离散输入，遥测读保持寄存器。 |
| `modbus_rtu_port_channel.h` | Modbus RTU 端口（串口）：轮询方式与 Modbus TCP 相同，传输是串口。 |
| `iec103_front_driver.h` | IEC 60870-5-103 主站驱动：字节交给会话解帧，每帧发 frameReceived；复位链路、总召唤、一级数据召唤。 |
| `iec103_port_channel.h` | IEC 103 串口端口：先复位链路，再总召唤一次，之后每周期召唤一级数据；遥信（类型 1、2）和遥测（类型 9）按 FUN*256+INF 找点。 |
| `rtdb_sink.h` | 写实时库的出口：遥测写 RTANALOG 断面和队列，遥信写 RTDIGITAL 断面和队列，SOE 只写队列。 |
| `front_runtime.h` | 装配：附着实时库，读配置，为每个支持的端口建通道并启动。 |
| `front_log.h` | 日志：一行一条，带毫秒时间，UTF-8。信息写 stdout，错误写 stderr。 |
| `src/front_main.cpp` | 产品程序 `arp_front` 的入口。 |

## 本机配置 front.ini

仓库只提交 `conf/front.ini.example`。真实的网口地址、串口设备名写在本机的 `conf/front.ini`，该文件已被 `.gitignore` 忽略。

- 段名 `CFGCOMMPORT.<PORTID>`，键名与 CFGCOMMPORT、RTUNITINFO 的列名相同（大写）。
- 本机独有的键：`DEVICENAME`（串口设备名，`PORTNAME` 只是库里的逻辑名）、`COMMONADDRESS`（IEC 104 公共地址）、`SLAVEADDRESS`（Modbus 从站地址）。
- 点的绑定：`YX.<点号>=<YXSIGNALID>`、`YC.<点号>=<YCSIGNALID>`。IEC 104 的点号是信息体地址，Modbus 的点号是通道号，IEC 103 的点号是 FUN*256+INF。

L1-3 会把端口配置换成 `arp_config` 的实现，届时 `front.ini` 只留本机独有的键。

## 对应的表和列

| 表 | 列 | 用途 |
| --- | --- | --- |
| CFGCOMMPORT | PORTID、PORTPROTOCOLID、PORTTYPE、IFOPENED、POLLINGINTV、PARANETPORT、PARANETADDR、PARANETADDRB、PARAASYNBAUD、PARAASYNDATABIT、PARAASYNSTOPBIT、PARAASYNCHECKBIT | 端口和网口、串口参数。 |
| RTUNITINFO | DOUBLENET、DOUBLEMAINORMAINSLAVE、AYXID、BYXID、ACHANNELUSINGYXID、BCHANNELUSINGYXID、PORTA、PORTB | 双网语义和 A/B 链路状态遥信。 |
| RTDIGITAL | YXSIGNALID、REALVALUE、STATUS、CURRENTTIMETAG | 遥信断面、遥信队列、SOE 队列。 |
| RTANALOG | YCSIGNALID、REALVALUE、STATUS、CURRENTTIMETAG | 遥测断面、遥测队列。 |

`STATUS` 为 0 表示品质有效。IEC 104 的品质取 SIQ 的 BL、SB、NT、IV 位，或 QDS 的 OV、BL、SB、NT、IV 位。

## 目标清单

| 目标 | 类别 | ctest 名 | 说明 |
| --- | --- | --- | --- |
| `arp_front_io` | 库 | | 传输、驱动、端口通道、写实时库。链 `arp_protocol`、`arp_rtdb`、Qt5 Core、Network、SerialPort。 |
| `arp_front` | 产品程序 | | 前置进程。`--instance` 必填，`--config` 缺省 `conf/front.ini`，`--run-for-ms` 缺省 0（一直运行），`--help`、`--version`。 |
| `arp_front_loopback_check` | 自检 | `front_loopback` | 回环自检：IEC 104 STARTDT、总召唤、遥信遥测核对；Modbus TCP 读寄存器。 |
| `arp_front_process_check` | 自检 | `front_process` | 端到端：起 `arp_rtdbmng` 和 `arp_front`，核对断面、SOE，断开工作侧后数据经另一侧到达。总超时 60 秒。 |
| `arp_front_serial_check` | 自检 | `front_serial` | 串口自检：Modbus RTU 经内存传输对仿真 RTU 对端，核对读值，对端静默后超时重发、通道重建，再核对恢复。 |
| `arp_front_iec103_check` | 自检 | `front_iec103` | 103 串口自检：经内存传输对仿真 103 对端，核对复位、总召唤后的遥信遥测，静默后超时重发、通道重建，再核对恢复。 |

`arp_front_io` 这个库名是因为 `arp_front` 留给前置进程。

## 已知限制

- OPERTYPE 为 oper_type::Stop（急停）时，当前按分处理，未确认。待 scada 与 L1 确认急停的下发方式后再改。
- IEC 103 串口已驱动，点号为 FUN*256+INF；本端口不做遥控下行。Modbus RTU 已驱动。
- PORTPROTOCOLID 取值 3（Modbus RTU）和 103（IEC 103）没有在仓库里核对过（仓库不含 STDPROTOCOL 行数据），待与现场库核对。
- 103 双串口（B 侧）的接线已写，自检只跑单侧；配置里 103 点按 FUN、INF 绑定的路径没有自检覆盖。
- 双网的工作侧按先连上的一侧确定。双网切换、会话重建都在自检里验证过；重建只在所有侧断开或会话超时后发生。
- 一侧断开走另一侧，两侧都断开后，驱动丢弃会话并用新会话重连，序号复位。
- 实时库队列满时整笔拒绝，前置进程只计数，不重试。消费者（L2 的 scada）需要及时取走队列。
- `CFGCOMMPORT` 等参数结构的字段仍是 camelCase（如 `paraAsynBaud`），按规范应改成原列名大写，计划在 L1-3 切到 `arp_config` 的结构时一起做。
