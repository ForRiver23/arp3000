# 前置通讯 I/O（front）

本模块把规约会话（`arp_protocol`）跑在真实的 TCP 与串口上。`Session` 只做编解码、超时、重发和链路状态，
不碰套接字和串口；这里负责字节的收发，并把会话的待发帧、定时 `onTick`、链路状态串起来。

命名空间 `arp::front`，对外头文件在 `include/arp/front/`。

## 结构

| 文件 | 作用 |
| --- | --- |
| `byte_transport.h` | 字节传输抽象：打开、关闭、写字节，收字节、断开、错误文本四类信号。 |
| `tcp_client_transport.h` | TCP 客户端传输，断线后按重连间隔重连。IEC 104 主站、Modbus TCP 主站用。 |
| `serial_transport.h` | 串口传输，参数从 `SerialLink` 带入。Modbus RTU、IEC 103 用。 |
| `session_driver.h` | 驱动基类：定时 `onTick`，写出会话待发帧，收到字节交给会话，链路状态变化发信号。 |
| `iec104_front_driver.h` | IEC 104 主站驱动：传输打开后自动 STARTDT，收到的 APDU 逐个发出。 |
| `modbus_tcp_front_driver.h` | Modbus TCP 主站驱动：`sendRequest` 发请求，响应以 `messageReceived` 发出。 |
| `modbus_rtu_front_driver.h` | Modbus RTU 主站驱动，与 TCP 版相同，无事务号。 |

## 对应的 CFGCOMMPORT 列

| 列 | 用途 |
| --- | --- |
| `PARANETADDR` / `PARANETADDRB` | 网口地址，按主备（`MAINSLAVE`）选 A 或 B。`NetLink::activeAddress` 取用。 |
| `PARANETPORT` | 网口端口。 |
| `PARAASYNBAUD` | 串口波特率。 |
| `PARAASYNDATABIT` | 串口数据位。 |
| `PARAASYNSTOPBIT` | 串口停止位。 |
| `PARAASYNCHECKBIT` | 串口校验：0 无校验，1 奇校验，2 偶校验。 |

`PORTNAME` 是库里的逻辑名，不是系统串口号。串口设备名由调用方通过 `SerialTransport::setDeviceName` 单独给。

## 目标清单

| 目标 | 类型 | 说明 |
| --- | --- | --- |
| `arp_front_io` | 静态库 | 传输、驱动。链 `arp_protocol`、`Qt5::Core`、`Qt5::Network`、`Qt5::SerialPort`。 |
| `arp_front_loopback_check` | 自检程序 | 回环自检，ctest 名 `front_loopback`。`--help`、`--version` 见程序本身。 |

`arp_front` 留给前置进程（M2），库名不能再用。

## 自检

`arp_front_loopback_check` 不需要界面。它在本进程起两个回环 TCP 服务，用 `arp_protocol_sim_peer` 应答：

1. IEC 104 主站：STARTDT，总召唤，核对确认、遥信点 1001 合、遥测点 1003 = 1000、结束帧。
2. Modbus TCP 主站：读保持寄存器 0..9（应为 100..109），读输入寄存器 4（应为 0x1234）。

全部通过返回 0，任何一步失败返回 1，总超时 30 秒。

## 已知限制

- 目前只支持一条传输。会话给出的网侧被忽略；双网需要每侧一条传输，待 L1-2 接入。
- TCP 断线重连后，IEC 104 会话的序号不复位。断线后应重建会话，这一步留给 L1-2。
- 驱动把 `yxWrites` 以 `yxWritesReady` 信号发出，写实时库由 L2 接收。
