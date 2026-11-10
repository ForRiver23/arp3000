# arp_canvas（画面与组态）

主接线图的画面模型、绘制、编辑和运行态显示。运行态由刷新器按绑定表从实时库取数，经决策器得到每个图元的显示状态（`sld_refresher`、`sld_decision`、`sld_binding`）。

## 对应的表

- `PICFILEINFO`、`SCENEFILEINFO`、`PICENGINEERINFO`：画面内容与文件信息（`CanvasDocument`）。
- `RTANALOG`：遥测点，限值列 `ALARMTOP`、`ALARMBOTTOM`，告警允许 `ALARMAVAILBLE`（运行目录，`loadRuntimeCatalog`）。
- `RTDIGITAL`：遥信点，点类型 `POINTTYPE`，合位点 `CLOSEPOINTID`、分位点 `OPENPOINTID`（运行目录）。
- `SYMBOLGRPPOLICYINFO`：策略 `REMARK`，版本 1 与版本 2 的编解码见 `decision_policy_codec`。当前未从配置库装入，待 L3 装载。
- `SIGNDATA`：挂牌标志。当前未装入，待 L3 装载。

## 待确认

- `kDoublePointType = 2`（`sld_decision.h`）：`RTDIGITAL.POINTTYPE` 中表示双点遥信的取值。待用户确认，确认前只在这一处定义。
- 双点的两位来自 `CLOSEPOINTID`（合位）与 `OPENPOINTID`（分位），10 为合、01 为分、00 与 11 为不定。
- 线索（组态工具「信号属性」的选项）：单点、合成双点、实双点、整型遥信，对应 `POINTTYPE`。双点有「合成双点」和「实双点」两种，两种的数值约定未确认，`kDoublePointType = 2` 只是暂定。
- `RTDIGITAL.ALARMSIGNALTYPE` 的取值（待现场确认，暂定 0 事故、1 预告、2 告知，集中在告警流的一处常量）。空值不进事故、预告、告知三个页签，只进 COS。

## 目标清单

- `arp_canvas`：静态库。
- `arp_canvas_demo`：画面编辑演示（独立配置时编入）。
- `arp_canvas_runtime_check`（ctest `canvas_runtime`）：决策真值表、REMARK 往返、刷新器与子进程 `arp_rtdbmng`。
- `arp_canvas_station_check`（ctest `canvas_station`）：临时 SQLite 库装入合成夹具，样例站绑定，子进程 `arp_rtdbmng` 写值，核对刷新结果。

## 合成夹具

- `tests/station_fixture.sql`：测试光伏电站的合成数据（遥信 1 至 30，遥测 1 至 49），不对应任何现场站。加载前先执行 `db/ghlxagc-scada/sqlite/01_schema.sql`。
