# 数据库维护：导入、导出、备份、恢复（设计稿，待用户确认）

数据配置分道 L3，2026-11-14。现状：`qt/src/dbmaint` 的导入导出只对 5 张配置表（厂站、间隔、一次设备、屏柜、主机）做 CSV，按 dbmaint 自己的文本会话逐条拼 SQL 写入，没有事务、不认二进制列；备份、恢复是空壳，界面写「暂不可用」，备份页列的是 `ISA300BAK`（Oracle 数据泵的作业主表，四套建库脚本都已去掉它，真库上这张表不存在）。

本稿给出做法和需要用户拍板的几处（第 9 节）。确认前不动代码。

## 1. 总体做法

- **逻辑备份为主，不调原生工具。** 全部经 `arp_db`（ABI 版本 3：参数化读写、二进制原样、事务），所以 Oracle、达梦、MySQL、SQLite 之间可以互相恢复，文件能逐表校验。
  - `expdp`、`dexp`、`mysqldump` 要在本机装数据库客户端，口令还得出现在命令行或参数文件里（违背「口令只从 `ARP_DB_PASSWORD` 读」），备份文件也只能回到同一种库。整库、物理级的备份交给数据库管理员在库服务器上做，写进部署文档，组态工具不调用。
- **一种文件格式，两种用途**：
  - **备份文件** `*.arpbak`：整表快照（全部配置表，可选带历史），恢复时整表替换。
  - **数据包** `*.arpdat`：按表、按厂站、按模板选出的一部分行，导入时按主键合并。
  - 两者同一个容器格式（第 2 节），只是清单里的「用途」和「范围」不同。
- **CSV 保留给单表人工编辑**（Excel 打开、改、再导入），范围从现在的 5 张表扩到全部配置表；含二进制列的表建议用数据包（第 3 节）。
- **写库一律在一个事务里**：导入、恢复中途任何一步失败或用户取消都整体回滚，库保持原样（用已提交的 ABI 版本 3）。
- **表、列只来自 `oracle_structure.sql`**：从它生成一份表目录（139 张表的列名、列序、类型、可空、主键），备份和导入都按它工作，不新建表、不新建列；备份记录不写库（第 6 节）。

## 2. 文件格式（`.arpbak` / `.arpdat`）

Qt 5 公开接口里没有 zip 写入（`QZipWriter` 是私有头），所以用自己的单文件容器，只用 QtCore：`qCompress`（zlib）分块压缩、`QJsonDocument` 写清单、`QCryptographicHash` 算 SHA-256。

```
文件头   8 字节魔数 "ARPDATA\n" + 格式版本(uint32) + 保留
HEAD 块  JSON：用途(备份/数据包)、创建时间(UTC)、来源库类型、程序版本、结构版本、范围、备注
对每张表：
  TABL 块  JSON：表名、列(名、类型、可空)、主键列
  ROWS 块  行数据，每块原文不超过 1 MB，qCompress 压缩
  TEND 块  JSON：行数、本表行数据的 SHA-256
MANI 块  JSON 清单：全部表的行数与 SHA-256、总行数
文件尾   魔数 + MANI 块偏移(uint64) + 文件前面全部字节的 SHA-256
```

- **每块**：4 字节类型、原文长度、压缩后长度、数据。多字节整数一律小端。
- **行编码**（ROWS 块解压后）：每个值 1 字节类型（0 NULL、1 文本、2 二进制）+ 4 字节长度 + 内容。
  - 文本是 UTF-8。
  - 二进制原样，含 0 字节也不截断。
  - NULL、空串、空二进制三者分开。
- **自描述、可校验**：读文件尾就能找到清单，不用读完整个文件就能列出内容；完整校验逐块解压，核对每表 SHA-256 和整文件 SHA-256。
- **结构版本** = 表目录内容的 SHA-256。与当前程序的结构版本不同时：
  - 只差在当前目录里没有的表或列：拒绝恢复，提示文件来自哪个版本；
  - 文件少列：缺的列按缺省值或 NULL 处理，预览里列出来，由用户确认。
- **写文件的安全**：先写 `名字.part`，全部写完、校验通过后再改名；取消或失败时删掉 `.part`，不会留下半个备份。
- **数值、日期的规范化**（跨库恢复时值一致）：
  - 数值按文本存，原样保留各库给出的写法（MySQL 的 `DECIMAL(38,10)` 读出来带补零，如 `1.0000000000`）。恢复时按文本绑定。
    - Oracle 会话先执行 `ALTER SESSION SET NLS_NUMERIC_CHARACTERS = '.,'`，保证小数点是 `.`。
    - 达梦、MySQL、SQLite 按文本转换，不依赖会话设置。
  - 日期统一写成 `YYYY-MM-DD HH24:MI:SS`。Qt 的 Oracle、MySQL 驱动读出的是带 `T` 的 ISO 写法，导出时转成上面的格式；SQLite 里本来就是这个格式的原样保留，所以同库往返逐字节不变。
    - 恢复到 Oracle、达梦时用 `TO_DATE(?, 'YYYY-MM-DD HH24:MI:SS')`，不依赖 `NLS_DATE_FORMAT`。
  - 标识符按库加引号：MySQL 用反引号，其余用双引号（五张中文名的装置模板表必须加引号）。
- **只能用本工具打开**：附一个命令行程序列出、校验、把某张表转出 CSV（第 7 节），现场不用另装软件就能看文件里有什么。

## 3. 导入导出

### 3.1 范围

- **按表**：在配置表里勾选任意几张。
- **按厂站**：
  - 有 `SITEID` 列的配置表按 `SITEID` 过滤；
  - `CFGEQUIP` 按所属间隔（`BAYID IN (该厂站的间隔)`）带出；
  - 没有厂站列的公共表（标准类型 `STD*`、装置模型、图元库等）可勾选「同时带公共表」整表带上。
  - 清单见附录 B，按库结构推出，请用户核对。
- **按模板**：装置模型与模板一组表，整表或按模型编号选行（附录 B）。
- **不做编号重排**：导入保留文件里的编号（`SITEID`、`BAYID`、`YCSIGNALID`…）。
  - 两套系统编号重叠时靠下面的冲突策略处理；
  - 要「改编号再并入」属于另一个功能，不在本期。

### 3.2 冲突策略（按主键判断）

| 策略 | 已有同主键的行 | 新行 |
| --- | --- | --- |
| 遇冲突停止（建议缺省） | 整次导入回滚，列出冲突的行 | — |
| 跳过已有 | 不动 | 插入 |
| 覆盖已有 | 用文件里的值更新 | 插入 |
| 整表替换 | 先删掉范围内的全部行（按厂站导入时只删该厂站的行），再插入 | 插入 |

- **没有主键的 36 张表**（附录 A）只能「追加」或「整表替换」，界面上其余两项不可选，预览里提示文件内有重复行。
- **「覆盖已有」的写法**：先按主键 `UPDATE`，受影响行数为 0 再 `INSERT`（ABI 版本 3 的行数）。
  - MySQL 驱动已打开 `CLIENT_FOUND_ROWS`，值没变的行也计为 1，不会误插重复行。

### 3.3 导入前预览与校验（不写库）

- **文件**：
  - 格式、校验和、结构版本；
  - CSV 必须是 UTF-8（带不带 BOM 都可），不是 UTF-8 时提示另存为 UTF-8，不猜编码。
- **列**：
  - 列名都在目录里；
  - 非空列有值；
  - 数值能解析，日期能解析；
  - 长度不超限：`VARCHAR2(n)` 按 UTF-8 字节、`NVARCHAR2(n)` 按字符，与报表模块的校验一致。
- **行**：
  - 文件内主键不重复；
  - 与库里比对，按表给出新增 / 相同 / 不同 / 冲突的行数；
  - 「不同」可展开看前后值（只读）。
- **确认**：预览通过后才能点「确认导入」，确认框里写清策略和各表行数。

### 3.4 CSV（单表）

- 编码 UTF-8，导出带 BOM（Excel 才能认出中文），导入两种都收。
- 第一行是原列名，界面表头显示中文名称（与现在相同）。
- NULL 写成空字段，空串写成 `""`，两者能分开（现有写法把两者都写成空，要改）。
- 二进制列写成 `base64:` 开头的文本，导入时还原。
  - Excel 单元格上限 32767 字符，超长的二进制在 Excel 里存一次就会被截断，所以含图、ICD、波形的表在界面上建议用数据包，导出 CSV 时提示。

## 4. 备份

### 4.1 范围

- **仅配置（缺省）**：除历史与日志外的全部业务表。
- **配置和历史**：再加历史与日志表（附录 A 的分组，`HTDAYSTORE_DATA` 等可能很大）。
- 两种都是整表，不做按条件的部分备份（那是数据包的事）。

### 4.2 一致性

- 配置表在**一个只读事务**里读完，得到同一时刻的快照：
  - Oracle：`SET TRANSACTION READ ONLY`；
  - 达梦：`SET TRANSACTION READ ONLY`（未在真库验证，不支持时退回下面的版本比对）；
  - MySQL InnoDB：`REPEATABLE READ` 快照；
  - SQLite：`BEGIN` 后读。
- 另外在开始和结束各读一次 `DBMODIFYVERSION`、`TABLEMODIFYTIME`（不写），两次不同就判定备份期间配置被修改，备份失败，提示重试。
- `DBMODIFYVERSION.MODIFYFLAG` 显示有未完成的在线修改时不开始备份。
- 历史与日志表只追加，不放进长事务（Oracle 上长时间读大表容易「快照过旧」）。
  - 逐表读到备份开始时刻为止（有时间列的表按时间列截止，取值记进清单）。
- 读用流式回调，不把整表装进内存。
  - 需要给 `arp::db::Database` 加一个逐行回调的参数化查询（版本 2 的 `query_params` 本来就是流式的，只增不改）。

### 4.3 文件与记录

- 用户选一个备份目录，本机记住（按用户保存在本地设置，不写库、不进仓库）。
- 文件名 `<库名>-<YYYYMMDD-HHMMSS>.arpbak`。
- 备份页的列表改为**列出备份目录里的文件**（读每个文件的清单：时间、范围、来源库、表数、行数、备注、是否通过校验），替代现在读 `ISA300BAK` 的列表。

## 5. 恢复

1. 选文件 → 完整校验（逐块解压、核对 SHA-256）→ 预览：
   - 备份时间、来源库、范围、结构版本是否相符；
   - 每张表的文件行数与当前库行数对照。
2. 目标：
   - **覆盖当前库**：范围内的表先删后写；
   - **恢复到空库**：要求库结构已建好（DBA 用对应方言的 `01_schema.sql` 建），且范围内的表都为空。
3. **恢复前自动再备份一次**同一范围到备份目录（名字带「恢复前」），这一步失败就不恢复。恢复到空库时跳过。
4. **一个事务里做**：
   - 逐表 `DELETE FROM`（不用 `TRUNCATE`：Oracle、达梦、MySQL 的 DDL 会隐式提交）；
   - 参数化 `INSERT`；
   - 每表写入行数与清单比对；
   - 全部对上才提交。
   - 任何失败或取消都回滚，库保持恢复前的样子。
5. 提交后再读一遍核对各表行数和 SHA-256，结果写在页面上。

- 进度按行数（总数来自清单），可以随时取消。
- 恢复按备份文件逐字节写回，不改任何值（版本号的处理见第 9 节 D5）。
- 恢复使用**单独的数据库连接**（按当前连接的同一份配置另开），不占组态工具正在用的连接，也不和别的页面的写操作混在一个事务里。

## 6. 版本号、`ISA300BAK` 与运行中的系统

- **`ISA300BAK`**：Oracle 数据泵自己建的作业主表，不是业务表，四套建库脚本都没有它。
  - 界面不再显示它，备份恢复与它无关（只在第 4.3 节换成备份文件列表）。
  - 内存示例里的那条作业行一并去掉。
- **不新建表、不新建列**：备份历史靠备份目录里的文件清单，不写任何「备份日志」表。
  - 用户日志表 `HTUSERLOG` 的 `LOGTYPE` 取值未知，不往里写。
- **恢复会改动正在运行的系统读的配置**：
  - 页面上提示先停采集和监控进程，或在维护时段做；
  - 恢复后各节点按版本通道重新装载（见 D5）。
  - 程序不替用户停进程。

## 7. 程序与模块划分

- **新库 `arp_dbmaint_archive`**（`qt/src/dbmaint/archive/`，无界面，只链 `arp_db` 和 QtCore）：
  - 表目录（由 `db/ghlxagc-scada/tools/build_catalog.py` 从 `oracle_structure.sql` 生成，`--check` 核对，与现有 SQLite 脚本生成器同一套解析）；
  - 容器读写；
  - 备份、恢复、导出、导入、预览；
  - 进度与取消用现有的 `ProgressSink`。
- **dbmaint 页面**（独立程序和组态工具里的「数据库维护」页共用）：
  - 改为调这个库；
  - 页面文字按「只写给运行和维护人员看的话」重写（现在备份页的提示里有「数据泵作业」「回调」等开发说明）；
  - 内存示例会话下这四项不可用。
- **命令行程序 `arp_dbarchive`**（见 D7）：
  - `--backup`、`--restore`、`--list`、`--verify`、`--to-csv TABLE`；
  - 遵循 GNU 约定；
  - 口令只从 `ARP_DB_PASSWORD` 读；
  - 可放进 Windows 任务计划或 cron 做定时备份。

## 8. 自检（SQLite 上实跑，ctest 注册，临时目录隔离）

- **导出→清表→导入**：合成库各表（含中文名表、无主键表），逐行逐列一致（含 NULL / 空串 / 空二进制之分）。
- **备份→改库（改、删、增行）→恢复**：各表内容与备份时逐字节一致，SHA-256 一致。
- **中途失败回滚**：
  - 在第 N 张表注入一条违反主键的行；
  - 恢复和导入都整体回滚，库与操作前一致；
  - 取消同样回滚。
- **二进制**：含 0 字节、长 1 MB 以上的二进制原样往返；空二进制与 NULL 分开。
- **四种冲突策略**各自的结果；没有主键的表只能追加、整表替换。
- **文件损坏**：改一个字节，校验必须失败、指出哪张表；截断的文件、`.part` 残留都拒绝。
- **结构版本不符时拒绝**。
- **CSV**：BOM、非 UTF-8 拒绝、`base64:` 二进制往返、NULL 与空串。
- **未验证的部分**：MySQL、Oracle、达梦没有真库，只能按代码核对，报告里写明：
  - Oracle 大二进制的参数绑定（Qt 的 Oracle 驱动按 LONG RAW 绑定）；
  - MySQL `max_allowed_packet` 对大二进制的限制；
  - 达梦的只读事务语句。

## 9. 需要用户拍板

| 编号 | 问题 | 建议 |
| --- | --- | --- |
| D1 | 文件格式：自研单文件容器（只用 QtCore，附命令行工具查看），还是标准 zip（要往 `third_party` 引入 miniz 一类的压缩库源码） | 自研容器 |
| D2 | 原生工具（`expdp`/`dexp`/`mysqldump`）是否也要支持 | 不支持，交给数据库管理员，写进部署文档 |
| D3 | 备份范围：「仅配置」「配置和历史」两档够不够；历史与日志的分组（附录 A）是否对 | 两档，缺省仅配置 |
| D4 | 恢复的事务粒度：全部一个事务（含历史时 Oracle 需要足够的回滚段），还是配置一个事务、历史逐表提交 | 全部一个事务；历史量大时再说 |
| D5 | 恢复后的版本号：原样写回备份里的 `DBMODIFYVERSION`，还是提交前把版本时间改成恢复时刻，让其他节点认为有新版本而重新同步 | 改成恢复时刻（否则备机可能认为自己更新而不同步）；需要确认 `MODIFYFLAG`、`MODIFYRESULT` 的取值约定（交接单第三节第 2 项） |
| D6 | 恢复前自动备份是否强制 | 强制（恢复到空库除外） |
| D7 | 是否要命令行程序 `arp_dbarchive` 做定时备份 | 要 |
| D8 | 导入冲突策略的缺省 | 遇冲突停止 |
| D9 | 按厂站、按模板的表清单（附录 B），以及「不做编号重排」 | 按附录 B；本期不做重排 |
| D10 | `ISA300BAK` 不再在界面出现，备份列表改为列备份目录里的文件 | 同意 |

## 附录 A：表的分组（按 `oracle_structure.sql`，139 张）

- **历史与日志（「配置和历史」才带）**：
  - 历史记录：`HTAGVCFILE`、`HTBREAKLIMITLOG`、`HTCOSLOG`、`HTDAYSTORE_DATA`、`HTEQUIPCHECKLOG`、`HTFAULTCURVELOG`、`HTFAULTREMLOG`、`HTMODIFYINFO`、`HTOPERATIONLOG`、`HTRLYSELFCHECKLOG`、`HTRLYSETTINGCONSISTLOG`、`HTRLYSETTINGLOG`、`HTRLYSOELOG`、`HTRLYWAVEANDLOGICLOG`、`HTSOELOG`、`HTUSERLOG`、`HTVQCLOG`；
  - 本地序号 `HTLOCALID`（与历史记录一起才有意义）；
  - 其他日志：`HISSIGNDATA`、`SYSERRORINFO`、`SERVEREXITLOG`、`USERLOGINFO`；
  - 改库日志：`CFGMODIFYINDEXLOG`、`CFGMODIFYLOG`、`RTMODIFYONLINE`；
  - 操作票历史：`WFHISTORYTICKET`；
  - 报表归档：`WEBREPORT`、`WEBDATA`。
- **配置**：其余全部（含 `HTDAYSTORE` 历史登记、`SYSINFOTABLE`、`DBMODIFYVERSION`、`TABLEMODIFYTIME`、五张中文名装置模板表）。
- **没有主键的 36 张**：
  - 报表与规则：`CELLINFO`、`CELLINFOU`、`REPORTFILEINFOU`、`REPORTINFO`、`REPORTINFO1`、`REPORTINFOU`、`RPTTIMECELL`、`RPTTIMECELLU`、`RULEINFO`、`RULEINFOU`；
  - 配置与模型：`CFGCVT`、`CFGSIGNMODEL`、`PORTMODEL1`、`RTCALCULATION`、`RTCOMPOSITESIGNAL`、`RTUNITINFO1`、`VQCACTCUSTOM`、`WFSYSINFO`、`YCDDSCOPEMODEL`；
  - 改库、日志与历史：`CFGMODIFYINDEXLOG`、`CFGMODIFYLOG`、`DBMODIFYVERSION`、`HISSIGNDATA`、`HTLOCALID`、`HTMODIFYINFO`、`HTRLYSETTINGCONSISTLOG`、`HTRLYSETTINGLOG`、`HTRLYWAVEANDLOGICLOG`、`SERVEREXITLOG`、`TABLEMODIFYTIME`、`USERLOGINFO`；
  - 五张中文名装置模板表。
- **含二进制列的 24 张（55 列）**：
  - 画面与图元：`PICFILEINFO`、`PICENGINEERINFO`、`PICCONTROLINFO`、`CFGSIGNMODEL`；
  - 模型与文件：`CFGUNITMODEL`（ICD）、`FILECONF`；
  - 计算与函数：`RTCALCULATION`、`FUNCTABLE`、`RTSCRIPTEXPRESSINFO`；
  - 装置与系统：`RTUNITINFO`、`SYSINFOTABLE`；
  - 报表：`REPORTFILEINFO(U)`、`WEBREPORT`、`WEBDATA`；
  - VQC：`VQCOTHER`、`VQCSYS`、`VQCXDL_BUS`、`VQCXDL_FEED`；
  - 历史与波形：`HTDAYSTORE_DATA`、`HTFAULTCURVELOG`、`HTFAULTREMLOG`、`HTRLYWAVEANDLOGICLOG`、`HTAGVCFILE`。

## 附录 B：按厂站、按模板的表（按列名推出，请核对）

- **按厂站，`WHERE SITEID = ?`**：
  - 厂站与间隔：`CFGSITE`、`CFGBAY`；
  - 四遥与遥设：`RTANALOG`、`RTDIGITAL`、`RTCONTROL`、`RTPOWER`、`ARPSET`、`RTCALCULATION`；
  - 节点与装置：`RTNODEINFO`、`RTUNITINFO`、`RTUNITINFO1`、`SIGYXANDOR`、`WHOLEYKSIGS`；
  - 通讯与屏柜：`CFGCOMMPORT`、`CFGSECTION`、`CFGHOST`、`CFGDIAODU`、`CFGDIAODUSIG`；
  - 画面与报表：`PICFILEINFO`、`SCENEFILEINFO`、`REPORTINFO`、`REPORTINFO1`、`REPORTINFOU`、`REPORTMODEL`；
  - 顺控：`SEQCTRLTICKET`、`SEQDEVSTATUSGROUP`；
  - VQC：`VQCADJUSTOBJ`、`VQCSYS`；
  - 五防与操作票：`CFGWFDEFAULTOPERTERM`、`CFGWFRULE`、`WFTYPICALTICKET`、`WFPRESAVEDTICKET`、`WFTEMPSAVEDTICKET`、`WFEXECUTETICKET`。
- **按厂站，经间隔或装置带出**：
  - `CFGEQUIP`：间隔属该厂站；
  - `SIGYXANDOR_CONTENT`：`SIGYXANDORID` 属该厂站的 `SIGYXANDOR`；
  - `CFGCVT`：装置属该厂站。
- **公共表（勾选才带）**：
  - 标准类型：`STDEQUIPTYPE`、`STDVOLTAGETYPE`、`STDVALUNIT`、`STDPROTOCOL`、`PROTOCOLS`；
  - 图元与画面引擎：`SYMBOLFILEINFO`、`SYMBOLGRPINFO`、`SYMBOLGRPPOLICYINFO`、`PICCONTROLINFO`、`PICENGINEERINFO`；
  - 其他：`FILECONF`、`FUNCTABLE`。
- **模板**：
  - 装置模型：`CFGUNITMODEL`、`PORTMODEL`、`PORTMODEL1`、`SECTMODEL`、`YCDDSCOPEMODEL`、`CFGSIGNMODEL`；
  - 装置模板：五张中文名装置模板表；
  - 61850：`LDTABLE61850`、`RCBTABLE61850`、`GOCBTABLE61850`、`SGCBTABLE61850`、`SOEASSOCTABLE61850`、`VARASSOCTABLE61850`（前三张按 `MODELID`，`SGCBTABLE61850` 按 `DEVICEID`，后两张按 `SCADALINKID`；这些列与装置模型编号的对应关系待核对，核对前整表带）。
