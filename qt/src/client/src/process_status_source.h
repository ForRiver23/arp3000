#ifndef ARP_CLIENT_PROCESS_STATUS_SOURCE_H
#define ARP_CLIENT_PROCESS_STATUS_SOURCE_H

#include <QList>
#include <QString>
#include <QStringList>

namespace arp {
namespace client {

/* 进程守护报告的一个受管进程。state 取 pending、starting、ready、restarting、failed、stopped、blocked。 */
struct ProcessEntry {
    QString name;
    QString state;
    int restarts;
    qint64 uptimeMs;
    QString lastExit;
    QString reason;
};

/* 进程状态来源。底栏只显示这里给出的状态；取不到时显示原因，不显示假状态。 */
class ProcessStatusSource {
public:
    virtual ~ProcessStatusSource();

    virtual bool fetch(QList<ProcessEntry> *entries, QString *error) const = 0;
};

/* 读 arp_launcher 的本地状态套接字。连不上时返回 false，错误文字为「进程守护未运行」。 */
class LauncherStatusSource : public ProcessStatusSource {
public:
    explicit LauncherStatusSource(const QString &statusName);

    bool fetch(QList<ProcessEntry> *entries, QString *error) const override;

    /* 解析快照文本行：首行「arp_launcher_status 1」，每进程一行，末行 end。格式不符返回 false。 */
    static bool parseLines(const QStringList &lines, QList<ProcessEntry> *entries, QString *error);

private:
    QString m_statusName;
};

} // namespace client
} // namespace arp

#endif
