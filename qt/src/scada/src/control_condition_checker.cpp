#include "control_condition_checker.h"

#include "arp/calc/engine.h"
#include "arp/calc/point_source.h"
#include "arp/calc/value.h"
#include "arp/config/config_loader.h"
#include "arp/config/config_row.h"
#include "arp/db/database.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/quality.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QList>

#include <cmath>

namespace arp {
namespace scada {
namespace {

QString condText(const char *source)
{
    return QCoreApplication::translate("ControlConditionChecker", source);
}

QString decodeBlobText(const QByteArray &blob)
{
    QByteArray text = blob;
    while (!text.isEmpty() && text.at(text.size() - 1) == '\0') {
        text.chop(1);
    }
    return QString::fromUtf8(text).trimmed();
}

// 实时库取点代理：与顺控 ConditionEvaluator / 五防 StateView 口径一致。
// 仅 Blocked / NonTopical / Invalid 视为不可用，允许人工置数 Substituted；
// 一旦读取到缺失或不可用测点即置 sawMissing()，杜绝 Lua `~=` / `not (==)` 在 MISSING 上误判放行。
class TrackingRtdbPointSource : public calc::PointSource {
public:
    explicit TrackingRtdbPointSource(const rtdb::RtdbMng *realtime)
        : m_realtime(realtime)
        , m_sawMissing(false)
    {
    }

    bool sawMissing() const
    {
        return m_sawMissing;
    }

    bool readPoint(calc::PointType type, qint64 id, calc::PointValue *out) override
    {
        if (m_realtime == nullptr || !m_realtime->isOpen() || out == nullptr || id <= 0) {
            m_sawMissing = true;
            return false;
        }
        if (type == calc::PointType::Analog || type == calc::PointType::Calculation) {
            rtdb::AnalogValue v = rtdb::AnalogValue::empty();
            if (!m_realtime->readYc(id, &v)) {
                m_sawMissing = true;
                return false;
            }
            out->value = v.REALVALUE;
            out->quality = v.STATUS;
            out->usable = !quality::blocksValue(v.STATUS);
            if (!out->usable) {
                m_sawMissing = true;
            }
            return true;
        }
        if (type == calc::PointType::Digital) {
            rtdb::DigitalValue v = rtdb::DigitalValue::empty();
            if (!m_realtime->readYx(id, &v)) {
                m_sawMissing = true;
                return false;
            }
            out->value = v.REALVALUE;
            out->quality = v.STATUS;
            out->usable = !quality::blocksValue(v.STATUS)
                && (v.REALVALUE == 0.0 || v.REALVALUE == 1.0);
            if (!out->usable) {
                m_sawMissing = true;
            }
            return true;
        }
        if (type == calc::PointType::Accumulator) {
            rtdb::PowerValue v = rtdb::PowerValue::empty();
            if (!m_realtime->readPower(id, &v)) {
                m_sawMissing = true;
                return false;
            }
            out->value = v.REALVALUE;
            out->quality = v.STATUS;
            out->usable = !quality::blocksValue(v.STATUS);
            if (!out->usable) {
                m_sawMissing = true;
            }
            return true;
        }
        m_sawMissing = true;
        return false;
    }

private:
    const rtdb::RtdbMng *m_realtime;
    bool m_sawMissing;
};

}  // namespace

ControlConditionChecker::ControlConditionChecker()
    : m_engine()
    , m_expressions()
    , m_handles()
    , m_compileErrors()
    , m_loaded(false)
{
}

ControlConditionChecker::~ControlConditionChecker()
{
    clearHandles();
}

void ControlConditionChecker::clearHandles()
{
    if (m_engine) {
        for (QHash<qint64, int>::const_iterator it = m_handles.constBegin();
             it != m_handles.constEnd(); ++it) {
            if (it.value() > 0) {
                m_engine->release(it.value());
            }
        }
    }
    m_handles.clear();
    m_compileErrors.clear();
}

bool ControlConditionChecker::load(arp::db::Database *db, QString *error)
{
    clearHandles();
    m_expressions.clear();
    m_engine.reset();
    m_loaded = false;

    if (db == nullptr) {
        if (error != nullptr) {
            *error = condText("加载条件表达式的数据库连接为空");
        }
        return false;
    }

    std::unique_ptr<calc::Engine> engine(new calc::Engine());
    if (!engine->isReady()) {
        if (error != nullptr) {
            *error = engine->initError();
        }
        return false;
    }

    const config::ConfigLoader loader;
    {
        QList<config::ConfigRow<arp::FUNCTABLE>> funcRows;
        if (!loader.loadFunctions(*db, &funcRows, error)) {
            return false;
        }
        for (int i = 0; i < funcRows.size(); ++i) {
            const config::ConfigRow<arp::FUNCTABLE> &item = funcRows.at(i);
            const QString name = item.row.NAME.trimmed();
            if (name.isEmpty() || item.isNull(QStringLiteral("EXPRESSION"))) {
                continue;
            }
            const QString body = decodeBlobText(item.row.EXPRESSION);
            if (body.isEmpty()) {
                continue;
            }
            QString fnError;
            engine->defineFunction(name, body, &fnError);
        }
    }

    QHash<qint64, QString> expressions;
    {
        // 主表：RTSCRIPTEXPRESSINFO（SCRIPTID -> SCRIPTEXP）
        QList<DbRow> scriptRows;
        if (!db->queryRows(QStringLiteral("SELECT \"SCRIPTID\", \"SCRIPTEXP\" "
                                          "FROM \"RTSCRIPTEXPRESSINFO\""),
                           QList<DbParam>(), &scriptRows, error)) {
            return false;
        }
        for (int i = 0; i < scriptRows.size(); ++i) {
            const DbRow &row = scriptRows.at(i);
            if (row.size() < 2) {
                continue;
            }
            qint64 scriptId = 0;
            if (!row.at(0).readInteger(&scriptId) || scriptId <= 0 || row.at(1).isNull()) {
                continue;
            }
            const QString exp = row.at(1).text().trimmed();
            if (!exp.isEmpty()) {
                expressions.insert(scriptId, exp);
            }
        }
    }
    {
        // 兜底表：RTCALCULATION（CALCID -> EXPRESSION BLOB），不覆盖 RTSCRIPTEXPRESSINFO 同号项。
        QList<config::ConfigRow<arp::RTCALCULATION>> calcRows;
        if (!loader.loadCalculations(*db, &calcRows, error)) {
            return false;
        }
        for (int i = 0; i < calcRows.size(); ++i) {
            const config::ConfigRow<arp::RTCALCULATION> &item = calcRows.at(i);
            if (item.isNull(QStringLiteral("CALCID")) || item.row.CALCID <= 0
                || item.isNull(QStringLiteral("EXPRESSION"))
                || expressions.contains(item.row.CALCID)) {
                continue;
            }
            const QString exp = decodeBlobText(item.row.EXPRESSION);
            if (!exp.isEmpty()) {
                expressions.insert(item.row.CALCID, exp);
            }
        }
    }

    m_engine = std::move(engine);
    m_expressions = expressions;
    m_loaded = true;
    return true;
}

void ControlConditionChecker::swap(ControlConditionChecker *other)
{
    if (other == nullptr) {
        return;
    }
    m_engine.swap(other->m_engine);
    m_expressions.swap(other->m_expressions);
    m_handles.swap(other->m_handles);
    m_compileErrors.swap(other->m_compileErrors);
    const bool tmpLoaded = m_loaded;
    m_loaded = other->m_loaded;
    other->m_loaded = tmpLoaded;
}

int ControlConditionChecker::compileCached(qint64 conditionExpId, const QString &expression,
                                           QString *error)
{
    const QHash<qint64, int>::const_iterator hit = m_handles.constFind(conditionExpId);
    if (hit != m_handles.constEnd()) {
        return hit.value();
    }
    const QHash<qint64, QString>::const_iterator errIt =
        m_compileErrors.constFind(conditionExpId);
    if (errIt != m_compileErrors.constEnd()) {
        if (error != nullptr) {
            *error = errIt.value();
        }
        return 0;
    }
    QString err;
    const int handle = m_engine->compileLua(expression, &err);
    if (handle <= 0) {
        m_compileErrors.insert(conditionExpId, err);
        if (error != nullptr) {
            *error = err;
        }
        return 0;
    }
    m_handles.insert(conditionExpId, handle);
    return handle;
}

bool ControlConditionChecker::evaluate(qint64 conditionExpId, const rtdb::RtdbMng *realtime,
                                       QString *detail)
{
    if (detail != nullptr) {
        detail->clear();
    }
    if (conditionExpId == 0 || conditionExpId == -1) {
        return true;
    }
    if (!m_loaded || !m_engine || !m_engine->isReady()) {
        if (detail != nullptr) {
            *detail = condText("闭锁条件计算引擎未就绪");
        }
        return false;
    }
    const QHash<qint64, QString>::const_iterator expIt = m_expressions.constFind(conditionExpId);
    if (expIt == m_expressions.constEnd()) {
        if (detail != nullptr) {
            *detail = condText("未找到闭锁条件表达式 %1").arg(conditionExpId);
        }
        return false;
    }
    QString compileError;
    const int handle = compileCached(conditionExpId, expIt.value(), &compileError);
    if (handle <= 0) {
        if (detail != nullptr) {
            *detail = condText("闭锁条件表达式 %1 编译失败：%2")
                          .arg(conditionExpId)
                          .arg(compileError);
        }
        return false;
    }

    TrackingRtdbPointSource source(realtime);
    m_engine->setPointSource(&source);
    const calc::Value val = m_engine->execute(handle);
    m_engine->setPointSource(nullptr);

    if (val.kind == calc::Value::Kind::Number) {
        if (!std::isfinite(val.number)) {
            if (detail != nullptr) {
                *detail = condText("闭锁条件表达式 %1 求值结果为非有限数").arg(conditionExpId);
            }
            return false;
        }
        if (source.sawMissing()) {
            if (detail != nullptr) {
                *detail = condText("闭锁条件表达式 %1 依赖测点缺失或品质不可用").arg(conditionExpId);
            }
            return false;
        }
        if (std::fabs(val.number) > 1e-9) {
            return true;
        }
        if (detail != nullptr) {
            *detail = condText("闭锁条件表达式 %1 求值为假").arg(conditionExpId);
        }
        return false;
    }
    if (val.kind == calc::Value::Kind::Missing || val.kind == calc::Value::Kind::Blank) {
        if (detail != nullptr) {
            *detail = condText("闭锁条件表达式 %1 依赖测点缺失或品质不可用").arg(conditionExpId);
        }
        return false;
    }
    if (detail != nullptr) {
        const QString msg = val.message.isEmpty() ? condText("求值错误") : val.message;
        *detail = condText("闭锁条件表达式 %1 执行失败：%2").arg(conditionExpId).arg(msg);
    }
    return false;
}

}  // namespace scada
}  // namespace arp
