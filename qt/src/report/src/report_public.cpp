#include "arp/report/report_public.h"

#include "arp/report/report_formula_engine.h"

namespace arp {
namespace report {

QStringList implementedFormulaFunctions()
{
    return ReportFormulaEngine::supportedFunctions();
}

QStringList unsupportedFormulaNotes()
{
    return ReportFormulaEngine::unsupportedFunctionsWithAlternatives();
}

} // namespace report
} // namespace arp
