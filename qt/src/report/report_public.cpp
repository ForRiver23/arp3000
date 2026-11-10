#include "report_public.h"

#include "report_formula.h"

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
