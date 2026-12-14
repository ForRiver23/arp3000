#ifndef ARP_CONFIG_TABLE_SPECS_H
#define ARP_CONFIG_TABLE_SPECS_H

#include "arp/acquire/front_tables.h"
#include "arp/acquire/history_tables.h"
#include "arp/acquire/iec61850_tables.h"
#include "arp/operate/sysinfo_types.h"
#include "arp/model/primary_equipment.h"
#include "arp/model/signal_calc.h"
#include "arp/model/unit_device.h"
#include "arp/acquire/dispatch_tables.h"
#include "arp/operate/picture_types.h"
#include "arp/operate/sign_types.h"
#include "arp/symbols/symbol_tables.h"

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QtGlobal>

#include <cstddef>
#include <vector>

namespace arp {
namespace config {

/* 整数列：导出里是 NUMBER，模型里是 qint64。 */
template <typename Row>
struct IntColumn {
    const char *name;
    qint64 Row::*field;
};

/* 实数列：模型里是 double。 */
template <typename Row>
struct RealColumn {
    const char *name;
    double Row::*field;
};

/* 文本列：模型里是 QString。 */
template <typename Row>
struct TextColumn {
    const char *name;
    QString Row::*field;
};

/* 时间列：模型里是 QDateTime。 */
template <typename Row>
struct TimeColumn {
    const char *name;
    QDateTime Row::*field;
};

/* 二进制列：模型里是 QByteArray。版本 2 的 ABI 按原始字节传出，0 字节不截断。 */
template <typename Row>
struct BlobColumn {
    const char *name;
    QByteArray Row::*field;
};

/*
 * 一张表的装载规格。SELECT 的列顺序固定为：整数、实数、文本、时间。
 * 解码时按同一顺序取值，所以 selectColumns() 和解码不会错位。
 */
template <typename Row>
struct TableSpec {
    const char *tableName = "";
    const char *keyName = "";
    std::vector<IntColumn<Row>> ints;
    std::vector<RealColumn<Row>> reals;
    std::vector<TextColumn<Row>> texts;
    std::vector<TimeColumn<Row>> times;
    std::vector<BlobColumn<Row>> blobs;

    int columnCount() const
    {
        return static_cast<int>(ints.size() + reals.size() + texts.size() + times.size()
                                + blobs.size());
    }

    QStringList selectColumns() const
    {
        QStringList names;
        for (std::size_t i = 0; i < ints.size(); ++i) {
            names << QString::fromLatin1(ints[i].name);
        }
        for (std::size_t i = 0; i < reals.size(); ++i) {
            names << QString::fromLatin1(reals[i].name);
        }
        for (std::size_t i = 0; i < texts.size(); ++i) {
            names << QString::fromLatin1(texts[i].name);
        }
        for (std::size_t i = 0; i < times.size(); ++i) {
            names << QString::fromLatin1(times[i].name);
        }
        for (std::size_t i = 0; i < blobs.size(); ++i) {
            names << QString::fromLatin1(blobs[i].name);
        }
        return names;
    }
};

TableSpec<arp::CFGSITE> cfgSiteSpec();
TableSpec<arp::CFGBAY> cfgBaySpec();
TableSpec<arp::CFGEQUIP> cfgEquipSpec();
TableSpec<arp::RTUNITINFO> rtUnitInfoSpec();
TableSpec<arp::RTANALOG> rtAnalogSpec();
TableSpec<arp::RTDIGITAL> rtDigitalSpec();
TableSpec<arp::RTCONTROL> rtControlSpec();
TableSpec<arp::RTPOWER> rtPowerSpec();
TableSpec<arp::ARPSET> arpSetSpec();
TableSpec<arp::acquire::CFGSECTION> cfgSectionSpec();
TableSpec<arp::acquire::CFGCOMMPORT> cfgCommPortSpec();
TableSpec<arp::acquire::HTDAYSTORE> htDayStoreSpec();
TableSpec<arp::SYSINFOTABLE> sysInfoSpec();
TableSpec<arp::PICFILEINFO> picFileInfoSpec();
TableSpec<arp::SYMBOLFILEINFO> symbolFileInfoSpec();
TableSpec<arp::SYMBOLGRPINFO> symbolGrpInfoSpec();
TableSpec<arp::SYMBOLGRPPOLICYINFO> symbolGrpPolicyInfoSpec();
TableSpec<arp::SIGNDATA> signDataSpec();
TableSpec<arp::acquire::CFGHOST> hostSpec();
TableSpec<arp::acquire::CFGDIAODU> dispatchSpec();
TableSpec<arp::acquire::CFGDIAODUSIG> dispatchSignalSpec();
TableSpec<arp::acquire::YCDDSCOPEMODEL> dispatchScopeModelSpec();
TableSpec<arp::RTCALCULATION> rtCalculationSpec();
TableSpec<arp::STDVALUNIT> stdValUnitSpec();
TableSpec<arp::FUNCTABLE> funcTableSpec();
TableSpec<arp::CFGUNITMODEL> cfgUnitModelSpec();
TableSpec<arp::acquire::LDTABLE61850> ldTable61850Spec();
TableSpec<arp::acquire::RCBTABLE61850> rcbTable61850Spec();
TableSpec<arp::acquire::GOCBTABLE61850> gocbTable61850Spec();
TableSpec<arp::acquire::SGCBTABLE61850> sgcbTable61850Spec();
TableSpec<arp::acquire::VARASSOCTABLE61850> varAssocTable61850Spec();
TableSpec<arp::acquire::SOEASSOCTABLE61850> soeAssocTable61850Spec();

} // namespace config
} // namespace arp

#endif
