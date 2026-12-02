#ifndef ARP_AGVC_PLANT_SIMULATOR_H
#define ARP_AGVC_PLANT_SIMULATOR_H

#include "arp/agvc/agvc_types.h"

#include <QtCore/QVector>

namespace arp {
namespace agvc {

// 轻量新能源/储能场站物理仿真器（一阶惯性 + 斜坡 + 母线电压灵敏度 + 频率扰动），
// 供闭环自检验证阶跃调节时间、超调量、无功置换与主备切换无扰性。
class PlantSimulator {
public:
    explicit PlantSimulator(const ObjectPackage& pkg);

    void setInitialOutput(int unitIndex, double pMw, double qMvar);
    void setBaseVoltageKv(double baseKv);
    void setVoltageSensitivityKvPerMvar(double kvPerMvar);
    void setGridFrequencyHz(double freqHz);
    void setTimeConstantSec(double tauSec);
    void setUnitOnline(int unitIndex, bool online);

    void applySetpoints(const QVector<rtdb::AutoSetpointRequest>& reqs);
    void advance(double dtSec);

    double gridPMw() const;
    double gridQMvar() const;
    double gridVKv() const;
    double gridFreqHz() const;
    double unitPMw(int unitIndex) const;
    double unitQMvar(int unitIndex) const;

    TickInput buildTickInput(qint64 nowUtcMs, qint64 nowMonoMs, int role, quint32 epoch) const;

private:
    struct SimUnit {
        double pActual;
        double qActual;
        double pCmd;
        double qCmd;
        bool hasLastSentP;
        bool hasLastSentQ;
        bool online;

        SimUnit()
            : pActual(0.0)
            , qActual(0.0)
            , pCmd(0.0)
            , qCmd(0.0)
            , hasLastSentP(false)
            , hasLastSentQ(false)
            , online(true)
        {
        }
    };

    ObjectPackage m_pkg;
    QVector<SimUnit> m_units;
    double m_baseVoltageKv;
    double m_kvPerMvar;
    double m_freqHz;
    double m_tauSec;
};

}  // namespace agvc
}  // namespace arp

#endif  // ARP_AGVC_PLANT_SIMULATOR_H
