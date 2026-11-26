# 数据库用户目录（operate/users）

`arp::operate::DbUserDirectory` 是 `arp::ui::UserDirectory` 的数据库实现。用户来自 `CFGSYSUSER`，权限来自它所在的 `CFGSYSUSERGROUP`，经 `arp::db::Database` 读取，查询参数全部用绑定参数。

目标：`arp_operate_users`（库）、`arp_operate_users_check`（自检，ctest `operate_users`）。

## 口令格式（依据原系统）

原系统 NS3000-S V2.01beta 的口令是**明文**保存在 `CFGSYSUSER.PASSWORD` 里，登录按原样比对：

- `libRTDB` 的 `CRtdbUserAuthority::compareUserPassword(QString, QString)`：取出用户记录，把记录里的口令字段转成 `QString`，与输入做 `compare`，相等即通过。没有做任何编码或散列。
- `libDatabaseCfg` 的 `CUserPasswdDlg::accept()`：修改口令时把输入的文本直接赋给记录的口令字段，没有调用编码函数。
- `encodedPassword`、`setEncodedPassword` 只出现在 XML、ICD 相关的库里，与登录口令无关。

本模块照此比对。注意：`operate/hmi/user_types.h` 和 `db/ghlxagc-scada/README.md` 原先写的「只保存口令哈希」与原系统不符，已改正。如果现场库里的口令其实是散列，比对会全部失败，需要先确认列值。

## 比对规则

- 库里没有口令（NULL 或空串）的用户不能登录。
- 用户不存在、口令错误、库里没有口令，错误信息一律是「用户名或口令错误」。
- 错误信息和日志不带口令，也不带库里的口令。

## 角色映射（假定，待现场确认）

原系统的权限是按 `USERAUTHORITY` 数值范围判断的（`CRtdbUserAuthority::IsUserHaveAuthority`），这里没有能完全还原的角色表，所以按下面的规则从已导出的列取值，是**假定**：

先算两项许可：操作许可 = 用户的 `ALLOWOPER` 与所在组的 `ALLOWOPER` 都非零；监视许可 = 用户的 `ALLOWMON` 与组的 `ALLOWMON` 都非零。用户表的这两列缺省为 1，所以组的设置相当于上限。

1. 操作和监视许可都没有 → 停用，不能登录（口令正确时提示「用户已停用，不能登录」）。
2. 所在组的 `SUPERUSERGROUP` 非零 → 维护（`Role::Maintenance`）。
3. 有操作许可 → 值班员（`Role::Operator`）。
4. 其余（只有监视许可） → 监视（`Role::Monitor`）。

NULL 的权限列按 0 处理，组不存在（`LEFT JOIN` 没有对上）时组的两列按 0 处理，即停用。`STDUSERGROUPAUTHORITY` 没有参与映射。`PASSWORD`、`ALLOWOPER`、`ALLOWMON`、`SUPERUSERGROUP` 的取值待现场核对后再调整映射。

## 能登录的用户列表

`users()` 只列出有口令、并且至少有一项权限的用户，按 `PERSONID` 升序。`passwordRequired` 恒为真。

## 登录与注销记录

`recordLogin` / `recordLogout`（底层 `writeLoginLog`）在同一事务内同步写入现有两张审计表（按 `SqlDialect` 适配 SQLite / MySQL / Oracle / 达梦日期格式）：

- `USERLOGINFO`：`LOGID` 递增、`USERID` 取 `CFGSYSUSER.PERSONID`、`USERNAME`（UTF-8 截断在 50 字节内）、`LOGTIME`、`LOGSTATUS`（`1` 登录、`0` 注销）。
- `HTUSERLOG`：`LOCALID` 递增、`REMOTEID = 0`、`USERNAME`、`STARTTIME`、`LOGTYPE`（`1` 登录、`0` 注销）、`LOGTYPENAME`（`登录` / `注销` / `超时注销`）。

`authenticate()` 本身不写日志，避免五防操作票监护人/操作人口令复核产生虚假登录记录；由客户端（`arp_client` 任务栏登录/注销/超时/退出）及独立本地登录的组态/维护工具（`arp_studio` / `arp_maint`）在会话切换时显式调用。

## 自检

夹具是合成的：四个组（维护、操作、监视、停用）、五个用户（含一个库里没有口令的用户），口令都是测试值。核对各角色映射、口令错误、用户不存在、停用、空口令、列表内容、错误信息不带口令，以及 `recordLogin` / `recordLogout` 写入 `USERLOGINFO` 与 `HTUSERLOG` 的列值和序号。
