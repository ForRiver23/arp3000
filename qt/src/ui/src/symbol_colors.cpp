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
