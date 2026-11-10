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

// 电压等级配色，按 docs/ui/sld-style.md 第 3 节。不是数据库列：STDVOLTAGETYPE 只有
// VOLTAGEID、VOLTAGENAME、TAGINFO。110kV 红、35kV 黄取自用户给的参考画面；
// 其余等级待用户确认，确认前统一用青色，避免看起来像已定稿。
const VoltageEntry kVoltageTable[] = {
    {1000.0, 0, 255, 255},
    {500.0, 0, 255, 255},
    {220.0, 0, 255, 255},
    {110.0, 255, 0, 0},
    {66.0, 0, 255, 255},
    {35.0, 255, 255, 0},
    {10.0, 0, 255, 255},
    {0.4, 0, 255, 255},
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

} // namespace ui
} // namespace arp
