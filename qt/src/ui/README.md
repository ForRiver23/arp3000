# arp_ui（共享界面库）

所有界面模块共用的调色板、状态色、字号间距、图标、公共控件、页面注册和会话角色。零 QSS：不调用 `setStyleSheet`，不放 `.qss`。

## 对应的表

本库不读写任何表。角色映射见下文「登录角色」。

## 目标清单

- `arp_ui`：静态库，公开头文件在 `include/arp/ui/`。
- `arp_ui_palette_check`（ctest `ui_palette`）：核对调色板、状态色、会话、页面注册、行高、工具条图标、统一组件（状态色、按钮角色、文字角色、工具条），以及版面检查本身能查出放不下的控件。
- `arp_ui_session_check`（ctest `ui_session`）：登录共享通道。
- `arp_ui_icon_check`（ctest `ui_icons`）：全部界面图标和启动图标各边长的 PNG 齐全、读得出、边长对、带透明通道、有笔画，界面图标两两不同；`QIcon` 按原尺寸取图不缩放、中间尺寸由大一档缩小、禁用态变灰；启动图标四角透明、中心不透明；提交的 `.ico` 与 PNG 一致。界面图标只用一种墨色、与原稿（`tests/icon_painter.cpp`）逐像素一致。另有 `--generate-png <icons 目录>`（按原稿重画全部界面图标的 PNG）、`--export-ico <目录>`（从 PNG 生成 `.ico`）和 `--export-png <文件>`（全部图标的样张：各边长、24 像素禁用态，以及启动图标）。
- CMake 函数 `arp_ui_app_icon(<目标> <名字>)`：Windows 上把 `icons/apps/<名字>.ico` 编进可执行文件（资源 `IDI_ICON1`）。现用于 `arp_client`（client）、`arp_studio`（studio）、`arp_launcher`（launcher）、`arp_dbcfg_app`（dbcfg）。

## 统一方法（各模块必须遵守）

界面上的颜色、字体、图标和常用控件只从本库取，模块里不再各写一套：

| 要做的事 | 用什么 | 不要再写 |
| --- | --- | --- |
| 程序配色 | `Palette::applyPaper(app)`：运行程序和组态工具都是纸面（白底黑字），画面画布另用黑底 | 模块自己的 `QPalette`、`setStyleSheet`、`.qss` |
| 字体字号 | `Metrics`（`applyPaper` 已设好应用字体） | 模块里的字体族列表和 `setPointSize` |
| 状态提示（告警、越下限、检修、通讯中断） | `StatusColors::apply(widget, tone, unrestored)`；表格模型用 `StatusColors::background/foreground(palette, …)` | 各模块的 tone 枚举和配色函数 |
| 状态灯 | `StatusColors::lamp(alarming)` | 模块里的红绿常量 |
| 主操作、次要操作、撤销按钮 | `CommandButton` 或 `CommandButton::applyRole(button, role)` | 按 role 属性写 QSS、各模块的按钮配色函数 |
| 分节标题、说明文字 | `TextRoles::apply(widget, TextRole::Title / Hint)` | QSS 的 `role` / `class` 选择器 |
| 工具条 | `ToolBar` + `Icons`：按钮只显示图标，悬停显示「文字 (快捷键)」，禁用的按钮悬停也显示 | `QToolBar` 加纯文字按钮、`QStyle::standardIcon` |
| 高 DPI | 建 `QApplication` 前调 `Metrics::prepareHighDpi()`：按系统缩放原样缩放（125% 就是 1.25 倍，150% 就是 1.5 倍） | 各自设 `AA_EnableHighDpiScaling`；Qt 5 缺省取整，150% 会按 200% 画 |
| 尺寸 | 按字体量（`fontMetrics`、`Metrics`），弹出窗口不超出屏幕 | 给文字控件写死像素宽度（`setMaximumWidth(72)` 之类） |
| 确认框 | `Notice::confirm` | 各写一个 `QMessageBox::question` |
| 版面检查 | `LayoutAudit::findProblems(window, screen)`；程序加 `--layout-check <宽x高>`，CMake 里 `arp_ui_add_layout_tests(<模块> <目标>)` 注册 1k/2k 各缩放的 ctest | 只靠截图目测 |

## 公开接口

- `Palette`：
  - `paperPalette()` / `applyPaper(app)`：统一的纸面调色板，覆盖全部角色和 Active / Inactive / Disabled 三组，设置 `Style` 和应用字体。
  - `monitorPalette()` / `apply(app)`：深色调色板，保留给深色底的场合；`isPaper(palette)` 判断浅底还是深底，状态色、按钮角色、文字角色按它取对应的一组（图标只有纸面一套）。
  - `clockFace()` / `clockInk()`：运行任务栏时钟的黑底亮绿字（NS3000 样式）。
- `Style`：以 Fusion 为底的 `QProxyStyle`，`apply` / `applyPaper` 设置它。只改 Fusion 不合版式的画法：`QToolBox` 的分区标题画成整行平底，左边展开箭头，当前分区加粗，标题间一条分隔线（组态工具的配置导航）。
- `StatusTone` / `StatusColors`：正常、告警、超下限、检修、通讯中断，纸面和深色各一组。告警类只在未复归时着色，已恢复时退回正常（`apply` 恢复继承的调色板）。
- `SymbolColors`：画面图元的墨色（深底、浅底两套）、合位红、分位绿、不定品红，以及按电压等级的配色（取值和出处见 `docs/ui/sld-style.md` 第 3 节）。合、分、不定是遥信位置色，不走 `StatusTone`。
- `Metrics`：字体族（微软雅黑优先）、正文字号 10pt、间距 4、行高 = 字高 + 6。全程序只在这里定义字号。`prepareHighDpi()` 在建 `QApplication` 前调用：开高 DPI 缩放、高 DPI 图标，缩放比不取整（Qt 5.14 起的 `PassThrough`）。
- `LayoutAudit`：版面检查。只看已显示的控件，按各自字体量：标签、按钮、复选框的宽高放不下文字；下拉框编辑区放不下选项；日期、数值框和只读输入框放不下内容；页签、表头文字被截短；表格行高小于字高，看得见的格子被截成「…」（悬停能看全文的不算）；工具条溢出；顶层窗口超出屏幕。`arp_ui_add_layout_tests(prefix target)`（本目录 CMakeLists 定义）注册 `<prefix>_layout_1k100` 到 `_2k150` 六个 ctest。
- `Icons` / `IconKind`：界面图标，PNG 图片 `icons/<边长>/<名字>.png`（见下文「图标」），`Icons::sides()` 是提供的边长，`Icons::resource(kind, 边长)` 是某张图的资源路径。种类：文件与编辑（新建、打开、保存、撤销、重做、剪切、复制、粘贴、删除、检查），排列（六种对齐、两种等距、旋转、两种翻转），视图（放大、缩小、适合窗口、1:1、网格、吸附、标尺、预览），点表（表格、新增行、复制行、删除行、记录详情、导出、导入、刷新），告警框（确定所有、暂停、打印、历史查询、设置、隐藏、排序），运行入口（开始/应用、主接线图、告警、监视、组态工具、用户、电源），静音，导航树的分组（文件夹）和页（文档）。`Icons::attach(action, kind)` 配图标并把悬停提示设成「去掉助记符和省略号的文字 + 快捷键」，动作已有自定提示时保留；文字运行中会变的动作（撤销、重做）只用 `Icons::icon(kind)`。
- `Icons::appIcon(AppIcon)`：产品程序的启动图标（运行监视、组态工具、启动与守护、数据库配置），主程序用 `QApplication::setWindowIcon` 设成窗口和任务栏图标；图片是 `icons/apps/<边长>/<名字>.png`，边长见 `Icons::appSides()`。
- `ToolBar`：统一的工具条（见上表）。需要图标旁带字的（告警框按 NS3000 的样子）用 `setToolButtonStyle` 改。
- `TextRole` / `TextRoles`：分节标题加粗，说明和只读地址类字段用弱化色（调色板的占位字色）。
- `Role` / `Session`：匿名、监视、值班员、维护四个角色，`Session::allows(required)` 判断页面是否可见或可创建。
- `UserDirectory`：用户目录接口，只定义接口。内存样例实现在 `arp_client`，接入配置库后换成数据库实现。
- `PageSpec` / `PageRegistry`：挂页接口。页面 id 用点分小写，如 `sld.main`。
- `DataTable`、`CommandButton`（主操作 / 次要 / 撤销）、`StatusLabel`、`WrapLabel`、`Panel`、`Notice`（提示、警告、确定 / 取消确认）：公共控件。
- `LoginDialog`、`SessionPublisher` / `SessionSubscriber`：共享登录窗和运行程序到组态工具的登录共享通道。

## 图标

图标都是 PNG 图片（32 位带透明通道），放在 `icons/`，由 `icons/arp_ui_icons.qrc` 编进库里。换图标只要用同名同尺寸的 PNG 覆盖；新加一种图标要同时改 `IconKind`、`icons.cpp` 的文件表和 qrc，每个边长各放一张。

**界面图标**（`icons/<边长>/<名字>.png`）：边长 16、24、32、36、48 各一张。菜单和表格里按 16 像素显示、工具条按 24 像素显示，开了系统缩放后 Qt 按「逻辑尺寸 × 缩放比」取图，所以 100%、150%、200% 下都有原尺寸的图（16→16/24/32，24→24/36/48），125% 之类取大一档的图缩小。禁用态不另出图，由 Qt 按样式自动变灰。

2026-11-14 按用户要求（「图标过于花哨」）改成**朴素统一的单色线框**：

- 原稿是代码：`tests/icon_painter.cpp`，在 24 格网格上画，活动区 3～21 格；线宽 24 像素时 1.5 像素，按边长等比，小图不细于 1.25 像素；圆头圆角；不填色（打印机的出纸点这类小圆点除外）。
- 只用一种墨色 `#303030`（`kIconInk`），浅色纸面上清楚。**颜色只表示状态**：图标本身不带颜色；告警、运行、通讯中断这些状态由状态色的控件（告警灯、状态提示）表示，不画进图标。
- 画法：文件、编辑用常见的通用图形（页、文件夹、磁盘、剪刀、剪贴板、垃圾桶）；对齐和等距画一条参照线加两块；箭头是线加折线箭头；新增、删除、复制行用表格旁边的加号、减号、两个方块；主接线图仍用电力系统的图形语言（母线、开关、出线），单色。
- 导航树的分组节点用 `folder`，打开页的节点和能拖到画布上的叶子用 `document`；任务栏的静音开关用 `mute`。
- 换图标、加图标：改 `tests/icon_painter.cpp`（新种类还要改 `IconKind`、`icons.cpp` 的文件表和 qrc），再在构建目录运行 `arp_ui_icon_check --generate-png <仓库>/qt/src/ui/icons` 重画全部 PNG 并提交。`ui_icons` 核对提交的 PNG 与原稿逐像素一致、只用一种墨色。

**启动图标**（`icons/apps/<边长>/<名字>.png`）：边长 16、24、32、48、64、128、256 各一张。原稿在 48 格网格上画，44 格圆角底板（圆角 10），自带底色，四角透明。16 像素时也要认得出，笔画不细于 2.5 格。

- `client`（运行监视）：黑底主接线图，110kV 母线，合位开关（红）接出线，分位开关（绿）接 110/35kV 变压器。
- `studio`（组态工具）：蓝底画布、接线图和铅笔。
- `launcher`（启动与守护）：绿底电源环，中间一道闪电。
- `dbcfg`（数据库配置）：数据库和齿轮。

换了启动图标的 PNG 后在仓库根运行 `qt\tools\run-msvc.bat qt\build-msvc\src\ui\arp_ui_icon_check.exe --export-ico qt/src/ui/icons/apps` 重新生成 `.ico`（七种边长的 PNG 原样放进去，可执行文件的图标取它）并一起提交；`ui_icons` 会核对两者一致。看效果用 `arp_ui_icon_check --export-png <文件>`（Windows 上设 `QT_QPA_PLATFORM=windows`，离屏平台没有字库写不出文件名）。

## 登录角色

`Role` 的取值待配置库确认。以下是已在导出中核对过的列，映射未定：

- `CFGSYSUSER`：`PERSONID`、`PERSONNAME`、`USERGROUPID`、`USERAUTHORITY`、`PASSWORD`、`USERROLEID`、`ALLOWOPER`、`ALLOWMON`。
- `CFGSYSUSERGROUP`：`ID`、`USERGROUPNAME`、`USERGROUPAUTHORITY`、`USERROLEID`、`ALLOWOPER`、`ALLOWMON`。
- `STDUSERGROUPAUTHORITY`：`USERGROUPID`、`USERGROUPNAME`、`GROUPAUTHORITY`。

接入时：用户的角色由 `USERAUTHORITY` 或 `USERROLEID` 经用户组映射得到，`ALLOWOPER` / `ALLOWMON` 决定能否操作、能否监视。具体取值等 L3 的配置库确认后再定。

## 源码

- `include/arp/ui/`：对外头文件。
- `src/`：实现。
- `icons/<边长>/`：界面图标的 PNG；`icons/apps/<边长>/`：启动图标的 PNG；`icons/apps/*.ico`：由 PNG 生成的 `.ico`；`icons/arp_ui_icons.qrc`：资源清单。
- `tests/`：自检。
