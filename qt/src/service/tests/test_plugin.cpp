// 自检用最小服务插件：打印 argv[0]、透传参数和 ARP_PROGRAM_NAME，并返回 --code 指定的退出码。

#include "arp/core/service_plugin_api.h"

#include <cstdlib>
#include <iostream>
#include <string>

extern "C" ARP_SERVICE_PLUGIN_EXPORT int arp_service_run(int argc, char **argv) {
    int code = 0;
    const char *envName = std::getenv("ARP_PROGRAM_NAME");
    std::cout << "argv0=" << (argc > 0 && argv[0] != nullptr ? argv[0] : "") << "\n";
    std::cout << "env=" << (envName != nullptr ? envName : "") << "\n";
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i] != nullptr ? std::string(argv[i]) : std::string();
        if (arg == "--code" && i + 1 < argc) {
            code = std::atoi(argv[++i]);
        } else {
            std::cout << "arg=" << arg << "\n";
        }
    }
    std::cout << std::flush;
    return code;
}
