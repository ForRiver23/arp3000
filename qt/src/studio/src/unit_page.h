#ifndef ARP_STUDIO_UNIT_PAGE_H
#define ARP_STUDIO_UNIT_PAGE_H

#include "arp/studio/export.h"

#include "arp/studio/record_page.h"
#include "bay_dialogs.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QVector>

class QAction;
class QPushButton;
class QStandardItemModel;
class QTableView;
class QUndoCommand;

namespace arp {
namespace studio {

class ParamForm;
class RecordBuffer;
class RecordGrid;
class StudioContext;

/*
 * 装置页（pageKey「db.unit:<UNITID>」）：一台二次设备的全部配置。间隔只建间隔，间隔里有哪些装置、装置的
 * 点表和一次设备都在这里配（用户 2026-11-25「间隔只创建间隔
 * 间隔内多少设备与设备点表信息均在二次设备内配置」）：
 *   装置参数；遥测、遥信、遥控、遥脉、遥设五张点表（按 UNITID 过滤）；一次设备（CFGEQUIP.LINKUNITID
 *   指向本装置的，精简列表、弹窗添加编辑，开关、刀闸连带位置遥信与关联遥控）。
 * 工具条上另有：信号导入…（按本装置的模板按需导入）、应用间隔变比（所属间隔的
 * PT、CT）、批量设置历史存储、
 * 批量关联一次设备、设置状态信号。全部改动进同一个撤销栈，保存时同一个事务写库；遥测、遥脉的存储方式、
 * 周期在同一次保存里同步 HTDAYSTORE 的登记。
 * 厂站、模板建好后只读（模板决定点表与 61850
 * 变量关联）；所属间隔只列本厂站的间隔，改了间隔保存时问要不要把名下的点和一次设备一起移过去；改了
 * 61850 装置的 IED 名，点的 MMS 变量名前缀跟着换。新加的点、设备按
 * 装置参数里现在的厂站、间隔、模板、逻辑节点带缺省值。
 */
class ARP_STUDIO_CORE_EXPORT UnitPage : public RecordPage {
public:
    UnitPage(const QString &key, const QString &unitId, StudioContext *context,
             QWidget *parent = nullptr);

    QString unitId() const { return m_unitId; }
    RecordGrid *pointGrid(const QString &table) const;
    RecordBuffer *equipBuffer() const;

    /* 按本装置配好的信号导入框：「已导入」按页里的点表算（含还没保存的），导入名查同间隔同类点重名。
     * 父对象是 parent，调用方负责删。 */
    SignalImportDialog *createImportDialog(QWidget *parent);
    /* 信号导入的结果加进各点表（重编主键，进撤销栈，保存时一起写库）。返回加了几个点。 */
    int importPoints(const QVector<ImportedPoint> &points);

    enum class Ratio { Pt, Ct, PtCt, Clear };
    /* 遥测、遥脉：把所属间隔的 PT、CT、PT×CT 或 0 写进 lines 这几行的变比（PTORCT，arp_scada
     * 当乘数用）。 */
    bool applyRatio(RecordGrid *grid, const QList<int> &lines, Ratio ratio, QString *error);
    /* 遥测、遥脉：lines 这几行的存储方式（0 不存储、1 分钟级、2 秒级）与周期。分钟级的周期要整除
     * 1440。 */
    bool applyStorage(RecordGrid *grid, const QList<int> &lines, int mode, int period,
                      QString *error);
    /* lines 这几行的所属一次设备。 */
    int linkEquip(RecordGrid *grid, const QList<int> &lines, const QString &equipId);
    /* 新加（equipId 为空）或改一台一次设备，连同 STATEYXID、RTDIGITAL.EQUIPID、RTCONTROL.EQUIPID、
     * RTDIGITAL.LINKCTRLID 四处（改绑、清空时旧点的引用一并清掉）。返回设备号。 */
    QString applyEquipEdit(const QString &equipId, const EquipEdit &edit);
    /* 删一台一次设备：先清掉本装置点上对它的引用，保存时先存点表、再删设备。别的装置还有点属于它时
     * 不删，error 写原因。 */
    bool removeEquip(const QString &equipId, QString *error);
    EquipEdit equipEditOf(const QString &equipId) const;
    /* 遥控的状态信号：把这个遥信的 LINKCTRLID 指向这个遥控（同一遥控别的遥信清掉）。yxId
     * 为空时只清。 */
    void setControlState(const QString &controlId, const QString &yxId);

    bool save(QString *error) override;
    void setEditable(bool editable) override;
    /* 「CFGEQUIP:<EQUIPID>」切到一次设备页签选中这台设备；其余交给 RecordPage。 */
    void focusObject(const QString &objectKey) override;

protected:
    bool beforeSave(QString *error) override;
    bool afterBuffersSaved(QString *error) override;

private:
    enum class Answer { Move, UnitOnly, Cancel };

    void addUnitForm();
    void addPointGrids();
    void addEquipSection();
    void watchChoices();
    QString formValue(const QString &column) const;
    QHash<QString, QString> carried() const;
    void refreshDefaults();
    int rowsOutside(const QString &bayId) const;
    QString bayLabel(const QString &bayId) const;
    Answer askMove(const QString &from, const QString &to, int rows);
    void moveToBay();
    void syncMountedPort();
    void renameMmsPrefix();
    QVector<ParamChoice> portChoices() const;
    QVector<ParamChoice> equipChoices() const;
    QVector<ParamChoice> controlChoices() const;
    QVector<ParamChoice> digitalChoices() const;
    QString bayCell(const char *column) const;
    int lineOf(RecordBuffer *buffer, const QString &key) const;
    void setCell(RecordBuffer *buffer, int line, const char *column, const QString &value,
                 QUndoCommand *parent);
    int outsideEquipRefs(const QString &equipId) const;
    bool syncStore(const QString &table, const QString &sigType, QString *error);
    void buildTools();
    void updateTools();
    void openImport();
    void openRatio();
    void openStorage();
    void openLinkEquip();
    void openControlState();
    void openModbusRules();
    QWidget *buildEquipTab();
    void refreshEquipList();
    void editEquip(const QString &equipId);
    void confirmRemoveEquip();
    QString selectedEquip() const;
    void selectEquip(const QString &equipId);
    QString pointName(const char *table, const QString &id) const;

    QString m_unitId;
    ParamForm *m_form;
    bool m_move;
    QString m_moveTo;
    QString m_oldIedName;
    QString m_newIedName;
    RecordGrid *m_equipGrid;
    QWidget *m_equipList;
    QStandardItemModel *m_equipModel;
    QTableView *m_equipView;
    QPushButton *m_equipAdd;
    QPushButton *m_equipEdit;
    QPushButton *m_equipRemove;
    QHash<QString, RecordGrid *> m_pointGrids;
    QAction *m_importAction;
    QAction *m_ratioAction;
    QAction *m_storageAction;
    QAction *m_linkAction;
    QAction *m_stateAction;
    QAction *m_modbusAction;
};

}  // namespace studio
}  // namespace arp

#endif
