# arp_import（数据导入）

导入向导：CSV 点表、Excel（另存为 CSV 后导入）、ICD、CID。组态工具「系统维护 → 数据导入」的页由 `arp_import_studio` 提供，导入规则和校验都在本库。

## 对应的表

写入的表只限 `import_allowed_tables.cpp` 列出的那几张（ICD、CID 的模板、逻辑设备、变量关联，以及实时点表）。表和列以 `db/ghlxagc-scada/source/oracle_structure.sql` 为准，导入不新建表和列。

## 写库规则

- **ICD、CID 的编号**：解析时给的是临时编号（从 1 起）。写库前 `ImportSession::renumberSclKeys` 按库里三张表现有的最大号（`UNITMODELID`、LD 的 ID、变量的 ID）往后重编，模板号（`MODELID`）跟着换。导第二个 ICD，或库里已有编号 1001 的模板，都不会被覆盖。
- **数据对象名**：按所在 LN / LN0 的 `prefix + lnClass + inst` 命名，不用 IED 里非标准的 `ln` 属性。
- **ICD 文件**：`ICDFILE` 存原文件的字节，不存 base64 文本。
- **厂家**：IED 的 manufacturer 写进 `COMPANYNAME`，没有时写「导入」。`desc`、`dU` 在预览里显示在备注列（`ImportDocument::noteColumn`），ICD 文件的预览不再是空的：取 `desc`；`desc` 空、是占位词（如 `undefine`）或只写了对象名时取 `dU`。`dU` 的文字有实体（`&amp;`）时也接全。
- **接入点**：只导 MMS 服务端接入点（带报告、定值或日志控制块的，通常 S1）下的逻辑设备和变量；GOOSE（G1）、采样值（M1）接入点下的 LD MMS 客户端读不到，不导。一个这样的接入点都没有时全部导入。规则与组态工具的 ICD 导入相同（`qt/src/studio/README.md`「ICD、CID 导入」）。
- **一个文件一个 IED**：ICD、CID 描述单个装置；文件里有多个 IED（整站 SCD 一类）时不导并说明原因，免得每个模板都存一份整个文件。超过 64 MB 的文件也不读。
- **在线修改版本**：每次导入都在同一个事务里记一个在线修改版本，操作人取组态工具的登录名（`ImportSession::setOperatorName`，空时写「组态工具」）。运行中的进程和主备节点据此知道配置改了。

## 校验

`mapping_validator.cpp` 的 `checkAddresses` 查同一装置（`UNITID`）内的重复地址，报告三类：

- 104 的信息体地址 `POINTID` 重复；
- Modbus 的寄存器 `SEQINNODE` 重复；
- `CPUADR`、`FUN`、`INF` 三者组合重复。

## 目标清单

- `arp_import`：静态库。源文件和头文件都直接放在本目录（`import_api.h`、`import_wizard.h` 等），还没整理成 `include/`、`src/` 的结构。
- `arp_import_demo`：演示程序（只在 `ARP_BUILD_DEMOS` 下编）。
- `arp_import_db_check`（ctest `import_sqlite`）：接 SQLite 库，用内置示例真的导入一次，核对写库规则和校验。
- `arp_import_wizard_check`（ctest `import_wizard`）：导入向导离屏运行，「加载示例」不留临时文件，映射与校验照常。
- `arp_import_studio`：组态工具里的数据导入页（`studio/`）。

## 源码

- 本目录：导入向导、解析（`scl_parser`、`csv_parser`、`excel_parser`）、映射与校验（`column_mapper`、`mapping_validator`）、写库会话（`import_session`）、库后端（`import_db_backend`）和在线修改版本（`import_version_sync`）。
- `studio/`：组态工具的页。
- `demo/`：演示程序。
- `tests/`：自检。
- `samples/`：示例文件（`demo.icd`、`demo_points.csv`）。
