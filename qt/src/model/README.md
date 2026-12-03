# 核心配置与点表模型（model）

本模块按 `db/ghlxagc-scada/source/oracle_structure.sql` 提供厂站、间隔、一次设备、二次装置及五遥点表、计算量、复合信号的内存结构与通用记录封装（列名保持原表大写），作为配置装载、图符、界面与后台服务的共用共享基础库。命名空间 `arp::model`。

## 目录

- `include/arp/model/`：对外头文件（`export.h`、`record.h`、`primary_equipment.h`、`unit_device.h`、`signal_calc.h`）。
- `src/`：实现文件（`record.cpp`、`primary_equipment.cpp`、`unit_device.cpp`、`signal_calc.cpp`）。

## 对应的表

- 一次设备与标准字典：`CFGSITE`、`CFGBAY`、`CFGEQUIP`、`CFGCVT`、`STDEQUIPTYPE`、`STDVALUNIT`、`STDVOLTAGETYPE`
- 二次装置与模板：`RTUNITINFO`、`RTUNITINFO1`、`CFGUNITMODEL`
- 五遥点表与计算量：`RTANALOG`、`RTDIGITAL`、`RTCONTROL`、`RTPOWER`、`ARPSET`、`RTCALCULATION`、`RTCOMPOSITESIGNAL`、`SIGYXANDOR`、`SIGYXANDOR_CONTENT`、`RTSCRIPTEXPRESSINFO`、`FUNCTABLE`

## 目标清单

| 目标 | 类别 | 说明 |
| --- | --- | --- |
| `arp_model` | 共享库 | 核心配置表与点表内存模型库（依赖 `Qt5::Core`，纳入 `ARP_SHARED_LIB_TARGETS`） |
