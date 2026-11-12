# 组态工具 arp_studio 的统一框架

用户要求（2026-11-10）：
- 组态在一个程序里完成，界面框架统一；
- 图形组态要有编辑器的常见功能和信号关联；
- 数据库组态分三支：模板配置（导入导出模板）、系统组态（系统参数配服务器参数，网络配置配网络）、厂站配置（配置间隔和间隔内装置）。

参考的是 NS3000 组态工具的版面：左边是配置导航，中间是文档页签，下面是信息输出。

本文规定外框和页面接口。外框、版面、配色由 Opus 实现；各页面的内容仍归原分道，按第 3 节的接口挂进来。

## 1. 程序

- 产品程序 `arp_studio`，窗口标题「组态工具」。库改名为 `arp_studio_core`（按 CLAUDE.md：模块里有同名产品程序时，库加后缀）。
- 运行客户端 `arp_client` 底部任务栏的系统菜单里有「组态工具」，登录后才能用，点了启动 `arp_studio` 进程。`arp_client` 自己不再内嵌任何组态页面。
- 启动参数：
  - `--db-config <ini>`：连接配置库，口令只从 `ARP_DB_PASSWORD` 读；
  - `--check`：自检后自己退出；
  - `--snap <文件> --snap-size <宽x高>`：后台静默截图，规则同 `arp_client`；
  - `--help`、`--version`。
- 各模块原来的独立演示程序（`arp_dbcfg_app`、`arp_draw_demo`、`arp_commcfg_demo`、`arp_import_demo`、`arp_dbmaint_demo`、`arp_canvas_demo` 等）不再进安装包，只在 `ARP_BUILD_DEMOS` 下编译。

## 2. 外框版面

```
┌菜单：文件(F) 编辑(E) 视图(V) 插入(I) 排列(A) 工具(T) 检查(K) 窗口(W) 帮助(H)────────────┐
│常用工具条：新建 打开 保存 │ 撤销 重做 │ 剪切 复制 粘贴 删除 │ 检查                  │
│当前页的工具条（只在该页激活时显示，例：画面编辑器的对齐、图层、文字、线型、图元）     │
├配置导航──────────┬文档页签：主接线图 ×│遥信表 ×│通讯节点 ×─────────────────────────┤
│▸数据库组态       │                                                                  │
│▾图形组态         │                    当前文档                                      │
│  图形│信号│设备│模板                                                                │
│  （树）          │                                                                  │
│▸通讯组态         │                                                                  │
│▸程序化操作组态   ├属性────────────────────── 当前页提供，可关闭 ─────────────────────┤
│▸系统维护         │                                                                  │
├信息输出：序号 时间 级别 模块 信息内容 ─────────────────────────────────────────────┤
└状态栏：数据库连接 · 当前用户 · 当前页的提示（如画面坐标、缩放比例）· 是否已修改 ──┘
```

- **配置导航**：左侧停靠窗，内容是 `QToolBox`，每个分区一个标题，同一时间只展开一个分区，和参考图一致。分区按第 4 节列出。双击树节点打开文档；已经打开的文档就切换到它的页签，不重复打开。
- **文档页签**：中间的 `QTabWidget`，页签可以关闭、可以拖动排序。关闭有未保存修改的页时询问「保存 / 不保存 / 取消」。「窗口」菜单列出全部打开的文档，另有「关闭全部」「关闭其他」。
- **属性**：右侧停靠窗。内容由当前页提供，没有属性的页显示空白。
- **信息输出**：底部停靠窗，五列：序号、时间、级别、模块、信息内容。级别是提示、警告、错误三种，用 `arp_ui` 的状态色，只给级别那一列上色。所有页面和检查结果都写到这里。双击一行跳到出处，即对应的文档和对象。
- **菜单与工具条**：「文件」「编辑」「窗口」「帮助」是外框的。保存、撤销、复制这些动作由外框转给当前页。「插入」「排列」和当前页工具条由当前页提供，切换页签时跟着换，没有就隐藏。
- **尺寸**：停靠窗的宽高、行高、边距都按字体量出（`QFontMetrics`），不写死像素，不给文字控件设固定宽度。停靠位置和大小用 `QSettings` 记住（只记版面，不记数据）。
- **配色**：用 `arp_ui` 的共享深色 QPalette，零 QSS。画布黑底，规范同 sld-style.md。

## 3. 页面接口（`arp_studio_core`，`include/arp/studio/`）

```cpp
namespace arp { namespace studio {

/* 外框交给页面和导航分区用的环境：配置库连接、当前用户、信息输出。 */
class StudioContext {
public:
    arp::db::Database *database() const;   // 没有连接时为 nullptr
    const arp::ui::Session &session() const;
    void report(MessageLevel level, const QString &module, const QString &text,
                const QString &pageKey = QString(), const QString &objectKey = QString());
};

/* 中间的一个文档页。pageKey 全局唯一，例如 "picture:12"、"table:RTDIGITAL"。 */
class ConfigPage : public QWidget {
    Q_OBJECT
public:
    virtual QString pageKey() const = 0;
    virtual QString pageTitle() const = 0;
    virtual bool isModified() const;
    virtual bool save(QString *error);
    virtual QUndoStack *undoStack();               // 没有撤销的页返回 nullptr
    virtual QList<QToolBar *> pageToolBars();      // 激活时显示
    virtual QList<QMenu *> pageMenus();            // 插入、排列等
    virtual QWidget *propertyWidget();             // 右侧属性栏
    virtual void focusObject(const QString &objectKey);  // 信息输出双击定位
    virtual void runCheck(StudioContext *context); // 检查(K)，结果写到信息输出
signals:
    void modifiedChanged(bool modified);
    void titleChanged();
};

/* 左侧导航的一个分区。 */
class NavigatorSection {
public:
    virtual ~NavigatorSection();
    virtual QString title() const = 0;
    virtual QWidget *createWidget(StudioContext *context, QWidget *parent) = 0;
    // 分区控件发出 openRequested(pageKey)，外框按 pageKey 找工厂建页。
};

/* 各模块库提供一个注册函数，由 arp_studio 的 main 显式调用，不靠探测头文件。 */
class StudioRegistry {
public:
    void addSection(int order, NavigatorSection *section);
    void addPageFactory(const QString &keyPrefix,
                        std::function<ConfigPage *(const QString &key, StudioContext *, QWidget *)>);
};

}}  // namespace arp::studio
```

- 每个模块提供 `void registerStudio(arp::studio::StudioRegistry *registry)`，放在自己的库里，例如 `arp::canvas::registerStudio`。`arp_studio` 的 CMake 直接链接这些库。原来按头文件探测（`arp_studio_probe_header`）的做法删掉。
- 数据只经 `arp::db::Database` 读写，用绑定参数。表和列只来自 `oracle_structure.sql`。

## 4. 导航分区和页面

### 4.1 数据库组态（L3）

树的结构按用户给的 NS3000 截图（2026-11-10），分三支。树上的名字都取自数据行，代码里不写死任何站名、节点名、模板名。

- **二次设备模板配置**：装置模板，表为 `CFGUNITMODEL`，模板里的点由同组的模型表定义；`CFGSIGNMODEL`、`YCDDSCOPEMODEL` 是否属于模板，由 L3 查证后写进 README。
  - 用途是导入导出模板：在间隔或二次设备下新建装置时选一个模板，自动生成点表；模板可以导出成文件，也可以从文件导入。
  - 导出文件用 UTF-8 文本，格式由 L3 定义并写进 README，要能和导入向导共用。
- **系统组态**
  - **系统参数**，用于配置服务器参数。每一项是一页参数表单（名称、取值、单位、取值范围），不是原始表格：
    - 后台服务器运行参数：`SYSINFOTABLE`，如 `SERVERMODE`、`FRONTERMODE`、`NETMODE`、`DEFAULTMAINSERVER`；
    - 后台客户端运行参数：参考 NS3000 的 clientrunparaview，例如再告警时间间隔、遥测长时间不刷新置无效时间、事故信号产生后判事故跳闸的有效时间；
    - 保护工程师站运行参数；
    - 五防系统参数：`CFGWFSYSPARAM`、`WFSYSINFO`、`WFHOSTCFG`。
    - 各参数落在哪张表哪一列，由 L3 到 NS3000 原系统里只读查证，查不到的不编列，在 README 里记成缺口。
  - **网络配置**，用于配置网络：节点列表，表为 `RTNODEINFO`、`CFGHOST`。每个节点一页：名称、类型（服务器、客户端、远动机等）、A 网和 B 网地址、主备属性。地址是现场数据，只存在库里，不进仓库。
- **厂站配置**，用于配置间隔和间隔内的装置：厂站 `CFGSITE` → 分两支：
  - **二次设备配置**：本站全部装置 `RTUNITINFO`。每个装置一页，内容是装置参数加点表（遥测 `RTANALOG`、遥信 `RTDIGITAL`、遥控 `RTCONTROL`、遥脉 `RTPOWER`、遥设 `ARPSET`）。
  - **间隔配置**：间隔 `CFGBAY` → 间隔内装置 → 点表。在间隔下新增装置时可以选模板。
- 点表页用现有的 studio 记录模型、记录对话框和字段规则。列标题用中文，存储用原列名。支持增、删、改、复制行，按列排序和筛选，导出 CSV。保存前按字段规则校验。

### 4.2 图形组态（L4 实现编辑器和关联，Opus 定外观）

导航页签和参考图一致：

- **图形**：画面树，来源 `PICFILEINFO` / `SCENEFILEINFO`，按厂站和画面分组。可以新建、重命名、删除、复制画面。
- **信号**：信号树，厂站 → 间隔 → 装置 → 遥测、遥信、遥控、遥调、遥脉。可以搜索名称或点号。信号可以拖到画布上。
- **设备**：一次设备树 `CFGEQUIP`。拖到画布上，生成对应图元并带上设备关联。
- **模板**：图元库（`SYMBOLFILEINFO`、`SYMBOLGRPINFO`、`SYMBOLGRPPOLICYINFO`、`PICCONTROLINFO`），按符号组分类，拖到画布上生成图元。

画面编辑器是一个 `ConfigPage`，只保留 `arp_canvas` 一套，`arp_draw` 退役，它独有的功能并入 canvas。编辑器常见功能都要有：

| 类别 | 功能 |
|---|---|
| 文件 | 新建、打开、保存、另存为、画面属性（尺寸、背景色、网格） |
| 编辑 | 撤销、重做（`QUndoStack`，每个修改都是一个命令），剪切、复制、粘贴（偏移一格）、删除、全选、查找图元（按名称或绑定点号） |
| 选择 | 单击、Ctrl 加选、框选、Tab 依次切换；方向键移动 1 格，Shift 加方向键移动 10 格 |
| 变换 | 拖动移动、八个控制点缩放、旋转 90°、水平翻转、垂直翻转、母线拉长 |
| 排列 | 左、右、上、下、水平居中、垂直居中对齐；水平、垂直等距分布；等宽、等高；置于顶层、底层，上移、下移一层；组合、取消组合；锁定、解锁 |
| 视图 | 放大、缩小、适合窗口、100%；网格显示和吸附；标尺；鼠标坐标显示在状态栏 |
| 图层 | 新建、重命名、删除；显示或隐藏；锁定；把选中图元移到某层 |
| 插入 | 直线、折线、矩形、圆角矩形、椭圆、圆弧、多边形、文字、图片、按钮（画面跳转）、模板图元、遥测文本框（显示格式如 `##.####`）、连线（端子吸附） |
| 样式 | 线色、线宽、线型、填充色、字体、字号、粗体、斜体、下划线、对齐（文字） |

信号关联：

- **拖放关联**：从「信号」页签把信号拖到图元上就完成关联，类型不合适的拒绝，原因写到信息输出。在空白处放下时，按信号类型生成默认图元：遥测生成数值框，遥信生成状态灯。
- **属性栏关联**：选中图元后在属性栏里看到、修改、清除关联：
  - 遥测：显示格式、单位、越限是否变色；
  - 遥信：合位点、分位点、单点或双点；
  - 遥控：控制点；
  - 显示策略：`SYMBOLGRPPOLICYINFO.REMARK`，第 2 版。
  现有的 `PointBindPanel`、`DecisionSignalPanel`、`ChartBindPanel` 并进属性栏。
- **批量关联**：按间隔复制（现有的 `SameModelCopyPanel`）：把一个间隔的图元和关联复制到同型号的另一个间隔，点号按装置重映射。复制前预览，冲突列出来。
- **关联检查**（检查菜单，或保存时自动做）：检查以下情况，结果写到信息输出，双击定位到图元：
  - 未关联的图元；
  - 关联到不存在的点号；
  - 同一个点被多个开关图元关联；
  - 遥控关联与遥信关联不在同一个间隔。
- **预览**：在编辑器里切到「运行预览」。用内存数据源或实时库驱动，画法和 `arp_client` 完全一样（sld-runtime.md 的决策顺序）。可以手动设置某个点的值来看动画。

### 4.3 通讯组态（L1）

- 树：主机 `CFGHOST` → 节点 `RTNODEINFO` → 通讯口 `CFGCOMMPORT` → 装置 `RTUNITINFO`；另有调度转发 `CFGDIAODU` → 转发信号 `CFGDIAODUSIG`。
- 页：节点和通讯口的参数页、规约参数页、转发表编辑页。转发表从「信号」拖入，自动编排序号。

### 4.4 程序化操作组态（L3，后做）

- 表：`SEQCTRLTICKET`、`SEQCTRLTICKETITEM`、`SEQDEVSTATUSGROUP`、`SEQDEVSTATUS`。
- 页：操作票列表、票项编辑（步骤、对象、目标状态、校验条件）。

### 4.5 系统维护（L3）

- 用户与权限（`CFGSYSUSER`、`CFGSYSUSERGROUP`、`STDUSERGROUPAUTHORITY`）、数据导入（导入向导改成页面）、数据库维护（版本、备份、历史清理接口）、连接配置。

## 5. 自检和截图

- `arp_studio --check`：
  - 外框建好后，各分区都在，按 pageKey 打开每类页面不出错；
  - 修改后能撤销；
  - 关闭有未保存修改的页时会询问（自检里自动回答）；
  - 信息输出能双击定位。
- 有界面的自检必须自己退出。`--snap` 后台静默截图（`WA_DontShowOnScreen`），输出外框整窗和各页的截图，交给 ui-snap 按分辨率矩阵验收。

## 6. 实现状态（2026-11-12）

已按第 1、2 节做好外框，页面暂时还是原来的 studio 页，没有走第 3 节的注册接口：

- 程序 `arp_studio`、库 `arp_studio_core`，窗口标题「组态工具」；支持 `--db-config`、`--check`、`--check --snap <目录>`、`--snap <文件> --snap-size <宽x高>`、`--help`、`--version`。
- 菜单：文件（登录、注销、关闭当前页、关闭全部页、退出）、编辑（新增、修改、删除，转给当前表格页，只读页和非表格页置灰）、视图（配置导航、信息输出、清空信息输出、语言）、窗口（关闭当前 / 其他 / 全部，列出打开的页）、帮助（关于）。插入、排列、工具、检查要等页面提供，现在不显示。常用工具条：登录、注销、新增、修改、删除、关闭当前页。
- 配置导航：五个分区，分区标题是面板色整条，展开的一条左侧强调色、前面三角朝下（只给 QToolBox 的标题按钮套一个以 Fusion 为底的 QProxyStyle，不改全程序风格）。
  - 数据库组态：一次设备、四遥点表，下面是厂站 / 间隔 / 设备 / 装置树；单击树节点切换页面的过滤范围，双击装置打开四遥点表、双击其余节点打开一次设备。
  - 通讯组态：前置端口、节点与主备、报文监视。
  - 系统维护：用户、权限、数据库、数据库维护、实时数据。
  - 图形组态、程序化操作组态：还没有页面可挂，分区里写明原因。
  - 按 CFGSYSUSER 等已有列算出的菜单权限决定显示哪些页；没有可用页的分区写「登录后显示这一组的配置页」或「当前用户没有这一组的权限」。权限变了，已打开但不再可见的页随即关闭并写进信息输出。
- 文档页签：可关闭、可拖动；没有打开的页时中间是欢迎页（未登录时带「登录」主按钮）。登录后自动打开第一个可见的页。
- 信息输出：五列，级别只在警告（琥珀）、错误（红）时上色；登录、注销、打开页面、权限变化、接库失败都写进来，双击有出处的行打开那一页。口令不进信息输出。
- 状态栏：数据来源、当前用户、当前页和是否可改、厂站树的当前选择，右侧正常 / 告警 / 检修三盏灯；告警灯只在有未复归告警时变红闪烁，否则灭成灰色。
- 属性停靠窗、未保存询问、撤销：现有页面都是改完即写，还没有属性和撤销，等页面按第 3 节接口提供后再加。
- 挂进来的外部页面仍归原分道。报文监视页已去掉样式表、跟随深色调色板；数据库页的样式表只引用调色板颜色，在深色下可读，去掉样式表仍归 L3。
