#ifndef ARP_MODEL_RECORD_H
#define ARP_MODEL_RECORD_H

#include "arp/model/export.h"

#include <memory>

// GHLXAGC 模型行。列只来自 oracle_structure.sql，不增列。
// 数值：标识、标志、序号、类型、地址、计次、功能码用 qint64。
// 测量值、限值、死区、系数、变比、标度、定值、倍率用 double。
// 导出中的 NUMBER 多数不带小数标度；带大于 0 的小数标度，或 FLOAT，也用 double。
// 时间用 QDateTime，文本用 QString，BLOB 用 QByteArray。
// 不包含用户表，不保存口令。
// 中文装置模板表没有表号，名字写在 unit_device.h 的注释里。

namespace arp
{

enum class TableId
{
    // 一次设备
    CFGSITE,
    CFGBAY,
    CFGEQUIP,
    STDVOLTAGETYPE,
    STDEQUIPTYPE,
    STDVALUNIT,
    CFGCVT,
    // 装置
    CFGUNITMODEL,
    RTUNITINFO,
    RTUNITINFO1,
    // 四遥与计算
    RTANALOG,
    RTDIGITAL,
    RTCONTROL,
    RTPOWER,
    ARPSET,
    RTCALCULATION,
    RTSCRIPTEXPRESSINFO,
    FUNCTABLE,
    RTCOMPOSITESIGNAL,
    SIGYXANDOR,
    SIGYXANDOR_CONTENT
};

// 按表号持有一条空记录。表号无法识别时，createRow 返回空指针。
class ARP_MODEL_EXPORT AnyRow
{
public:
    virtual ~AnyRow();

    virtual TableId tableId() const = 0;
    virtual const char *tableName() const = 0;

protected:
    AnyRow();

private:
    AnyRow(const AnyRow &) = delete;
    AnyRow &operator=(const AnyRow &) = delete;
};

template <typename Row>
class RowBox : public AnyRow
{
public:
    RowBox()
    {
        row_.reset(new Row());
    }

    TableId tableId() const override
    {
        return Row::tableId();
    }

    const char *tableName() const override
    {
        return Row::tableName();
    }

    Row &get()
    {
        return *row_;
    }

    const Row &get() const
    {
        return *row_;
    }

private:
    std::unique_ptr<Row> row_;
};

template <typename Row>
Row *rowOf(AnyRow *any)
{
    RowBox<Row> *box = dynamic_cast<RowBox<Row> *>(any);
    if (box == nullptr) {
        return nullptr;
    }
    return &box->get();
}

template <typename Row>
const Row *rowOf(const AnyRow *any)
{
    const RowBox<Row> *box = dynamic_cast<const RowBox<Row> *>(any);
    if (box == nullptr) {
        return nullptr;
    }
    return &box->get();
}

ARP_MODEL_EXPORT std::unique_ptr<AnyRow> createRow(TableId id);

// 表号对应的 Oracle 表名。无法识别时返回空指针。
ARP_MODEL_EXPORT const char *tableNameOf(TableId id);

} // namespace arp

#endif
