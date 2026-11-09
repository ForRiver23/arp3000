#ifndef ARP_SYMBOLS_SYMBOL_EQUIP_ALIGN_H
#define ARP_SYMBOLS_SYMBOL_EQUIP_ALIGN_H

#include <QtGlobal>

// 内置图元与 STDEQUIPTYPE.EQUIPTYPEID 的对照编号；SYMBOLFILEINFO.GRATYPE 取同值。
// EQUIPTYPENAME 由 SymbolCatalog::builtinStdEquipTypes() 提供；现场库行由组态入库维护。

namespace arp
{
namespace symbols
{

// 符号组标识（SYMBOLGRPINFO.GRPID）。
const qint64 kGrpPrimary = 1; // 一次图元
const qint64 kGrpNewEnergy = 2; // 新能源图元

// 一次设备类型，编号与 #24 样例种子 SYMBOLFILEINFO.GRATYPE 一致。
const qint64 kEquipBreaker = 1; // 断路器
const qint64 kEquipDisconnector = 2; // 隔离开关
const qint64 kEquipEarthingSwitch = 3; // 接地刀闸
const qint64 kEquipTransformer2 = 4; // 双绕组变压器
const qint64 kEquipTransformer3 = 5; // 三绕组变压器
const qint64 kEquipBusbar = 6; // 母线
const qint64 kEquipCurrentTransformer = 7; // 电流互感器
const qint64 kEquipVoltageTransformer = 8; // 电压互感器
const qint64 kEquipArrester = 9; // 避雷器
const qint64 kEquipCapacitor = 10; // 电容器

// 种子没有的一次／站用项。避开 1–18 与 20–26。
const qint64 kEquipDcPanel = 27; // 直流屏
const qint64 kEquipFeeder = 28; // 馈线
const qint64 kEquipBayDoor = 29; // 网门
const qint64 kEquipGroundWire = 30; // 地线

// 种子没有的三项。类型号避开 1–30 与整段 50–60。GRAID 从 1501 起。
const qint64 kEquipStationTransformer = 31; // 站用变
const qint64 kEquipGroundingTransformer = 32; // 接地变
const qint64 kEquipOltcTransformer = 33; // 有载调压
const qint64 kGraStationTransformer = 1501;
const qint64 kGraGroundingTransformer = 1502;
const qint64 kGraOltcTransformer = 1503;

// 新能源设备类型（STDEQUIPTYPE.EQUIPTYPEID）。
const qint64 kEquipPhotovoltaic = 20; // 光伏
const qint64 kEquipWindTurbine = 21; // 风机
const qint64 kEquipEnergyStorage = 22; // 储能
const qint64 kEquipInverter = 23; // 逆变器
const qint64 kEquipSvgReactive = 24; // SVG 无功
const qint64 kEquipBoxTransformer = 25; // 箱变
const qint64 kEquipCombinerBox = 26; // 汇流箱

} // namespace symbols
} // namespace arp

#endif
