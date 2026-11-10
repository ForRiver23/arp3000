#include "arp/model/record.h"

#include "arp/model/primary_equipment.h"
#include "arp/model/unit_device.h"
#include "arp/model/signal_calc.h"

namespace arp
{

AnyRow::AnyRow()
{
}

AnyRow::~AnyRow()
{
}

template class RowBox<CFGSITE>;
template class RowBox<CFGBAY>;
template class RowBox<CFGEQUIP>;
template class RowBox<STDVOLTAGETYPE>;
template class RowBox<STDEQUIPTYPE>;
template class RowBox<STDVALUNIT>;
template class RowBox<CFGCVT>;
template class RowBox<CFGUNITMODEL>;
template class RowBox<RTUNITINFO>;
template class RowBox<RTUNITINFO1>;
template class RowBox<RTANALOG>;
template class RowBox<RTDIGITAL>;
template class RowBox<RTCONTROL>;
template class RowBox<RTPOWER>;
template class RowBox<ARPSET>;
template class RowBox<RTCALCULATION>;
template class RowBox<RTSCRIPTEXPRESSINFO>;
template class RowBox<FUNCTABLE>;
template class RowBox<RTCOMPOSITESIGNAL>;
template class RowBox<SIGYXANDOR>;
template class RowBox<SIGYXANDOR_CONTENT>;

std::unique_ptr<AnyRow> createRow(TableId id)
{
    std::unique_ptr<AnyRow> row;
    switch (id) {
    case TableId::CFGSITE:
        row.reset(new RowBox<CFGSITE>());
        break;
    case TableId::CFGBAY:
        row.reset(new RowBox<CFGBAY>());
        break;
    case TableId::CFGEQUIP:
        row.reset(new RowBox<CFGEQUIP>());
        break;
    case TableId::STDVOLTAGETYPE:
        row.reset(new RowBox<STDVOLTAGETYPE>());
        break;
    case TableId::STDEQUIPTYPE:
        row.reset(new RowBox<STDEQUIPTYPE>());
        break;
    case TableId::STDVALUNIT:
        row.reset(new RowBox<STDVALUNIT>());
        break;
    case TableId::CFGCVT:
        row.reset(new RowBox<CFGCVT>());
        break;
    case TableId::CFGUNITMODEL:
        row.reset(new RowBox<CFGUNITMODEL>());
        break;
    case TableId::RTUNITINFO:
        row.reset(new RowBox<RTUNITINFO>());
        break;
    case TableId::RTUNITINFO1:
        row.reset(new RowBox<RTUNITINFO1>());
        break;
    case TableId::RTANALOG:
        row.reset(new RowBox<RTANALOG>());
        break;
    case TableId::RTDIGITAL:
        row.reset(new RowBox<RTDIGITAL>());
        break;
    case TableId::RTCONTROL:
        row.reset(new RowBox<RTCONTROL>());
        break;
    case TableId::RTPOWER:
        row.reset(new RowBox<RTPOWER>());
        break;
    case TableId::ARPSET:
        row.reset(new RowBox<ARPSET>());
        break;
    case TableId::RTCALCULATION:
        row.reset(new RowBox<RTCALCULATION>());
        break;
    case TableId::RTSCRIPTEXPRESSINFO:
        row.reset(new RowBox<RTSCRIPTEXPRESSINFO>());
        break;
    case TableId::FUNCTABLE:
        row.reset(new RowBox<FUNCTABLE>());
        break;
    case TableId::RTCOMPOSITESIGNAL:
        row.reset(new RowBox<RTCOMPOSITESIGNAL>());
        break;
    case TableId::SIGYXANDOR:
        row.reset(new RowBox<SIGYXANDOR>());
        break;
    case TableId::SIGYXANDOR_CONTENT:
        row.reset(new RowBox<SIGYXANDOR_CONTENT>());
        break;
    default:
        row.reset(nullptr);
        break;
    }
    return row;
}

const char *tableNameOf(TableId id)
{
    switch (id) {
    case TableId::CFGSITE:
        return "CFGSITE";
    case TableId::CFGBAY:
        return "CFGBAY";
    case TableId::CFGEQUIP:
        return "CFGEQUIP";
    case TableId::STDVOLTAGETYPE:
        return "STDVOLTAGETYPE";
    case TableId::STDEQUIPTYPE:
        return "STDEQUIPTYPE";
    case TableId::STDVALUNIT:
        return "STDVALUNIT";
    case TableId::CFGCVT:
        return "CFGCVT";
    case TableId::CFGUNITMODEL:
        return "CFGUNITMODEL";
    case TableId::RTUNITINFO:
        return "RTUNITINFO";
    case TableId::RTUNITINFO1:
        return "RTUNITINFO1";
    case TableId::RTANALOG:
        return "RTANALOG";
    case TableId::RTDIGITAL:
        return "RTDIGITAL";
    case TableId::RTCONTROL:
        return "RTCONTROL";
    case TableId::RTPOWER:
        return "RTPOWER";
    case TableId::ARPSET:
        return "ARPSET";
    case TableId::RTCALCULATION:
        return "RTCALCULATION";
    case TableId::RTSCRIPTEXPRESSINFO:
        return "RTSCRIPTEXPRESSINFO";
    case TableId::FUNCTABLE:
        return "FUNCTABLE";
    case TableId::RTCOMPOSITESIGNAL:
        return "RTCOMPOSITESIGNAL";
    case TableId::SIGYXANDOR:
        return "SIGYXANDOR";
    case TableId::SIGYXANDOR_CONTENT:
        return "SIGYXANDOR_CONTENT";
    default:
        return nullptr;
    }
}

} // namespace arp
