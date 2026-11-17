# arp3000 部署说明

面向装机和运维。版本与包名：顶层 `project(arp3000 VERSION ...)` 给出版本号，CPack 生成 `arp3000-<版本>-win64.zip`（Windows）或 `arp3000-<版本>-linux-x86_64.tar.gz`（Linux）。解压后的顶层目录就是安装根。`--version` 输出「程序名 版本 (提交号)」，提交号能对上发行的源码。

本文只写仓库里有的东西。现场的网口地址、设备名、数据库地址、站名不进仓库，只写在现场的 `conf/` 文件里。

## 安装布局

| 路径（相对安装根） | 内容 |
| --- | --- |
| `bin/` | 产品程序：`arp_launcher`（进程守护）、`arp_client`（运行主程序）、`arp_studio`（组态工具）、`arp_maint`（系统维护：用户与权限、数据导入、数据库维护、连接配置，只给维护角色）；运行时加载的数据库驱动 `arp_db_mysql`、`arp_db_oracle`、`arp_db_dameng`、`arp_db_sqlite`；Windows 上还有 windeployqt 部署的 Qt 运行库 |
| `bin/i18n/` | 界面译文 `arp3000_zh_CN.qm`、`arp3000_en_US.qm` |
| `bin/platforms/` | Windows 上的 offscreen 平台插件（无界面自检用） |
| `conf/` | 现场配置：`launcher.ini`、`front.ini`、`database.ini`、`history.ini`（可选），以及对应的 `.example` 样例。日志也写在这里（`conf/logs/`） |
| `share/arp3000/db/<方言>/01_schema.sql` | 建库脚本：`mysql`、`oracle`、`dameng`、`sqlite` 四种；`clickhouse` 只建历史数据表，见「历史数据存到 ClickHouse」 |
| `share/arp3000/db/source/oracle_structure.sql` | 表结构的权威来源（Oracle 导出），维护工具据此比对 |
| `share/arp3000/db/README.md` | 建库脚本的说明（MySQL 8 等前提） |
| `share/arp3000/systemd/arp3000.service.in` | systemd 单元模板，不自动启用 |

演示程序和自检程序不装。

## 配置文件

### conf/launcher.ini：进程守护

复制 `launcher.ini.example` 为 `launcher.ini` 后修改。段名就是进程名。

`[launcher]` 段：

| 键 | 缺省 | 含义 |
| --- | --- | --- |
| `log_dir` | `logs` | 日志目录，相对配置文件所在目录（即 `conf/logs/`） |
| `workdir` | `..` | 子进程的工作目录，相对配置文件目录（即安装根）。`args` 里的 `conf/...` 相对它找 |
| `stop_timeout_ms` | 5000 | 停止时等待每个进程收尾的时间，超时强制结束 |
| `backoff_base_ms`、`backoff_max_ms` | 1000、60000 | 崩溃重启的退避起点与上限，每次翻倍 |
| `restart_window_ms` | 600000 | 统计重启次数的时间窗口 |
| `status_name` | `arp_launcher_status` | 状态查询的本地套接字名 |

进程段的键：`program`（可执行文件名或绝对路径）、`args`（空格分隔）、`depends`（依赖的进程名，逗号分隔，依赖就绪后才启动）、`autostart`（缺省 true）、`optional`（缺省 false，程序没有安装时标为 blocked 而不报错）、`restart_limit`（窗口内允许的重启次数，超过就 failed 并停掉下游）、`ready_ms`（没打印就绪行时，存活这么久算就绪）、`ready_text`（就绪行，缺省 `ARP_READY`）。

样例里的进程链：`arp_rtdbmng`（实时库，先于其他进程）→ `arp_front`、`arp_hisstore`、`arp_scada`、`arp_client`。`netbus` 是占位段，总线进程形态定下来后再补。所有进程用同一个实例名（`--instance`），实例名与 `front.ini`、`database.ini` 保持一致。

检查配置，不启动进程：

```bat
bin\arp_launcher.exe --config conf\launcher.ini --check
```

检查的内容：文件能读出来，段名合法且不重复，依赖存在、无环，自启动进程的程序能找到。通过返回 0，否则逐条列出并返回 1。

### conf/front.ini：前置通讯

复制 `front.ini.example` 为 `front.ini`。每个端口一段 `[CFGCOMMPORT.<PORTID>]`，键名与表 `CFGCOMMPORT`、`RTUNITINFO` 的列名相同（大写）。本机独有的键：`DEVICENAME`（串口设备名）、`COMMONADDRESS`（IEC 104 公共地址）、`SLAVEADDRESS`（Modbus 从站地址）。点的绑定写成 `YX.<点号>=<YXSIGNALID>` 与 `YC.<点号>=<YCSIGNALID>`。

样例里的地址全是占位（`<主站网 A 地址>` 之类），换成本机的取值再用。

### conf/database.ini：数据库连接

复制 `database.ini.example`：

```ini
driver=mysql          ; mysql、oracle、dameng 或 sqlite
library=arp_db_mysql  ; 对应的驱动库名，驱动在 bin/ 里
host=<数据库主机>
port=0                ; 0 表示用驱动的缺省端口
database=<库名或 SQLite 文件路径>
user=<账号>
password_env=ARP_DB_PASSWORD
```

口令不写进文件。`password_env` 指向的环境变量（这里是 `ARP_DB_PASSWORD`）里放口令；SQLite 合成库没有口令，去掉 `password_env` 那一行即可。`host`、`database`、`user` 由现场填写，不要提交进仓库。

程序连上 MySQL 后会把本次连接的会话设成 `ANSI_QUOTES`（只影响这一条连接，不改服务端全局设置），双引号即标识符，现场不用另配。

## 数据库初始化

建库脚本按方言放在 `share/arp3000/db/<方言>/01_schema.sql`，内容只有表结构（建库、建表），不建用户，不写口令，不含行数据。

- **MySQL 8**：脚本按 MySQL 8 编写（InnoDB、`utf8mb4`、排序规则 `utf8mb4_0900_ai_ci`）。MySQL 5.7 没有这个排序规则，不能原样执行。在安装目录下执行：

  ```bat
  mysql --default-character-set=utf8mb4 --user=<账号> -p < share\arp3000\db\mysql\01_schema.sql
  ```

  口令用 `-p` 交互输入，不要写在命令行里。

- **Oracle**：用 SQL*Plus 以建表账号执行 `share/arp3000/db/oracle/01_schema.sql`，字符集按 UTF-8 客户端。
- **达梦（DM）**：用达梦的客户端执行 `share/arp3000/db/dameng/01_schema.sql`，客户端字符集 UTF-8。
- **SQLite**（开发与自检）：`share/arp3000/db/sqlite/01_schema.sql` 用于本地开发库。现场不用 SQLite。

脚本只建结构。运行库需要的点表、限值等配置数据由现场通过组态工具（`arp_studio`）填写。仓库里的合成夹具（`*_fixture.sql`）只给开发与自检用，现场不导入。

## 口令环境变量

`ARP_DB_PASSWORD` 只从环境变量读取，配置文件里只写变量名。各进程继承 `arp_launcher` 的环境：

- 前台运行：在启动 `arp_launcher` 的 shell 里设置该变量。
- Windows 服务：服务不继承登录用户的环境变量。用系统环境变量（`setx /M`，需要管理员）设置，或者在注册表里给服务配置环境，设置后重启服务。
- systemd：用 `systemctl edit arp3000` 写一段 drop-in：

  ```ini
  [Service]
  Environment=ARP_DB_PASSWORD=<口令>
  ```

  口令出现在 drop-in 文件里，文件权限设为只有 root 能读。

## 历史数据存到 ClickHouse（可选）

默认历史数据存在配置库里，什么都不配就是这样。要把历史数据放到 ClickHouse 时，配置表仍在配置库，按下面做。

1. 在 ClickHouse 里建一个库（名字由现场定），建运行用的账号，让它能在这个库里写入、读取、删除行（清理用 `ALTER TABLE ... DELETE`）。账号与口令由现场管理，不写进仓库。
2. 在这个库里建表。建表脚本是 `share/arp3000/db/clickhouse/01_schema.sql`，只建 `HTDAYSTORE_DATA` 一张表。用 ClickHouse 客户端、以建表账号执行，口令交互输入。`clickhouse-client` 走的是原生端口（缺省 9000），不是下面 `history.ini` 里的 HTTP 端口：

  ```bat
  clickhouse-client --host <主机> --port <端口> --user <账号> --ask-password --database <库名> --multiquery < share\arp3000\db\clickhouse\01_schema.sql
  ```

3. 复制 `conf/history.ini.example` 为 `conf/history.ini`，改成：

  ```ini
  backend=clickhouse
  url=http://<主机>:<HTTP 端口>
  database=<库名>
  user=<账号>
  password_env=ARP_DB_PASSWORD
  ```

  `url` 只支持 http，端口缺省 8123。`history.ini` 里不写口令，写 `password` 这个键会被拒绝。

4. 口令放进 `password_env` 指向的环境变量。现场用 `ARP_DB_PASSWORD` 时，与配置库共用这个变量，设法同上面「口令环境变量」一节。ClickHouse 账号不用口令时删掉 `password_env` 那一行；写了名字而变量没设，启动时报错。
5. 启动后检查：`arp_client` 启动时按 `history.ini` 建历史后端，配置写错时报错退出。`arp_hisstore` 的 ClickHouse 连不上时只告警，写库失败会重试，恢复后接着写。

切换 `backend` 不会把配置库里已有的历史数据搬到 ClickHouse，历史查询只读当前配置的位置。

## 启动与停止

### 前台运行（Windows 与 Linux 通用）

```bat
bin\arp_launcher.exe --config conf\launcher.ini
```

Ctrl+C（或 Linux 上的 SIGINT、SIGTERM）停止：launcher 逆序停止所有子进程，先停下游，最后停实时库。

### Windows 服务

注册需要管理员权限。`--config` 必须是绝对路径，服务不知道当前目录。

```bat
bin\arp_launcher.exe --install-service --config "<安装根的绝对路径>\conf\launcher.ini"
sc start arp3000
sc stop arp3000
bin\arp_launcher.exe --uninstall-service
```

服务名缺省 `arp3000`，用 `--service-name` 改（注册、注销时都要带）。服务的启动类型是自动。服务模式下停止服务走同样的逆序停止；服务没有控制台，子进程收不到优雅停止信号，会在 `stop_timeout_ms` 之后被强制结束。所以 `stop_timeout_ms` 要大于各进程收尾所需的时间。

### Linux systemd

生成单元文件，替换安装根和服务名。安装根的路径不要有空格：

```bash
/opt/arp3000/bin/arp_launcher --print-service-unit --prefix /opt/arp3000 \
  | sudo tee /etc/systemd/system/arp3000.service
sudo systemctl daemon-reload
sudo systemctl enable --now arp3000
```

单元里 `KillSignal=SIGTERM`，停止时 launcher 逆序停止所有进程；超时（30 秒）后 systemd 强制结束。单元文件不会自动启用，上面的命令需要你自己执行。

## 日志与状态

- `conf/logs/<进程名>.log`：每个子进程的 stdout 与 stderr，每行带 ISO 时间戳。
- `conf/logs/arp_launcher.log`：守护进程自己的事件（启动、就绪、退出、崩溃、重启、失败、停止）。
- `conf/logs/<程序>.run.log`：产品程序自己的运行日志，每行「时间 级别 进程号 内容」。
- `conf/logs/dumps/`：产品程序的崩溃报告，文件名 `<程序>-<年月日>-<时分秒>-<进程号>`，Windows 是 `.dmp`，其他平台是 `.txt`。每个程序只留最近 5 份，启动时清理。
- 轮换：上面的 `.log` 与 `.run.log` 都按大小轮换，单份 5 MB，每个文件共 5 份（`<文件>`、`<文件>.1` … `<文件>.4`，最老的删掉）。`dumps/` 按份数保留，不按大小轮换。
- 状态查询：本机进程连接本地套接字 `status_name`（缺省 `arp_launcher_status`）即可读到每个进程的状态、进程号、重启次数、运行时长、上次退出码。协议见 `qt/src/launcher/README.md`。

排查顺序：先看 `arp_launcher.log` 里的 `crash`、`failed`、`blocked`、`restart` 事件；`crash` 事件带 `report=` 的，到 `conf/logs/dumps/` 里找对应报告（分析方法见下一节）。再看对应进程的 `.log` 和 `<程序>.run.log`；进程不就绪时检查它有没有打印 `ARP_READY`，没有打印时 `ready_ms` 到了才算就绪。

### 分析崩溃报告

Windows：用 `arp3000-<版本>-win64-symbols.zip` 解压出的 `symbols/` 目录，它与产品包同一次构建。PDB 必须和出事的程序是同一次构建，版本对不上时分析出来的函数名和行号都不可靠。报告里的版本说明（程序名、版本、提交号、编译时间）就是对照依据，`--version` 也能看到同样的信息。

- WinDbg：File → Open Dump File 打开 `.dmp`，然后执行 `.sympath+ <symbols 目录的绝对路径>`、`.reload /f`，再 `!analyze -v`。
- Visual Studio：直接打开 `.dmp`，把符号路径设为同一个 `symbols` 目录。

Linux：报告里的调用栈已经带函数名（产品程序链接时加了 `-rdynamic`），只看函数名通常就够了。要行号时，用同一次构建、未剥离的程序：

```bash
addr2line -f -e <程序> <偏移>
```

`<偏移>` 取栈帧里括号中的 `+0x…`，它相对程序加载的基址，所以对没有函数名的帧直接用。带函数名的帧（`函数名+0x…`），先用 `nm -C <程序>` 查出函数的地址，再加上偏移，把结果交给 `addr2line`。

## 升级

1. 停止服务（`sc stop arp3000` 或 `systemctl stop arp3000`）。
2. 备份 `conf/` 目录，备份数据库。
3. 解压新版本包，替换 `bin/` 与 `share/`，保留 `conf/` 与 `conf/logs/`（含 `conf/logs/dumps/` 里的崩溃报告）。新版本的 `conf/*.example` 与现场配置对照后按需合并。`conf/history.ini` 决定历史数据存在配置库还是 ClickHouse，升级时保留现场的这个文件；没有它就存配置库。
4. 检查配置：`bin\arp_launcher.exe --config conf\launcher.ini --check`。
5. 启动服务。

分析升级前的崩溃报告要用旧版本的符号包（Windows 的 PDB）或旧版本的未剥离程序，新版本的符号对不上旧报告。

本仓库不提供数据库自动迁移脚本。建库脚本描述的是当前版本的结构；版本之间结构有变化时，需要按发行说明人工执行差异，并先备份数据库。
