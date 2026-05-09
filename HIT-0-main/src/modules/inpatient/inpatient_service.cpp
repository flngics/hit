#include "modules/inpatient/inpatient_service.h"

#include <algorithm>
#include <climits>
#include <utility>

#include "app/runtime/runtime_codec.h"
#include "core/time_utils.h"

using namespace std;

namespace hospital::modules::inpatient {

namespace {

constexpr int kMaxMoneyAmount = 10000000;

const domain::Ward* FindWardById(const core::LinkedList<domain::Ward>& wards, const string& ward_id) {
    for (const auto& ward : wards) {
        if (ward.id == ward_id) {
            return &ward;
        }
    }
    return nullptr;
}

const domain::Ward* FindWardForBed(const core::LinkedList<domain::Ward>& wards, const domain::Bed& bed) {
    return FindWardById(wards, bed.ward_id);
}

domain::Bed* FindBedById(const string& bed_id, core::LinkedList<domain::Bed>* beds) {
    if (beds == nullptr) {
        return nullptr;
    }
    for (auto& bed : *beds) {
        if (bed.id == bed_id) {
            return &bed;
        }
    }
    return nullptr;
}

const domain::Consultation* FindConsultationById(const string& consultation_id,
                                                 const core::LinkedList<domain::Consultation>* consultations) {
    if (consultations == nullptr) {
        return nullptr;
    }
    for (const auto& consultation : *consultations) {
        if (consultation.id == consultation_id) {
            return &consultation;
        }
    }
    return nullptr;
}

domain::InpatientRecord* FindRecord(const string& inpatient_id, core::LinkedList<domain::InpatientRecord>* records) {
    if (records == nullptr) {
        return nullptr;
    }
    for (auto& record : *records) {
        if (record.id == inpatient_id) {
            return &record;
        }
    }
    return nullptr;
}

int CountStayDays(const domain::InpatientRecord& record) {
    if (!record.actual_discharge_at.empty()) {
        return core::CountStayDaysByDateRange(record.admitted_at, record.actual_discharge_at);
    }
    if (!record.expected_discharge_date.empty()) {
        return core::CountStayDaysByDateRange(record.admitted_at, record.expected_discharge_date);
    }
    return 1;
}

int CalculatePendingAmount(const domain::InpatientRecord& record) {
    int pending = 0;
    for (const auto& charge : record.charges) {
        if (!charge.settled) {
            pending += charge.amount;
        }
    }
    return pending;
}

int WardCapacity(core::WardType ward_type) {
    switch (ward_type) {
        case core::WardType::kGeneral: return 2;
        case core::WardType::kSingle: return 1;
        case core::WardType::kIcu: return 1;
    }
    return 1;
}

int MinimumDepositForWard(core::WardType ward_type) {
    switch (ward_type) {
        case core::WardType::kGeneral: return 1000;
        case core::WardType::kSingle: return 2000;
        case core::WardType::kIcu: return 3000;
    }
    return 1000;
}

bool IsBedAllocatable(const domain::Bed& bed) {
    return bed.status == core::BedStatus::kAvailable;
}

int CountOccupiedBedsInWard(const core::LinkedList<domain::Bed>& beds, const string& ward_id) {
    int occupied = 0;
    for (const auto& bed : beds) {
        if (bed.ward_id == ward_id && bed.status == core::BedStatus::kOccupied) {
            ++occupied;
        }
    }
    return occupied;
}

bool IsWardFullForAdmission(const domain::Ward& ward, const core::LinkedList<domain::Bed>& beds) {
    return CountOccupiedBedsInWard(beds, ward.id) >= WardCapacity(ward.type);
}

bool IsBedAssignableForAdmission(const domain::Bed& bed,
                                 const AdmitRequest& request,
                                 const core::LinkedList<domain::Ward>& wards,
                                 const core::LinkedList<domain::Bed>& beds) {
    if (!IsBedAllocatable(bed) || bed.type != request.ward_type) {
        return false;
    }
    const domain::Ward* ward = FindWardForBed(wards, bed);
    if (ward == nullptr || ward->department_code != request.department_code || ward->type != request.ward_type) {
        return false;
    }
    return !IsWardFullForAdmission(*ward, beds);
}

domain::Bed* SelectBedForAdmission(const AdmitRequest& request,
                                   const core::LinkedList<domain::Ward>& wards,
                                   core::LinkedList<domain::Bed>* beds) {
    if (beds == nullptr) {
        return nullptr;
    }

    if (!request.preferred_bed_id.empty()) {
        domain::Bed* preferred = FindBedById(request.preferred_bed_id, beds);
        if (preferred == nullptr || !IsBedAssignableForAdmission(*preferred, request, wards, *beds)) {
            return nullptr;
        }
        return preferred;
    }

    domain::Bed* selected = nullptr;
    for (auto& bed : *beds) {
        if (!IsBedAssignableForAdmission(bed, request, wards, *beds)) {
            continue;
        }
        if (selected == nullptr || bed.id < selected->id) {
            selected = &bed;
        }
    }
    return selected;
}

int ResolveWardDailyRate(const core::LinkedList<domain::Ward>& wards, const domain::InpatientRecord& record) {
    const domain::Ward* ward = FindWardById(wards, record.ward_id);
    return ward == nullptr ? 0 : ward->daily_rate_cents;
}

string ResolveWardTypeText(const core::LinkedList<domain::Ward>& wards, const domain::InpatientRecord& record) {
    const domain::Ward* ward = FindWardById(wards, record.ward_id);
    return ward == nullptr ? "" : app::runtime::WardTypeToText(ward->type);
}

void AppendStayCharge(domain::InpatientRecord* record, int amount, const string& created_at) {
    if (record == nullptr || amount <= 0) {
        return;
    }
    domain::InpatientCharge charge;
    charge.id = record->id + "-STAY-" + to_string(record->charges.size() + 1);
    charge.amount = amount;
    charge.settled = false;
    charge.created_at = created_at;
    record->charges.push_back(charge);
}

}  // namespace

InpatientService::InpatientService(core::IdGenerator* id_generator) : id_generator_(id_generator) {}

void InpatientService::SetCurrentDate(const string& current_date) {
    (void)current_date;
}

void InpatientService::SetConsultations(const core::LinkedList<domain::Consultation>* consultations) {
    consultations_ = consultations;
}

void InpatientService::SetTimestampProvider(TimestampProvider provider) {
    timestamp_provider_ = std::move(provider);
}

string InpatientService::NowSecond() const {
    if (timestamp_provider_) {
        return timestamp_provider_();
    }
    return core::BuildCurrentSecondTimestamp();
}

core::OperationResult InpatientService::Admit(const AdmitRequest& request,
                                              const core::LinkedList<domain::Ward>& wards,
                                              core::LinkedList<domain::Bed>* beds,
                                              core::LinkedList<domain::InpatientRecord>* records) const {
    return AdmitInternal(request, wards, beds, records, true);
}

core::OperationResult InpatientService::AdmitInternal(const AdmitRequest& request,
                                                      const core::LinkedList<domain::Ward>& wards,
                                                      core::LinkedList<domain::Bed>* beds,
                                                      core::LinkedList<domain::InpatientRecord>* records,
                                                      bool validate_consultation) const {
    if (request.patient_id.empty() || request.department_code.empty() || request.deposit_cents < 1000 ||
        request.deposit_cents > kMaxMoneyAmount || records == nullptr || beds == nullptr || id_generator_ == nullptr) {
        return {core::ErrorCode::kInvalidInput, "入院信息无效"};
    }
    if (validate_consultation) {
        if (request.consultation_id.empty()) {
            return {core::ErrorCode::kNotFound, "未找到看诊记录"};
        }
        const domain::Consultation* consultation = FindConsultationById(request.consultation_id, consultations_);
        if (consultation == nullptr || !consultation->active) {
            return {core::ErrorCode::kNotFound, "未找到看诊记录"};
        }
        if (consultation->patient_id != request.patient_id) {
            return {core::ErrorCode::kConflict, "看诊记录与患者不匹配"};
        }
    }
    domain::Bed* bed = SelectBedForAdmission(request, wards, beds);
    if (bed == nullptr) {
        return {core::ErrorCode::kNotFound, "没有可用床位"};
    }
    const domain::Ward* ward = FindWardForBed(wards, *bed);
    if (ward == nullptr) {
        return {core::ErrorCode::kNotFound, "未找到病房"};
    }
    if (request.deposit_cents < MinimumDepositForWard(ward->type)) {
        return {core::ErrorCode::kInvalidInput, "押金不满足病房要求"};
    }
    const string current_ts = NowSecond();
    const auto normalized_admit = core::NormalizeOptionalEventTimestamp(request.admit_timestamp, current_ts);
    if (!normalized_admit.has_value()) {
        return {core::ErrorCode::kInvalidInput, "入院信息无效"};
    }
    if (!request.expected_discharge_date.empty()) {
        if (!core::IsValidDate(request.expected_discharge_date)) {
            return {core::ErrorCode::kInvalidInput, "入院信息无效"};
        }
        const auto stay_diff = core::DaysBetweenDates(normalized_admit->substr(0, 10), request.expected_discharge_date);
        if (!stay_diff.has_value() || stay_diff.value() < 0) {
            return {core::ErrorCode::kInvalidInput, "入院信息无效"};
        }
    }

    domain::InpatientRecord record;
    record.id = id_generator_->Next("IP");
    record.consultation_id = request.consultation_id;
    record.patient_id = request.patient_id;
    record.ward_id = ward->id;
    record.bed_id = bed->id;
    record.deposit_cents = request.deposit_cents;
    record.status = core::InpatientStatus::kAdmitted;
    record.admitted_at = normalized_admit.value();
    record.expected_discharge_date = request.expected_discharge_date;
    record.last_settlement_at = record.admitted_at;
    record.active = true;
    record.payments.push_back({record.id + "-PAY-1", request.deposit_cents, record.admitted_at, "", request.deposit_cents});
    records->push_back(record);

    bed->status = core::BedStatus::kOccupied;
    bed->current_patient_id = request.patient_id;
    return {core::ErrorCode::kOk, record.id};
}

core::OperationResult InpatientService::Admit(const string& patient_id,
                                              int deposit,
                                              const string& requested_ward,
                                              const string& admit_timestamp,
                                              core::LinkedList<domain::Bed>* beds,
                                              core::LinkedList<domain::InpatientRecord>* records) const {
    core::WardType ward_type = core::WardType::kGeneral;
    string preferred_bed_id;
    string department_code = "INTERNAL";
    if (requested_ward == "SINGLE") {
        ward_type = core::WardType::kSingle;
        department_code = "SURGERY";
    } else if (requested_ward == "ICU") {
        ward_type = core::WardType::kIcu;
        department_code = "EMERGENCY";
    } else if (requested_ward == "GENERAL") {
        ward_type = core::WardType::kGeneral;
        department_code = "INTERNAL";
    } else if (!requested_ward.empty()) {
        preferred_bed_id = requested_ward;
        if (requested_ward.rfind("ICU", 0) == 0) {
            ward_type = core::WardType::kIcu;
            department_code = "EMERGENCY";
        }
    }
    core::LinkedList<domain::Ward> synthesized_wards;
    domain::Ward general{"WARD-G-01", core::WardType::kGeneral, "INTERNAL", 20000};
    domain::Ward single{"WARD-S-01", core::WardType::kSingle, "SURGERY", 40000};
    domain::Ward icu{"WARD-I-01", core::WardType::kIcu, "EMERGENCY", 80000};
    synthesized_wards.push_back(general);
    synthesized_wards.push_back(single);
    synthesized_wards.push_back(icu);
    return AdmitInternal({"", patient_id, department_code, ward_type, preferred_bed_id, "", deposit, admit_timestamp},
                         synthesized_wards,
                         beds,
                         records,
                         false);
}

core::OperationResult InpatientService::AddCharge(const string& inpatient_id,
                                                  int amount,
                                                  core::LinkedList<domain::InpatientRecord>* records) const {
    if (inpatient_id.empty() || amount <= 0 || amount > kMaxMoneyAmount) {
        return {core::ErrorCode::kInvalidInput, "费用必须为正数"};
    }
    domain::InpatientRecord* record = FindRecord(inpatient_id, records);
    if (record == nullptr) {
        return {core::ErrorCode::kNotFound, "未找到住院记录"};
    }
    if (record->status == core::InpatientStatus::kDischarged) {
        return {core::ErrorCode::kFinalStateViolation, "已出院记录不能新增费用"};
    }
    domain::InpatientCharge charge;
    charge.id = inpatient_id + "-CHG-" + to_string(record->charges.size() + 1);
    charge.amount = amount;
    charge.created_at = NowSecond();
    record->charges.push_back(charge);
    return {core::ErrorCode::kOk, "费用登记成功"};
}

core::OperationResult InpatientService::TopUpDeposit(const string& inpatient_id,
                                                     int amount,
                                                     const string& operator_id,
                                                     core::LinkedList<domain::InpatientRecord>* records) const {
    if (inpatient_id.empty() || amount <= 0 || amount > kMaxMoneyAmount || records == nullptr) {
        return {core::ErrorCode::kInvalidInput, "补交押金信息无效"};
    }
    domain::InpatientRecord* record = FindRecord(inpatient_id, records);
    if (record == nullptr) {
        return {core::ErrorCode::kNotFound, "未找到住院记录"};
    }
    if (record->deposit_cents > INT_MAX - amount) {
        return {core::ErrorCode::kInvalidInput, "押金金额超出允许范围"};
    }
    record->deposit_cents += amount;
    record->payments.push_back({inpatient_id + "-PAY-" + to_string(record->payments.size() + 1),
                                amount,
                                NowSecond(),
                                operator_id,
                                record->deposit_cents - record->settled_amount_cents});
    return {core::ErrorCode::kOk, "押金补交成功"};
}

core::OperationResult InpatientService::SettlePendingCharges(const string& inpatient_id,
                                                             const core::LinkedList<domain::Ward>& wards,
                                                             core::LinkedList<domain::InpatientRecord>* records) const {
    if (records == nullptr || inpatient_id.empty()) {
        return {core::ErrorCode::kInvalidInput, "住院记录存储未初始化"};
    }
    domain::InpatientRecord* record = FindRecord(inpatient_id, records);
    if (record == nullptr) {
        return {core::ErrorCode::kNotFound, "未找到住院记录"};
    }
    if (record->status != core::InpatientStatus::kDischarged && record->charges.empty()) {
        const int daily_rate = ResolveWardDailyRate(wards, *record);
        if (daily_rate > 0) {
            AppendStayCharge(record, CountStayDays(*record) * daily_rate, NowSecond());
        }
    }
    for (auto& charge : record->charges) {
        if (!charge.settled) {
            if (charge.amount <= 0 || record->settled_amount_cents > INT_MAX - charge.amount) {
                return {core::ErrorCode::kInvalidInput, "费用状态无效"};
            }
            charge.settled = true;
            record->settled_amount_cents += charge.amount;
        }
    }
    record->last_settlement_at = NowSecond();
    return {core::ErrorCode::kOk, "待结算费用已结算"};
}

core::OperationResult InpatientService::SettlePendingCharges(const string& inpatient_id,
                                                             core::LinkedList<domain::InpatientRecord>* records) const {
    core::LinkedList<domain::Ward> empty_wards;
    return SettlePendingCharges(inpatient_id, empty_wards, records);
}

core::OperationResult InpatientService::Discharge(const string& inpatient_id,
                                                  const string& discharge_timestamp,
                                                  const core::LinkedList<domain::Ward>& wards,
                                                  core::LinkedList<domain::InpatientRecord>* records,
                                                  core::LinkedList<domain::Bed>* beds) const {
    if (records == nullptr) {
        return {core::ErrorCode::kInvalidInput, "住院记录存储未初始化"};
    }
    domain::InpatientRecord* record = FindRecord(inpatient_id, records);
    if (record == nullptr) {
        return {core::ErrorCode::kNotFound, "未找到住院记录"};
    }
    if (record->status == core::InpatientStatus::kDischarged) {
        return {core::ErrorCode::kFinalStateViolation, "已出院记录不能撤销"};
    }

    const string current_ts = NowSecond();
    const auto normalized_discharge = core::NormalizeOptionalEventTimestamp(discharge_timestamp, current_ts);
    if (!normalized_discharge.has_value()) {
        return {core::ErrorCode::kInvalidInput, "出院信息无效"};
    }
    if (core::CompareTimestamp(normalized_discharge.value(), record->admitted_at) < 0) {
        return {core::ErrorCode::kInvalidInput, "出院日期不能早于入院日期"};
    }

    const string previous_discharge = record->actual_discharge_at;
    record->actual_discharge_at = normalized_discharge.value();

    const int daily_rate = ResolveWardDailyRate(wards, *record);
    if (daily_rate > 0 && record->charges.empty()) {
        AppendStayCharge(record, CountStayDays(*record) * daily_rate, normalized_discharge.value());
    }

    const core::OperationResult settle_result = SettlePendingCharges(inpatient_id, wards, records);
    if (!settle_result.Ok()) {
        record->actual_discharge_at = previous_discharge;
        return settle_result;
    }
    record->status = core::InpatientStatus::kDischarged;
    record->active = false;
    if (beds != nullptr) {
        for (auto& bed : *beds) {
            if (bed.id == record->bed_id) {
                bed.status = core::BedStatus::kAvailable;
                bed.current_patient_id.clear();
                break;
            }
        }
    }
    return {core::ErrorCode::kOk, "出院办理完成"};
}

core::OperationResult InpatientService::Discharge(const string& inpatient_id,
                                                  const core::LinkedList<domain::Ward>& wards,
                                                  core::LinkedList<domain::InpatientRecord>* records,
                                                  core::LinkedList<domain::Bed>* beds) const {
    return Discharge(inpatient_id, NowSecond(), wards, records, beds);
}

core::OperationResult InpatientService::Discharge(const string& inpatient_id,
                                                  const string& discharge_timestamp,
                                                  core::LinkedList<domain::InpatientRecord>* records,
                                                  core::LinkedList<domain::Bed>* beds) const {
    core::LinkedList<domain::Ward> empty_wards;
    return Discharge(inpatient_id, discharge_timestamp, empty_wards, records, beds);
}

core::OperationResult InpatientService::Discharge(const string& inpatient_id,
                                                  core::LinkedList<domain::InpatientRecord>* records,
                                                  core::LinkedList<domain::Bed>* beds) const {
    core::LinkedList<domain::Ward> empty_wards;
    return Discharge(inpatient_id, NowSecond(), empty_wards, records, beds);
}

vector<reports::DebtAlertRow> InpatientService::BuildDebtAlerts(const core::LinkedList<domain::InpatientRecord>& records) const {
    vector<reports::DebtAlertRow> rows;
    for (const auto& record : records) {
        const int pending_amount = CalculatePendingAmount(record);
        const int balance = record.deposit_cents - record.settled_amount_cents;
        if (balance >= 1000 && pending_amount == 0) {
            continue;
        }
        rows.push_back({record.id, record.patient_id, balance, pending_amount,
                        balance < 1000 ? 1000 - balance + pending_amount : pending_amount,
                        record.last_settlement_at});
    }
    return rows;
}

vector<reports::BedUtilizationRow> InpatientService::BuildBedUtilizationReport(const core::LinkedList<domain::Ward>& wards,
                                                                               const core::LinkedList<domain::Bed>& beds) const {
    vector<reports::BedUtilizationRow> rows;
    for (const auto& ward : wards) {
        reports::BedUtilizationRow row;
        row.ward_id = ward.id;
        row.department = ward.department_code;
        row.ward_type = app::runtime::WardTypeToText(ward.type);
        for (const auto& bed : beds) {
            if (bed.ward_id != ward.id) {
                continue;
            }
            ++row.total_beds;
            if (bed.status == core::BedStatus::kOccupied) {
                ++row.occupied_beds;
            } else if (bed.status == core::BedStatus::kMaintenance || bed.status == core::BedStatus::kCleaning) {
                ++row.maintenance_beds;
            } else {
                ++row.available_beds;
            }
        }
        if (row.total_beds > 0) {
            row.utilization_percent = static_cast<int>((row.occupied_beds * 100) / row.total_beds);
        }
        rows.push_back(row);
    }
    return rows;
}

reports::InpatientSummary InpatientService::BuildSummary(const string& inpatient_id,
                                                         const core::LinkedList<domain::Ward>& wards,
                                                         const core::LinkedList<domain::InpatientRecord>& records) const {
    reports::InpatientSummary summary;
    for (const auto& record : records) {
        if (record.id != inpatient_id) {
            continue;
        }
        summary.inpatient_id = record.id;
        summary.consultation_id = record.consultation_id;
        summary.patient_id = record.patient_id;
        summary.ward_id = record.ward_id;
        summary.bed_id = record.bed_id;
        summary.ward_type = ResolveWardTypeText(wards, record);
        summary.settled_amount = record.settled_amount_cents;
        summary.pending_amount = CalculatePendingAmount(record);
        summary.deposit_balance = record.deposit_cents - record.settled_amount_cents;
        summary.daily_rate_cents = ResolveWardDailyRate(wards, record);
        summary.stay_cost_cents = CountStayDays(record) * summary.daily_rate_cents;
        summary.admitted_at = record.admitted_at;
        summary.expected_discharge_date = record.expected_discharge_date;
        summary.last_settlement_at = record.last_settlement_at;
        summary.actual_discharge_at = record.actual_discharge_at;
        summary.total_days = CountStayDays(record);
        summary.low_balance_warning = summary.deposit_balance < 1000;
        summary.suggested_top_up = summary.deposit_balance < 1000 ? 1000 - summary.deposit_balance + summary.pending_amount : 0;
        return summary;
    }
    return summary;
}

reports::InpatientSummary InpatientService::BuildSummary(const string& inpatient_id,
                                                         const core::LinkedList<domain::InpatientRecord>& records) const {
    core::LinkedList<domain::Ward> empty_wards;
    return BuildSummary(inpatient_id, empty_wards, records);
}

reports::InpatientSummary InpatientService::BuildSummary(const string& inpatient_id,
                                                         const core::LinkedList<domain::Ward>& wards,
                                                         core::LinkedList<domain::InpatientRecord>* records) const {
    if (records == nullptr) {
        return {};
    }
    domain::InpatientRecord* record = FindRecord(inpatient_id, records);
    if (record == nullptr) {
        return {};
    }
    if (record->status != core::InpatientStatus::kDischarged) {
        (void)SettlePendingCharges(inpatient_id, wards, records);
    }
    auto summary = BuildSummary(inpatient_id, wards, static_cast<const core::LinkedList<domain::InpatientRecord>&>(*records));
    summary.auto_settled = record->status != core::InpatientStatus::kDischarged;
    return summary;
}

reports::InpatientSummary InpatientService::BuildSummary(const string& inpatient_id,
                                                         core::LinkedList<domain::InpatientRecord>* records) const {
    core::LinkedList<domain::Ward> empty_wards;
    return BuildSummary(inpatient_id, empty_wards, records);
}

reports::DischargeStatement InpatientService::BuildDischargeStatement(const string& inpatient_id,
                                                                      const core::LinkedList<domain::Ward>& wards,
                                                                      const core::LinkedList<domain::InpatientRecord>& records) const {
    reports::DischargeStatement statement;
    for (const auto& record : records) {
        if (record.id != inpatient_id) {
            continue;
        }
        statement.inpatient_id = record.id;
        statement.patient_id = record.patient_id;
        statement.admitted_at = record.admitted_at;
        statement.discharged_at = record.actual_discharge_at;
        statement.deposit_paid = record.deposit_cents;
        statement.settled_amount = record.settled_amount_cents;
        statement.pending_amount = CalculatePendingAmount(record);
        statement.final_balance = record.deposit_cents - record.settled_amount_cents - statement.pending_amount;
        statement.lines.push_back({"DEPOSIT_PAID", record.deposit_cents});
        const int daily_rate = ResolveWardDailyRate(wards, record);
        if (daily_rate > 0) {
            statement.lines.push_back({"STAY_DAYS", CountStayDays(record)});
            statement.lines.push_back({"WARD_DAILY_RATE", daily_rate});
            statement.lines.push_back({"WARD_STAY_TOTAL", CountStayDays(record) * daily_rate});
        }
        for (const auto& charge : record.charges) {
            statement.lines.push_back({charge.id, charge.amount});
        }
        return statement;
    }
    return statement;
}

reports::DischargeStatement InpatientService::BuildDischargeStatement(const string& inpatient_id,
                                                                      const core::LinkedList<domain::InpatientRecord>& records) const {
    core::LinkedList<domain::Ward> empty_wards;
    return BuildDischargeStatement(inpatient_id, empty_wards, records);
}

}  // namespace hospital::modules::inpatient
