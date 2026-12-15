#ifndef ARP_REPORT_AUTO_PRINTER_H
#define ARP_REPORT_AUTO_PRINTER_H

#include "arp/report/export.h"

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QtGlobal>

class QSettings;
class QTimer;

namespace arp {

namespace db {
class Database;
}

namespace report {

/*
 * 定时自动打印。对打开了自动打印的报表（ISAUTOPRINT = 1），每到「上一个周期结束后的打印时刻」
 * （日报：每天 PRINTTIME 打前一天；月报：每月 1 日 PRINTTIME 打上个月；年报：1 月 1 日打上一年），
 * 运行上一个周期、打印（份数取 PRINTCOPIES，页面设置取本机记住的），再存一份运行结果到报表存档（WEBREPORT）。
 *
 * 由 arp_client 承载：打印机接在值班工作站上，打印要走工作站的桌面会话和打印队列，arp_client 在这些机器上常驻；
 * 后台进程（scada、hisstore、front、launcher）可能跑在没有打印机、没有桌面会话的服务器上，也不该链接界面和打印模块。
 * 多台工作站都开着 arp_client 时，只在一台上打开自动打印（本机设置 isEnabledOnThisMachine），避免重复打印。
 *
 * 不重打：同一进程里打过的不再打；重启后看报表存档，本周期已有打印时刻之后的存档就算打过。
 * 打印失败不记为打过，下次检查（缺省每分钟）再试。
 */
class ARP_REPORT_EXPORT AutoPrinter : public QObject {
    Q_OBJECT

public:
    explicit AutoPrinter(arp::db::Database *db, QObject *parent = nullptr);
    ~AutoPrinter() override;

    /* 本机是否承担自动打印（QSettings 的 report/autoPrint，缺省否）。 */
    static bool isEnabledOnThisMachine(QSettings *settings = nullptr);
    static void setEnabledOnThisMachine(bool enabled, QSettings *settings = nullptr);

    /* 不送打印机，改为在目录里生成 PDF（没有打印机的机器和自检用）。空串恢复送缺省打印机。 */
    void setPdfDirectory(const QString &directory);
    /* 页面设置从这里读；为空时用缺省的 QSettings。不拥有它。 */
    void setSettings(QSettings *settings);

    void start(int intervalMs = 60000);
    void stop();

    /* 按 now 检查一次，返回这次打印的报表数。messages 收集失败原因，可为空指针。 */
    int checkNow(const QDateTime &now, QStringList *messages = nullptr);

signals:
    void reportPrinted(qint64 reportId, const QString &title);
    /* message 是给操作员看的业务说法（如「自动打印失败：打印机不可用」），底层原文只写日志。
     * reportId 为 0 时是整张报表清单读取失败，不属于某一张报表。 */
    void reportFailed(qint64 reportId, const QString &message);

private slots:
    void onTimer();

private:
    bool printOne(qint64 reportId, const QDateTime &now, QString *error, bool *printed);

    arp::db::Database *m_db;
    QSettings *m_settings;
    QString m_pdfDirectory;
    QTimer *m_timer;
    QSet<QString> m_done;
    QHash<QString, QDateTime> m_backoffUntil;
    /* 清单读取失败是否已经提示过；读成功后复位，恢复后再失败会再提示。 */
    bool m_listFailureShown;
};

} // namespace report
} // namespace arp

#endif
