#ifndef ARP_CONFIG_CONFIG_LOADER_H
#define ARP_CONFIG_CONFIG_LOADER_H

#include "arp/config/config_snapshot.h"
#include "arp/config/export.h"

#include <QList>
#include <QString>
#include <QVector>

namespace arp {

namespace db { class Database; }

namespace config {

/*
 * 配置装载：经 arp::db::Database 读一次性配置表，装成模型结构。
 * 列集合与模型字段一一对应，列名保持原大写；BLOB 列按字节装载（需要版本 2 的驱动，见 README）。
 * 失败时返回 false，error 里有表名、主键、列名和原始文本；此时 out 的内容不完整，不要使用。
 * 本类没有状态，多次调用互不影响。
 */
class ARP_CONFIG_EXPORT ConfigLoader {
public:
    bool load(arp::db::Database &db, ConfigSnapshot *out, QString *error) const;

    bool loadSites(arp::db::Database &db, QList<ConfigRow<arp::CFGSITE>> *out, QString *error) const;
    bool loadBays(arp::db::Database &db, QList<ConfigRow<arp::CFGBAY>> *out, QString *error) const;
    bool loadEquips(arp::db::Database &db, QList<ConfigRow<arp::CFGEQUIP>> *out, QString *error) const;
    bool loadUnits(arp::db::Database &db, QList<ConfigRow<arp::RTUNITINFO>> *out, QString *error) const;
    bool loadAnalogs(arp::db::Database &db, QList<ConfigRow<arp::RTANALOG>> *out, QString *error) const;
    bool loadDigitals(arp::db::Database &db, QList<ConfigRow<arp::RTDIGITAL>> *out, QString *error) const;
    bool loadControls(arp::db::Database &db, QList<ConfigRow<arp::RTCONTROL>> *out, QString *error) const;
    bool loadPowers(arp::db::Database &db, QList<ConfigRow<arp::RTPOWER>> *out, QString *error) const;
    /* 遥设（ARPSET）。 */
    bool loadSetpoints(arp::db::Database &db, QList<ConfigRow<arp::ARPSET>> *out,
                       QString *error) const;
    bool loadPorts(arp::db::Database &db, QList<ConfigRow<arp::acquire::CFGCOMMPORT>> *out,
                   QString *error) const;
    bool loadSections(arp::db::Database &db, QList<ConfigRow<arp::acquire::CFGSECTION>> *out,
                      QString *error) const;
    /* 历史存储登记（HTDAYSTORE）。按主键 ID 升序。 */
    bool loadDayStores(arp::db::Database &db, QList<ConfigRow<arp::acquire::HTDAYSTORE>> *out,
                       QString *error) const;
    /* 系统运行参数（SYSINFOTABLE）。 */
    bool loadSysInfo(arp::db::Database &db, QList<ConfigRow<arp::SYSINFOTABLE>> *out,
                     QString *error) const;
    /* 运行决策用：画面文件（PICFILEINFO，内容按字节）、图元文件、符号组、符号组策略、当前挂牌。 */
    bool loadPictures(arp::db::Database &db, QList<ConfigRow<arp::PICFILEINFO>> *out, QString *error) const;
    bool loadSymbolFiles(arp::db::Database &db, QList<ConfigRow<arp::SYMBOLFILEINFO>> *out,
                         QString *error) const;
    bool loadSymbolGroups(arp::db::Database &db, QList<ConfigRow<arp::SYMBOLGRPINFO>> *out,
                          QString *error) const;
    bool loadSymbolPolicies(arp::db::Database &db, QList<ConfigRow<arp::SYMBOLGRPPOLICYINFO>> *out,
                            QString *error) const;
    bool loadSigns(arp::db::Database &db, QList<ConfigRow<arp::SIGNDATA>> *out, QString *error) const;
    /* 对上转发：监控通道（CFGHOST）与调度转发表（CFGDIAODU、CFGDIAODUSIG）。 */
    bool loadHosts(arp::db::Database &db, QList<ConfigRow<arp::acquire::CFGHOST>> *out,
                   QString *error) const;
    bool loadDispatches(arp::db::Database &db, QList<ConfigRow<arp::acquire::CFGDIAODU>> *out,
                        QString *error) const;
    bool loadDispatchSignals(arp::db::Database &db, QList<ConfigRow<arp::acquire::CFGDIAODUSIG>> *out,
                             QString *error) const;
    /* 遥测调度范围（YCDDSCOPEMODEL）：调度转发按遥测属性名取满度值。按 ID 升序。 */
    bool loadDispatchScopeModels(arp::db::Database &db,
                                 QList<ConfigRow<arp::acquire::YCDDSCOPEMODEL>> *out,
                                 QString *error) const;
    /* 装置型号模板（CFGUNITMODEL，按 UNITMODELID 升序）及 IEC 61850 六张配置表（按 ID 升序）。 */
    bool loadUnitModels(arp::db::Database &db, QList<ConfigRow<arp::CFGUNITMODEL>> *out,
                        QString *error) const;
    bool loadIec61850Lds(arp::db::Database &db, QList<ConfigRow<arp::acquire::LDTABLE61850>> *out,
                         QString *error) const;
    bool loadIec61850Rcbs(arp::db::Database &db, QList<ConfigRow<arp::acquire::RCBTABLE61850>> *out,
                          QString *error) const;
    bool loadIec61850Gocbs(arp::db::Database &db,
                           QList<ConfigRow<arp::acquire::GOCBTABLE61850>> *out,
                           QString *error) const;
    bool loadIec61850Sgcbs(arp::db::Database &db,
                           QList<ConfigRow<arp::acquire::SGCBTABLE61850>> *out,
                           QString *error) const;
    bool loadIec61850VarAssocs(arp::db::Database &db,
                               QList<ConfigRow<arp::acquire::VARASSOCTABLE61850>> *out,
                               QString *error) const;
    bool loadIec61850SoeAssocs(arp::db::Database &db,
                               QList<ConfigRow<arp::acquire::SOEASSOCTABLE61850>> *out,
                               QString *error) const;
    /* 计算量（RTCALCULATION），按 CALCID 升序；表达式与中间码按字节装载。不在 load() 里。 */
    bool loadCalculations(arp::db::Database &db, QList<ConfigRow<arp::RTCALCULATION>> *out,
                          QString *error) const;
    /* 自定义函数（FUNCTABLE），按 FUNCID 升序；表达式与中间码按字节装载。不在 load() 里。 */
    bool loadFunctions(arp::db::Database &db, QList<ConfigRow<arp::FUNCTABLE>> *out,
                       QString *error) const;
    /* 量纲（STDVALUNIT），按 VALUNITID 升序。不在 load() 里。 */
    bool loadValueUnits(arp::db::Database &db, QList<ConfigRow<arp::STDVALUNIT>> *out,
                        QString *error) const;

    /* 按主键集合精确装载（记录级增量重装用，自动按 SqlDialect::inListLimit 分片，按主键升序）。 */
    bool loadSitesByIds(arp::db::Database &db, const QVector<qint64> &ids,
                        QList<ConfigRow<arp::CFGSITE>> *out, QString *error) const;
    bool loadBaysByIds(arp::db::Database &db, const QVector<qint64> &ids,
                       QList<ConfigRow<arp::CFGBAY>> *out, QString *error) const;
    bool loadEquipsByIds(arp::db::Database &db, const QVector<qint64> &ids,
                         QList<ConfigRow<arp::CFGEQUIP>> *out, QString *error) const;
    bool loadUnitsByIds(arp::db::Database &db, const QVector<qint64> &ids,
                        QList<ConfigRow<arp::RTUNITINFO>> *out, QString *error) const;
    bool loadAnalogsByIds(arp::db::Database &db, const QVector<qint64> &ids,
                          QList<ConfigRow<arp::RTANALOG>> *out, QString *error) const;
    bool loadDigitalsByIds(arp::db::Database &db, const QVector<qint64> &ids,
                           QList<ConfigRow<arp::RTDIGITAL>> *out, QString *error) const;
    bool loadControlsByIds(arp::db::Database &db, const QVector<qint64> &ids,
                           QList<ConfigRow<arp::RTCONTROL>> *out, QString *error) const;
    bool loadPowersByIds(arp::db::Database &db, const QVector<qint64> &ids,
                         QList<ConfigRow<arp::RTPOWER>> *out, QString *error) const;
    bool loadSetpointsByIds(arp::db::Database &db, const QVector<qint64> &ids,
                            QList<ConfigRow<arp::ARPSET>> *out, QString *error) const;
};

} // namespace config
} // namespace arp

#endif
