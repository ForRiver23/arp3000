#ifndef ARP_SCADA_CALC_PROCESS_H
#define ARP_SCADA_CALC_PROCESS_H

#include "expression_syntax.h"

#include <QString>
#include <QtGlobal>

namespace arp {
namespace db {
class Database;
}

namespace scada {

class CalcRunner;

struct CalcOptions {
    QString instance;
    QString dbConfigPath;
    ExpressionSyntax syntax = ExpressionSyntax::Lua;
    // 计算周期（真实毫秒）。固定周期，一轮算得比周期长时下一轮紧接着开始。
    int periodMs = 1000;
    // 计算引擎的内存上限（MB）。编译好的计算量常驻，10 万个简单表达式约 58 MB。
    int memoryMb = 256;
    qint64 runForMs = 0;
};

// arp_rtcalc 进程（对应 NS3000 的 cal_analysis）：附着实时库，从库里装入函数表、计算量与写回目标，
// 按周期算一轮（CalcRunner）。跟随实时库段头的节点角色：备机不算不写（断面由主机同步过来），
// 由备变主时下一轮把每个目标点都写一次。配置只在启动时装入，在线改库后重启本进程生效。
class CalcProcess {
public:
    explicit CalcProcess(const CalcOptions &options);

    // 返回进程退出码：0 正常；2 附着实时库失败；3 连不上库；4 装载失败或引擎建不起来。
    // （命令行参数错是 1，由 main 返回。）
    int run();

    // 请求停止。信号处理函数调用它，主循环看到后收尾退出。
    static void requestStop();

private:
    CalcProcess(const CalcProcess &) = delete;
    CalcProcess &operator=(const CalcProcess &) = delete;

    bool attachRealtime(QString *error);
    bool connectDb(arp::db::Database *db, QString *error);
    bool load(arp::db::Database *db, CalcRunner *runner, QString *error);
    void loop(CalcRunner *runner);

    CalcOptions m_options;
};

}  // namespace scada
}  // namespace arp

#endif
