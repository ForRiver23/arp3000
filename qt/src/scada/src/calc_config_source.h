#ifndef ARP_SCADA_CALC_CONFIG_SOURCE_H
#define ARP_SCADA_CALC_CONFIG_SOURCE_H

#include "expression_syntax.h"

#include <QString>
#include <QStringList>

namespace arp {
namespace db {
class Database;
}

namespace scada {

class CalcRunner;

// 装载结果：登记了多少，哪些行没登记（原因写给运行维护人员看日志）。
struct CalcLoadReport {
    int functions = 0;
    int calculations = 0;
    int targets = 0;
    QStringList problems;
};

// 实时计算的配置：从库里读出函数表、计算量与写回目标，转成 Lua 后登记进 CalcRunner。
//   FUNCTABLE      NAME、EXPRESSION（BLOB，UTF-8 文本）：公共函数；
//   RTCALCULATION  CALCID、EXPRESSION（BLOB，UTF-8 文本）：计算量；
//   RTANALOG、RTDIGITAL、RTPOWER 的 CALCID（大于 0）：结果写回的点。
// 只读这几列，不读写中间码列（MIDCODE 等，原系统的格式未知）。arp_config 还没有这几张表的装载接口，
// 这里先用参数化查询直接读（标识符不加引号，与 arp_config 相同），接口有了以后换成它。
// 一行转不了、编译不过、目标指向没登记的计算量，都记进 problems 并跳过，不挡其他行。
// 查询失败返回假（error 给出原因）。
class CalcConfigSource {
public:
    // 装载用到的表（在线改了配置时，改了这些表才重装，见 arp/operate/config_watch.h）。
    static QStringList tables();

    static bool load(arp::db::Database *db, ExpressionSyntax syntax, CalcRunner *runner,
                     CalcLoadReport *report, QString *error);
};

}  // namespace scada
}  // namespace arp

#endif
