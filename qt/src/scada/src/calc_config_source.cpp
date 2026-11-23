#include "calc_config_source.h"

#include "calc_runner.h"

#include "arp/calc/point_source.h"
#include "arp/config/config_loader.h"
#include "arp/config/config_row.h"

#include "arp/db/database.h"

#include <QCoreApplication>
#include <QList>

namespace arp {
namespace scada {
namespace {

QString sourceText(const char *text)
{
    return QCoreApplication::translate("CalcConfigSource", text);
}

bool loadFunctions(arp::db::Database *db, ExpressionSyntax syntax, CalcRunner *runner,
                   CalcLoadReport *report, QString *error)
{
    const config::ConfigLoader loader;
    QList<config::ConfigRow<arp::FUNCTABLE>> rows;
    if (!loader.loadFunctions(*db, &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const config::ConfigRow<arp::FUNCTABLE> &item = rows.at(i);
        const QString funcId = item.isNull(QStringLiteral("FUNCID"))
            ? QString()
            : QString::number(item.row.FUNCID);
        const QString name = item.row.NAME.trimmed();
        QByteArray lua;
        QString problem;
        if (name.isEmpty()) {
            problem = sourceText("函数名为空");
        } else if (item.isNull(QStringLiteral("EXPRESSION"))) {
            problem = sourceText("表达式为空");
        } else if (toLuaSource(syntax, ExpressionKind::Function, item.row.EXPRESSION, &lua,
                               &problem)
                   && runner->addFunction(name, lua, &problem)) {
            report->functions += 1;
            continue;
        }
        report->problems << QStringLiteral("FUNCTABLE FUNCID=%1 NAME=%2: %3")
                                .arg(funcId, name, problem);
    }
    return true;
}

bool loadCalculations(arp::db::Database *db, ExpressionSyntax syntax, CalcRunner *runner,
                      CalcLoadReport *report, QString *error)
{
    const config::ConfigLoader loader;
    QList<config::ConfigRow<arp::RTCALCULATION>> rows;
    if (!loader.loadCalculations(*db, &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        // 快到内存上限时停下：再编译多半失败，而且每次分配失败引擎都要整次回收，装载会拖到几十秒。
        if (runner->memoryNearLimit()) {
            report->problems << sourceText("计算引擎的内存上限不够，余下 %1 行计算量没有登记")
                                    .arg(rows.size() - i);
            break;
        }
        const config::ConfigRow<arp::RTCALCULATION> &item = rows.at(i);
        const bool idNull = item.isNull(QStringLiteral("CALCID"));
        const qint64 calcId = item.row.CALCID;
        QByteArray lua;
        QString problem;
        if (idNull || calcId <= 0) {
            problem = sourceText("编号为空或不大于 0");
        } else if (runner->hasCalculation(calcId)) {
            problem = sourceText("编号重复，保留前一行");
        } else if (item.isNull(QStringLiteral("EXPRESSION"))) {
            problem = sourceText("表达式为空");
        } else if (toLuaSource(syntax, ExpressionKind::Calculation, item.row.EXPRESSION, &lua,
                               &problem)
                   && runner->addCalculation(calcId, lua, &problem)) {
            report->calculations += 1;
            continue;
        }
        report->problems << QStringLiteral("RTCALCULATION CALCID=%1: %2")
                                .arg(idNull ? QString() : QString::number(calcId), problem);
    }
    return true;
}

bool loadTargets(arp::db::Database *db, const char *table, const char *idColumn,
                 calc::PointType pointType, CalcRunner *runner, CalcLoadReport *report,
                 QString *error)
{
    const QString sql = QStringLiteral("SELECT %1, CALCID FROM %2 WHERE CALCID > 0 ORDER BY %1")
                            .arg(QString::fromLatin1(idColumn), QString::fromLatin1(table));
    QList<DbRow> rows;
    if (!db->queryRows(sql, QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        qint64 pointId = 0;
        qint64 calcId = 0;
        if (!rows.at(i).at(0).readInteger(&pointId) || !rows.at(i).at(1).readInteger(&calcId)) {
            continue;
        }
        if (!runner->hasCalculation(calcId)) {
            report->problems << QStringLiteral("%1 %2=%3: %4")
                                    .arg(QString::fromLatin1(table), QString::fromLatin1(idColumn))
                                    .arg(pointId)
                                    .arg(sourceText("CALCID=%1 没有可用的计算量，不写回")
                                             .arg(calcId));
            continue;
        }
        runner->addTarget(calcId, pointType, pointId);
        report->targets += 1;
    }
    return true;
}

}  // namespace

QStringList CalcConfigSource::tables()
{
    return QStringList() << QStringLiteral("FUNCTABLE") << QStringLiteral("RTCALCULATION")
                         << QStringLiteral("RTANALOG") << QStringLiteral("RTDIGITAL")
                         << QStringLiteral("RTPOWER");
}

bool CalcConfigSource::load(arp::db::Database *db, ExpressionSyntax syntax, CalcRunner *runner,
                            CalcLoadReport *report, QString *error)
{
    return loadFunctions(db, syntax, runner, report, error)
           && loadCalculations(db, syntax, runner, report, error)
           && loadTargets(db, "RTANALOG", "YCSIGNALID", calc::PointType::Analog, runner, report,
                          error)
           && loadTargets(db, "RTDIGITAL", "YXSIGNALID", calc::PointType::Digital, runner,
                          report, error)
           && loadTargets(db, "RTPOWER", "YMSIGNALID", calc::PointType::Accumulator, runner,
                          report, error);
}

}  // namespace scada
}  // namespace arp
