#pragma once

#include <string>
#include <vector>

#include "core/types.h"
#include "core/operation_result.h"
#include "reports/report_contracts.h"

using namespace std;

namespace hospital::reports {

class ReportService {
public:
    int CalculateRevenue(const RevenueBreakdown& data) const;
    string RenderRevenueReport(const RevenueBreakdown& breakdown) const;
    string RenderFeeList(const vector<FeeItem>& fee_items) const;
    string RenderInpatientSummary(const InpatientSummary& summary) const;
    string RenderDoctorWorkload(const vector<DoctorWorkloadRow>& rows) const;
    string RenderDrugInventory(const vector<DrugInventoryRow>& rows) const;
    string RenderBedUtilization(const vector<BedUtilizationRow>& rows) const;
    string RenderDebtAlerts(const vector<DebtAlertRow>& rows) const;
    string RenderDischargeStatement(const DischargeStatement& statement) const;
};

}  // namespace hospital::reports
