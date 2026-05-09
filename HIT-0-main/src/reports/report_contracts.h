#pragma once

#include <string>
#include <vector>

#include "core/types.h"

using namespace std;

namespace hospital::reports {

struct FeeItem {
    string name;
    int amount = 0;
    bool count_in_revenue = true;
};

struct RevenueBreakdown {
    int exam_fee = 0;
    int dispensed_prescription_fee = 0;
    int pending_prescription_fee = 0;
    int settled_inpatient_fee = 0;
};

struct InpatientSummary {
    string inpatient_id;
    string consultation_id;
    string patient_id;
    string ward_id;
    string bed_id;
    string ward_type;
    int settled_amount = 0;
    int pending_amount = 0;
    int deposit_balance = 0;
    int daily_rate_cents = 0;
    int stay_cost_cents = 0;
    string admitted_at;
    string expected_discharge_date;
    string last_settlement_at;
    string actual_discharge_at;
    int total_days = 0;
    int suggested_top_up = 0;
    bool low_balance_warning = false;
    bool auto_settled = false;
    string patient_name;
};

struct BedUtilizationRow {
    string ward_id;
    string department;
    string ward_type;
    int total_beds = 0;
    int occupied_beds = 0;
    int maintenance_beds = 0;
    int available_beds = 0;
    int utilization_percent = 0;
};

struct DoctorWorkloadRow {
    string doctor_id;
    string department;
    int registration_count = 0;
    int consultation_count = 0;
    int exam_count = 0;
    int prescription_count = 0;
    string doctor_name;
};

struct DrugInventoryRow {
    string drug_id;
    string drug_name;
    int dispensed_quantity = 0;
    int stock = 0;
    int low_stock_threshold = 0;
};

struct DebtAlertRow {
    string inpatient_id;
    string patient_id;
    int deposit_balance = 0;
    int pending_amount = 0;
    int suggested_top_up = 0;
    string last_settlement_at;
    string patient_name;
};

struct DischargeStatementLine {
    string item;
    int amount = 0;
};

struct DischargeStatement {
    string inpatient_id;
    string patient_id;
    string admitted_at;
    string discharged_at;
    int deposit_paid = 0;
    int settled_amount = 0;
    int pending_amount = 0;
    int final_balance = 0;
    vector<DischargeStatementLine> lines;
    string patient_name;
};

struct ReportAccessContext {
    core::Role role = core::Role::kPatient;
    string department;
    string operator_id;
    string patient_id;
};

}  // namespace hospital::reports
