#ifndef ARP_WF_DEVICE_CHECKER_H
#define ARP_WF_DEVICE_CHECKER_H

#include "arp/wf/export.h"

#include "arp/wf/checker.h"

#include <QList>
#include <QObject>
#include <QTimer>
#include <QtGlobal>

namespace arp {
namespace wf {

class DeviceDriver;
struct DeviceAnswer;

// 独立五防装置：经 DeviceDriver 向五防机请求允许或禁止，不看本系统的断面。
// 一问一答：请求排队，上一个请求应答、超时或断线后才发下一个。
// 超时（应答时间内没有应答）、断线（等应答时连接断开）、没连上，一律不通过，wfResult 为五防不可用。
class ARP_WF_EXPORT DeviceChecker : public QObject, public Checker {
    Q_OBJECT
public:
    // config、driver 不归本类所有。
    DeviceChecker(const WfConfig *config, DeviceDriver *driver, QObject *parent = nullptr);
    ~DeviceChecker() override;

    void setAnswerTimeoutMs(int ms);
    int answerTimeoutMs() const;

    void check(const OperationRequest &request, const StateView &view, Callback done) override;

private:
    struct Pending {
        OperationRequest request;
        Callback done;
        quint32 sequence;
    };

    void sendNext();
    void finishCurrent(const CheckResult &result);
    void failAll(const CheckResult &result);
    void onAnswered(const DeviceAnswer &answer);
    void onDisconnected();
    void onTimeout();
    CheckResult resultOfAnswer(const DeviceAnswer &answer) const;

    const WfConfig *m_config;
    DeviceDriver *m_driver;
    QList<Pending> m_queue;  // 第一个是在等应答的那个（m_waiting 为真时）
    bool m_waiting;
    quint32 m_nextSequence;
    int m_timeoutMs;
    QTimer m_timer;
};

}  // namespace wf
}  // namespace arp

#endif
