#ifndef SIG_TYPE_H
#define SIG_TYPE_H

namespace draw {

// 测点类型，对应 draw 绑定的实时库表。与图元种类无关，图元种类只在 arp_symbols 定义。
enum SigType {
    SigNone = 0,
    SigYc = 1,
    SigYx = 2,
    SigYk = 3,
    SigYs = 4
};

}

#endif
