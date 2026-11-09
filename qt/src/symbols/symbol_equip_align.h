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

// 一次设备类型（STDEQUIPTYPE.EQUIPTYPEID）。
const qint64 kEquipBreaker = 10; // 断路器
const qint64 kEquipDisconnector = 11; // 隔离开关
const qint64 kEquipTransformer = 12; // 变压器
const qint64 kEquipBusbar = 13; // 母线
const qint64 kEquipGround = 14; // 接地（接地刀；地线另列）

// 与 #24 样例种子一致。一次组里还没有这两项。
const qint64 kEquipCurrentTransformer = 7; // 电流互感器
const qint64 kEquipVoltageTransformer = 8; // 电压互感器

// 一次／站用补充类型。避开 10–14 与 20–26。
const qint64 kEquipTransformer2 = 50; // 两卷变压器
const qint64 kEquipTransformer3 = 51; // 三卷变压器
const qint64 kEquipStationTransformer = 52; // 站用变
const qint64 kEquipGroundingTransformer = 53; // 接地变
const qint64 kEquipOltcTransformer = 54; // 有载调压
const qint64 kEquipCapacitor = 55; // 电容器
const qint64 kEquipArrester = 56; // 避雷器
const qint64 kEquipDcPanel = 57; // 直流屏
const qint64 kEquipFeeder = 58; // 馈线
const qint64 kEquipBayDoor = 59; // 网门
const qint64 kEquipGroundWire = 60; // 地线

const qint64 kStationPrimaryFirst = kEquipTransformer2;
const qint64 kStationPrimaryLast = kEquipGroundWire;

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
