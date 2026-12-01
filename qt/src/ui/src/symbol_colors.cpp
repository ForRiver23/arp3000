#include "arp/ui/symbol_colors.h"

#include <cmath>

namespace arp {
namespace ui {

namespace {

struct VoltageEntry {
    double kv;
    int red;
    int green;
    int blue;
};

// 电压等级配色，按 docs/ui/sld-style.md 第 3 节（来源逐行写在那里）。不是数据库列：
// STDVOLTAGETYPE 只有 VOLTAGEID、VOLTAGENAME、TAGINFO。
// 有 RGB 的取自 DL/T 1230《电力系统图形描述规范》送审稿的电压等级色彩表；
// 只有色名的取自 GSB G51001-94 色标 / GB 50171 的色名，RGB 为近似值，待用正式文本核对。
const VoltageEntry kVoltageTable[] = {
    {1000.0, 0, 0, 255},    // 中蓝，DL/T 1230 送审稿
    {800.0, 0, 0, 255},     // 中蓝，DL/T 1230 送审稿
    {750.0, 250, 128, 10},  // 橙，DL/T 1230 送审稿
    {500.0, 255, 0, 0},     // 红，DL/T 1230 送审稿
    {330.0, 255, 255, 255}, // 白，色标色名，RGB 待核对
    {220.0, 128, 0, 128},   // 紫，DL/T 1230 送审稿
    {110.0, 240, 65, 85},   // 朱红，DL/T 1230 送审稿
    {66.0, 255, 165, 0},    // 橙黄（色标为 60kV），RGB 待核对
    {60.0, 255, 165, 0},    // 橙黄，色标色名，RGB 待核对
    {35.0, 255, 255, 0},    // 鲜黄，DL/T 1230 送审稿
    {20.0, 0, 255, 255},    // 未找到出处，暂用青色
    {10.0, 200, 30, 90},    // 绛红，色标色名，RGB 待核对
    {6.0, 0, 0, 139},       // 深蓝，色标色名，RGB 待核对；黑底上偏暗
    {0.4, 205, 133, 63},    // 黄褐，色标色名，RGB 待核对
};

const int kVoltageCount = int(sizeof(kVoltageTable) / sizeof(kVoltageTable[0]));

// 次序同 MarkTone。
const QColor kMarkTones[] = {
    QColor(32, 40, 52, 255),  // IdleBadgeDark：远方就地未选中的块：黑底
    QColor(216, 222, 230, 255),  // IdleBadgePaper：远方就地未选中的块：白底
    QColor(118, 130, 146, 255),  // IdleTextDark：未选中块的字：黑底
    QColor(114, 124, 136, 255),  // IdleTextPaper：未选中块的字：白底
    QColor(56, 68, 86, 255),  // IdleEdgeDark：未选中块的边：黑底
    QColor(180, 190, 202, 255),  // IdleEdgePaper：未选中块的边：白底
    QColor(13, 17, 24, 255),  // DialFaceDark：旋钮盘面：黑底
    QColor(246, 248, 251, 255),  // DialFacePaper：旋钮盘面：白底
    QColor(214, 31, 31, 255),  // AlarmFill：远方、投入的红块
    QColor(255, 77, 79, 255),  // AlarmBright：亮红：远方边、网络中断、告警灯、合位键边
    QColor(255, 90, 90, 255),  // AlarmEdge：压板投入的边
    QColor(0, 204, 85, 255),  // RunFill：就地、分位键的绿块
    QColor(0, 200, 83, 255),  // StrapRunFill：压板退出的绿底
    QColor(0, 255, 102, 255),  // RunBright：亮绿：就地边、分位键边
    QColor(0, 230, 90, 255),  // NetOk：网络正常
    QColor(6, 26, 11, 255),  // LocalText：就地块上的字
    QColor(6, 32, 12, 255),  // RunText：绿底上的字
    QColor(16, 48, 16, 255),  // KeyGreenText：遥控键「分」的字
    QColor(232, 238, 245, 255),  // CommBreakAccent：通讯中断的边、状态色
    QColor(40, 48, 60, 255),  // PlateCommBreak：通讯中断的面板底
    QColor(59, 50, 8, 255),  // PlateMaintenance：检修的面板底
    QColor(20, 27, 38, 255),  // PlateDark：远方就地面板：黑底
    QColor(236, 240, 245, 255),  // PlatePaper：远方就地面板：白底
    QColor(200, 210, 220, 255),  // JackCommBreak：网口：通讯中断
    QColor(184, 26, 26, 255),  // JackBroken：网口：中断
    QColor(0, 184, 74, 255),  // JackOk：网口：正常
    QColor(19, 27, 38, 255),  // NetPlateDark：网络状态牌：黑底
    QColor(236, 241, 246, 255),  // NetPlatePaper：网络状态牌：白底
    QColor(11, 16, 23, 255),  // ShellDark：网口壳：黑底
    QColor(255, 255, 255, 255),  // LightText：白：深色块上的字、白底的壳、断线叉
    QColor(106, 114, 126, 255),  // LedBezel：数码管窗的灰边
    QColor(0, 0, 0, 160),  // LedShadow：数码管窗上沿的暗线
    QColor(255, 255, 255, 70),  // LedGlint：数码管窗下沿的亮线
    QColor(164, 24, 24, 255),  // LedAlarmOff：越限时数码管的暗段
    QColor(56, 56, 56, 255),  // LedInterruptedOff：通讯中断时数码管的暗段
    QColor(144, 156, 170, 255),  // LedNoDataOn：没数据时数码管的亮段
    QColor(34, 40, 48, 255),  // LedNoDataOff：没数据时数码管的暗段
    QColor(120, 132, 146, 255),  // LedDotNoData：没数据时的状态点
    QColor(255, 102, 255, 255),  // IndeterminateEdge：不定的边
    QColor(208, 214, 222, 255),  // CommBreakEdge：通讯中断键的边
    QColor(24, 30, 38, 255),  // PaperText：浅底上的深字
    QColor(255, 229, 72, 255),  // MaintenanceEdge：检修键的边
    QColor(255, 232, 96, 255),  // StrapMaintenanceEdge：压板检修的边
    QColor(28, 24, 0, 255),  // MaintenanceText：检修黄底上的字
    QColor(90, 98, 110, 255),  // KeyBaseDark：遥调键：黑底
    QColor(216, 220, 226, 255),  // KeyBasePaper：遥调键：白底
    QColor(240, 240, 240, 255),  // ArrowDark：遥调键箭头：黑底
    QColor(32, 32, 32, 255),  // ArrowPaper：遥调键箭头：白底
    QColor(0, 0, 0, 90),  // BevelShadow：光字牌凸边的暗面
    QColor(230, 236, 242, 255),  // StrapCommBreak：压板通讯中断的底
    QColor(40, 52, 68, 255),  // StrapIdleDark：压板常态：黑底
    QColor(216, 224, 232, 255),  // StrapIdlePaper：压板常态：白底
    QColor(0, 0, 0, 70),  // KnobShadow：压板滑块的边
    QColor(250, 252, 255, 255),  // KnobFace：压板滑块
};

const int kMarkToneCount = int(sizeof(kMarkTones) / sizeof(kMarkTones[0]));

const VoltageEntry *findVoltage(double kv)
{
    for (int i = 0; i < kVoltageCount; ++i) {
        if (std::fabs(kVoltageTable[i].kv - kv) < 1e-6) {
            return &kVoltageTable[i];
        }
    }
    return nullptr;
}

} // namespace

QColor SymbolColors::ink(bool onDark)
{
    return onDark ? QColor(216, 224, 234) : QColor(26, 30, 36);
}

QColor SymbolColors::wire(bool onDark)
{
    return onDark ? QColor(140, 200, 160) : QColor(34, 110, 70);
}

// 红合绿分，与参考画面一致；纯色，保证在黑底上醒目。
QColor SymbolColors::closed()
{
    return QColor(255, 0, 0);
}

QColor SymbolColors::open()
{
    return QColor(0, 255, 0);
}

// 不定态用品红：黄色已经是 35kV 的电压色，不能再表示状态。
QColor SymbolColors::indeterminate()
{
    return QColor(255, 0, 255);
}

// 白底块：黑画布上一眼看得出，与合红、分绿、不定品红、电压色都不混。
QColor SymbolColors::interruptedBlock() { return QColor(255, 255, 255); }

QColor SymbolColors::locateFrame() { return QColor(255, 255, 255); }

QColor SymbolColors::manualSet() { return QColor(0, 150, 255); }

QColor SymbolColors::manualBlocked() { return QColor(255, 140, 0); }

QColor SymbolColors::signBan() { return QColor(204, 0, 0); }

QColor SymbolColors::signBanText() { return QColor(255, 255, 255); }

QColor SymbolColors::signNoticeText() { return QColor(0, 0, 0); }

QColor SymbolColors::signOutline() { return QColor(255, 255, 255); }

QColor SymbolColors::simulationBar() { return QColor(106, 27, 154); }

QColor SymbolColors::simulationText() { return QColor(255, 255, 255); }

QColor SymbolColors::mark(MarkTone tone)
{
    const int index = static_cast<int>(tone);
    return index >= 0 && index < kMarkToneCount ? kMarkTones[index] : QColor();
}

QColor SymbolColors::runtimeBackground() { return QColor(0, 0, 0); }

QColor SymbolColors::runtimeNoticeText() { return QColor(220, 220, 220); }

QColor SymbolColors::linkLost() { return QColor(200, 0, 0); }

QColor SymbolColors::linkLostText() { return QColor(255, 255, 255); }

QColor SymbolColors::manualText() { return QColor(255, 255, 255); }

// 黑底上的面板是纯黑、边框是墨色，不用灰色（用户 2026-11-17「不要使用灰色，背景默认为纯黑」）。
QColor SymbolColors::panel(bool onDark) { return onDark ? QColor(0, 0, 0) : QColor(232, 236, 241); }

QColor SymbolColors::bezel(bool onDark) { return onDark ? ink(true) : QColor(110, 120, 134); }

QColor SymbolColors::chartFace() { return QColor(252, 252, 252); }

QColor SymbolColors::chartGrid() { return QColor(214, 219, 226); }

QColor SymbolColors::ledFace() { return QColor(0, 0, 0); }

QColor SymbolColors::netPanel() { return QColor(14, 28, 50); }

QColor SymbolColors::netEdge() { return QColor(48, 82, 128); }

QColor SymbolColors::netText() { return QColor(236, 242, 250); }

QColor SymbolColors::netSubText() { return QColor(146, 168, 198); }

QColor SymbolColors::netPanelTop() { return QColor(26, 46, 76); }

QColor SymbolColors::phaseA() { return QColor(255, 255, 0); }

QColor SymbolColors::phaseB() { return QColor(0, 255, 0); }

QColor SymbolColors::phaseC() { return QColor(255, 0, 0); }

QColor SymbolColors::measureText() { return QColor(255, 255, 255); }

QColor SymbolColors::navButton() { return QColor(48, 48, 48); }

QColor SymbolColors::navCurrent() { return QColor(22, 78, 140); }

QColor SymbolColors::gaugeAccent() { return QColor(90, 196, 255); }

QColor SymbolColors::ledOn() { return QColor(40, 255, 90); }

QColor SymbolColors::ledOff() { return QColor(0, 46, 18); }

QColor SymbolColors::brass() { return QColor(201, 162, 72); }

QColor SymbolColors::maintenanceTag() { return QColor(255, 214, 0); }

QColor SymbolColors::gridDot(bool onDark) { return onDark ? QColor(255, 255, 255) : QColor(150, 156, 166); }

bool SymbolColors::hasVoltage(double kv)
{
    return findVoltage(kv) != nullptr;
}

QColor SymbolColors::voltage(double kv)
{
    const VoltageEntry *entry = findVoltage(kv);
    if (entry == nullptr) {
        return QColor();
    }
    return QColor(entry->red, entry->green, entry->blue);
}

QList<double> SymbolColors::voltageLevels() {
    QList<double> levels;
    for (int i = 0; i < kVoltageCount; ++i) {
        levels.append(kVoltageTable[i].kv);
    }
    return levels;
}

QString SymbolColors::voltageName(double kv) {
    return QString::number(kv, 'g', 6) + QStringLiteral("kV");
}

} // namespace ui
} // namespace arp
