#ifndef ARP_CLIENT_PLACE_SIGN_DIALOG_H
#define ARP_CLIENT_PLACE_SIGN_DIALOG_H

#include "arp/operate/sign_types.h"

#include <QDialog>
#include <QList>
#include <QPointF>
#include <QString>
#include <QtGlobal>

class QPushButton;
class QTableWidget;

namespace arp {
namespace ui {
class StatusLabel;
class WrapLabel;
}  // namespace ui

namespace client {

class WfService;

/*
 * 主接线图右键「挂牌…」（docs/ui/wf-client.md 第 4 节）：给一个一次设备挂一块安全标示牌。
 * 列出全部标示牌模板（CFGSIGNMODEL：名称、闭锁说明 BANTYPE、作用范围 BANOBJECT），挂牌人是当前登录
 * 用户；「挂牌」经 SignStore::placeSign 写 HISSIGNDATA，并按当前画面名与图元坐标写 SIGNDATA
 * （主接线图显示用），成功后 WfService::reloadSigns 刷新挂牌快照，主接线图角标随之出来。
 * 同一设备可以叠加多块。要值班员或维护登录。
 */
class PlaceSignDialog : public QDialog {
    Q_OBJECT

public:
    /* PICNAME 是当前画面的文件名（SIGNDATA.PICNAME），pos 是图元在画面上的坐标。 */
    PlaceSignDialog(WfService *service, qint64 EQUIPID, const QString &PICNAME, const QPointF &pos,
                    QWidget *parent = nullptr);

    int modelCount() const;
    /* 选中模板（CFGSIGNMODEL.SIGNID）；没有这个模板时返回假。 */
    bool selectModel(qint64 SIGNID);
    qint64 selectedModel() const;
    /* 挂上选中的模板。成功后 placed() 是写进库的 HISSIGNDATA 行。 */
    bool place(QString *error);
    /* 选中的牌作用范围不是本设备（所属间隔、全站）时挂牌前的确认文字；本设备的牌为空。 */
    QString scopeConfirmText() const;
    const arp::HISSIGNDATA &placed() const { return m_placed; }
    /* 结论一行（自检用）。 */
    QString message() const;

signals:
    /* 挂牌已落库，挂牌快照已刷新。 */
    void signPlaced(qint64 EQUIPID, qint64 signHistoryId);

private:
    void build();
    void refreshExisting();
    void refreshActions();
    bool allowed(QString *error) const;
    void setMessage(const QString &text, bool failed);

    WfService *m_service;
    qint64 m_equip;
    QString m_picName;
    QPointF m_pos;
    QList<arp::CFGSIGNMODEL> m_models;
    arp::HISSIGNDATA m_placed;
    QTableWidget *m_table;
    ui::WrapLabel *m_existing;
    ui::WrapLabel *m_description;
    ui::StatusLabel *m_status;
    QPushButton *m_place;
};

}  // namespace client
}  // namespace arp

#endif
