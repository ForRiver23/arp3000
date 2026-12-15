#ifndef ARP_WF_SIGN_STORE_H
#define ARP_WF_SIGN_STORE_H

#include "arp/wf/export.h"

#include "arp/operate/sign_types.h"

#include <QCoreApplication>
#include <QList>
#include <QString>
#include <QtGlobal>

#include <functional>

namespace arp {
namespace db {
class Database;
}

namespace wf {

// 挂牌请求：MODELID 指向 CFGSIGNMODEL.SIGNID，EQUIPID 指向 CFGEQUIP.EQUIPID，CREATEPERSON 必填。
// 若给出 PICNAME（画面文件名），同一事务内顺带写入 SIGNDATA 供主接线图显示（SIGNINDEX 记 HISSIGNDATA.ID）。
struct PlaceSignRequest {
    qint64 MODELID = 0;
    qint64 EQUIPID = 0;
    QString CREATEPERSON;
    QString PICNAME;
    qint64 POINTX = 0;
    qint64 POINTY = 0;
    qint64 SIZEX = 0;
    qint64 SIZEY = 0;
    QString TEXTNAME;
};

// 挂牌结果：返回写入库的 HISSIGNDATA 行、可选 SIGNDATA 行及本次提交的改库版本号。
struct PlaceSignResult {
    arp::HISSIGNDATA historyRow;
    bool wrotePictureSign = false;
    arp::SIGNDATA pictureRow;
    qint64 configVersion = 0;
};

// 摘牌请求：支持「谁挂牌谁摘牌」权责校验；非原挂牌人摘牌在开启校验时须填写监护人/值长代摘确认。
struct RemoveSignRequest {
    qint64 signHistoryId = 0;
    QString OVERPERSON;
    QString supervisorName;
    bool requireSamePersonOrSupervisor = false;
};

// 挂牌与摘牌的数据读写（CFGSIGNMODEL、HISSIGNDATA、SIGNDATA），表与列严格来自 oracle_structure.sql。
//  - 支持同设备多牌叠加：多次挂牌各自生成独立 HISSIGNDATA 记录，互不覆盖。
//  - 挂牌/摘牌均经 OnlineModifyLog 在同一事务内提交并递增改库版本，同时在实时库已打开时立即
//    publishConfigVersion 通知 arp_scada、arp_front、arp_client 刷新挂牌与画面。
class ARP_WF_EXPORT SignStore {
    Q_DECLARE_TR_FUNCTIONS(arp::wf::SignStore)

public:
    // db 由调用方持有，必须已打开。
    explicit SignStore(db::Database *db);

    SignStore(const SignStore &) = delete;
    SignStore &operator=(const SignStore &) = delete;

    db::Database *database() const { return m_db; }

    // 可选挂牌变更即时门铃回调（除已附着 RtdbMng::bumpSignGeneration 外额外通知宿主）。
    typedef std::function<void()> SignDoorbell;
    void setSignDoorbell(const SignDoorbell &doorbell);

    // 读取全部标志牌模板（CFGSIGNMODEL，按 SIGNID 升序）。
    bool listModels(QList<arp::CFGSIGNMODEL> *out, QString *error) const;
    // 保存标志牌模板：SIGNID 已存在时更新，否则插入；同事务登记 OnlineModifyLog 并触发挂牌门铃。
    bool saveModel(const arp::CFGSIGNMODEL &model, QString *error);
    bool saveModel(const arp::CFGSIGNMODEL &model, const QString &operatorName, QString *error);

    // 读取全部在线未摘牌记录（HISSIGNDATA 中 SIGNONLINE <> 0 且 OVERTIME IS NULL，按 ID 升序）。
    bool listActiveSigns(QList<arp::HISSIGNDATA> *out, QString *error) const;
    // 读取指定设备的全部在线未摘牌记录。
    bool listActiveSignsForEquip(qint64 EQUIPID, QList<arp::HISSIGNDATA> *out, QString *error) const;

    // 挂牌：校验模板与挂牌人，原子写入 HISSIGNDATA（及可选 SIGNDATA）并记录改库版本。
    bool placeSign(const PlaceSignRequest &request, PlaceSignResult *out, QString *error);

    // 摘牌：按 HISSIGNDATA.ID 摘除指定一块在线标志牌，填写 OVERPERSON / OVERTIME 并将 SIGNONLINE 置 0；
    // 若 SIGNDATA 有对应画面牌（SIGNINDEX = signHistoryId），同步将 NOACTIVE 置 1。
    // remainingOnEquip（可为空）返回该设备上仍剩余的在线挂牌块数（用于提示同设备多牌叠加状态）。
    bool removeSign(qint64 signHistoryId, const QString &OVERPERSON, int *remainingOnEquip,
                    QString *error);
    bool removeSign(const RemoveSignRequest &request, int *remainingOnEquip, QString *error);

    // 批量摘除指定设备上的在挂标示牌（MODELID > 0 仅摘该模板，MODELID == 0 摘该设备全部在挂牌）。
    // 供操作票摘牌项执行使用；同一事务原子提交并发布配置版本。
    bool removeSignsForEquip(qint64 EQUIPID, qint64 MODELID, const QString &OVERPERSON,
                             const QString &supervisorName, int *removedCount,
                             int *remainingOnEquip, QString *error);

    // 供 WfConfigLoader / DispatchWf / ScadaConfigSource 共用的静态只读装载。
    static bool loadModels(db::Database &db, QList<arp::CFGSIGNMODEL> *out, QString *error);
    static bool loadActiveSigns(db::Database &db, QList<arp::HISSIGNDATA> *out, QString *error);

    // 外层事务统一提交后发布配置版本并递增挂牌门铃（供电脑钥匙回传归档等组合事务调用）。
    void notifySignsCommitted(qint64 version) const;

private:
    db::Database *m_db;
    SignDoorbell m_signDoorbell;
};

}  // namespace wf
}  // namespace arp

#endif
