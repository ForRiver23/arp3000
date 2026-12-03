#ifndef ARP_STUDIO_PARAM_SPEC_H
#define ARP_STUDIO_PARAM_SPEC_H

#include "arp/studio/export.h"

#include <QString>
#include <QStringList>
#include <QVector>

namespace arp {
namespace studio {

class StudioStore;
struct ColumnDef;

enum class ParamKind { Integer, Number, Text, Choice, ReadOnly };

/* 选项的取值来自数据行：遥信、遥测、遥控、遥设、厂站、间隔、设备、装置、模板、节点名。 */
/* FrontAlias：通讯类节点（isCommNodeType）的逻辑号，后台校时设置用。 */
enum class ParamSource {
    None,
    Digital,
    Analog,
    Control,
    ArpSet,
    Site,
    Bay,
    Equip,
    Unit,
    UnitModel,
    NodeName,
    FrontAlias
};

struct ParamChoice {
    QString value;
    QString text;
};

/*
 * 参数表单的一项：名称、取值、单位、取值范围。column 是所在表的原列名。
 * 名称和取值范围按 NS3000 组态工具的对话框查证，出处和推断的地方见 qt/src/studio/README.md。
 */
struct ParamSpec {
    QString column;
    QString label;
    QString unit;
    ParamKind kind = ParamKind::Text;
    bool hasRange = false;
    qlonglong minimum = 0;
    qlonglong maximum = 0;
    QVector<ParamChoice> choices;
    ParamSource source = ParamSource::None;
    bool ipAddress = false;
    QString note;
    /* 只显示不能改（选项仍按名称显示）：装置建好以后，厂站、二次设备模板不在装置参数里改。 */
    bool readOnly = false;
    /* 数据行选项只取 filterColumn 等于 filterValue 的行，例如装置的所属间隔只列本厂站的间隔。 */
    QString filterColumn;
    QString filterValue;
};

/* 系统组态下的参数页。which 是 pageKey 冒号后的部分。 */
struct SysParamPage {
    QString which;
    QString title;
    QString table;
};
ARP_STUDIO_CORE_EXPORT QVector<SysParamPage> sysParamPages();
ARP_STUDIO_CORE_EXPORT QVector<ParamSpec> sysParamSpecs(const QString &which);

/* 网络配置里一个节点（RTNODEINFO 一行）的参数。commOnly 为假时不列通讯节点才用的两项
 * （SERVERLINKYD 后台主动连接、DOUBLEMAINORMAINSLAVE 双主运行模式），普通服务器、客户端等用它。 */
ARP_STUDIO_CORE_EXPORT QVector<ParamSpec> nodeParamSpecs(bool commOnly = true);

/* 承担对上、对下规约通讯的节点类型（RTNODEINFO.NODETYPE）：1 前置机、9 远动工作站、11 总控、
 * 12 规约转换器、13 保护管理机、14 保信子站。只有它们进通讯组态的「通讯节点」；
 * 0 未配置、2 服务器、3 客户端、4 配置客户端、5 网关、6 浏览客户端、7 保护工程师站、
 * 8 WEB 服务器、10 五防客户端只在「网络配置」里维护 IP 与类型。 */
ARP_STUDIO_CORE_EXPORT bool isCommNodeType(int nodeType);
ARP_STUDIO_CORE_EXPORT bool isCommNodeType(const QString &raw);

/* 按表结构列出全部列（BLOB 列不列），外键列换成数据行选项。skip 里的列不列。 */
ARP_STUDIO_CORE_EXPORT QVector<ParamSpec> tableParamSpecs(const QString &table, const QStringList &skip = QStringList());

/* 取值范围一列的文字。 */
ARP_STUDIO_CORE_EXPORT QString rangeText(const ParamSpec &spec, const ColumnDef *column);
/* 某个取值显示成什么：选项显示选项文字，其余原样。 */
ARP_STUDIO_CORE_EXPORT QString displayText(const ParamSpec &spec, const StudioStore *store, const QString &value);
/* 选项：固定选项加上来自数据行的选项。 */
ARP_STUDIO_CORE_EXPORT QVector<ParamChoice> choicesOf(const ParamSpec &spec, const StudioStore *store);
/* 按列类型、取值范围、地址格式校验。通过返回空串，否则返回原因。 */
ARP_STUDIO_CORE_EXPORT QString checkParam(const ParamSpec &spec, const QString &table, const QString &value);

}  // namespace studio
}  // namespace arp

#endif
