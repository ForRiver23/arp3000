#include "studio_modules.h"

#include "arp/agvc/register_studio.h"
#include "arp/canvas/canvas_document.h"
#include "arp/canvas/mock_canvas_data.h"
#include "arp/canvas/register_studio.h"
#include "arp/commcfg/register_studio.h"
#include "arp/db/database.h"
#include "arp/hisstore/day_record.h"
#include "arp/hisstore/history_backend.h"
#include "arp/hisstore/relational_backend.h"
#include "arp/report/register_studio.h"
#include "arp/report/report_constants.h"
#include "arp/report/report_document.h"
#include "arp/report/report_repository.h"
#include "arp/report/report_signal_mapper.h"
#include "arp/report/report_template.h"
#include "arp/studio/register_studio.h"
#include "arp/studio/studio_registry.h"
#include "studio_ui.h"

#include <QDate>
#include <QDateTime>
#include <QList>
#include <QRect>
#include <QString>
#include <QTime>

#include <cmath>
#include <cstddef>

namespace arp {
namespace studio {

namespace {

const double kPi = 3.14159265358979323846;

bool tableRowCount(arp::db::Database *db, const char *table, qint64 *count, QString *error) {
    QList<arp::DbRow> rows;
    if (!db->queryRows(QStringLiteral("SELECT COUNT(*) FROM \"%1\"").arg(QLatin1String(table)),
                       QList<arp::DbParam>(), &rows, error)) {
        return false;
    }
    *count = (!rows.isEmpty() && !rows.first().isEmpty()) ? rows.first().first().toInteger() : 0;
    return true;
}

bool insertSeedPicture(arp::db::Database *db, qint64 picId, const QString &fileName,
                       const QString &sceneName, const arp::canvas::CanvasDocument &doc,
                       const QString &now, QString *error) {
    QList<arp::DbParam> pic;
    pic << arp::DbParam::integerParam(picId) << arp::DbParam::text(fileName)
        << arp::DbParam::text(now) << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(0)
        << arp::DbParam::bytes(doc.picFile().qtContent);
    QList<arp::DbParam> scene;
    scene << arp::DbParam::integerParam(picId) << arp::DbParam::text(sceneName)
          << arp::DbParam::integerParam(0) << arp::DbParam::integerParam(1);
    return db->execParams(QStringLiteral("INSERT INTO \"PICFILEINFO\" (\"PICID\", \"PICFILENAME\", "
                                         "\"LASTSAVETIME\", \"SITEID\", \"PICTYPE\", \"QTCONTENT\") "
                                         "VALUES (?, ?, ?, ?, ?, ?)"),
                          pic, error) &&
           db->execParams(QStringLiteral("INSERT INTO \"SCENEFILEINFO\" (\"PICID\", \"PICNAME\", "
                                         "\"PICTYPE\", \"SITEID\") VALUES (?, ?, ?, ?)"),
                          scene, error);
}

bool seedPictureIfEmpty(arp::db::Database *db, QString *error) {
    qint64 existingPics = 0;
    qint64 existingMods = 0;
    if (!tableRowCount(db, "PICFILEINFO", &existingPics, error) ||
        !tableRowCount(db, "CFGMODIFYINDEXLOG", &existingMods, error)) {
        return false;
    }
    if (existingPics > 0 || existingMods > 0) {
        return true;
    }
    const QString now = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    arp::canvas::CanvasDocument mainDoc;
    arp::canvas::MockCanvasData::fillSampleDocument(&mainDoc);
    mainDoc.syncQtContentFromScene();
    arp::canvas::CanvasDocument overviewDoc;
    arp::canvas::MockCanvasData::fillSampleOverviewDocument(&overviewDoc);
    overviewDoc.syncQtContentFromScene();
    arp::canvas::CanvasDocument monitorDoc;
    arp::canvas::MockCanvasData::fillSampleMonitorDocument(&monitorDoc);
    monitorDoc.syncQtContentFromScene();
    return insertSeedPicture(db, arp::canvas::MockCanvasData::kMainPictureId,
                             arp::canvas::MockCanvasData::pictureFileName(),
                             StudioUi::tr("合成主接线图"), mainDoc, now, error) &&
           insertSeedPicture(db, arp::canvas::MockCanvasData::kOverviewPictureId,
                             arp::canvas::MockCanvasData::overviewPictureFileName(),
                             StudioUi::tr("全站运行监视总览"), overviewDoc, now, error) &&
           insertSeedPicture(db, arp::canvas::MockCanvasData::kMonitorPictureId,
                             arp::canvas::MockCanvasData::monitorPictureFileName(),
                             StudioUi::tr("新能源与站控监视"), monitorDoc, now, error);
}

/* 五防标示牌模板、初始在挂牌、防误规则、操作术语、票号规则、典型票与可预演草稿票。 */
bool seedSampleWf(arp::db::Database *db, QString *error) {
    const QString now = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    qint64 cnt = 0;
    if (!tableRowCount(db, "CFGSIGNMODEL", &cnt, error)) {
        return false;
    }
    if (cnt == 0) {
        const struct {
            int id;
            const char *name;
            int banObj;
            int banType;
            const char *desc;
        } models[] = {
            {1, "禁止合闸 有人工作", 0, 1, "设备检修有人工作，严禁合闸送电"},
            {2, "禁止合闸 线路有人工作", 0, 1, "线路侧有人工作，严禁合闸送电"},
            {3, "禁止分闸", 0, 2, "保电运行或特殊方式，禁止分闸操作"},
            {4, "禁止操作", 0, 3, "设备异常或闭锁状态，禁止分合闸及遥调"},
            {5, "在此工作", 0, 0, "工作地点标示（提示类，不闭锁操作）"},
            {6, "止步 高压危险", 0, 0, "安全警示标示（提示类，不闭锁操作）"},
            {7, "间隔禁止操作", 1, 3, "本间隔全面检修，闭锁间隔内全部操作"},
        };
        for (std::size_t i = 0; i < sizeof(models) / sizeof(models[0]); ++i) {
            QList<arp::DbParam> p;
            p << arp::DbParam::integerParam(models[i].id)
              << arp::DbParam::text(QString::fromUtf8(models[i].name))
              << arp::DbParam::integerParam(models[i].banObj)
              << arp::DbParam::integerParam(models[i].banType)
              << arp::DbParam::integerParam(48) << arp::DbParam::integerParam(24)
              << arp::DbParam::integerParam(0)
              << arp::DbParam::text(QString::fromUtf8(models[i].desc));
            if (!db->execParams(
                    QStringLiteral("INSERT INTO \"CFGSIGNMODEL\" (\"SIGNID\", \"SIGNNAME\", "
                                   "\"BANOBJECT\", \"BANTYPE\", \"ORGSIZEX\", \"ORGSIZEY\", "
                                   "\"SHOWTYPE\", \"SIGNDES\") VALUES (?, ?, ?, ?, ?, ?, ?, ?)"),
                    p, error)) {
                return false;
            }
        }
    }
    if (!tableRowCount(db, "HISSIGNDATA", &cnt, error)) {
        return false;
    }
    if (cnt == 0) {
        // 5150 检修地刀（EQUIPID 36）在挂「禁止合闸 有人工作」；8442（EQUIPID 4）在挂「在此工作」。
        const struct {
            int id;
            int modelId;
            int equipId;
            const char *person;
        } signs[] = {
            {1, 1, 36, "值班甲"},
            {2, 5, 4, "值班甲"},
        };
        for (std::size_t i = 0; i < sizeof(signs) / sizeof(signs[0]); ++i) {
            QList<arp::DbParam> p;
            p << arp::DbParam::integerParam(signs[i].id)
              << arp::DbParam::integerParam(signs[i].modelId)
              << arp::DbParam::integerParam(signs[i].equipId)
              << arp::DbParam::integerParam(0) << arp::DbParam::integerParam(0)
              << arp::DbParam::integerParam(48) << arp::DbParam::integerParam(24)
              << arp::DbParam::text(QString::fromUtf8(signs[i].person))
              << arp::DbParam::text(now) << arp::DbParam::integerParam(1);
            if (!db->execParams(
                    QStringLiteral("INSERT INTO \"HISSIGNDATA\" (\"ID\", \"MODELID\", \"EQUIPID\", "
                                   "\"POINTX\", \"POINTY\", \"SIZEX\", \"SIZEY\", "
                                   "\"CREATEPERSON\", \"CREATETIME\", \"SIGNONLINE\") "
                                   "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"),
                    p, error)) {
                return false;
            }
        }
    }
    if (!tableRowCount(db, "CFGWFRULEWARNINGTYPE", &cnt, error)) {
        return false;
    }
    if (cnt == 0) {
        const struct {
            int id;
            int code;
            const char *info;
        } warnings[] = {
            {1, 31, "接地刀闸在合位，禁止合断路器"},
            {2, 32, "断路器在合位，禁止带负荷拉合隔离开关"},
            {3, 33, "隔离开关未拉开，禁止合接地刀闸"},
            {4, 34, "断路器在合位，禁止带电合接地刀闸"},
            {5, 35, "接地刀闸在合位，禁止合隔离开关"},
        };
        for (std::size_t i = 0; i < sizeof(warnings) / sizeof(warnings[0]); ++i) {
            QList<arp::DbParam> p;
            p << arp::DbParam::integerParam(warnings[i].id)
              << arp::DbParam::integerParam(warnings[i].id)
              << arp::DbParam::integerParam(warnings[i].code)
              << arp::DbParam::text(QString::fromUtf8(warnings[i].info));
            if (!db->execParams(
                    QStringLiteral("INSERT INTO \"CFGWFRULEWARNINGTYPE\" (\"ID\", "
                                   "\"WARNINGTYPEID\", \"WARNINGCODE\", \"WARNINGINFO\") "
                                   "VALUES (?, ?, ?, ?)"),
                    p, error)) {
                return false;
            }
        }
    }
    if (!tableRowCount(db, "CFGWFRULE", &cnt, error)) {
        return false;
    }
    if (cnt == 0) {
        // 规则表达式按 Lua 写：yx(id) 在分位为 0、合位为 1。YX 编号与 synthetic_fixture.cpp 严格一致：
        // 8440=2, 8442=3, 844=4, 84420=5, 8441=6, 84410=7, 84400=8, 503=10, 5030=11, 505=12, 5050=13, 515=26, 5150=27
        const struct {
            int id;
            int ruleId;
            const char *sn;
            int ruleType;
            const char *exp;
        } rules[] = {
            {1, 101, "QF844", 1, "ALL(NEED(EQ(yx(5), 0), 31), NEED(EQ(yx(7), 0), 31))"},
            {2, 102, "QS8442", 0, "NEED(EQ(yx(4), 0), 32)"},
            {3, 103, "QS8442", 1, "ALL(NEED(EQ(yx(4), 0), 32), NEED(EQ(yx(2), 0), 35), NEED(EQ(yx(5), 0), 35))"},
            {4, 104, "QS8441", 0, "NEED(EQ(yx(4), 0), 32)"},
            {5, 105, "QS8441", 1, "ALL(NEED(EQ(yx(4), 0), 32), NEED(EQ(yx(7), 0), 35))"},
            {6, 106, "QE84420", 1, "ALL(NEED(EQ(yx(3), 0), 33), NEED(EQ(yx(4), 0), 34))"},
            {7, 107, "QE84410", 1, "ALL(NEED(EQ(yx(6), 0), 33), NEED(EQ(yx(4), 0), 34))"},
            {8, 108, "QF503", 1, "NEED(EQ(yx(11), 0), 31)"},
            {9, 109, "QE5030", 1, "NEED(EQ(yx(10), 0), 34)"},
            {10, 110, "QF505", 1, "NEED(EQ(yx(13), 0), 31)"},
            {11, 111, "QE5050", 1, "NEED(EQ(yx(12), 0), 34)"},
            {12, 112, "QF515", 1, "NEED(EQ(yx(27), 0), 31)"},
            {13, 113, "QE5150", 1, "NEED(EQ(yx(26), 0), 34)"},
        };
        for (std::size_t i = 0; i < sizeof(rules) / sizeof(rules[0]); ++i) {
            QList<arp::DbParam> p;
            p << arp::DbParam::integerParam(rules[i].id)
              << arp::DbParam::integerParam(rules[i].ruleId) << arp::DbParam::integerParam(1)
              << arp::DbParam::text(QLatin1String(rules[i].sn))
              << arp::DbParam::integerParam(rules[i].ruleType)
              << arp::DbParam::text(QLatin1String(rules[i].exp))
              << arp::DbParam::integerParam(1);
            if (!db->execParams(
                    QStringLiteral("INSERT INTO \"CFGWFRULE\" (\"ID\", \"RULEID\", \"SITEID\", "
                                   "\"WFEQUIPSN\", \"RULETYPE\", \"WFEXP\", \"VALID\") "
                                   "VALUES (?, ?, ?, ?, ?, ?, ?)"),
                    p, error)) {
                return false;
            }
        }
    }
    if (!tableRowCount(db, "CFGWFDEFAULTOPERTERM", &cnt, error)) {
        return false;
    }
    if (cnt == 0) {
        const struct {
            int id;
            int eqType;
            int operType;
            const char *desc;
            const char *term;
        } terms[] = {
            {1, 1, 0, "断开", "断开{EQUIPNAME}"},
            {2, 1, 1, "合上", "合上{EQUIPNAME}"},
            {3, 2, 0, "拉开", "拉开{EQUIPNAME}"},
            {4, 2, 1, "合上", "合上{EQUIPNAME}"},
            {5, 3, 0, "拉开", "拉开{EQUIPNAME}"},
            {6, 3, 1, "合上", "合上{EQUIPNAME}"},
        };
        for (std::size_t i = 0; i < sizeof(terms) / sizeof(terms[0]); ++i) {
            QList<arp::DbParam> p;
            p << arp::DbParam::integerParam(terms[i].id)
              << arp::DbParam::integerParam(terms[i].id)
              << arp::DbParam::integerParam(terms[i].eqType)
              << arp::DbParam::integerParam(terms[i].operType) << arp::DbParam::integerParam(0)
              << arp::DbParam::text(QString::fromUtf8(terms[i].desc))
              << arp::DbParam::text(QString::fromUtf8(terms[i].term));
            if (!db->execParams(
                    QStringLiteral("INSERT INTO \"CFGWFDEFAULTOPERTERM\" (\"ID\", \"OPERTERMID\", "
                                   "\"EQUIPTYPEID\", \"OPERTYPE\", \"VOLTAGEID\", \"OPERATEDESC\", "
                                   "\"OPERTERM\") VALUES (?, ?, ?, ?, ?, ?, ?)"),
                    p, error)) {
                return false;
            }
        }
    }
    if (!tableRowCount(db, "CFGWFTICKETTEMPLATEPARA", &cnt, error)) {
        return false;
    }
    if (cnt == 0) {
        QList<arp::DbParam> p;
        p << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(0)
          << arp::DbParam::integerParam(4) << arp::DbParam::text(QStringLiteral("OP-"))
          << arp::DbParam::integerParam(0);
        if (!db->execParams(
                QStringLiteral("INSERT INTO \"CFGWFTICKETTEMPLATEPARA\" (\"ID\", \"TICKETNO\", "
                               "\"TICKETNOLENGTH\", \"PREFIXOFTICKETNO\", \"TICKETNOGROWMODE\") "
                               "VALUES (?, ?, ?, ?, ?)"),
                p, error)) {
            return false;
        }
    }
    if (!tableRowCount(db, "WFTICKET", &cnt, error)) {
        return false;
    }
    if (cnt == 0) {
        // 1 张可立即模拟预演的草稿操作票（ID=1）与 2 张典型票（ID=2、3）。
        const struct {
            int id;
            int ticketType;
            const char *name;
        } tickets[] = {
            {1, 1, "503 集电线运行转检修"},
            {2, 2, "844 出线运行转冷备用"},
            {3, 2, "505 集电线运行转检修"},
        };
        for (std::size_t i = 0; i < sizeof(tickets) / sizeof(tickets[0]); ++i) {
            QList<arp::DbParam> p;
            p << arp::DbParam::integerParam(tickets[i].id) << arp::DbParam::integerParam(0)
              << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(tickets[i].ticketType)
              << arp::DbParam::text(QString::fromUtf8(tickets[i].name)) << arp::DbParam::text(now)
              << arp::DbParam::integerParam(0);
            if (!db->execParams(
                    QStringLiteral("INSERT INTO \"WFTICKET\" (\"ID\", \"DIRID\", \"NODETYPE\", "
                                   "\"TICKETTYPE\", \"NAME\", \"CREATETIME\", \"OPERRESULT\") "
                                   "VALUES (?, ?, ?, ?, ?, ?, ?)"),
                    p, error)) {
                return false;
            }
        }
        const struct {
            int id;
            int ticketId;
            int idx;
            const char *term;
            int yxId;
            int operType;
            int execType;
        } items[] = {
            // 票 1：503 集电线运行转检修
            {1, 1, 1, "断开 503 断路器", 10, 0, 1},
            {2, 1, 2, "检查 503 断路器确在分位", 10, 0, 4},
            {3, 1, 3, "合上 5030 接地刀闸", 11, 1, 2},
            {4, 1, 4, "在 503 挂「禁止合闸 有人工作」", 10, 1, 5},
            // 票 2（典型票）：844 出线运行转冷备用
            {5, 2, 1, "断开 844 断路器", 4, 0, 1},
            {6, 2, 2, "检查 844 断路器确在分位", 4, 0, 4},
            {7, 2, 3, "拉开 8442 隔离开关", 3, 0, 2},
            {8, 2, 4, "拉开 8441 隔离开关", 6, 0, 2},
            // 票 3（典型票）：505 集电线运行转检修
            {9, 3, 1, "断开 505 断路器", 12, 0, 1},
            {10, 3, 2, "检查 505 断路器确在分位", 12, 0, 4},
            {11, 3, 3, "合上 5050 接地刀闸", 13, 1, 2},
        };
        for (std::size_t i = 0; i < sizeof(items) / sizeof(items[0]); ++i) {
            QList<arp::DbParam> p;
            p << arp::DbParam::integerParam(items[i].id)
              << arp::DbParam::integerParam(items[i].ticketId)
              << arp::DbParam::integerParam(items[i].idx)
              << arp::DbParam::text(QString::fromUtf8(items[i].term))
              << arp::DbParam::integerParam(items[i].yxId)
              << arp::DbParam::integerParam(items[i].operType) << arp::DbParam::integerParam(0)
              << arp::DbParam::integerParam(items[i].execType);
            if (!db->execParams(
                    QStringLiteral("INSERT INTO \"WFTICKETITEM\" (\"ID\", \"TICKETID\", "
                                   "\"ITEMINDEX\", \"OPERTERM\", \"YXID\", \"OPERTYPE\", "
                                   "\"OPERRESULT\", \"EXECUTETYPE\") "
                                   "VALUES (?, ?, ?, ?, ?, ?, ?, ?)"),
                    p, error)) {
                return false;
            }
        }
    }
    if (!tableRowCount(db, "WFTYPICALTICKET", &cnt, error)) {
        return false;
    }
    if (cnt == 0) {
        const struct {
            int id;
            const char *name;
            int bayId;
            int voltId;
        } typicals[] = {
            {2, "844 出线运行转冷备用", 1, 1},
            {3, "505 集电线运行转检修", 5, 2},
        };
        for (std::size_t i = 0; i < sizeof(typicals) / sizeof(typicals[0]); ++i) {
            QList<arp::DbParam> p;
            p << arp::DbParam::integerParam(typicals[i].id)
              << arp::DbParam::text(QString::fromUtf8(typicals[i].name))
              << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(typicals[i].bayId)
              << arp::DbParam::integerParam(typicals[i].voltId)
              << arp::DbParam::text(StudioUi::tr("正常运行方式"))
              << arp::DbParam::text(StudioUi::tr("值班甲"))
              << arp::DbParam::text(StudioUi::tr("值班乙"))
              << arp::DbParam::text(StudioUi::tr("值长")) << arp::DbParam::text(now)
              << arp::DbParam::integerParam(2);
            if (!db->execParams(
                    QStringLiteral("INSERT INTO \"WFTYPICALTICKET\" (\"ID\", "
                                   "\"WFTYPICALTICKETNAME\", \"SITEID\", \"BAYID\", \"VOLTAGEID\", "
                                   "\"RUNMODE\", \"OPERATOR\", \"SUPERVISOR\", \"WATCH\", "
                                   "\"CREATETIME\", \"CREATETICKETMODE\") "
                                   "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"),
                    p, error)) {
                return false;
            }
        }
    }
    return true;
}

/* 生成示例光伏电站 5 分钟级真实形态采样值（白天抛物线发电、电压微波动、温度随负荷变化、电量递增）。 */
double sampleCurveValue(int sigType, int sigId, const QString &sigName, int slot, int dayOffset) {
    const double hour = (slot * 5.0) / 60.0;
    const double solar = (hour >= 6.0 && hour <= 18.5)
                             ? std::sin(((hour - 6.0) / 12.5) * kPi)
                             : 0.0;
    const double dayScale = dayOffset == 0 ? 1.0 : 0.94;
    const double ripple = 1.0 + 0.015 * std::sin(slot * 0.27 + sigId * 0.7);
    if (sigType == 3) {
        // 844 上网电量：按白天出力积分单调递增。
        const double base = dayOffset == 0 ? 12300.0 : 12120.0;
        const double progress =
            hour <= 6.0 ? 0.0
                        : (hour >= 18.5 ? 1.0 : 0.5 * (1.0 - std::cos(((hour - 6.0) / 12.5) * kPi)));
        return base + progress * 186.5 * dayScale;
    }
    if (sigName.contains(QStringLiteral("油面温度"))) {
        return (47.5 + (sigId == 2 ? 1.4 : 0.0) + 11.0 * solar * dayScale) * ripple;
    }
    if (sigName.contains(QStringLiteral("绕组温度"))) {
        return (53.0 + 14.5 * solar * dayScale) * ripple;
    }
    if (sigName.contains(QStringLiteral("档位"))) {
        return (hour >= 10.0 && hour <= 15.0) ? 10.0 : 9.0;
    }
    if (sigName.endsWith(QStringLiteral(" Uab"))) {
        const double base = sigId <= 8 ? 110.8 : 35.2;
        return base + (sigId <= 8 ? 0.9 : 0.35) * std::sin(hour * 0.5 + sigId);
    }
    if (sigName.endsWith(QStringLiteral(" Ua")) || sigName.endsWith(QStringLiteral(" Ub")) ||
        sigName.endsWith(QStringLiteral(" Uc"))) {
        const double base = sigId <= 8 ? 64.0 : 20.35;
        return base + (sigId <= 8 ? 0.45 : 0.18) * std::sin(hour * 0.5 + sigId);
    }
    if (sigName.endsWith(QStringLiteral(" Fr"))) {
        return 50.0 + 0.03 * std::sin(slot * 0.15);
    }
    if (sigName.endsWith(QStringLiteral(" P"))) {
        if (sigId == 10 || sigId == 39) {  // 844 / 501 汇总有功
            return 35.6 * solar * dayScale * ripple;
        }
        if (sigId == 43) {  // SVG 有功损耗
            return 0.12 + 0.04 * solar;
        }
        if (sigId == 47) {  // 站用变
            return 0.28 + 0.08 * solar;
        }
        // 集电线 503/505/507/509
        const double peak = 7.6 + ((sigId / 4) % 4) * 0.45;
        return peak * solar * dayScale * ripple;
    }
    if (sigName.endsWith(QStringLiteral(" Ia"))) {
        if (sigId == 9 || sigId == 38) {
            return (12.0 + 185.0 * solar * dayScale) * ripple;
        }
        if (sigId == 42) {
            return 68.0 + 12.0 * solar;
        }
        if (sigId == 46) {
            return 16.5 + 3.0 * solar;
        }
        return (5.0 + (120.0 + ((sigId / 4) % 4) * 7.0) * solar * dayScale) * ripple;
    }
    if (sigName.endsWith(QStringLiteral(" Q"))) {
        return (sigId == 44 ? 4.2 : 0.45) + 1.1 * solar * dayScale;
    }
    if (sigName.endsWith(QStringLiteral(" COS"))) {
        return solar > 0.05 ? 0.992 : 0.965;
    }
    return 10.0 * ripple;
}

bool seedSampleHistoryData(arp::db::Database *db, QString *error) {
    qint64 cnt = 0;
    if (!tableRowCount(db, "HTDAYSTORE_DATA", &cnt, error)) {
        return false;
    }
    if (cnt > 0) {
        return true;
    }
    QList<arp::DbRow> regs;
    if (!db->queryRows(QStringLiteral("SELECT \"ID\", \"SIGTYPE\", \"SIGID\", \"SIGNAME\", "
                                      "\"STOREMODE\", \"STOREPERIOD\", \"BAYNAME\" "
                                      "FROM \"HTDAYSTORE\" ORDER BY \"ID\""),
                       QList<arp::DbParam>(), &regs, error)) {
        return false;
    }
    if (regs.isEmpty()) {
        return true;
    }
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const QDate today = QDateTime::fromMSecsSinceEpoch(nowMs).date();
    QList<arp::hisstore::Segment> segments;
    for (int d = -1; d <= 0; ++d) {
        const QDate date = today.addDays(d);
        const qint64 dayStartMs = QDateTime(date, QTime(0, 0, 0)).toMSecsSinceEpoch();
        for (int r = 0; r < regs.size(); ++r) {
            const arp::DbRow &row = regs.at(r);
            const qint64 linkId = row.at(0).toInteger();
            const int sigType = static_cast<int>(row.at(1).toInteger());
            const int sigId = static_cast<int>(row.at(2).toInteger());
            const QString sigName = row.at(3).text();
            const int storeMode = static_cast<int>(row.at(4).toInteger());
            const int periodMin = qMax(1, static_cast<int>(row.at(5).toInteger()));
            const QString bayName = row.at(6).text();
            if (storeMode != 1 || bayName.contains(QStringLiteral("#5"))) {
                // 保持第 8 间隔（#5 光伏集电线）离线缺数，便于在报表与曲线里直观看到缺数效果。
                continue;
            }
            arp::hisstore::DayRecord record(dayStartMs, periodMin);
            arp::hisstore::Segment seg;
            seg.linkId = linkId;
            seg.storeMode = 1;
            seg.startMs = dayStartMs;
            seg.periodMs = static_cast<qint64>(periodMin) * 60000;
            seg.energy = (sigType == 3);
            const int slotCount = record.slotCount();
            seg.points.reserve(slotCount);
            for (int s = 0; s < slotCount; ++s) {
                const qint64 t = record.slotStartMs(s);
                // 当天只预置到当前时刻以前，不生成未来时段数据，也不占用后续实时采样槽位。
                if (d == 0 && t > nowMs) {
                    break;
                }
                const double val = sampleCurveValue(sigType, sigId, sigName, s, d);
                record.addSample(t, val, true);
                seg.points.append(arp::hisstore::HistoryPoint(t, val, 0));
            }
            seg.stats = record.stats();
            segments.append(seg);
        }
    }
    if (segments.isEmpty()) {
        return true;
    }
    arp::hisstore::RelationalBackend backend(db);
    return backend.writeSegments(segments, error);
}

/* 预置 1 套库内日报模板与 2 张可直接运行的示例日报（关联真实 HTDAYSTORE 登记 + 公式汇总行）。 */
bool seedSampleReports(arp::db::Database *db, QString *error) {
    qint64 modelCount = 0;
    qint64 reportCount = 0;
    if (!tableRowCount(db, "REPORTMODEL", &modelCount, error) ||
        !tableRowCount(db, "REPORTINFOU", &reportCount, error)) {
        return false;
    }
    if (modelCount > 0 && reportCount > 0) {
        return true;
    }
    QList<arp::DbRow> regRows;
    if (!db->queryRows(QStringLiteral("SELECT \"ID\", \"SIGTYPE\", \"SIGID\", \"SIGNAME\", "
                                      "\"STOREMODE\", \"STOREPERIOD\", \"SITENAME\", \"BAYNAME\", "
                                      "\"EQUIPNAME\" FROM \"HTDAYSTORE\" ORDER BY \"ID\""),
                       QList<arp::DbParam>(), &regRows, error)) {
        return false;
    }
    QHash<qint64, arp::report::HTDAYSTORE> regById;
    for (int i = 0; i < regRows.size(); ++i) {
        const arp::DbRow &r = regRows.at(i);
        arp::report::HTDAYSTORE item;
        item.ID = r.at(0).toInteger();
        item.SIGTYPE = r.at(1).toInteger();
        item.SIGID = r.at(2).toInteger();
        item.SIGNAME = r.at(3).text();
        item.STOREMODE = r.at(4).toInteger();
        item.STOREPERIOD = r.at(5).toInteger();
        item.SITENAME = r.at(6).text();
        item.BAYNAME = r.at(7).text();
        item.EQUIPNAME = r.at(8).text();
        regById.insert(item.ID, item);
    }
    if (modelCount == 0) {
        arp::report::ReportTemplateStore tplStore(db);
        arp::report::ReportDocument tpl = arp::report::ReportTemplateStore::builtInLayout(
            arp::report::kReportTypeDaily, StudioUi::tr("光伏电站运行日报模板"));
        qint64 tplId = 0;
        if (!tplStore.save(tpl, &tplId, error)) {
            return false;
        }
    }
    if (reportCount == 0 && regById.size() >= 50) {
        arp::report::ReportRepository repo(db);
        const auto buildDaily = [&regById, &repo, error](const QString &name,
                                                         const QList<qint64> &regIds,
                                                         const QStringList &colTitles,
                                                         const QStringList &units) -> bool {
            arp::report::ReportDocument doc = arp::report::ReportTemplateStore::createReport(
                arp::report::ReportTemplateStore::builtInLayout(arp::report::kReportTypeDaily, name),
                name, 1);
            const int cols = regIds.size() + 1;
            doc.resize(34, qMax(cols, 8));
            doc.cellAt(0, 0).text = name;
            doc.unmergeCells(QRect(0, 0, doc.colCount(), 1));
            doc.mergeCells(QRect(0, 0, cols, 1));
            doc.unmergeCells(QRect(0, 1, doc.colCount(), 1));
            doc.mergeCells(QRect(0, 1, cols, 1));
            doc.unmergeCells(QRect(1, 2, doc.colCount() - 1, 1));
            for (int c = 1; c < doc.colCount(); ++c) {
                doc.cellAt(2, c).text.clear();
                doc.cellAt(3, c).text.clear();
                doc.cellAt(4, c).text.clear();
            }
            doc.cellAt(2, 1).text = StudioUi::tr("主要运行量测");
            if (cols > 2) {
                doc.mergeCells(QRect(1, 2, cols - 1, 1));
            }
            doc.cellAt(2, 1).bold = true;
            doc.cellAt(2, 1).hAlign = 2;
            arp::report::ReportSignalMapper::fillTimeAxis(&doc, QRect(0, 5, 1, 24), 0, false);
            for (int i = 0; i < regIds.size(); ++i) {
                const int col = i + 1;
                doc.cellAt(3, col).text = colTitles.at(i);
                doc.cellAt(3, col).bold = true;
                doc.cellAt(3, col).hAlign = 2;
                doc.cellAt(4, col).text = units.at(i);
                doc.cellAt(4, col).hAlign = 2;
                if (regById.contains(regIds.at(i))) {
                    const arp::report::HTDAYSTORE reg = regById.value(regIds.at(i));
                    const int statCode = reg.SIGTYPE == 3 ? arp::report::kStatDayPowerHourEnergy
                                                          : arp::report::kStatDayAnalogHour;
                    arp::report::ReportSignalMapper::applyStatBindings(
                        &doc, QRect(col, 5, 1, 24), QList<arp::report::HTDAYSTORE>() << reg,
                        statCode, 0, 2);
                }
                const QString colL = arp::report::ReportCell::colLetter(col);
                const QString range = colL + QStringLiteral("6:") + colL + QStringLiteral("29");
                doc.cellAt(29, col).cellType = arp::report::kCellTypeFormula;
                doc.cellAt(29, col).formula = QStringLiteral("=MAX(") + range + QLatin1Char(')');
                doc.cellAt(29, col).decimalPlaces = 2;
                doc.cellAt(30, col).cellType = arp::report::kCellTypeFormula;
                doc.cellAt(30, col).formula = QStringLiteral("=MIN(") + range + QLatin1Char(')');
                doc.cellAt(30, col).decimalPlaces = 2;
                doc.cellAt(31, col).cellType = arp::report::kCellTypeFormula;
                doc.cellAt(31, col).formula = QStringLiteral("=AVERAGE(") + range + QLatin1Char(')');
                doc.cellAt(31, col).decimalPlaces = 2;
            }
            doc.cellAt(29, 0).text = StudioUi::tr("最大");
            doc.cellAt(30, 0).text = StudioUi::tr("最小");
            doc.cellAt(31, 0).text = StudioUi::tr("平均");
            for (int r = 29; r <= 31; ++r) {
                doc.cellAt(r, 0).bold = true;
                doc.cellAt(r, 0).hAlign = 2;
            }
            return repo.saveReport(&doc, error);
        };
        if (!buildDaily(StudioUi::tr("测试站运行日报"),
                        QList<qint64>() << 16 << 10 << 19 << 23 << 27 << 31 << 50,
                        QStringList() << QStringLiteral("35kV Uab") << QStringLiteral("844 P")
                                      << QStringLiteral("503 P") << QStringLiteral("505 P")
                                      << QStringLiteral("507 P") << QStringLiteral("509 P")
                                      << StudioUi::tr("上网电量"),
                        QStringList() << QStringLiteral("kV") << QStringLiteral("MW")
                                      << QStringLiteral("MW") << QStringLiteral("MW")
                                      << QStringLiteral("MW") << QStringLiteral("MW")
                                      << QStringLiteral("MWh"))) {
            return false;
        }
        if (!buildDaily(StudioUi::tr("#1 主变运行日报"),
                        QList<qint64>() << 1 << 2 << 3 << 4 << 8 << 9,
                        QStringList() << StudioUi::tr("油面温度1") << StudioUi::tr("油面温度2")
                                      << StudioUi::tr("绕组温度") << StudioUi::tr("档位")
                                      << QStringLiteral("110kV Uab") << QStringLiteral("844 Ia"),
                        QStringList() << QStringLiteral("℃") << QStringLiteral("℃")
                                      << QStringLiteral("℃") << QString()
                                      << QStringLiteral("kV") << QStringLiteral("A"))) {
            return false;
        }
    }
    return true;
}

/* 预置当天近期告警与历史事件，使客户端告警窗、历史事件查询连库即可看到完整分类记录。 */
bool seedSampleEvents(arp::db::Database *db, QString *error) {
    const QDateTime now = QDateTime::currentDateTime();
    const auto ts = [&now](int minsAgo) {
        return now.addSecs(-minsAgo * 60).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    };
    const QString site = StudioUi::tr("测试站");
    qint64 cnt = 0;

    if (!tableRowCount(db, "HTCOSLOG", &cnt, error)) {
        return false;
    }
    if (cnt == 0) {
        const struct {
            int id;
            const char *bay;
            const char *equip;
            int yxId;
            const char *yxName;
            int oldV;
            int newV;
            int mins;
            int bayId;
            int eqId;
            int ack;
        } rows[] = {
            {1, "#1 接地站用变", "515 断路器", 26, "515 位置", 1, 0, 180, 11, 35, 1},
            {2, "#1 接地站用变", "5150 接地刀闸", 27, "5150 位置", 0, 1, 175, 11, 36, 1},
            {3, "#1 SVG", "5133 隔离开关", 22, "5133 位置", 1, 0, 45, 9, 28, 0},
        };
        for (std::size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
            QList<arp::DbParam> p;
            p << arp::DbParam::integerParam(rows[i].id) << arp::DbParam::integerParam(0)
              << arp::DbParam::text(site) << arp::DbParam::text(QString::fromUtf8(rows[i].bay))
              << arp::DbParam::text(QString::fromUtf8(rows[i].equip))
              << arp::DbParam::integerParam(rows[i].yxId)
              << arp::DbParam::text(QString::fromUtf8(rows[i].yxName))
              << arp::DbParam::integerParam(rows[i].oldV)
              << arp::DbParam::integerParam(rows[i].newV)
              << arp::DbParam::text(ts(rows[i].mins)) << arp::DbParam::integerParam(rows[i].bayId)
              << arp::DbParam::integerParam(rows[i].eqId) << arp::DbParam::integerParam(120)
              << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(rows[i].ack)
              << arp::DbParam::text(rows[i].ack ? StudioUi::tr("值班甲") : QString());
            if (!db->execParams(
                    QStringLiteral("INSERT INTO \"HTCOSLOG\" (\"LOCALID\", \"REMOTEID\", "
                                   "\"SITENAME\", \"BAYNAME\", \"EQUIPNAME\", \"YXID\", "
                                   "\"YXNAME\", \"OLDVALUE\", \"NEWVALUE\", \"STARTTIME\", "
                                   "\"BAYID\", \"EQUIPID\", \"MSEC\", \"SITEID\", \"FLAGACK\", "
                                   "\"ACKPERSON\") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"),
                    p, error)) {
                return false;
            }
        }
    }
    if (!tableRowCount(db, "HTSOELOG", &cnt, error)) {
        return false;
    }
    if (cnt == 0) {
        QList<arp::DbParam> p;
        p << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(0)
          << arp::DbParam::text(site) << arp::DbParam::text(StudioUi::tr("#1 接地站用变"))
          << arp::DbParam::text(StudioUi::tr("515 断路器")) << arp::DbParam::integerParam(26)
          << arp::DbParam::text(StudioUi::tr("515 位置")) << arp::DbParam::integerParam(0)
          << arp::DbParam::text(StudioUi::tr("分闸")) << arp::DbParam::text(ts(180))
          << arp::DbParam::integerParam(35) << arp::DbParam::integerParam(1)
          << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(11)
          << arp::DbParam::integerParam(35) << arp::DbParam::text(StudioUi::tr("值班甲"));
        if (!db->execParams(
                QStringLiteral("INSERT INTO \"HTSOELOG\" (\"LOCALID\", \"REMOTEID\", \"SITENAME\", "
                               "\"BAYNAME\", \"EQUIPNAME\", \"YXID\", \"YXNAME\", \"VALUETYPE\", "
                               "\"EVENTNAME\", \"STARTTIME\", \"STARTMS\", \"FLAGACK\", "
                               "\"SITEID\", \"BAYID\", \"EQUIPID\", \"ACKPERSON\") "
                               "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"),
                p, error)) {
            return false;
        }
    }
    if (!tableRowCount(db, "HTBREAKLIMITLOG", &cnt, error)) {
        return false;
    }
    if (cnt == 0) {
        QList<arp::DbParam> p;
        p << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(0)
          << arp::DbParam::text(site) << arp::DbParam::text(StudioUi::tr("#1 主变"))
          << arp::DbParam::text(StudioUi::tr("#1 主变")) << arp::DbParam::integerParam(1)
          << arp::DbParam::integerParam(1) << arp::DbParam::text(StudioUi::tr("#1 主变 油面温度 1"))
          << arp::DbParam::integerParam(1) << arp::DbParam::text(StudioUi::tr("越上限"))
          << arp::DbParam::text(ts(95)) << arp::DbParam::text(ts(70))
          << arp::DbParam::realParam(75.0) << arp::DbParam::realParam(76.4)
          << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(1)
          << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(2)
          << arp::DbParam::integerParam(10) << arp::DbParam::realParam(72.8)
          << arp::DbParam::text(StudioUi::tr("值班甲"));
        if (!db->execParams(
                QStringLiteral("INSERT INTO \"HTBREAKLIMITLOG\" (\"LOCALID\", \"REMOTEID\", "
                               "\"SITENAME\", \"BAYNAME\", \"EQUIPNAME\", \"SIGTYPE\", "
                               "\"SIGNALID\", \"SIGNALNAME\", \"BREAKLIMITTYPE\", \"EVENTNAME\", "
                               "\"STARTTIME\", \"ENDTIME\", \"LIMITVALUE\", \"BREAKVALUE\", "
                               "\"RECOVERD\", \"FLAGACK\", \"SITEID\", \"BAYID\", \"EQUIPID\", "
                               "\"RECOVERVALUE\", \"ACKPERSON\") "
                               "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"),
                p, error)) {
            return false;
        }
    }
    if (!tableRowCount(db, "HTRLYSOELOG", &cnt, error)) {
        return false;
    }
    if (cnt == 0) {
        QList<arp::DbParam> p;
        p << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(0)
          << arp::DbParam::text(site) << arp::DbParam::text(StudioUi::tr("110kV 出线"))
          << arp::DbParam::text(StudioUi::tr("844 断路器"))
          << arp::DbParam::text(StudioUi::tr("110kV 出线 测控"))
          << arp::DbParam::text(StudioUi::tr("装置自检正常"))
          << arp::DbParam::text(StudioUi::tr("过流一段")) << arp::DbParam::text(QStringLiteral("0.0"))
          << arp::DbParam::text(QStringLiteral("A")) << arp::DbParam::text(ts(210))
          << arp::DbParam::integerParam(10) << arp::DbParam::integerParam(1)
          << arp::DbParam::integerParam(10) << arp::DbParam::integerParam(1)
          << arp::DbParam::integerParam(0);
        if (!db->execParams(
                QStringLiteral("INSERT INTO \"HTRLYSOELOG\" (\"LOCALID\", \"REMOTEID\", "
                               "\"SITENAME\", \"BAYNAME\", \"EQUIPNAME\", \"UNITNAME\", "
                               "\"EVENTNAME\", \"FAULTNAME\", \"FAULTVALUE\", \"MEASURE\", "
                               "\"STARTTIME\", \"STARTMS\", \"FLAGACK\", \"FRONTERALIAID\", "
                               "\"EVENTSEQID\", \"EVENTKIND\") "
                               "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"),
                p, error)) {
            return false;
        }
    }
    if (!tableRowCount(db, "HTOPERATIONLOG", &cnt, error)) {
        return false;
    }
    if (cnt == 0) {
        QList<arp::DbParam> p;
        p << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(0)
          << arp::DbParam::text(site) << arp::DbParam::text(StudioUi::tr("#1 接地站用变"))
          << arp::DbParam::text(StudioUi::tr("515 断路器")) << arp::DbParam::integerParam(10)
          << arp::DbParam::text(StudioUi::tr("515 遥控")) << arp::DbParam::integerParam(0)
          << arp::DbParam::integerParam(0) << arp::DbParam::text(ts(181))
          << arp::DbParam::text(StudioUi::tr("值班甲"))
          << arp::DbParam::text(StudioUi::tr("值班乙"))
          << arp::DbParam::text(StudioUi::tr("分闸执行成功")) << arp::DbParam::integerParam(0)
          << arp::DbParam::integerParam(1);
        if (!db->execParams(
                QStringLiteral("INSERT INTO \"HTOPERATIONLOG\" (\"LOCALID\", \"REMOTEID\", "
                               "\"SITENAME\", \"BAYNAME\", \"EQUIPNAME\", \"CTRLSIGID\", "
                               "\"CTRLSIGNAME\", \"OPERTYPE\", \"OPERVALUE\", \"STARTTIME\", "
                               "\"OPERATORNAME\", \"SUPERVISORNAME\", \"OPERATIONMSG\", "
                               "\"OPERATIONRESULT\", \"FLAGACK\") "
                               "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"),
                p, error)) {
            return false;
        }
    }
    if (!tableRowCount(db, "HTUSERLOG", &cnt, error)) {
        return false;
    }
    if (cnt == 0) {
        QList<arp::DbParam> p;
        p << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(0)
          << arp::DbParam::text(StudioUi::tr("值班甲")) << arp::DbParam::text(ts(240))
          << arp::DbParam::integerParam(1) << arp::DbParam::text(StudioUi::tr("值班登录"));
        if (!db->execParams(
                QStringLiteral("INSERT INTO \"HTUSERLOG\" (\"LOCALID\", \"REMOTEID\", "
                               "\"USERNAME\", \"STARTTIME\", \"LOGTYPE\", \"LOGTYPENAME\") "
                               "VALUES (?, ?, ?, ?, ?, ?)"),
                p, error)) {
            return false;
        }
    }
    if (!tableRowCount(db, "SYSERRORINFO", &cnt, error)) {
        return false;
    }
    if (cnt == 0) {
        QList<arp::DbParam> p;
        p << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(0)
          << arp::DbParam::text(site) << arp::DbParam::text(StudioUi::tr("#5 光伏集电线 测控"))
          << arp::DbParam::text(StudioUi::tr("装置通讯中断（测试离线间隔）"))
          << arp::DbParam::text(ts(30)) << arp::DbParam::integerParam(0);
        if (!db->execParams(
                QStringLiteral("INSERT INTO \"SYSERRORINFO\" (\"LOCALID\", \"REMOTEID\", "
                               "\"SITENAME\", \"SOURCENAME\", \"ERRORINFO\", \"STARTTIME\", "
                               "\"FLAGACK\") VALUES (?, ?, ?, ?, ?, ?, ?)"),
                p, error)) {
            return false;
        }
    }
    return true;
}

/* 预置示例计算量（全站光伏总有功）与逻辑或组合遥信（全站事故总）。 */
bool seedSampleCalc(arp::db::Database *db, QString *error) {
    qint64 cnt = 0;
    if (!tableRowCount(db, "RTCALCULATION", &cnt, error)) {
        return false;
    }
    if (cnt == 0) {
        const QByteArray expr("yc(19) + yc(23) + yc(27) + yc(31) + yc(35)");
        QList<arp::DbParam> p;
        p << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(1)
          << arp::DbParam::integerParam(5) << arp::DbParam::integerParam(1)
          << arp::DbParam::integerParam(10) << arp::DbParam::bytes(expr);
        if (!db->execParams(
                QStringLiteral("INSERT INTO \"RTCALCULATION\" (\"CALCID\", \"SITEID\", "
                               "\"EQUIPID\", \"SIGNALTYPE\", \"SIGNALID\", \"EXPRESSION\") "
                               "VALUES (?, ?, ?, ?, ?, ?)"),
                p, error)) {
            return false;
        }
    }
    if (!tableRowCount(db, "SIGYXANDOR", &cnt, error)) {
        return false;
    }
    if (cnt == 0) {
        QList<arp::DbParam> head;
        head << arp::DbParam::integerParam(1) << arp::DbParam::text(StudioUi::tr("全站事故总合并"))
             << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(10)
             << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(1)
             << arp::DbParam::text(StudioUi::tr("全站事故总")) << arp::DbParam::integerParam(1)
             << arp::DbParam::integerParam(0) << arp::DbParam::integerParam(0)
             << arp::DbParam::integerParam(1);
        if (!db->execParams(
                QStringLiteral("INSERT INTO \"SIGYXANDOR\" (\"ID\", \"SIGNAME\", \"SITEID\", "
                               "\"NODEALIAID\", \"UNITID\", \"CHANNELID\", \"CHANNELNAME\", "
                               "\"SIGTYPE\", \"DELAYCLOSE\", \"DELAYOPEN\", \"CALSIGTYPE\") "
                               "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"),
                head, error)) {
            return false;
        }
        const struct {
            int id;
            int unitId;
            int chId;
            const char *unitName;
            const char *chName;
        } members[] = {
            {1, 1, 4, "110kV 出线 测控", "844 位置"},
            {2, 4, 10, "#1 光伏集电线 测控", "503 位置"},
            {3, 5, 12, "#2 光伏集电线 测控", "505 位置"},
        };
        for (std::size_t i = 0; i < sizeof(members) / sizeof(members[0]); ++i) {
            QList<arp::DbParam> m;
            m << arp::DbParam::integerParam(members[i].id) << arp::DbParam::integerParam(1)
              << arp::DbParam::integerParam(members[i].id)
              << arp::DbParam::integerParam(members[i].id)
              << arp::DbParam::integerParam(members[i].unitId)
              << arp::DbParam::integerParam(members[i].chId)
              << arp::DbParam::text(QString::fromUtf8(members[i].unitName))
              << arp::DbParam::text(QString::fromUtf8(members[i].chName))
              << arp::DbParam::integerParam(1) << arp::DbParam::integerParam(1);
            if (!db->execParams(
                    QStringLiteral("INSERT INTO \"SIGYXANDOR_CONTENT\" (\"ID\", \"SIGYXANDORID\", "
                                   "\"SEQID\", \"HTSEQID\", \"UNITID\", \"CHANNELID\", "
                                   "\"UNITNAME\", \"CHANNELNAME\", \"VALIDFLAG\", \"SIGTYPE\") "
                                   "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"),
                    m, error)) {
                return false;
            }
        }
    }
    return true;
}

}  // namespace

void registerOtherModules(StudioRegistry *registry) {
    arp::canvas::registerStudio(registry);
    arp::report::registerStudio(registry);
    arp::commcfg::registerStudio(registry);
    arp::agvc::registerStudio(registry);
}

StudioProduct studioProduct() {
    StudioProduct product;
    product.title = StudioUi::tr("组态工具");
    product.program = QStringLiteral("arp_studio");
    product.summary =
        StudioUi::tr("数据库组态、图形组态、报表组态、通讯组态、程序化操作组态与 AGVC 控制组态。");
    product.registerModules = [](StudioRegistry *registry) {
        registerStudio(registry);
        registerOtherModules(registry);
    };
    return product;
}

bool seedSamplePicture(arp::db::Database *db, QString *error) {
    if (db == nullptr || !db->isOpen()) {
        return true;
    }
    return seedPictureIfEmpty(db, error) && seedSampleWf(db, error) &&
           seedSampleHistoryData(db, error) && seedSampleReports(db, error) &&
           seedSampleEvents(db, error) && seedSampleCalc(db, error);
}

}  // namespace studio
}  // namespace arp
