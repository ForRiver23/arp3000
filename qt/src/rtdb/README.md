# arp_rtdb 实时库

## 用途

保存遥测、遥信断面，并提供遥测、遥信、SOE、命令四条先进先出队列。
前置进程写入四遥，SCADA 进程消费队列，人机界面读断面。

两种后端，接口相同：

- 进程内：`RtdbMng::open` 在本进程内存里建库，供单进程自检。
- 跨进程：宿主进程 `arp_rtdbmng` 调用 `createShared` 建共享段并常驻；
  其他进程调用 `attachShared` 附着。段名 `arp3000.<实例名>.rtdb`，
  互斥锁是同名加 `.lock` 的 `QSystemSemaphore`。实例名只允许 ASCII 字母、数字、`_`、`-`，不写死站名。

## 对应的表和列

| 表 | 用途 | 内存字段 |
| --- | --- | --- |
| RTANALOG | 遥测断面，主键 YCSIGNALID | YCSIGNALID、REALVALUE、STATUS、CURRENTTIMETAG |
| RTDIGITAL | 遥信断面和 SOE，主键 YXSIGNALID | YXSIGNALID、REALVALUE、STATUS、CURRENTTIMETAG |
| RTCONTROL | 命令队列 | CTRLSIGNALID、CONTROLTYPE、OPERTYPE、SETTINGVALUE |

CURRENTTIMETAG 原列是 DATE，这里按 Unix 纪元毫秒存放。

## 共享段布局

固定布局，进程内块和共享段用同一份布局：

1. 头 80 字节：魔数、版本、头长、总长，容量头（断面槽数、四条队列深度），
   已占用槽数，各区偏移。
2. 遥测槽表、遥信槽表。
3. 遥测、遥信、SOE、命令四条队列，每条是 16 字节队列头加记录数组。

`attachShared` 读头后用容量头重算布局，与头里的偏移、总长逐项比对，
版本、魔数或任一项不一致就拒绝附着（`kBadLayout`）。

## 目标清单

| 目标 | 类别 | ctest 名 | 说明 |
| --- | --- | --- | --- |
| arp_rtdb | 库 | | 进程内与跨进程两种后端 |
| arp_rtdbmng | 产品程序 | rtdb_daemon（冒烟） | 按实例名建段并常驻，信号或 `--run-for-ms` 到时释放 |
| arp_rtdb_inproc_check | 自检 | rtdb_inproc | 进程内后端，并包含附着入口检查 |
| arp_rtdb_ipc_check | 自检 | rtdb_ipc | 父进程启动自身的 `--child` 子进程，逐项核对，总超时 30 秒 |

## 已知限制

- 跨进程锁是 `QSystemSemaphore`，临界区只做内存读写，不做分配和 IO。
  如果进程在临界区内崩溃，其他进程可能阻塞在锁上，这一点还未在故障注入下验证。
- 宿主退出后，已附着的进程仍保留旧映射，直到它们自己分离。
