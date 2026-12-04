#ifndef ARP_UI_SYMBOL_COLORS_H
#define ARP_UI_SYMBOL_COLORS_H

#include "arp/ui/export.h"

#include <QColor>
#include <QList>
#include <QString>

namespace arp {
namespace ui {

/* 仪表类标注图元（远方就地、网络状态、遥测显示、遥控、遥调、压板、光字牌）面板上的细分色，取值表在
 * symbol_colors.cpp。绘制代码按名字取，不写色值（sld-style 第 12、13 节）。 */
enum class MarkTone {
    IdleBadgeDark,
    IdleBadgePaper,
    IdleTextDark,
    IdleTextPaper,
    IdleEdgeDark,
    IdleEdgePaper,
    DialFaceDark,
    DialFacePaper,
    AlarmFill,
    AlarmBright,
    AlarmEdge,
    RunFill,
    StrapRunFill,
    RunBright,
    NetOk,
    LocalText,
    RunText,
    KeyGreenText,
    CommBreakAccent,
    PlateCommBreak,
    PlateMaintenance,
    PlateDark,
    PlatePaper,
    JackBroken,
    JackOk,
    NetPlateDark,
    NetPlatePaper,
    ShellDark,
    LightText,
    LedBezel,
    LedShadow,
    LedGlint,
    LedNoDataOn,
    LedDotNoData,
    IndeterminateEdge,
    CommBreakEdge,
    PaperText,
    MaintenanceEdge,
    StrapMaintenanceEdge,
    MaintenanceText,
    KeyBaseDark,
    KeyBasePaper,
    ArrowDark,
    ArrowPaper,
    BevelShadow,
    StrapCommBreak,
    StrapIdleDark,
    StrapIdlePaper,
    KnobShadow,
    KnobFace
};

/* 图元与连线的颜色，只在这里定义，绘制代码不写色值。
 * 合、分、不定三色是遥信位置色：合闸红、分闸绿、不定品红，与 StatusTone 的告警类无关。
 * 电压等级配色不是数据库列。STDVOLTAGETYPE 只有 VOLTAGEID、VOLTAGENAME、TAGINFO，没有颜色列，
 * 这一组颜色是本项目约定。 */
class ARP_UI_EXPORT SymbolColors {
public:
    // 墨色。onDark 为真时用于深色底（浅色线条），否则用于浅色底（深色线条）。
    static QColor ink(bool onDark);
    static QColor wire(bool onDark);
    static QColor closed();
    static QColor open();
    static QColor indeterminate();
    // 通讯中断提示的底块（白色），开关和状态信号画在它上面（docs/ui/sld-style.md 第 4 节）。
    static QColor interruptedBlock();
    // 画面上「定位」框出图元的框（白色，围在白底块外一圈）。
    static QColor locateFrame();
    // 编辑画面上的选中色：图元、基本图形、名称标注的虚线框和连线下的光晕都用它，
    // 选中什么都是同一种蓝。深底取选中色提亮一档（黑底上看得清），浅底取选中色。
    static QColor editSelection(bool onDark);
    // 人工操作的标记（sld-style 第 11 节）：置数蓝底、封锁橙底，上面白字「置」「封」。
    static QColor manualSet();
    static QColor manualBlocked();
    // 安全标示牌角标（sld-style 第 13 节）：闭锁类（禁合、禁分、禁操）取 GB 2893 安全红，比合位的
    // 纯红暗一档，白字；提示类用检修黄底（maintenanceTag）黑字；外圈白描边与合位红、检修黄块分开。
    static QColor signBan();
    static QColor signBanText();
    static QColor signNoticeText();
    static QColor signOutline();
    // 模拟预演态提示条（sld-style 第 13 节）：紫底白字，与合红分绿、检修黄、通讯中断白、断链红都分得开。
    static QColor simulationBar();
    static QColor simulationText();
    // 运行画面的底（sld-style 第 1 节：纯黑，四周留黑边），画面区空着时的提示字（浅灰）。
    static QColor runtimeBackground();
    static QColor runtimeNoticeText();
    // 「实时数据中断」整库断链提示条（sld-runtime 第 2 节）：红底白字。
    static QColor linkLost();
    static QColor linkLostText();
    // 人工置数、封锁小方牌上的「置」「封」字（白）。
    static QColor manualText();

    // 仪表类图元（旋钮、网卡、压板底板、光字牌、遥控按钮）的面板底色和边框色。
    static QColor panel(bool onDark);
    static QColor bezel(bool onDark);
    // 曲线、统计图的图面：白底、浅灰网格，与运行时的曲线窗一致（深浅底一样）。
    static QColor chartFace();
    static QColor chartGrid();
    // 数码管（时间图元、遥测读数、主变档位）：黑底，亮段绿；灭段不画（sld-style 第 12 节）。
    static QColor ledFace();
    // 双网元件的藏青面板（上沿 netPanelTop 往下渐深到 netPanel，压暗后状态色更显眼，
    // 用户 2026-11-19）、边框、名称字色和型号等次要字色（用户 2026-11-17 截图）。
    static QColor netPanelTop();
    static QColor netPanel();
    static QColor netEdge();
    static QColor netText();
    static QColor netSubText();
    // 量测文字（sld-style 第 7 节）：相别色 A 相黄 #FFFF00、B 相绿 #00FF00、C 相红 #FF0000，
    // 其他量测（P、Q、COS、频率、温度……）白 #FFFFFF。相别按测点名认，见 arp/canvas/measure_color.h。
    static QColor phaseA();
    static QColor phaseB();
    static QColor phaseC();
    static QColor measureText();
    // 画面上控件（按钮）的缺省底色：深灰 #303030（sld-style 第 2 节），属性里没设填充色时用它。
    static QColor navButton();
    // 一排跳转按钮里指向本画面（「当前画面」）那一个的底色：深蓝 #164E8C。
    static QColor navCurrent();
    // 新能源动态元件的强调色：风向箭头。
    static QColor gaugeAccent();
    // 新能源动态元件的太阳（光伏出力、日照共用一种画法）：琥珀色，不用检修黄，检修黄边框里的
    // 太阳不会被看成检修。
    static QColor sun();
    static QColor ledOn();
    // 网口针脚、压板接线柱的铜色。
    static QColor brass();
    // 组态画布的网格点：深底白色（用户 2026-11-17），浅底深灰。
    static QColor gridDot(bool onDark);
    // 检修挂牌：黄色（用户 2026-11-17「检修应该使用黄色」），牌边用深色墨。
    static QColor maintenanceTag();
    // 仪表类标注图元的细分色（MarkTone）。
    static QColor mark(MarkTone tone);

    // 额定电压（千伏）对应的颜色，表和出处见 docs/ui/sld-style.md 第 3 节。表外的电压返回无效色。
    static bool hasVoltage(double kv);
    static QColor voltage(double kv);
    // 配色表里的电压等级（千伏），从高到低。电压等级下拉框按它列。
    static QList<double> voltageLevels();
    // 电压等级的文字：35kV、0.4kV。
    static QString voltageName(double kv);
};

} // namespace ui
} // namespace arp

#endif
