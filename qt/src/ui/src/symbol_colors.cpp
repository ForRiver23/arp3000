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

// 本项目约定的电压等级配色，不是数据库列。颜色之间相差较大，且避开合、分、不定三色。
const VoltageEntry kVoltageTable[] = {
    {1000.0, 150, 100, 220},
    {500.0, 210, 90, 170},
    {220.0, 235, 135, 60},
    {110.0, 70, 160, 220},
    {66.0, 90, 200, 180},
    {35.0, 120, 130, 220},
    {10.0, 200, 170, 100},
    {0.4, 160, 160, 165},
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

QColor SymbolColors::closed()
{
    return QColor(224, 64, 56);
}

QColor SymbolColors::open()
{
    return QColor(46, 170, 90);
}

QColor SymbolColors::indeterminate()
{
    return QColor(240, 200, 40);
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
