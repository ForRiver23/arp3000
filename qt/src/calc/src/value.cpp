#include "arp/calc/value.h"

#include "arp/calc/point_source.h"

namespace arp {
namespace calc {

Value::Value()
    : kind(Kind::Missing)
    , number(0.0)
{
}

Value Value::makeNumber(double value)
{
    Value out;
    out.kind = Kind::Number;
    out.number = value;
    return out;
}

Value Value::makeMissing()
{
    return Value();
}

Value Value::makeError(const QString &message)
{
    Value out;
    out.kind = Kind::Error;
    out.message = message;
    return out;
}

Value Value::makeBlank()
{
    Value out;
    out.kind = Kind::Blank;
    return out;
}

Value Value::makeText(const QString &value)
{
    Value out;
    out.kind = Kind::Text;
    out.text = value;
    return out;
}

PointSource::~PointSource()
{
}

} // namespace calc
} // namespace arp
