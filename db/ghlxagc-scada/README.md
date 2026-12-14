# GHLXAGC SCADA 库结构

NS3000-S V2.01beta（源码 r6278，运行目录 `arp3000`）的库结构参考。源库是 Oracle，模式名 `GHLXAGC`，导出名 `GHLXAGC_202312292141`。

事实来源是 [`source/oracle_structure.sql`](source/oracle_structure.sql)：143 张表（原库导出 140 张 + 经豁免新增的 3 张 AGVC 关系配置表 `CFGAGVCPARAM`/`CFGAGVCUNIT`/`CFGAGVCVIRTUAL`）、106 个主键、165 个列缺省、2 个视图。全量 142 张业务表与 2 个视图的逐列类型、约束、默认值及中文业务备注见 [`docs/data/db-schema.md`](../../docs/data/db-schema.md)。没有行数据、库链接和口令。安装目录 `NS3000-S_V2.01beta/` 被 gitignore，二进制、节点 IP 和现场站名数据不进入仓库。

四套脚本只做类型和语法翻译。表名、列名、列顺序、空值属性和主键与导出一致。源库没有外键，脚本里也不建外键。

| 脚本 | 库 |
| --- | --- |
| [`oracle/01_schema.sql`](oracle/01_schema.sql) | Oracle |
| [`dameng/01_schema.sql`](dameng/01_schema.sql) | 达梦 DM8 |
| [`mysql/01_schema.sql`](mysql/01_schema.sql) | MySQL 8，InnoDB，utf8mb4 |
| [`sqlite/01_schema.sql`](sqlite/01_schema.sql) | SQLite 3，本地开发库，由 [`tools/build_sqlite_schema.py`](tools/build_sqlite_schema.py) 生成 |
| [`clickhouse/01_schema.sql`](clickhouse/01_schema.sql) | ClickHouse，只有历史数据表 `HTDAYSTORE_DATA`（ReplacingMergeTree），配置表不在 ClickHouse 里 |

在目标模式 `GHLXAGC` 下执行。脚本不建用户，不写口令。MySQL 脚本会创建数据库 `GHLXAGC`。

## 规模

导出 140 张表，另豁免新增 3 张 AGVC 关系配置表（`CFGAGVCPARAM`、`CFGAGVCUNIT`、`CFGAGVCVIRTUAL`），共 143 张。`ISA300BAK` 是 Oracle Data Pump 的主表，四套脚本都去掉它。业务表 142 张。

主键 106 个，都在这 142 张表上。`WFSIGMAP`、`WFTICKETTEMPLATEPARA` 的主键在导出里没有约束名，脚本保持不命名。其余主键沿用原约束名（3 张新增 AGVC 表主键名为 `CFGAGVCPARAMID`、`CFGAGVCUNITID`、`CFGAGVCVIRTUALID`）。

列缺省 165 个，写在列定义上，取值与导出相同，都是整数。`CFGSYSUSER.PASSWORD` 保留字段，类型与导出一致，没有缺省口令。

视图 2 个：`ANALOGLINKVIEW`、`POWERLINKVIEW`。

## 类型

| Oracle | 达梦 DM8 | MySQL 8 | SQLite 3 |
| --- | --- | --- | --- |
| `VARCHAR2(n)` | `VARCHAR(n)` | `VARCHAR(n)` | `VARCHAR(n)` |
| `NVARCHAR2(n)` | `NVARCHAR(n)` | `VARCHAR(n)` | `NVARCHAR(n)` |
| `CHAR(1)` | `CHAR(1)` | `CHAR(1)` | `CHAR(1)` |
| `NUMBER` | `NUMBER` | `DECIMAL(38,10)` | `NUMERIC` |
| `NUMBER(p,s)` | `NUMBER(p,s)` | `DECIMAL(p,s)` | `NUMERIC(p,s)` |
| `NUMBER(*,0)` | `NUMBER(38,0)` | `DECIMAL(38,0)` | `NUMERIC(38,0)` |
| `FLOAT(126)` | `FLOAT(126)` | `DECIMAL(38,10)` | `REAL` |
| `DATE` | `DATE`（含时间） | `DATETIME` | `DATETIME` |
| `BLOB` | `BLOB` | `LONGBLOB` | `BLOB` |

SQLite 的列按声明类型名决定亲和性，不校验长度和精度。`VARCHAR`、`NVARCHAR`、`CHAR` 得到文本亲和性，`NUMERIC` 得到数值亲和性，`REAL` 是 8 字节双精度浮点，所以 `FLOAT(126)` 的精度低于 Oracle，超过双精度的十进制位会丢失。`DATETIME` 按文本存放，格式由写入方决定。

ClickHouse 的类型单独翻译，不在上表里。`ID`、`LINKID` 译成 `Int64`，其余 `NUMBER` 译成 `Nullable(Float64)`；`DATE` 译成 `DateTime`，统计时刻 `MAXTIME`、`MINTIME` 译成 `Nullable(DateTime)`；`BLOB` 译成 `Nullable(String)`。导出的主键 `(LINKID, YMD)` 写成排序键，引擎 `ReplacingMergeTree()`，按 `toYYYYMM(YMD)` 分区。脚本在现场给定的库里执行，不在 `GHLXAGC` 模式下。

## SQLite 脚本

[`sqlite/01_schema.sql`](sqlite/01_schema.sql) 是本地开发库用的，由 [`tools/build_sqlite_schema.py`](tools/build_sqlite_schema.py) 从 `source/oracle_structure.sql` 生成，不手改。

- 主键写成表内的 `CONSTRAINT ... PRIMARY KEY`，因为 SQLite 不支持 `ALTER TABLE ... ADD CONSTRAINT`。约束名沿用导出。
- 视图去掉 `WITH READ ONLY`。SQLite 视图本身只读，没有 `INSTEAD OF` 触发器时不能写。
- 空值属性与导出一致。38 个主键列在导出里没有 `NOT NULL`。Oracle 主键隐含非空，SQLite 的非整数主键允许 NULL，唯一约束对 NULL 不生效。这 38 列是已知差异，没有改成非空。
- 驱动 `arp_db_sqlite` 每次 exec 只执行一条语句，脚本要逐条执行。

生成和核对：

```
python db/ghlxagc-scada/tools/build_sqlite_schema.py          生成 sqlite/01_schema.sql
python db/ghlxagc-scada/tools/build_sqlite_schema.py --check  核对源与现有脚本一致，并在内存 sqlite3 里逐表核对列、NOT NULL、缺省值、主键
```

核对用的是 Python 标准库的 `sqlite3`，不需要装其他包。

`FLOAT(126)` 在 Oracle 里是 `NUMBER` 的子类型。MySQL 用 `DECIMAL(38,10)` 保留十进制精度。`BLOB` 译成 `LONGBLOB`，避免 MySQL 的 `BLOB`（64KB）截断波形、画面和 ICD。

五张装置模板表各有 147 列。按 utf8mb4 把全部 `VARCHAR2` 算成 `VARCHAR` 时，单行会超过 InnoDB 的 65535 字节。这五张表从最长列起改为 `TEXT`，直到放得下。列名不变。每张改为 `TEXT` 的列是 `DEFTAGCTRLWORD`、`YCEXTINFO`、`YMEXTINFO`、`YXEXTINFO`、`ZJEXTINFO`。同表里其余 `VARCHAR2(1200)` 仍是 `VARCHAR`。

MySQL 的主键索引名固定为 `PRIMARY`。脚本里的 `ALTER TABLE` 仍写出导出的约束名，执行后索引名是 `PRIMARY`。导出里有的主键列没有 `NOT NULL`；MySQL 要求主键列非空，执行时会把这些列变成非空。Oracle 和达梦脚本保持导出的空值属性。

`rtdbconf.xml` 里的容量只写在下面的运行备注里，不写成 DDL 的 `CHECK` 或长度限制。

MySQL 8.0.46 上已执行 `mysql/01_schema.sql`：139 张业务表、2 个视图、103 个主键、0 个外键，表引擎为 InnoDB，字符集为 utf8mb4。本机没有 Oracle 和达梦服务器，这两套脚本没有在库里执行。

## 启动

运行目录是 `arp3000`。

1. 先起总线进程 `netbusmng`、`nb_tcp`、`nb_udp`。
2. 再起实时库 `rtdbmng`。
3. `rtdbmng` 按 `autostartconf` 拉起其余进程。

共享内存表在 `conf/sys/rtdbconf.xml`。进程 FIFO 在 `interProcessConfig.xml`。

## 1. 总线

`netbusmng`、`nb_tcp`、`nb_udp` 使用 `RTNODEINFO`（节点）。脚本只有表结构，没有节点行，也没有 IP 和站名数据。

## 2. 实时库 rtdbmng

`rtdbmng` 按 `conf/sys/rtdbconf.xml` 建共享内存。容量以该文件为准，不抄进本仓库，也不写进 DDL。

仓库里没有安装目录，因此不抄 XML 里的容量，也不编第 40 项以外的序号。第 40 项是装置模板，对应下面五张列结构相同的中文表。每张 147 列，导出里没有主键。不另建一张模板表。

- `后台AGVC_1`
- `升压站数据`
- `通讯机虚装置模板`
- `虚装置模版`
- `远景风机scada数据`

运行库写入的 `SIGNMODEL` 就是导出里的 `CFGSIGNMODEL`（标志牌模型）。脚本只建 `CFGSIGNMODEL`。

有中文角色、且导出里存在的实时表：

| 表 | 角色 |
| --- | --- |
| `RTNODEINFO` | 节点 |
| `RTUNITINFO` | 装置 |
| `RTUNITINFO1` | 装置补充 |
| `RTANALOG` | 遥测 |
| `RTDIGITAL` | 遥信 |
| `RTCONTROL` | 遥控 |
| `RTPOWER` | 遥脉 |
| `ARPSET` | 遥设 |
| `RTCALCULATION` | 计算量 |
| `RTCOMPOSITESIGNAL` | 合成信号 |
| `SIGYXANDOR` | 虚遥信与或 |
| `SIGYXANDOR_CONTENT` | 虚遥信与或的分量 |
| `CFGSIGNMODEL` | 标志牌模型，运行名 `SIGNMODEL` |

实时库还会用到这些已导出的配置表：`CFGSITE`（厂站）、`CFGBAY`（间隔）、`CFGEQUIP`（一次设备）、`STDEQUIPTYPE`、`STDVOLTAGETYPE`、`STDVALUNIT`、`SYSINFOTABLE`（系统运行参数）、`FILECONF`（文件内容）。

## 3. SCADA 主进程 scada

`scada` 使用 `RTANALOG`、`RTDIGITAL`、`RTCONTROL`、`RTPOWER`、`ARPSET`、`RTCALCULATION`、`RTCOMPOSITESIGNAL`、`SIGYXANDOR`。

导出里还有两张相关表，脚本照译，不另造：`SIGYXANDOR_CONTENT`、`WHOLEYKSIGS`（全站遥控闭锁信号）。

## 4. 前置 frontprotocol

端口和规约使用已有的表：

- `CFGCOMMPORT`：通信端口，规约号在 `PORTPROTOCOLID`
- `CFGSECTION`：通信分段
- `PORTMODEL`、`PORTMODEL1`：端口模板
- `PROTOCOLS`、`STDPROTOCOL`：规约目录
- `SECTMODEL`：分段模板
- `CFGDIAODU`、`CFGDIAODUSIG`：调度转发
- `CFGHOST`：主机转发
- `YCDDSCOPEMODEL`：遥测调度范围

IEC 103、IEC 104、Modbus RTU、Modbus TCP、CAN 是端口规约，写在上述端口和规约表里。不新建协议表。装置行在 `RTUNITINFO`。

## 5. 61850 客户端 t850client

只用这六张表：

- `LDTABLE61850`：`MODELID`、`LDREF`
- `RCBTABLE61850`：报告控制块
- `GOCBTABLE61850`：GOOSE 控制块
- `SGCBTABLE61850`：定值组控制块
- `VARASSOCTABLE61850`：SCADA 点与 MMS 变量
- `SOEASSOCTABLE61850`：SOE 与数据集

装置模型用已有的 `CFGUNITMODEL`，61850 相关列是 `SERVERNAME61850` 和 `ICDFILE`。不建 IED 表，不建逻辑节点表。

## 6. 人机界面 client

画面：`PICFILEINFO`、`PICCONTROLINFO`、`PICENGINEERINFO`、`SCENEFILEINFO`。

图元：`SYMBOLFILEINFO`、`SYMBOLGRPINFO`、`SYMBOLGRPPOLICYINFO`、`POLICYFILEINFO`。

报表：`CELLINFO`、`CELLINFOU`、`REPORTFILEINFO`、`REPORTFILEINFOU`、`REPORTINFO`、`REPORTINFO1`、`REPORTINFOU`、`REPORTMODEL`、`RPTTIMECELL`、`RPTTIMECELLU`、`RULEINFO`、`RULEINFOU`、`WEBREPORT`。`WEBDATA` 随这组人机数据一起保留。

登录：`CFGSYSUSER`、`CFGSYSUSERGROUP`、`STDUSERGROUPAUTHORITY`、`USERLOGINFO`。`CFGSYSUSER.PASSWORD` 只有字段。

挂牌位置在 `SIGNDATA`，挂牌历史在 `HISSIGNDATA`，牌子模型在 `CFGSIGNMODEL`。

## 7. 告警 alarm 与 soundplay

`alarm` 和 `soundplay` 使用导出里的这些日志：

| 表 | 日志 |
| --- | --- |
| `HTCOSLOG` | COS，遥信变位 |
| `HTSOELOG` | SOE |
| `HTBREAKLIMITLOG` | 越限 |
| `HTRLYSOELOG` | 保护事件 |
| `HTRLYSELFCHECKLOG` | 自检 |
| `HTOPERATIONLOG` | 操作 |
| `SYSERRORINFO` | 系统故障 |

同属这组、导出里已经有的日志：`SERVEREXITLOG`（进程退出）、`HTEQUIPCHECKLOG`、`HTFAULTCURVELOG`、`HTFAULTREMLOG`、`HTRLYSETTINGLOG`、`HTRLYSETTINGCONSISTLOG`、`HTRLYWAVEANDLOGICLOG`、`HTUSERLOG`。`HTLOCALID` 保存这些日志的本地序号。

导出里没有单独的声音文件表。

### 导出缺口

运行库有、这份导出没有，列定义未知，所以只记在这里，不建表、不编列：

- `ALARMSCHEME`
- `ALARMEVENTMUSTER`
- `ALARMGROUP`

## 8. 历史 hisdatatodbserver

- `HTDAYSTORE`：历史采样登记。`SIGTYPE = 1` 为遥测，`SIGTYPE = 3` 为遥脉。
- `HTDAYSTORE_DATA`：按 `LINKID`、`YMD` 存放曲线和表计，主键是这两列。

`ANALOGLINKVIEW` 把 `HTDAYSTORE` 中 `SIGTYPE = 1` 的行按 `SIGID = YCSIGNALID` 连到 `RTANALOG`。`POWERLINKVIEW` 把 `SIGTYPE = 3` 的行按 `SIGID = YMSIGNALID` 连到 `RTPOWER`。Oracle 和达梦视图带 `WITH READ ONLY`。MySQL 的连接视图本身不可更新。

## 9. 库修改 dbmodifyserver

`CFGMODIFYINDEXLOG`、`CFGMODIFYLOG`、`RTMODIFYONLINE`、`DBMODIFYVERSION`、`TABLEMODIFYTIME`。导出里还有 `HTMODIFYINFO`，一并保留。

## 10. VQC、顺控、五防、CVT、AGVC

只用导出里已有的表。

VQC：`VQCACTCUSTOM`、`VQCADJUSTOBJ`、`VQCOTHER`、`VQCSYS`、`VQCXDL_BUS`、`VQCXDL_FEED`、`HTVQCLOG`。

顺控 `seqctrlserver`：`SEQCTRLTICKET`、`SEQCTRLTICKETITEM`、`SEQDEVSTATUS`、`SEQDEVSTATUSGROUP`。

五防 `wfconfig` / `wfkeycomm`：`CFGWFDEFAULTOPERTERM`、`CFGWFEQUIPLOCK`、`CFGWFEQUIPOPERTERM`、`CFGWFKEYCOMMPARAM`、`CFGWFLINKDEFINE`、`CFGWFRULE`、`CFGWFRULEWARNINGTYPE`、`CFGWFSYSPARAM`、`CFGWFTICKETTEMPLATEPARA`、`STDWFLOCKTYPE`、`STDWFRUNMODE`、`WFDEFAULTOPERTERM`、`WFEQUIPLOCK`、`WFEQUIPOPERTERM`、`WFEXECUTETICKET`、`WFHISTORYTICKET`、`WFHOSTCFG`、`WFKEYVIEW`、`WFPRESAVEDTICKET`、`WFSIGMAP`、`WFSYSINFO`、`WFTEMPSAVEDTICKET`、`WFTICKET`、`WFTICKETITEM`、`WFTICKETTEMPLATEPARA`、`WFTYPICALTICKET`。

CVT：`CFGCVT`。

AGVC：`AGVCADJUSTOBJ`、`HTAGVCFILE`，以及经豁免新增的 3 张关系配置表：
- `CFGAGVCPARAM`（主键 `AGVCADJUSTOBJID`）：并网点测点、安全闭锁信号、AGC/AVC/一次调频站级整定参数；
- `CFGAGVCVIRTUAL`（主键 `AGVCADJUSTOBJID`）：虚装置调度命令与返送遥测/遥信点映射；
- `CFGAGVCUNIT`（主键 `ID`）：可控机组（逆变器/风机/PCS/SVG）清单、测点、下发目标与物理限值。

## 11. 计算 cal_analysis

`RTCALCULATION`（与 `scada` 共用这一张表）、`RTSCRIPTEXPRESSINFO`、`FUNCTABLE`。

## 核对

上面各节出现的业务表合起来是 142 张。`ISA300BAK` 不在其中。四套 `CREATE TABLE` 各 142 条，没有 `FOREIGN KEY`。SQLite 脚本由上面的工具核对，C++ 自检 `arp_db_sqlite_check`（ctest 名 `db_sqlite`）也在库里核对 142 张表、2 个视图和 2 个 `HTCOSLOG` 二级索引。

## 二级索引规范（`HTCOSLOG`）

原表结构只保留源库导出的主键，不增表、不增列、不建外键。在百万级历史变位记录下，`HTCOSLOG` 存在四类高频热查询（仅靠原主键 `(LOCALID, REMOTEID)` 会触发全表扫描）：

1. `arp_scada` 单点确认：`UPDATE "HTCOSLOG" SET "FLAGACK" = ?, "ACKPERSON" = ? WHERE "YXID" = ? AND "REMOTEID" = 0 AND "FLAGACK" = 0`
2. `arp_scada` 批量确认：`UPDATE "HTCOSLOG" SET "FLAGACK" = ?, "ACKPERSON" = ? WHERE "YXID" IN (...) AND "REMOTEID" = 0 AND "FLAGACK" = 0`
3. 备机事件确认对账（`EventSync::sendUnacked`，每秒）：`SELECT "LOCALID" FROM "HTCOSLOG" WHERE "REMOTEID" = 0 AND "FLAGACK" = 0 ORDER BY "LOCALID" DESC`
4. 客户端启动未确认回溯（`DbAlarmFeed::pollCos`）：`SELECT ... FROM "HTCOSLOG" WHERE "FLAGACK" = 0 AND "LOCALID" < ? ORDER BY "LOCALID" DESC`

`HTCOSLOG.FLAGACK` 在四套结构中均为 `NOT NULL`（0 表示未确认，1 表示已确认），上述查询统一使用 `"FLAGACK" = 0` 谓词，以保证各库优化器稳定命中索引。

### 四方言建库 DDL

| 方言 | 脚本位置 | 索引定义 | 说明 |
| --- | --- | --- | --- |
| **SQLite 3** | [`sqlite/01_schema.sql`](sqlite/01_schema.sql)（由 `build_sqlite_schema.py` 生成） | `CREATE INDEX "IDX_HTCOSLOG_UNACK_YX" ON "HTCOSLOG" ("YXID", "REMOTEID") WHERE "FLAGACK" = 0;`<br>`CREATE INDEX "IDX_HTCOSLOG_UNACK_LOCAL" ON "HTCOSLOG" ("LOCALID", "REMOTEID") WHERE "FLAGACK" = 0;` | 部分索引仅收录未确认行；已确认历史行移出索引，稳态体积几乎零增长。 |
| **MySQL 8** | [`mysql/01_schema.sql`](mysql/01_schema.sql) | ``CREATE INDEX `IDX_HTCOSLOG_UNACK_YX` ON `HTCOSLOG` (`FLAGACK`, `YXID`, `REMOTEID`);``<br>``CREATE INDEX `IDX_HTCOSLOG_UNACK_LOCAL` ON `HTCOSLOG` (`FLAGACK`, `LOCALID`, `REMOTEID`);`` | 复合 B-tree 索引，前导列 `FLAGACK` 过滤未确认集合，第二列按点或按 `LOCALID DESC` 无排序扫描。 |
| **Oracle** | [`oracle/01_schema.sql`](oracle/01_schema.sql) | `CREATE INDEX "IDX_HTCOSLOG_UNACK_YX" ON "HTCOSLOG" ("FLAGACK", "YXID", "REMOTEID");`<br>`CREATE INDEX "IDX_HTCOSLOG_UNACK_LOCAL" ON "HTCOSLOG" ("FLAGACK", "LOCALID", "REMOTEID");` | 与标准 SQL 谓词直配；千万行以上现场亦可在运维期可选用基于 `CASE WHEN "FLAGACK" = 0 THEN ... END` 的函数索引进一步压减索引体积。 |
| **达梦 DM8** | [`dameng/01_schema.sql`](dameng/01_schema.sql) | `CREATE INDEX "IDX_HTCOSLOG_UNACK_YX" ON "HTCOSLOG" ("FLAGACK", "YXID", "REMOTEID");`<br>`CREATE INDEX "IDX_HTCOSLOG_UNACK_LOCAL" ON "HTCOSLOG" ("FLAGACK", "LOCALID", "REMOTEID");` | 复合 B-tree 索引，与 Oracle 写法一致。 |

### 既有现场库在线补建 DDL

存量库升级时建议在业务低谷期按对应方言执行在线建索引（避免长时间锁写）：

- **MySQL 8**：
  ```sql
  ALTER TABLE `HTCOSLOG`
    ADD INDEX `IDX_HTCOSLOG_UNACK_YX` (`FLAGACK`, `YXID`, `REMOTEID`),
    ADD INDEX `IDX_HTCOSLOG_UNACK_LOCAL` (`FLAGACK`, `LOCALID`, `REMOTEID`),
    ALGORITHM=INPLACE, LOCK=NONE;
  ```
- **Oracle / 达梦 DM8**：
  ```sql
  CREATE INDEX "IDX_HTCOSLOG_UNACK_YX" ON "HTCOSLOG" ("FLAGACK", "YXID", "REMOTEID") ONLINE;
  CREATE INDEX "IDX_HTCOSLOG_UNACK_LOCAL" ON "HTCOSLOG" ("FLAGACK", "LOCALID", "REMOTEID") ONLINE;
  ```
- **SQLite 3**（支持幂等补建）：
  ```sql
  CREATE INDEX IF NOT EXISTS "IDX_HTCOSLOG_UNACK_YX" ON "HTCOSLOG" ("YXID", "REMOTEID") WHERE "FLAGACK" = 0;
  CREATE INDEX IF NOT EXISTS "IDX_HTCOSLOG_UNACK_LOCAL" ON "HTCOSLOG" ("LOCALID", "REMOTEID") WHERE "FLAGACK" = 0;
  ```

### 风暴写入与热查询实测对比

使用 [`tools/bench_htcoslog_indexes.py`](tools/bench_htcoslog_indexes.py) 在 SQLite 3.49.1（WAL + `synchronous=NORMAL`，256 行/事务，10 万已确认历史行 + 2 万未确认风暴写入，稳态保留 500 条未确认）下实测：

| 索引方案 | 10 万历史写入 (ms) | 2 万风暴写入 (ms) | 单点确认 `ack_1` (ms) | 100 点批量确认 `ack_in` (ms) | 备机未确认扫描 `sync_unack` (ms) | 客户端未确认回溯 `feed_unack` (ms) | 库体积 (MB) |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 无二级索引（仅主键） | 196.44 | 35.49 | 11.875 | 15.118 | 26.300 | 27.765 | 15.15 |
| 部分索引（SQLite 方案） | 283.70 | 59.67 | 0.016（742×） | 0.108（140×） | 0.136（193×） | 0.755（37×） | 15.40 |
| 复合索引（MySQL/Oracle/达梦同构） | 781.64 | 160.11 | 0.068（175×） | 1.802（8.4×） | 0.421（62×） | 1.912（14.5×） | 18.56 |

复测命令：

```
python db/ghlxagc-scada/tools/bench_htcoslog_indexes.py --history 100000 --storm 20000 --unacked 500
```
