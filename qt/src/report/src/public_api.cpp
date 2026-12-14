#include "arp/report/public_api.h"

#include "arp/report/formula_engine.h"

namespace arp {
namespace report {

QStringList implementedFormulaFunctions()
{
    return FormulaEngine::supportedFunctions();
}

QStringList unsupportedFormulaNotes()
{
    return FormulaEngine::unsupportedFunctionsWithAlternatives();
}

} // namespace report
} // namespace arp
