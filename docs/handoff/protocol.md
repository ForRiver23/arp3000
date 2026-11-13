# 协议分道交接（lane/protocol）

接手时先 `git merge lane/l6-ui`（或主线指定的基线），再读 `CLAUDE.md`、`docs/ROADMAP.md`、
`qt/src/front/README.md`（104 正向隔离、双网、周期召唤、待现场确认的假定）、`qt/src/wf/README.md`（五防设计，等用户确认）。
`qt/src/protocol/README.md` 目前不存在。

构建（Linux，`-j2`，只编需要的目标）：

```
cmake -S <工作树>/qt -B <构建目录> -DCMAKE_CXX_COMPILER=g++
cmake --build <构建目录> -j2 --target <目标...>
cd <构建目录> && QT_QPA_PLATFORM=offscreen ctest -R 'protocol|front|proto_debug|commcfg' --output-on-failure
```

## 拥有的目录

`qt/src/protocol` `qt/src/front` `qt/src/proto_debug` `qt/src/commcfg`；本轮另外允许在 `qt/src/config` 里只增不改地加调度转发表的装载，
以及在 studio 的通讯组态分区里改挂页接入点（外框、配色归界面分道）。

## 任务清单（按顺序，每项单独提交）

1. **调度转发接进 arp_front**（含用户新要求的置数标识开关）。**未开始写代码。**
   - `qt/src/config` 只增不改：照 `table_specs.cpp` 写法加 `YCDDSCOPEMODEL` 的装载。
   - FrontRuntime 按 CFGDIAODU 建 `Iec104ForwardChannel`；转发点按 SIGSUBTYPE、YCSCOPE / YCDDSCOPEMODEL 选归一化、标度化或短浮点及比例
     （取值约定集中一处，README 记待现场确认）；转发表没有分组列，组召唤如实否定。
   - 人工置数的点转发时是否带置数标识（IEC 104 品质描述的 SB 位）按调度通道可配置：本机 ini 键，缺省带。
     值和品质来自实时库断面与转发游标（性能分道保证置数品质位原样进断面）。
   - 自检：临时 SQLite（建库脚本 + 合成夹具）→ 装载 → 主站对调度子站端到端核对类型、比例、组召唤否定、SB 位开关两种。
2. **通讯组态树形结构重做**：先写设计发主线转用户确认，确认后再实现（`qt/src/commcfg`）。
   板卡 CFGSECTION 下挂可增减的端口 CFGCOMMPORT（串口 / 网口 / CAN），采集（对下）挂装置 RTUNITINFO，
   监控（对上）挂调度通道 CFGDIAODU、主机转发 CFGHOST，再到转发表 CFGDIAODUSIG；需核实主线给的列映射
   （SECTMODELID→SECTMODEL.SECTTYPENAME、PORTMODEL 生成缺省端口、PORTUSAGE 是否区分采集/监控、装置挂端口的关联列）。
   拖放挂载、增删可撤销、界面不露表名列名；自检在临时 SQLite 上核对写回列。
3. **103 / Modbus / CAN 深入审查**：列出会丢数据、会错数据、会卡死的问题（带 文件:行）并修，每项修前失败、修后通过的自检。
   线索：103 FCB 在重发与复位时的处理；Modbus RTU 帧间静默与应答长度校验；CAN 远程帧和 DLC 异常时的重新同步；
   三者超时重试耗尽后的链路恢复。
4. **五防**：等主线转来用户确认后再做（设计见 `qt/src/wf/README.md`）。

## 做到哪一步

- 已把 `lane/l6-ui`（8d0e58b）并入 `lane/protocol`（快进），之后只读了文档和 config 代码，没有改任何代码。
- 已核实（第 1 项的起点）：
  - `CFGDIAODU`、`CFGDIAODUSIG` 已经由 L3 装进 `arp_config`（提交 173db41：`dispatchSpec()`、`dispatchSignalSpec()` 在
    `qt/src/config/src/table_specs.cpp`，`loadDispatches`、`loadDispatchSignals` 在 `config_loader.cpp`，快照字段
    `ConfigSnapshot::dispatches`、`dispatchSignals`），不用再加。
  - `YCDDSCOPEMODEL` 的行结构已在 `qt/src/acquire/include/arp/acquire/dispatch_tables.h`（ID、YCPROPERTYNAME、DDSCOPE、TAGINFO），
    但 `arp_config` 还没装载。该表在导出里**没有主键约束**（只有 `ID NOT NULL`），`loadTable` 按 `keyName` 排序，用 `ID` 即可。
  - `CFGHOST` 行结构也已在 `dispatch_tables.h`，第 2 项要用时同样未装载。

## 续做第一步

在 `qt/src/config` 只增不改：

1. `table_specs.h` 末尾加 `TableSpec<arp::acquire::YCDDSCOPEMODEL> dispatchScopeModelSpec();`，`table_specs.cpp` 末尾照
   `dispatchSignalSpec()` 加实现（ints：ID、DDSCOPE；texts：YCPROPERTYNAME、TAGINFO；keyName "ID"）。
2. `config_loader.h/.cpp` 加 `loadDispatchScopeModels`，`ConfigSnapshot` 末尾加 `dispatchScopeModels`，`load()` 末尾串上；
   `config_load_check` 加行数核对（夹具在 `qt/src/operate/tests/synthetic_fixture.sql`，归 L3，需要行时放前置自己的夹具
   `qt/src/front/tests/front_synthetic_fixture.sql`）。
3. 然后在 `qt/src/front` 写转发配置装配（`config_port_source` 旁边）和 `front_runtime` 的转发通道建立，再做取值约定与 SB 位开关。
