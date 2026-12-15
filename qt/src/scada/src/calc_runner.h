#ifndef ARP_SCADA_CALC_RUNNER_H
#define ARP_SCADA_CALC_RUNNER_H

#include "arp/calc/calculation_program.h"
#include "arp/calc/engine.h"
#include "arp/calc/point_source.h"
#include "arp/calc/value.h"
#include "arp/rtdb/capacity_warning.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QPair>
#include <QSet>
#include <QString>
#include <QtGlobal>

#include <cstdint>
#include <vector>

namespace arp {
namespace scada {

// 实时计算：arp_calc 的引擎接实时库。对应 NS3000 的 cal_analysis。
//
// - 取点：yc、yx、ym 读实时库断面（品质按 quality::blocksValue 判断能不能用，不能用时脚本拿到缺数），
//   calc(号) 取计算量的结果：这一轮已经算过的取这一轮的，还没算到的取上一轮的。
// - 顺序：按 CALCID 升序起步。某个计算量读到了这一轮还没算到的 calc(号)，就记下这条依赖，
//   这一轮结束后按记下的依赖重排（被依赖的先算），之后同一轮里就能拿到新值。依赖成环的按 CALCID 顺序，
//   环里读到的是上一轮的值（计算量引用自己就是取自己上一轮的值）。
// - 写回：结果写到点表里 CALCID 指向这个计算量的点（RTANALOG、RTDIGITAL、RTPOWER 的 CALCID 列），
//   和前置一样走 writeYc、writeYx、writeYm（写断面并入队，scada 照常判越限、变位），时标是这一轮的时刻。
//   缺数、错误写成品质无效（值取断面上原来的值）；遥信的结果必须是 0 到 3 的整数，否则也按品质无效。
//   值和品质与上次写的相同就不写；写失败（队列满）的下一轮再写。因容量被拒（点数到上限、队列满）时
//   在标准错误说明是实时库容量不够、上限多大（同一种问题每分钟最多一条）。
class CalcRunner : public calc::PointSource {
public:
    // memoryBytes 是引擎的内存上限：编译好的计算量常驻引擎（简单表达式每个约 0.6 KB），上限要按计算量的多少给。
    CalcRunner(rtdb::RtdbMng *realtime, qint64 memoryBytes);
    ~CalcRunner() override;

    // 引擎没建起来时为假，原因见 error。
    bool ready(QString *error) const;

    bool addFunction(const QString &name, const QByteArray &lua, QString *error);
    bool addCalculation(qint64 calcId, const QByteArray &lua, QString *error);
    bool hasCalculation(qint64 calcId) const;
    // 计算量 calcId 的结果写到这个点。
    void addTarget(qint64 calcId, calc::PointType pointType, qint64 pointId);

    int calculationCount() const;
    int targetCount() const;
    qint64 memoryInUse() const;
    // 引擎内存已用到上限的四分之三以上：再登记多半因内存不够失败（每次分配失败还要整次回收，很慢）。
    bool memoryNearLimit() const;

    // 算一轮，结果写回目标点。nowMs 是写回的时标（纪元毫秒）。
    void runCycle(qint64 nowMs);
    // 头一轮之前调（启动、由备升主后）：每个计算量的「上一轮结果」先取它第一个目标点断面上的值
    // （品质可用时），再空算一轮（不写）记下 calc(号) 的依赖、排好顺序，然后恢复结果。
    // 不这样做，头一轮里引用后面计算量或引用自己上一轮的计算量拿不到值，目标点会被写成品质无效一轮。
    void prime();
    // 忘掉上次写过的值：下一轮每个目标点都写一次（备机升主时用）。
    void forgetWritten();

    bool readPoint(calc::PointType type, qint64 id, calc::PointValue *out) override;

    // 最近一轮的结果（还没算过返回假）。
    bool result(qint64 calcId, calc::Value *out) const;
    // 当前的求值顺序（CALCID）。
    QList<qint64> order() const;

    qint64 cycles() const;
    qint64 writes() const;
    qint64 writeFailures() const;
    int reorders() const;

private:
    CalcRunner(const CalcRunner &) = delete;
    CalcRunner &operator=(const CalcRunner &) = delete;

    struct Result {
        calc::Value value;
        qint64 quality = 0;
        qint64 cycle = 0;
    };

    struct Written {
        double value = 0.0;
        qint64 status = 0;
    };

    struct CachedPoint {
        bool present = false;
        calc::PointValue value;
    };

    typedef QPair<int, qint64> PointKey;

    // 按当前顺序算一遍；write 为假时只算不写（prime 用）。
    void evaluateAll(qint64 nowMs, bool write);
    // 每轮开始前把已知输入点整批读进本轮缓存，避免逐点跨进程加锁。
    void prefetchInputs();
    void cacheWrittenPoint(calc::PointType pointType, qint64 pointId, double value, qint64 status);
    bool readDirect(calc::PointType type, qint64 id, calc::PointValue *out) const;
    void writeTargets(qint64 calcId, const calc::Value &value, qint64 propagatedQuality,
                      qint64 nowMs);
    bool writePoint(calc::PointType pointType, qint64 pointId, double value, qint64 status,
                    qint64 nowMs);
    double imageValue(calc::PointType pointType, qint64 pointId) const;
    void rebuildOrder();

    rtdb::RtdbMng *m_realtime;
    rtdb::CapacityWarning m_capacityWarning;
    // 引擎在前：CalculationProgram 析构时要用引擎释放句柄。
    calc::Engine m_engine;
    calc::CalculationProgram m_program;
    QSet<qint64> m_registered;
    QList<qint64> m_order;
    QHash<qint64, Result> m_results;
    // 计算量 → 它读到过的、当时还没算到的计算量。
    QHash<qint64, QSet<qint64>> m_dependencies;
    QHash<qint64, QList<QPair<calc::PointType, qint64>>> m_targets;
    QHash<PointKey, Written> m_written;
    // 表达式读到过的断面点号，供每轮开始前整批读取。
    QSet<qint64> m_analogInputSet;
    QSet<qint64> m_digitalInputSet;
    QSet<qint64> m_powerInputSet;
    std::vector<std::int64_t> m_analogInputIds;
    std::vector<std::int64_t> m_digitalInputIds;
    std::vector<std::int64_t> m_powerInputIds;
    QHash<qint64, CachedPoint> m_cycleAnalog;
    QHash<qint64, CachedPoint> m_cycleDigital;
    QHash<qint64, CachedPoint> m_cyclePower;
    qint64 m_cycle;
    // 这一轮正在算的计算量；不在一轮里时 m_evaluating 为假。
    bool m_evaluating;
    qint64 m_current;
    qint64 m_currentPropagatedQuality;
    // 登记了新的计算量、或这一轮记下了新的依赖：下一轮开始前重排。
    bool m_orderDirty;
    bool m_newDependency;
    qint64 m_writes;
    qint64 m_writeFailures;
    int m_reorders;
};

}  // namespace scada
}  // namespace arp

#endif
