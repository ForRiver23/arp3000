# arp_scada_run

进程内 SCADA 运行库。语言 C++11，只链接 Qt5::Core。内存行的字段名与 `db/ghlxagc-scada/source/oracle_structure.sql` 已有列一致。

- 遥信变位更新 `RTDIGITAL`，输出沿 `HTCOSLOG`、`HTSOELOG`
- 遥测越限使用 `RTANALOG` 里已经导出的限值列，输出沿 `HTBREAKLIMITLOG`
- 品质写入 `RTDIGITAL.STATUS` 与 `RTANALOG.STATUS`
- 遥控对 `RTCONTROL` 做选择、执行、撤销。超时把 `SYSINFOTABLE.OPERTIMEOUT` 的秒换算成毫秒，由 `QTimer` 或整数毫秒时钟结算；到时后再执行或撤销都不再下发

本目录被 `add_subdirectory` 接入时不再调用 `project()`。一次接线拓扑和独立控制过程表不在本库实现，进行中的遥控只留在进程内存里。
