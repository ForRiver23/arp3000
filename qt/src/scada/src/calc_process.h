#ifndef ARP_SCADA_CALC_PROCESS_H
#define ARP_SCADA_CALC_PROCESS_H

#include "expression_syntax.h"

#include <QElapsedTimer>
#include <QString>
#include <QtGlobal>

#include <memory>

namespace arp {
namespace db {
class Database;
}
namespace operate {
class ConfigWatch;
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
// 由备变主时下一轮把每个目标点都写一次。在线改了配置（段头的配置版本变了，改的是函数表、计算量或
// 三张点表）时按新配置另建一个计算器，装好、预热（CalcRunner::prime）后换下旧的，运行中不重启。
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
    // 新建一个计算器并装好配置；失败时返回空，error 是原因。
    std::unique_ptr<CalcRunner> build(arp::db::Database *db, QString *error);
    // 段头的配置版本变了、改的表本进程用到时重装：成功时换下 *runner。
    void followConfig(std::unique_ptr<CalcRunner> *runner, arp::operate::ConfigWatch *watch);
    void loop(std::unique_ptr<CalcRunner> *runner, arp::operate::ConfigWatch *watch);
    // 记下装配置时的版本（先记再装）。
    void markLoaded(arp::db::Database *db, arp::operate::ConfigWatch *watch);

    CalcOptions m_options;
    // 换下的计算器累计的轮数、写次数与写失败次数（退出时的统计算总数）。
    qint64 m_doneCycles;
    qint64 m_doneWrites;
    qint64 m_doneFailures;
    // 在线改了配置、库连不上时的重试间隔计时。
    QElapsedTimer m_configRetry;
};

}  // namespace scada
}  // namespace arp

#endif
