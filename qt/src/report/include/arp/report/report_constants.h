#ifndef ARP_REPORT_REPORT_CONSTANTS_H
#define ARP_REPORT_REPORT_CONSTANTS_H

namespace arp {
namespace report {

/* REPORTINFO.REPORTTYPE — 日/月/年周期，与历史取样粒度一致。 */
const int kReportTypeDaily = 1;
const int kReportTypeMonthly = 2;
const int kReportTypeYearly = 3;

/* CELLINFO.CELLTYPE */
const int kCellTypeText = 0;
const int kCellTypeFormula = 1;
const int kCellTypeSignal = 2;
const int kCellTypeTimeLabel = 3;
const int kCellTypeStaticNumber = 4;

/* CELLINFO.SIGTYPE — 与 HTDAYSTORE.SIGTYPE / schema 视图一致 */
const int kSigTypeAnalog = 1;
const int kSigTypeDigital = 2;
const int kSigTypePower = 3;

/* CELLINFO.VALUETYPE — 历史统计列 */
const int kValueTypeRealtime = 0;
const int kValueTypeMax = 1;
const int kValueTypeMin = 2;
const int kValueTypeAvg = 3;
const int kValueTypeSum = 4;
const int kValueTypeCurvePoint = 5;

/* 时间轴方向：ROWQUERY=1 横轴，COLQUERY=1 纵轴（可同时只启用其一为主轴）。 */
const int kTimeAxisHorizontal = 1;
const int kTimeAxisVertical = 2;

const char kMissingDisplay[] = "*";
const char kPasswordEnvName[] = "ARP_DB_PASSWORD";

} // namespace report
} // namespace arp

#endif
