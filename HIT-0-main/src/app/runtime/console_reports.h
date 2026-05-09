#pragma once

#include <iosfwd>
#include <string>
#include <vector>

#include "app/runtime/runtime_state.h"
#include "domain/entities.h"
namespace hospital::app::runtime {

std::vector<reports::DebtAlertRow> BuildDebtAlertsByAccess(const RuntimeState& s, const domain::Account& account);
void PrintInpatientSummaryReport(RuntimeState& s, std::ostream& out, const std::string& inpatient_id);
void PrintDischargeStatementReport(RuntimeState& s, std::ostream& out, const std::string& inpatient_id);
void PrintPatientTimelineReport(const RuntimeState& s, std::ostream& out, const std::string& patient_key);

}  // namespace hospital::app::runtime
