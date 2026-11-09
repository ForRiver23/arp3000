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

// 一次设备补充。GRAID 与类型号相同，GRATYPE 等于 GRAID，一次组 GRPID 为 1。
const int kGraDcPanel = 27;
const int kGraFeeder = 28;
const int kGraBayDoor = 29;
const int kGraGroundWire = 30;
const int kGraStationTransformer = 52;
const int kGraGroundingTransformer = 53;
const int kGraOltcTransformer = 54;

// 运行状态目录。GRAID 与 qt/src/symbols 的 5001、5002 对齐，GRATYPE 为 0。
const int kGrpRunStatus = 5;
const int kGraRemoteLocal = 5001;
const int kGraNetStatus = 5002;

// 四遥显示目录。GRAID 与 6001、6002、6003 对齐，GRATYPE 为 0。
const int kGrpFourRemote = 6;
const int kGraAnalogDisplay = 6001;
const int kGraRemoteControl = 6002;
const int kGraSetpoint = 6003;

enum SigType {
    SigNone = 0,
    SigYc = 1,
    SigYx = 2,
    SigYk = 3,
    SigYs = 4
};

}

#endif
