#ifndef ARP_STUDIO_PARAM_SPEC_H
#define ARP_STUDIO_PARAM_SPEC_H

#include <QString>
#include <QStringList>
#include <QVector>

namespace arp {
namespace studio {

class StudioStore;
struct ColumnDef;

enum class ParamKind { Integer, Number, Text, Choice, ReadOnly };

/* 选项的取值来自数据行：遥信点、厂站、间隔、装置、模板、节点名。 */
enum class ParamSource { None, Digital, Site, Bay, Unit, UnitModel, NodeName };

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
};

/* 系统组态下的参数页。which 是 pageKey 冒号后的部分。 */
struct SysParamPage {
    QString which;
    QString title;
    QString table;
};
QVector<SysParamPage> sysParamPages();
QVector<ParamSpec> sysParamSpecs(const QString &which);

/* 网络配置里一个节点（RTNODEINFO 一行）的参数。 */
QVector<ParamSpec> nodeParamSpecs();

/* 按表结构列出全部列（BLOB 列不列），外键列换成数据行选项。skip 里的列不列。 */
QVector<ParamSpec> tableParamSpecs(const QString &table, const QStringList &skip = QStringList());

/* 取值范围一列的文字。 */
QString rangeText(const ParamSpec &spec, const ColumnDef *column);
/* 某个取值显示成什么：选项显示选项文字，其余原样。 */
QString displayText(const ParamSpec &spec, const StudioStore *store, const QString &value);
/* 选项：固定选项加上来自数据行的选项。 */
QVector<ParamChoice> choicesOf(const ParamSpec &spec, const StudioStore *store);
/* 按列类型、取值范围、地址格式校验。通过返回空串，否则返回原因。 */
QString checkParam(const ParamSpec &spec, const QString &table, const QString &value);

}  // namespace studio
}  // namespace arp

#endif
