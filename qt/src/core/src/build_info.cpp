#include "arp/core/build_info.h"

#include "arp/core/version.h"

namespace arp {
namespace core {

namespace {

// 函数内的静态量：arp_build_stamp 在别的翻译单元的静态初始化里登记，不能依赖初始化顺序。
std::string &buildTimeSlot() {
    static std::string slot;
    return slot;
}

}  // namespace

void setBuildTime(const char *text) { buildTimeSlot() = text != nullptr ? text : ""; }

std::string buildTime() { return buildTimeSlot(); }

std::string versionText(const std::string &program) {
    std::string text = program + " " + versionString();
    if (!buildCommit().empty()) {
        text += " (" + buildCommit() + ")";
    }
    text += "\n";
    if (!buildTime().empty()) {
        text += "编译时间：" + buildTime() + "\n";
    }
    return text;
}

}  // namespace core
}  // namespace arp
