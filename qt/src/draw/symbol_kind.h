#ifndef SYMBOL_KIND_H
#define SYMBOL_KIND_H

namespace draw {

// SYMBOLFILEINFO.GRATYPE。形状代码写在已有列里，不另建图元表。
enum SymbolGraType {
    GraBreaker = 1,
    GraDisconnector = 2,
    GraEarthingSwitch = 3,
    GraTransformer2 = 4,
    GraTransformer3 = 5,
    GraBusbar = 6,
    GraCurrentTransformer = 7,
    GraVoltageTransformer = 8,
    GraArrester = 9,
    GraCapacitor = 10,
    GraReactor = 11,
    GraGenerator = 12,
    GraPhotovoltaic = 13,
    GraWind = 14,
    GraStorage = 15,
    GraInverter = 16,
    GraSvg = 17,
    GraBoxTransformer = 18
};

enum SigType {
    SigNone = 0,
    SigYc = 1,
    SigYx = 2,
    SigYk = 3,
    SigYs = 4
};

}

#endif
