# arp_db 数据库连接层

统一的数据库接口。主程序和各模块只通过 `arp::db::Database` 连库、执行语句、读结果，不直接链接 QtSql。四种库（MySQL、Oracle、达梦、SQLite）的驱动各自是一个动态库，主程序按 `database.ini` 里的 `library` 名字用 `QLibrary` 加载，驱动内部用 Qt 的 SQL 插件（QMYSQL、QOCI、QODBC、QSQLITE）。主程序本身不链接 Qt SQL 模块，只依赖 Qt5 Core。

写法差别（日期参数、读日期列、分页、IN 列表上限）只放在 `SqlDialect` 一处；模块里不按 `driver()` 的名字自己分支。

## 结构

| 文件 | 作用 |
| --- | --- |
| `include/arp/db/arp_db_api.h` | 驱动与主程序之间的 C ABI，版本 1、2、3 的结构与函数指针。 |
| `include/arp/db/database.h` | `arp::db::Database`、`DatabaseConfig`、`DbRowSink`，以及 `DbValue`、`DbParam`、`DbRow`（命名空间 `arp`）。 |
| `include/arp/db/transaction.h` | `arp::db::Transaction`，事务守卫。 |
| `include/arp/db/sql_dialect.h` | `arp::db::SqlDialect`，各库写法差别。头文件开头的注释写了以后加一种库要改哪几处。 |
| `src/database.cpp` | 配置文件解析、驱动装载与版本选择、参数化执行、结果读取、事务入口。 |
| `src/transaction.cpp` | `Transaction` 的实现。 |
| `src/sql_dialect.cpp` | `SqlDialect` 的实现。 |
| `src/sql_driver_impl.h`、`src/sql_driver_impl.cpp` | 四个驱动共用的实现，`arp_sql_driver_create` 按版本填好 C ABI 的表。 |
| `src/db_mysql.cpp`、`db_oracle.cpp`、`db_dameng.cpp`、`db_sqlite.cpp` | 四个驱动的入口，各自导出 `arp_db_create`。 |
| `database.ini.example` | 连接配置样例（mysql）。 |
| `export.map` | 驱动动态库只导出 `arp_db_create`（Linux 版本脚本）。 |
| `load_example.cpp` | 示例程序：从 ini 加载驱动并打开连接。 |
| `version_probe.cpp` | 版本探针，只给配置检查用，不是数据库驱动，不链 Qt SQL。 |
| `config_check.cpp` | 配置解析与驱动版本检查的自检。 |

自检的源文件在上一级的 `qt/src/operate/tests/`：`sqlite_check.cpp`、`dialect_check.cpp`、`transaction_check.cpp`、`legacy_v2_driver.cpp`（自检专用的旧驱动）、`synthetic_fixture.sql`（合成夹具）。

## 目标

| 目标 | 类型 | ctest 名 | 说明 |
| --- | --- | --- | --- |
| `arp_db_headers` | 接口库 | — | 只提供 `db/include` 的头文件路径。驱动只链它。 |
| `arp_db` | 静态库 | — | `database.cpp`、`transaction.cpp`、`sql_dialect.cpp`，依赖 Qt5::Core。模块链接它。 |
| `arp_db_mysql` | 驱动（动态库） | — | 内部 QMYSQL。连上后会话加 `ANSI_QUOTES`，事务用的表引擎要求 InnoDB。 |
| `arp_db_oracle` | 驱动（动态库） | — | 内部 QOCI。 |
| `arp_db_dameng` | 驱动（动态库） | — | 内部 QODBC，ODBC 驱动名 `DM8 ODBC DRIVER`。 |
| `arp_db_sqlite` | 驱动（动态库） | — | 内部 QSQLITE，本地开发库。 |
| `arp_db_version_probe` | 动态库 | — | 版本探针，给 `db_config` 用，不是驱动。 |
| `arp_db_load_example` | 示例程序 | — | 从 ini 加载并打开。 |
| `arp_db_legacy_v2_driver` | 动态库（仅自检） | — | 只认到 ABI 版本 2 的旧驱动，只在 `ARP_BUILD_TESTS` 下编。 |
| `arp_db_config_check` | 自检 | `db_config` | 样例配置、口令规则、驱动版本检查。 |
| `arp_db_sqlite_check` | 自检 | `db_sqlite` | SQLite 端到端：建库、核对表与视图、写入合成夹具并查询。 |
| `arp_db_dialect_check` | 自检 | `db_dialect` | 四种库的写法逐条核对；SQLite 上真跑；设了 `ARP_MYSQL_HOST` 时 MySQL 上也跑。 |
| `arp_db_transaction_check` | 自检 | `db_transaction` | 事务提交、回滚、受影响行数；旧驱动上的行为。 |

所有自检在 `ARP_BUILD_TESTS`（缺省 ON）时注册。

## 连接配置 database.ini

主程序从 ini 读连接参数。格式：

- 每行「键=值」，键和值两端的空白去掉，值里可以再有 `=`（只在第一个 `=` 处切分）。
- 不分段。出现 `[段名]` 报错。
- `#` 或 `;` 开头的行、空行是注释或跳过。
- 不认识的键报错，重复的键报错，行里没有 `=` 报错。
- 文件开头的 UTF-8 BOM 去掉。文件大于 64 KB 报错。
- 键 `password` 直接拒绝（不区分大小写）。口令不写进文件。

七个键：

| 键 | 说明 |
| --- | --- |
| `driver` | 库类型：`mysql`、`oracle`、`dameng`、`sqlite`。不能为空。决定 `SqlDialect`，不决定加载哪个库。 |
| `library` | 驱动动态库名或路径，如 `arp_db_mysql`。不能为空。 |
| `host` | 主机。可以为空。 |
| `port` | 端口，0 到 65535，0 表示打开时不指定。 |
| `database` | 库名。达梦的值里含 `=` 时当作调用方给的连接串。SQLite 时是库文件路径。 |
| `user` | 用户名。可以为空。 |
| `password_env` | 存放口令的环境变量名，可以省略或留空。 |

七个键都要出现（`password_env` 除外），值可以为空。`password_env` 只接受合法的环境变量名。

口令规则：`open` 时才从 `password_env` 指向的环境变量读。留空时口令是空串（SQLite 不用口令）。写了名字而变量没设，`open` 报错「未设置环境变量」。错误信息里出现口令时替换成 `***`。样例里是：

```
driver=mysql
library=arp_db_mysql
host=
port=0
database=
user=
password_env=ARP_DB_PASSWORD
```

库名（`library`）的解析：

- 给了库目录（`loadFromIni` 的第二个参数）且 `library` 是相对路径时，拼在库目录下面；库目录不存在报错。
- 没给库目录，或 `library` 是绝对路径，原样交给 `QLibrary`。只写库名时靠系统搜索。
- 装载后 `libraryPath()` 返回实际文件的路径（带目录的相对路径转成绝对路径）。另外按同一配置开连接时把它填进 `DatabaseConfig::library`，换线程、换工作目录后仍能找到。

## 驱动的装载与版本

驱动是 C ABI 的动态库，导出函数 `arp_db_create(int api_version)`，主程序只通过 `QLibrary::resolve` 找它，不直接链接驱动。

- 主程序依次请求版本 3、2、1，取驱动支持的最高版本。驱动不支持某版本时返回空指针，就再要低一个版本。
- 找不到库、缺导出符号、版本不符，直接返回错误，不改去试别的库。
- 驱动声称版本 3 却缺事务函数时加载被拒绝（见 `db_transaction` 自检）。
- 新库加载成功后才替换当前会话；失败时原来的连接还在。
- 驱动动态库在进程里不卸载（`PreventUnloadHint`）。

`apiVersion()` 返回 1、2 或 3，未加载时为 0。

## C ABI 的三个版本

`arp_db_api.h` 写了 ABI 规则：结构体字段顺序不能改，新增字段只能加在末尾并增加版本号；高版本的表以低版本的表开头，同一块内存可以当低版本用；文本一律 UTF-8；不把 C++ 对象穿过边界。

- **版本 1**：文本接口。`open`、`close`、`exec`、`query`（每行是 0 结尾的文本指针，NULL 用空指针表示，二进制列按文本传出，遇 0 字节截断）、`last_error`。
- **版本 2**：在版本 1 上加 `exec_params`、`query_params`。参数用占位符 `?` 按位置绑定（`ARP_DB_PARAM_NULL`、`TEXT`、`BYTES`、`INTEGER`、`REAL`）。结果值带类型和长度（`NULL`、`TEXT`、`BYTES`），二进制按原始字节传出，0 字节不截断，空串与 NULL 能分开。
- **版本 3**：在版本 2 上加 `begin`、`commit`、`rollback`、`exec_params_affected`（受影响行数，给不出时为 -1）。

`Database` 的版本 2 方法（`execParams`、`queryRows`、`queryEach`）在驱动只有版本 1 时返回错误；版本 3 的方法（事务、带行数的 `execParams`）在驱动不支持事务时返回错误、不执行任何语句，调用方据此退回逐条自动提交的做法。

## 使用

```cpp
arp::db::Database db;
QString error;
if (!db.loadFromIni(iniPath, &error)) { /* 配置或驱动错误 */ }
if (!db.open(&error)) { /* 连接错误 */ }

QList<arp::DbRow> rows;
db.queryRows(
    QStringLiteral("SELECT \"SITENAME\" FROM \"CFGSITE\" WHERE \"SITEID\" = ?"),
    QList<arp::DbParam>() << arp::DbParam::integerParam(1),
    &rows, &error);
```

`Database` 的主要接口：

| 方法 | 说明 |
| --- | --- |
| `loadConfig(iniPath, &config, &err)`（静态） | 只解析 ini，不加载驱动。 |
| `loadFromIni(iniPath[, libraryDir], &err)` | 解析 ini 后装载驱动。 |
| `loadFromConfig(config, libraryDir, &err)` | 按配置对象装载，不经文件。 |
| `open` / `close` / `isOpen` | 连接与关闭。`open` 需要先有 `QCoreApplication`。关闭时还有进行中的事务，驱动先回滚。 |
| `exec(sql)` | 执行一条没有参数的语句。 |
| `execScript(path, &count)` | 逐条执行脚本。每条以行末分号结束，空行与行首 `--` 注释跳过，一行可有多条语句；引号没闭合或末尾缺分号报错。 |
| `query(sql, callback, userData)` | 版本 1 的文本查询，回调返回非 0 提前结束。 |
| `execParams(sql, params[, &affected])` | 版本 2 参数化执行；带 `affected` 的重载需要版本 3。 |
| `queryRows(sql, params, &rows)` | 一次把结果装进 `QList<DbRow>`。 |
| `queryEach(sql, params, sink)` | 逐行交给 `DbRowSink::onRow`，不装进内存（备份、导出用）。`onRow` 返回 false 时提前结束，仍返回 true。一行的值只在回调期间有效。 |
| `supportsTransactions` / `inTransaction` | 驱动是否有事务接口，连接是否在事务里。 |
| `beginTransaction` / `commitTransaction` / `rollbackTransaction` | 手工事务。不支持嵌套。 |
| `driver`、`dialect`、`libraryName`、`libraryPath`、`host`、`port`、`databaseName`、`user`、`passwordEnv` | 配置的只读信息。`dialect()` 按 `driver` 定。 |

`DbValue` 的 `kind` 分 `Null`、`Text`、`Bytes`：空串是 `Text`，空二进制是 `Bytes`，二者都不是 NULL。整数列用 `toInteger(fallback)` 或 `readInteger(&out)` 读：认带空白的文本和 NUMBER 读成的「12.0」，NULL、二进制、不是数的给缺省值（原先历史存储、计算、主备同步、五防各写一个 integerOf）。`DbParam` 用静态函数构造：`text`、`bytes`、`integerParam`、`realParam`、`nullParam`。

`Database` 不是线程安全的。另一个线程要连同一个库，就按宿主的 `DatabaseConfig` 另开一个 `Database`。

## 事务

`arp::db::Transaction` 是守卫：`begin` 成功后，没有 `commit` 就离开作用域时自动回滚。

```cpp
arp::db::Transaction tx(&db);
if (!tx.begin(&error)) { /* 旧驱动或库不支持事务 */ }
if (!db.execParams(sql, params, &affected, &error)) { return false; }  // 析构时回滚
if (!tx.commit(&error)) { return false; }                              // 失败时驱动已回滚
```

各驱动怎么做（`sql_driver_impl.cpp` 事务段的注释）：

- QSQLITE 执行 `BEGIN`、`COMMIT`、`ROLLBACK`。
- QMYSQL 执行 `BEGIN WORK`、`COMMIT`、`ROLLBACK`。
- QOCI 关掉每条语句后的自动提交，提交和回滚调 `OCITransCommit`、`OCITransRollback`。
- QODBC（达梦）关掉 `SQL_ATTR_AUTOCOMMIT`，提交和回滚调 `SQLEndTran`，结束后恢复自动提交。
- 不用 `exec("BEGIN")`：QOCI 不认这条语句，QODBC 下它也不会关掉自动提交。

约定：事务按连接，不支持嵌套。`commit` 失败时驱动已回滚，返回后不在事务里。Oracle、达梦、MySQL 的 DDL（CREATE、ALTER、DROP、TRUNCATE）会隐式提交，事务里只放 INSERT、UPDATE、DELETE。

受影响行数：只对 INSERT、UPDATE、DELETE 有意义。UPDATE 按匹配条件的行数计，值没变的行也算。MySQL 驱动连接时打开 `CLIENT_FOUND_ROWS` 以做到这一点，各库一致。SQLite 上同样如此。

## 写法差别：SqlDialect

标准 SQL 约定，各模块都照写：

- 标识符（表名、列名）用双引号，字符串常量用单引号。
- MySQL 驱动连上后把会话设成 `ANSI_QUOTES`，双引号是标识符。这只影响这条连接。
- 所以 `SqlDialect::quote()` 对四种库都一样，只做双引号转义。

只有下面几处分库，其余都是共同写法：

| 函数 | Oracle、达梦 | MySQL、SQLite、其他 |
| --- | --- | --- |
| `kind()` | `Oracle`、`Dameng` | `MySql`、`Sqlite`；`driver` 不认得时为 `Unknown` |
| `oracleLike()` | 真 | 假 |
| `dateSlot()` | `TO_DATE(?, 'YYYY-MM-DD HH24:MI:SS')` | `?` |
| `daySlot()` | `TO_DATE(?, 'YYYY-MM-DD')` | `?` |
| `dateText(列)` | `TO_CHAR(列, 'YYYY-MM-DD HH24:MI:SS')` | 列本身（驱动给的文本可能带 `T`，用 `dateOf` 解析） |
| `paged(sql, offset, count)` | 用 `ROWNUM` 套两层 | `sql LIMIT count OFFSET offset`（sql 要自带 `ORDER BY`） |
| `inListLimit()` | 500 | 500（Oracle 上限 1000，旧 SQLite 参数上限 999，统一取小的） |

与种类无关的静态函数：

- `quote(标识符)`：双引号转义。
- `dateParam(QDateTime)`：本机时间写成 `yyyy-MM-dd HH:mm:ss`，无效时间是 NULL。
- `dayParam(QDate)`：`yyyy-MM-dd`，无效日期是 NULL。
- `dateOf(DbValue)`、`dateOf(QString)`：读回的日期，认 `yyyy-MM-dd HH:mm:ss`、ISO（带 `T`）、带毫秒、带时区后缀、只到日。统一按本机时间解释，认不出返回无效时间。

使用的约定：模块拼 SQL 时用 `dateSlot()`、`daySlot()` 占位，参数用 `dateParam`、`dayParam` 生成；读日期列用 `dateText()` 包一层再用 `dateOf()` 解析。

## 增加一种数据库

1. 新建 `src/db_<名字>.cpp`，导出 `arp_db_create`，调用 `arp_sql_driver_create(版本, 驱动标签, Qt 的 SQL 插件名, ODBC 驱动名或 0, 连接选项或 0)`。
2. 在 `qt/src/operate/CMakeLists.txt` 里加一行 `arp_add_sql_driver(arp_db_<名字> db_<名字>)`。
3. 在 `sql_dialect.cpp` 的 `kindOf` 里认出它的 `driver` 名字，给 `SqlDialect::Kind` 加一个值，并在 `sql_dialect.cpp` 的各函数里补它的写法（`oracleLike()` 只在 Oracle、达梦为真，新库要分清楚）。
4. 在 `tests/dialect_check.cpp` 里加它的写法核对，并在 `arp_db_dialect_check` 的 `add_dependencies` 里加它的驱动。

驱动本身只能用 `Qt5::Sql` 提供的插件，且驱动目标 `CXX_VISIBILITY_PRESET hidden` 并用 `export.map` 限定导出。

## 自检

运行环境变量与参数写在下表；所有自检都用 `--help` 查看用法。

| ctest | 程序 | 参数 | 核对什么 | 环境变量 |
| --- | --- | --- | --- | --- |
| `db_config` | `arp_db_config_check` | `database.ini.example`、`arp_db_version_probe` 的路径 | 样例能解析；口令只从 `password_env` 读；版本不符的驱动被拒绝；就绪的驱动加载成功；`password_env` 指向的变量未设置时 `open` 报错。 | 自检内部设 `ARP_DB_PROBE_MODE`（`mismatch` 或 `ready`）和 `ARP_DB_PASSWORD`，结束时清除。 |
| `db_sqlite` | `arp_db_sqlite_check` | `arp_db_sqlite` 路径、`01_schema.sql`、`synthetic_fixture.sql` | 用临时目录里的库文件建库，核对表与视图的数目，写入合成夹具（站名、间隔名等都是测试名），查询核对。 | 无。 |
| `db_dialect` | `arp_db_dialect_check` | `arp_db_sqlite` 路径、`arp_db_mysql` 路径 | 四种库的写法逐条核对；SQLite 上真跑：建带保留字列名（`MAXVALUE`、`WHEN`）的表，写入日期、按日期筛选、读日期列、分页。 | 设 `ARP_MYSQL_HOST` 时在 MySQL 上再跑一遍。端口取 `ARP_MYSQL_PORT`（缺省 3306），库名取 `ARP_MYSQL_DATABASE`，用户取 `ARP_MYSQL_USER`。这个服务端不用口令。没设 `ARP_MYSQL_HOST` 时 MySQL 那一遍跳过并说明。 |
| `db_transaction` | `arp_db_transaction_check` | `arp_db_sqlite` 路径、`arp_db_legacy_v2_driver` 路径、`01_schema.sql` | 提交后数据留下，回滚后不留；中途一条失败整体回滚；INSERT、UPDATE、DELETE 的受影响行数；不支持嵌套、没有事务时提交报错；守卫离开作用域自动回滚；关闭连接时回滚；含 0 字节的二进制；旧驱动报版本 2、事务返回错误且不执行语句；声称版本 3 却缺函数的驱动被拒绝。 | 自检内部设 `ARP_DB_LEGACY_MODE`（`broken3`），结束时清除。 |

自检用的库文件和临时表都在 `QTemporaryDir` 里，结束时删除，可以同时跑多份（CLAUDE.md「自检隔离」）。`db_dialect` 的表名带进程号和随机数，跑完删表。

`load_example` 不是自检，也不注册到 ctest。
