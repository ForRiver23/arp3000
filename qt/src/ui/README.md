# arp_ui（共享界面库）

所有界面模块共用的调色板、状态色、字号间距、公共控件、页面注册和会话角色。零 QSS：不调用 `setStyleSheet`，不放 `.qss`。

## 对应的表

本库不读写任何表。角色映射见下文「登录角色」。

## 目标清单

- `arp_ui`：静态库，公开头文件在 `include/arp/ui/`。
- `arp_ui_palette_check`（ctest `ui_palette`）：核对调色板、状态色、会话、页面注册和行高。

## 公开接口

- `Palette`：深色监控风调色板，覆盖全部角色和 Active / Inactive / Disabled 三组。`Palette::apply(app)` 设置 Fusion 与调色板。
- `StatusTone` / `StatusColors`：正常、告警、超下限、检修、通讯中断。告警类只在未复归时着色，已恢复时退回正常色。
- `SymbolColors`：图元墨色（深底、浅底两套）、合位红、分位绿、不定黄，以及按电压等级的母线配色。合、分、不定是遥信位置色，不走 `StatusTone`。
- 电压等级配色（1000、500、220、110、66、35、10、0.4 kV）：来源：本项目约定，非数据库列。`STDVOLTAGETYPE` 只有 `VOLTAGEID`、`VOLTAGENAME`、`TAGINFO`，没有颜色列，所以这组颜色由本库定义。
- `Metrics`：字体族（微软雅黑优先）、正文字号 10pt、间距 4、行高 = 字高 + 6。全程序只在这里定义字号。
- `Role` / `Session`：匿名、监视、值班员、维护四个角色，`Session::allows(required)` 判断页面是否可见或可创建。
- `UserDirectory`：用户目录接口，只定义接口。内存样例实现在 `arp_client`，接入配置库后换成数据库实现。
- `PageSpec` / `PageRegistry`：挂页接口。页面 id 用点分小写，如 `sld.main`。
- `DataTable`、`CommandButton`（主操作 / 次要 / 撤销）、`StatusLabel`、`Panel`、`Notice`：公共控件。

## 登录角色

`Role` 的取值待配置库确认。以下是已在导出中核对过的列，映射未定：

- `CFGSYSUSER`：`PERSONID`、`PERSONNAME`、`USERGROUPID`、`USERAUTHORITY`、`PASSWORD`、`USERROLEID`、`ALLOWOPER`、`ALLOWMON`。
- `CFGSYSUSERGROUP`：`ID`、`USERGROUPNAME`、`USERGROUPAUTHORITY`、`USERROLEID`、`ALLOWOPER`、`ALLOWMON`。
- `STDUSERGROUPAUTHORITY`：`USERGROUPID`、`USERGROUPNAME`、`GROUPAUTHORITY`。

接入时：用户的角色由 `USERAUTHORITY` 或 `USERROLEID` 经用户组映射得到，`ALLOWOPER` / `ALLOWMON` 决定能否操作、能否监视。具体取值等 L3 的配置库确认后再定。

## 源码

- `include/arp/ui/`：对外头文件。
- `src/`：实现。
- `tests/`：自检。
