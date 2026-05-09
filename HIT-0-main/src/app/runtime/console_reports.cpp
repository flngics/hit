#include "app/runtime/console_features.h"

#include <algorithm>
#include <istream>
#include <ostream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "app/runtime/console_io.h"
#include "app/runtime/console_reports.h"
#include "app/runtime/runtime_codec.h"
#include "app/runtime/runtime_lookup.h"
#include "app/runtime/runtime_state_internal.h"
#include "core/time_utils.h"

namespace hospital::app::runtime {

using namespace std;

namespace {

// 以下为报表辅助结构
// 将复杂对象整理成可直接输出的行数据
struct ConsultationExamStats {
    vector<string> item_names;
    int item_count = 0;
    int total_fee_cents = 0;
    bool has_formal_record = false;
};

struct ConsultationDetailRow {
    string consultation_id;
    string registration_id;
    string patient_id;
    string doctor_id;
    string department;
    string timestamp;
    string status;
    string fee_summary;
    string patient_display;
    string doctor_display;
    string department_display;
};

struct TimeRangeRecordRow {
    string timestamp;
    string type;
    string id;
    string patient_id;
    string doctor_id;
    string department;
    string summary;
    string patient_display;
    string doctor_display;
    string department_display;
};

enum class ReportAudience {
    kAdminOnly,
    kMedicalOrAdmin,
};

string DisplayNameWithId(const string& name, const string& id);
string ResolvePatientDisplay(const RuntimeState& s, const string& patient_id);
string ResolveDoctorDisplay(const RuntimeState& s, const string& doctor_id);
string DepartmentDisplayName(const string& department);

bool IsSupportedReportTimestamp(const string& raw) {
    return core::NormalizeToSecondTimestamp(raw).has_value();
}

string JoinNames(const vector<string>& names) {
    string result;
    for (size_t i = 0; i < names.size(); ++i) {
        if (i > 0) {
            result += ", ";
        }
        result += names[i];
    }
    return result;
}

string DepartmentForDoctor(const string& doctor_id) {
    if (doctor_id.rfind("NK", 0) == 0) return "INTERNAL";
    if (doctor_id.rfind("WK", 0) == 0) return "SURGERY";
    if (doctor_id.rfind("GK", 0) == 0) return "ORTHOPEDICS";
    if (doctor_id.rfind("EK", 0) == 0) return "PEDIATRICS";
    if (doctor_id.rfind("JZ", 0) == 0) return "EMERGENCY";
    return "UNKNOWN";
}

string DrugDisplayName(const domain::Drug& drug) {
    if (!drug.generic_name.empty()) {
        return drug.generic_name;
    }
    if (!drug.trade_name.empty()) {
        return drug.trade_name;
    }
    return drug.name;
}

string PrescriptionItemDisplayName(const RuntimeState& s, const domain::PrescriptionItem& item) {
    if (!item.drug_name_snapshot.empty()) {
        return item.drug_name_snapshot;
    }
    const auto* drug = FindById(s.drugs, item.drug_id);
    return drug == nullptr ? item.drug_id : DrugDisplayName(*drug);
}

string RenderLowStockAlerts(const vector<domain::Drug>& drugs) {
    ostringstream oss;
    oss << "[低库存预警]\n";
    if (drugs.empty()) {
        oss << "暂无低库存预警。\n";
        return oss.str();
    }
    for (size_t i = 0; i < drugs.size(); ++i) {
        oss << (i + 1) << ". 药品：" << DrugDisplayName(drugs[i]) << "（" << drugs[i].id << "）"
            << " | 库存=" << drugs[i].stock
            << " | 预警阈值=" << drugs[i].low_stock_threshold << "\n";
    }
    return oss.str();
}

string ResolveRegistrationDepartment(const domain::Registration& registration) {
    return registration.department.empty() ? DepartmentForDoctor(registration.doctor_id) : registration.department;
}

string ResolveRegistrationMoment(const domain::Registration& registration, bool allow_date_fallback) {
    if (const auto ts = core::NormalizeToSecondTimestamp(registration.created_at); ts.has_value()) {
        return ts.value();
    }
    if (allow_date_fallback && core::IsValidDate(registration.date)) {
        if (const auto ts = core::BuildHourSlotAppointmentTimestamp(registration.date, registration.slot_start_hour); ts.has_value()) {
            return ts.value();
        }
    }
    return "";
}

string ResolveConsultationTimestamp(const domain::Consultation& consultation, const domain::Registration* registration) {
    if (const auto ts = core::NormalizeToSecondTimestamp(consultation.created_at); ts.has_value()) {
        return ts.value();
    }
    if (registration != nullptr) {
        const string fallback = ResolveRegistrationMoment(*registration, true);
        if (!fallback.empty()) {
            return fallback;
        }
    }
    return "1970-01-01 00:00:00";
}

string ResolvePrescriptionTimestamp(const domain::Prescription& prescription,
                                    const domain::Consultation& consultation,
                                    const domain::Registration* registration) {
    if (const auto ts = core::NormalizeToSecondTimestamp(prescription.created_at); ts.has_value()) {
        return ts.value();
    }
    return ResolveConsultationTimestamp(consultation, registration);
}

string ResolvePatientId(const domain::Consultation& consultation, const domain::Registration* registration) {
    if (!consultation.patient_id.empty()) {
        return consultation.patient_id;
    }
    return registration == nullptr ? "" : registration->patient_id;
}

string ResolveDoctorId(const domain::Consultation& consultation, const domain::Registration* registration) {
    if (!consultation.doctor_id.empty()) {
        return consultation.doctor_id;
    }
    return registration == nullptr ? "" : registration->doctor_id;
}

string BuildExamRecordItemSummary(const domain::ExamRecord& exam) {
    vector<string> names;
    for (const auto& item : exam.items) {
        names.push_back(item.name);
    }
    return JoinNames(names);
}

ConsultationExamStats BuildConsultationExamStats(const RuntimeState& s, const domain::Consultation& consultation) {
    ConsultationExamStats stats;
    // 优先使用正式检查记录
    // 如果旧数据没有正式检查记录，则回退到看诊记录中的简化字段
    for (const auto& exam : s.exams) {
        if (!exam.active || exam.consultation_id != consultation.id) {
            continue;
        }
        stats.has_formal_record = true;
        stats.total_fee_cents += exam.total_fee_cents;
        for (const auto& item : exam.items) {
            stats.item_names.push_back(item.name);
            ++stats.item_count;
        }
    }
    if (!stats.has_formal_record) {
        stats.item_names = consultation.exam_items;
        stats.item_count = static_cast<int>(consultation.exam_items.size());
        stats.total_fee_cents = stats.item_count * 500;
    }
    return stats;
}

bool CanAccessConsultationRow(const domain::Account& account, const string& department, const string& doctor_id) {
    if (account.role == core::Role::kAdmin) {
        return true;
    }
    if (account.role == core::Role::kDoctor) {
        return department == account.department && doctor_id == account.id;
    }
    if (account.role == core::Role::kNurse) {
        return department == account.department;
    }
    return false;
}

bool RequireReportAccess(ostream& out,
                         const domain::Account& account,
                         const string& report_name,
                         ReportAudience audience) {
    if (account.role == core::Role::kAdmin) {
        return true;
    }
    if (audience == ReportAudience::kMedicalOrAdmin &&
        (account.role == core::Role::kDoctor || account.role == core::Role::kNurse)) {
        return true;
    }
    out << report_name
        << (audience == ReportAudience::kAdminOnly
                ? "仅对管理员账号开放。\n"
                : "仅对管理员、医生或护士账号开放。\n");
    return false;
}

pair<string, string> ReadOptionalTimeRange(istream& in, ostream& out) {
    out << "支持格式：YYYY-MM-DD、YYYY-MM-DD HH:MM、YYYY-MM-DD HH:MM:SS\n";
    return {ReadOptionalText(in, out, "请输入开始时间（可选）："),
            ReadOptionalText(in, out, "请输入结束时间（可选）：")};
}

vector<reports::FeeItem> BuildPatientFeeItems(const RuntimeState& s,
                                              const string& patient_id,
                                              const string& start,
                                              const string& end) {
    // 先收集费用项和时间戳
    // 最后统一排序，保证费用清单按时间顺序输出
    vector<pair<string, reports::FeeItem>> ordered_items;

    for (const auto& registration : s.registrations) {
        const string timestamp = ResolveRegistrationMoment(registration, true);
        if (registration.patient_id != patient_id || !core::IsTimestampInRange(timestamp, start, end)) {
            continue;
        }
        ordered_items.push_back({timestamp,
                                 {"挂号费 | 挂号号=" + registration.id + " | 医生=" + ResolveDoctorDisplay(s, registration.doctor_id),
                                  2000,
                                  registration.active}});
    }

    for (const auto& consultation : s.consultations) {
        const auto* registration = FindById(s.registrations, consultation.registration_id);
        if (ResolvePatientId(consultation, registration) != patient_id) {
            continue;
        }
        const string consultation_timestamp = ResolveConsultationTimestamp(consultation, registration);
        if (!core::IsTimestampInRange(consultation_timestamp, start, end)) {
            continue;
        }

        bool has_formal_exam = false;
        for (const auto& exam : s.exams) {
            if (!exam.active || exam.consultation_id != consultation.id ||
                !core::IsTimestampInRange(exam.created_at, start, end)) {
                continue;
            }
            has_formal_exam = true;
            ordered_items.push_back({exam.created_at,
                                     {"检查费 | 检查号=" + exam.id + " | 项目=" + BuildExamRecordItemSummary(exam),
                                      exam.total_fee_cents,
                                      true}});
        }
        if (!has_formal_exam) {
            for (const auto& item_name : consultation.exam_items) {
                ordered_items.push_back({consultation_timestamp,
                                         {"检查费 | 检查号=" + consultation.id + " | 项目=" + item_name,
                                          500,
                                          consultation.active}});
            }
        }
    }

    for (const auto& prescription : s.prescriptions) {
        const auto* consultation = FindById(s.consultations, prescription.consultation_id);
        if (consultation == nullptr) {
            continue;
        }
        const auto* registration = FindById(s.registrations, consultation->registration_id);
        if (ResolvePatientId(*consultation, registration) != patient_id) {
            continue;
        }
        const string timestamp = ResolvePrescriptionTimestamp(prescription, *consultation, registration);
        if (!core::IsTimestampInRange(timestamp, start, end)) {
            continue;
        }
        for (const auto& item : prescription.items) {
            const int unit_price = item.unit_price_cents > 0 ? item.unit_price_cents : detail::ResolveDrugUnitPrice(s, item.drug_id);
            const int subtotal = item.subtotal_cents > 0 ? item.subtotal_cents : unit_price * item.quantity;
            ordered_items.push_back({timestamp,
                                     {"药品费 | 处方号=" + prescription.id + " | 药品=" + PrescriptionItemDisplayName(s, item) +
                                          " | 数量=" + to_string(item.quantity) + " | 单价=" + core::FormatCentsAsYuan(unit_price),
                                      subtotal,
                                      prescription.status == core::PrescriptionStatus::kDispensed}});
        }
    }

    for (const auto& inpatient : s.inpatients) {
        if (inpatient.patient_id != patient_id) {
            continue;
        }
        for (const auto& charge : inpatient.charges) {
            if (!core::IsTimestampInRange(charge.created_at, start, end)) {
                continue;
            }
            ordered_items.push_back({charge.created_at,
                                     {"住院费用 | 住院号=" + inpatient.id + " | 费用号=" + charge.id,
                                      charge.amount,
                                      charge.settled}});
        }
    }

    sort(ordered_items.begin(), ordered_items.end(), [](const auto& left, const auto& right) {
        if (left.first == right.first) {
            return left.second.name < right.second.name;
        }
        return left.first < right.first;
    });

    vector<reports::FeeItem> fee_items;
    for (const auto& item : ordered_items) {
        fee_items.push_back(item.second);
    }
    return fee_items;
}

vector<reports::DoctorWorkloadRow> BuildDoctorWorkloadRows(const RuntimeState& s,
                                                           const domain::Account& account,
                                                           const string& start,
                                                           const string& end) {
    unordered_map<string, reports::DoctorWorkloadRow> rows_by_doctor;

    for (const auto& registration : s.registrations) {
        const string timestamp = ResolveRegistrationMoment(registration, true);
        if (!registration.active || !core::IsTimestampInRange(timestamp, start, end)) {
            continue;
        }
        auto& row = rows_by_doctor[registration.doctor_id];
        row.doctor_id = registration.doctor_id;
        row.department = ResolveRegistrationDepartment(registration);
        ++row.registration_count;
    }

    for (const auto& consultation : s.consultations) {
        const auto* registration = FindById(s.registrations, consultation.registration_id);
        const string doctor_id = ResolveDoctorId(consultation, registration);
        const string department = registration == nullptr ? DepartmentForDoctor(doctor_id) : ResolveRegistrationDepartment(*registration);
        const string timestamp = ResolveConsultationTimestamp(consultation, registration);
        if (doctor_id.empty() || !core::IsTimestampInRange(timestamp, start, end)) {
            continue;
        }
        auto& row = rows_by_doctor[doctor_id];
        row.doctor_id = doctor_id;
        row.department = department;
        ++row.consultation_count;
        row.exam_count += BuildConsultationExamStats(s, consultation).item_count;
        if (!consultation.prescription_id.empty()) {
            ++row.prescription_count;
        }
    }

    vector<reports::DoctorWorkloadRow> rows;
    for (auto& entry : rows_by_doctor) {
        if (account.role == core::Role::kDoctor && entry.second.doctor_id != account.id) {
            continue;
        }
        if (account.role == core::Role::kNurse && entry.second.department != account.department) {
            continue;
        }
        rows.push_back(entry.second);
    }
    sort(rows.begin(), rows.end(), [](const auto& left, const auto& right) {
        return left.doctor_id < right.doctor_id;
    });
    for (auto& row : rows) {
        if (const auto* doctor = FindById(s.doctors, row.doctor_id); doctor != nullptr) {
            row.doctor_name = doctor->name;
        }
    }
    return rows;
}

string DisplayNameWithId(const string& name, const string& id) {
    if (!name.empty() && !id.empty()) return name + "（" + id + "）";
    if (!name.empty()) return name;
    if (!id.empty()) return id;
    return "-";
}

string ResolvePatientDisplay(const RuntimeState& s, const string& patient_id) {
    const auto* patient = FindById(s.patients, patient_id);
    if (patient == nullptr) return patient_id.empty() ? "-" : patient_id;
    return DisplayNameWithId(patient->name, patient->id);
}

string ResolveDoctorDisplay(const RuntimeState& s, const string& doctor_id) {
    const auto* doctor = FindById(s.doctors, doctor_id);
    if (doctor == nullptr) return doctor_id.empty() ? "-" : doctor_id;
    return DisplayNameWithId(doctor->name, doctor->id);
}

string DepartmentDisplayName(const string& department) {
    if (department == "INTERNAL") return "内科（INTERNAL）";
    if (department == "CARDIO") return "心内科（CARDIO）";
    if (department == "SURGERY") return "外科（SURGERY）";
    if (department == "ORTHOPEDICS") return "骨科（ORTHOPEDICS）";
    if (department == "PEDIATRICS") return "儿科（PEDIATRICS）";
    if (department == "EMERGENCY") return "急诊科（EMERGENCY）";
    if (department == "ALL") return "全部科室（ALL）";
    return department;
}

vector<reports::DrugInventoryRow> BuildDrugInventoryRows(const RuntimeState& s) {
    unordered_map<string, int> dispensed_quantities;
    for (const auto& prescription : s.prescriptions) {
        if (prescription.status != core::PrescriptionStatus::kDispensed) {
            continue;
        }
        for (const auto& item : prescription.items) {
            dispensed_quantities[item.drug_id] += item.quantity;
        }
    }

    vector<reports::DrugInventoryRow> rows;
    for (const auto& drug : s.drugs) {
        rows.push_back({drug.id, DrugDisplayName(drug), dispensed_quantities[drug.id], drug.stock, drug.low_stock_threshold});
    }
    sort(rows.begin(), rows.end(), [](const auto& left, const auto& right) {
        return left.drug_id < right.drug_id;
    });
    return rows;
}

vector<reports::BedUtilizationRow> BuildBedUtilizationRows(const RuntimeState& s) {
    return s.inpatient_service.BuildBedUtilizationReport(s.wards, s.beds);
}

string BuildInpatientMoment(const domain::InpatientRecord& inpatient) {
    if (const auto ts = core::NormalizeToSecondTimestamp(inpatient.admitted_at); ts.has_value()) {
        return ts.value();
    }
    if (const auto ts = core::NormalizeToSecondTimestamp(inpatient.last_settlement_at); ts.has_value()) {
        return ts.value();
    }
    return "";
}

string ResolveInpatientDepartment(const RuntimeState& s, const domain::InpatientRecord& inpatient) {
    const string inpatient_moment = BuildInpatientMoment(inpatient);
    string best_before_key;
    string best_before_department;
    string best_any_key;
    string best_any_department;

    for (const auto& registration : s.registrations) {
        if (registration.patient_id != inpatient.patient_id) {
            continue;
        }
        const string key = ResolveRegistrationMoment(registration, false);
        if (key.empty()) {
            continue;
        }
        const string department = ResolveRegistrationDepartment(registration);
        if (best_any_key.empty() || key >= best_any_key) {
            best_any_key = key;
            best_any_department = department;
        }
        if (!inpatient_moment.empty() && key <= inpatient_moment &&
            (best_before_key.empty() || key >= best_before_key)) {
            best_before_key = key;
            best_before_department = department;
        }
    }

    return best_before_department.empty() ? best_any_department : best_before_department;
}

reports::RevenueBreakdown BuildRevenue(const RuntimeState& s) {
    reports::RevenueBreakdown breakdown;
    for (const auto& exam : s.exams) {
        if (!exam.active) {
            continue;
        }
        breakdown.exam_fee += exam.total_fee_cents;
    }
    for (const auto& prescription : s.prescriptions) {
        if (!prescription.active) {
            continue;
        }
        const int amount = detail::CalculatePrescriptionAmount(s, prescription);
        if (prescription.status == core::PrescriptionStatus::kDispensed) {
            breakdown.dispensed_prescription_fee += amount;
        } else if (prescription.status == core::PrescriptionStatus::kPendingDispense) {
            breakdown.pending_prescription_fee += amount;
        }
    }
    for (const auto& inpatient : s.inpatients) {
        if (!inpatient.active) {
            continue;
        }
        breakdown.settled_inpatient_fee += inpatient.settled_amount_cents;
    }
    return breakdown;
}

vector<TimeRangeRecordRow> BuildTimeRangeRows(const RuntimeState& s,
                                              const domain::Account& account,
                                              const string& start,
                                              const string& end) {
    vector<TimeRangeRecordRow> rows;

    for (const auto& registration : s.registrations) {
        const string timestamp = ResolveRegistrationMoment(registration, true);
        if (timestamp.empty() || !core::IsTimestampInRange(timestamp, start, end)) {
            continue;
        }
        if (!CanAccessConsultationRow(account, ResolveRegistrationDepartment(registration), registration.doctor_id) &&
            account.role != core::Role::kPatient) {
            continue;
        }
        rows.push_back({timestamp,
                        "REGISTRATION",
                        registration.id,
                        registration.patient_id,
                        registration.doctor_id,
                        ResolveRegistrationDepartment(registration),
                        registration.status_note.empty() ? RegistrationStatusToText(registration.status) : registration.status_note,
                        ResolvePatientDisplay(s, registration.patient_id),
                        ResolveDoctorDisplay(s, registration.doctor_id),
                        DepartmentDisplayName(ResolveRegistrationDepartment(registration))});
    }

    for (const auto& consultation : s.consultations) {
        const auto* registration = FindById(s.registrations, consultation.registration_id);
        const string timestamp = ResolveConsultationTimestamp(consultation, registration);
        const string doctor_id = ResolveDoctorId(consultation, registration);
        const string department = registration == nullptr ? DepartmentForDoctor(doctor_id) : ResolveRegistrationDepartment(*registration);
        if (!core::IsTimestampInRange(timestamp, start, end) || !CanAccessConsultationRow(account, department, doctor_id)) {
            continue;
        }
        rows.push_back({timestamp,
                        "CONSULTATION",
                        consultation.id,
                        ResolvePatientId(consultation, registration),
                        doctor_id,
                        department,
                        consultation.diagnosis,
                        ResolvePatientDisplay(s, ResolvePatientId(consultation, registration)),
                        ResolveDoctorDisplay(s, doctor_id),
                        DepartmentDisplayName(department)});
    }

    for (const auto& exam : s.exams) {
        const auto* consultation = FindById(s.consultations, exam.consultation_id);
        const auto* registration = consultation == nullptr ? nullptr : FindById(s.registrations, consultation->registration_id);
        const string department = registration == nullptr ? DepartmentForDoctor(exam.doctor_id) : ResolveRegistrationDepartment(*registration);
        if (!core::IsTimestampInRange(exam.created_at, start, end) ||
            !CanAccessConsultationRow(account, department, exam.doctor_id)) {
            continue;
        }
        rows.push_back({exam.created_at,
                        "EXAM",
                        exam.id,
                        exam.patient_id,
                        exam.doctor_id,
                        department,
                        BuildExamRecordItemSummary(exam),
                        ResolvePatientDisplay(s, exam.patient_id),
                        ResolveDoctorDisplay(s, exam.doctor_id),
                        DepartmentDisplayName(department)});
    }

    for (const auto& prescription : s.prescriptions) {
        const auto* consultation = FindById(s.consultations, prescription.consultation_id);
        if (consultation == nullptr) {
            continue;
        }
        const auto* registration = FindById(s.registrations, consultation->registration_id);
        const string doctor_id = ResolveDoctorId(*consultation, registration);
        const string department = registration == nullptr ? DepartmentForDoctor(doctor_id) : ResolveRegistrationDepartment(*registration);
        const string timestamp = ResolvePrescriptionTimestamp(prescription, *consultation, registration);
        if (!core::IsTimestampInRange(timestamp, start, end) || !CanAccessConsultationRow(account, department, doctor_id)) {
            continue;
        }
        rows.push_back({timestamp,
                        "PRESCRIPTION",
                        prescription.id,
                        ResolvePatientId(*consultation, registration),
                        doctor_id,
                        department,
                        PrescriptionStatusToText(prescription.status),
                        ResolvePatientDisplay(s, ResolvePatientId(*consultation, registration)),
                        ResolveDoctorDisplay(s, doctor_id),
                        DepartmentDisplayName(department)});
    }

    for (const auto& inpatient : s.inpatients) {
        const string department = ResolveInpatientDepartment(s, inpatient);
        if (!core::IsTimestampInRange(inpatient.admitted_at, start, end) ||
            !CanAccessConsultationRow(account, department, "")) {
            continue;
        }
        rows.push_back({inpatient.admitted_at,
                        "INPATIENT",
                        inpatient.id,
                        inpatient.patient_id,
                        "",
                        department,
                        InpatientStatusToText(inpatient.status),
                        ResolvePatientDisplay(s, inpatient.patient_id),
                        "-",
                        DepartmentDisplayName(department)});
    }

    sort(rows.begin(), rows.end(), [](const TimeRangeRecordRow& left, const TimeRangeRecordRow& right) {
        const int cmp = core::CompareTimestamp(left.timestamp, right.timestamp);
        if (cmp == 0) {
            if (left.type == right.type) {
                return left.id < right.id;
            }
            return left.type < right.type;
        }
        return cmp < 0;
    });
    return rows;
}

string RenderTimeRangeRows(const vector<TimeRangeRecordRow>& rows) {
    ostringstream oss;
    oss << "时间 | 类型 | 编号 | 患者 | 医生 | 科室 | 摘要\n";
    for (const auto& row : rows) {
        string type = row.type;
        if (type == "REGISTRATION") type = "挂号";
        else if (type == "CONSULTATION") type = "就诊";
        else if (type == "EXAM") type = "检查";
        else if (type == "PRESCRIPTION") type = "处方";
        else if (type == "INPATIENT") type = "住院";
        oss << row.timestamp << " | " << type << " | " << row.id << " | "
            << row.patient_display << " | " << row.doctor_display << " | " << row.department_display
            << " | " << row.summary << "\n";
    }
    return oss.str();
}

string RenderCurrentInpatientRows(const RuntimeState& s) {
    ostringstream oss;
    oss << "住院号 | 患者 | 床位 | 状态 | 入院时间\n";
    for (const auto& inpatient : s.inpatients) {
        if (!inpatient.active || inpatient.status == core::InpatientStatus::kDischarged ||
            inpatient.status == core::InpatientStatus::kDeleted || inpatient.status == core::InpatientStatus::kVoided) {
            continue;
        }
        oss << inpatient.id << " | " << ResolvePatientDisplay(s, inpatient.patient_id) << " | " << inpatient.bed_id << " | "
            << InpatientStatusToText(inpatient.status) << " | " << inpatient.admitted_at << "\n";
    }
    return oss.str();
}

vector<ConsultationDetailRow> BuildConsultationDetailRows(const RuntimeState& s,
                                                          const domain::Account& account,
                                                          const string& requested_department,
                                                          const string& requested_doctor_id,
                                                          const string& start,
                                                          const string& end) {
    vector<ConsultationDetailRow> rows;
    for (const auto& consultation : s.consultations) {
        const auto* registration = FindById(s.registrations, consultation.registration_id);
        const string department = registration == nullptr ? DepartmentForDoctor(consultation.doctor_id)
                                                          : ResolveRegistrationDepartment(*registration);
        const string doctor_id = ResolveDoctorId(consultation, registration);
        const string patient_id = ResolvePatientId(consultation, registration);
        const string timestamp = ResolveConsultationTimestamp(consultation, registration);
        if (!requested_department.empty() && department != requested_department) {
            continue;
        }
        if (!requested_doctor_id.empty() && doctor_id != requested_doctor_id) {
            continue;
        }
        if (!core::IsTimestampInRange(timestamp, start, end) || !CanAccessConsultationRow(account, department, doctor_id)) {
            continue;
        }

        const auto exam_stats = BuildConsultationExamStats(s, consultation);
        int rx_fee = 0;
        string status = consultation.active ? "ACTIVE" : "VOID";
        if (!consultation.prescription_id.empty()) {
            const auto* prescription = FindById(s.prescriptions, consultation.prescription_id);
            if (prescription != nullptr) {
                rx_fee = detail::CalculatePrescriptionAmount(s, *prescription);
                if (prescription->status == core::PrescriptionStatus::kDispensed) {
                    status += "|RX_DISPENSED";
                } else if (prescription->status == core::PrescriptionStatus::kPendingDispense) {
                    status += "|RX_PENDING";
                } else if (prescription->status == core::PrescriptionStatus::kReturned) {
                    status += "|RX_RETURNED";
                } else {
                    status += "|RX_ROLLED_BACK";
                }
            }
        }

        rows.push_back({consultation.id,
                        consultation.registration_id,
                        patient_id,
                        doctor_id,
                        department,
                        timestamp,
                        status,
                        "合计=" + core::FormatCentsAsYuan(exam_stats.total_fee_cents + rx_fee) +
                            "（检查=" + core::FormatCentsAsYuan(exam_stats.total_fee_cents) +
                            "，处方=" + core::FormatCentsAsYuan(rx_fee) + "）",
                        ResolvePatientDisplay(s, patient_id),
                        ResolveDoctorDisplay(s, doctor_id),
                        DepartmentDisplayName(department)});
    }
    sort(rows.begin(), rows.end(), [](const ConsultationDetailRow& left, const ConsultationDetailRow& right) {
        const int cmp = core::CompareTimestamp(left.timestamp, right.timestamp);
        if (cmp == 0) {
            return left.consultation_id < right.consultation_id;
        }
        return cmp < 0;
    });
    return rows;
}

string RenderConsultationDetailRows(const vector<ConsultationDetailRow>& rows) {
    ostringstream oss;
    oss << "就诊号 | 挂号号 | 患者 | 医生 | 科室 | 时间 | 状态 | 费用\n";
    for (const auto& row : rows) {
        string status = row.status;
        if (status == "ACTIVE") status = "有效";
        else if (status == "VOID") status = "已作废";
        else {
            if (status.find("ACTIVE") != string::npos) status = "有效";
            if (status.find("VOID") != string::npos) status = "已作废";
            if (status.find("RX_PENDING") != string::npos) status += "|处方待发药";
            if (status.find("RX_DISPENSED") != string::npos) status += "|处方已发药";
            if (status.find("RX_RETURNED") != string::npos) status += "|处方已退药";
            if (status.find("RX_ROLLED_BACK") != string::npos) status += "|处方已回滚";
        }
        oss << row.consultation_id << " | "
            << row.registration_id << " | "
            << row.patient_display << " | "
            << row.doctor_display << " | "
            << row.department_display << " | "
            << row.timestamp << " | "
            << status << " | "
            << row.fee_summary << "\n";
    }
    return oss.str();
}

string RecordTypeLabel(domain::RecordType type) {
    switch (type) {
        case domain::RecordType::kRegistration: return "挂号";
        case domain::RecordType::kConsultation: return "看诊";
        case domain::RecordType::kExam: return "检查";
        case domain::RecordType::kPrescription: return "处方";
        case domain::RecordType::kInpatient: return "住院";
    }
    return "未知";
}

string DisplayNameWithId_dup(const string& name, const string& id) {
    if (!name.empty() && !id.empty()) return name + "（" + id + "）";
    if (!name.empty()) return name;
    if (!id.empty()) return id;
    return "-";
}

string ResolvePatientDisplay_dup(const RuntimeState& s, const string& patient_id) {
    const auto* patient = FindById(s.patients, patient_id);
    return patient == nullptr ? (patient_id.empty() ? "-" : patient_id) : DisplayNameWithId(patient->name, patient->id);
}

string ResolveDoctorDisplay_dup(const RuntimeState& s, const string& doctor_id) {
    const auto* doctor = FindById(s.doctors, doctor_id);
    return doctor == nullptr ? (doctor_id.empty() ? "-" : doctor_id) : DisplayNameWithId(doctor->name, doctor->id);
}

string DepartmentDisplayName_dup(const string& department) {
    if (department == "INTERNAL") return "内科（INTERNAL）";
    if (department == "CARDIO") return "心内科（CARDIO）";
    if (department == "SURGERY") return "外科（SURGERY）";
    if (department == "ORTHOPEDICS") return "骨科（ORTHOPEDICS）";
    if (department == "PEDIATRICS") return "儿科（PEDIATRICS）";
    if (department == "EMERGENCY") return "急诊科（EMERGENCY）";
    if (department == "ALL") return "全部科室（ALL）";
    return department;
}

bool HandleReportMenuChoice(RuntimeState& s, istream& in, ostream& out, const domain::Account& account, int choice) {
    switch (choice) {
        case 1: {
            const string patient_key = account.role == core::Role::kPatient
                                           ? account.id
                                           : ReadRequiredText(in, out, "请输入患者编号或身份证号：");
            PrintPatientTimelineReport(s, out, patient_key);
            return true;
        }
        case 2: {
            const string patient_id = account.role == core::Role::kPatient
                                          ? account.id
                                          : ReadRequiredText(in, out, "请输入患者编号：");
            const auto [start, end] = ReadOptionalTimeRange(in, out);
            if (patient_id.empty()) {
                return false;
            }
            out << "患者费用清单：\n" << s.report_service.RenderFeeList(BuildPatientFeeItems(s, patient_id, start, end));
            return true;
        }
        case 3:
            PrintInpatientSummaryReport(s, out, ReadRequiredText(in, out, "请输入住院记录编号："));
            return true;
        case 4: {
            const string patient_key = account.role == core::Role::kPatient
                                           ? account.id
                                           : ReadRequiredText(in, out, "请输入患者编号或身份证号：");
            PrintPatientTimelineReport(s, out, patient_key);
            return true;
        }
        case 5: {
            if (!RequireReportAccess(out, account, "按医生工号查看诊疗信息", ReportAudience::kMedicalOrAdmin)) return true;
            const string doctor_id = ReadRequiredText(in, out, "请输入医生工号：");
            if (account.role == core::Role::kDoctor && doctor_id != account.id) {
                out << "无权访问：医生只能查看自己的诊疗信息。\n";
                return true;
            }
            if (account.role == core::Role::kNurse && DepartmentForDoctor(doctor_id) != account.department) {
                out << "无权访问：护士只能查看本科室诊疗信息。\n";
                return true;
            }
            out << "按医生工号查看诊疗信息：\n"
                << RenderConsultationDetailRows(BuildConsultationDetailRows(s, account, "", doctor_id, "", ""));
            return true;
        }
        case 6: {
            if (!RequireReportAccess(out, account, "按科室查看诊疗信息", ReportAudience::kMedicalOrAdmin)) return true;
            const string department = ReadRequiredText(in, out, "请输入科室代码：");
            if ((account.role == core::Role::kDoctor || account.role == core::Role::kNurse) && department != account.department) {
                out << "无权访问：仅可查看所属科室。\n";
                return true;
            }
            out << "按科室查看诊疗信息：\n"
                << RenderConsultationDetailRows(BuildConsultationDetailRows(s, account, department, "", "", ""));
            return true;
        }
        case 7: {
            const string keyword = ReadRequiredText(in, out, "请输入药品名称或关键字：");
            const auto candidates = s.consultation_service.SearchDrugCandidates(keyword, s.drugs, 20);
            out << "按药品名称查询：\n";
            if (candidates.empty()) {
                out << "未找到匹配的药品。\n";
                return true;
            }
            for (const auto& candidate : candidates) {
                out << candidate.drug_id << " | " << candidate.generic_name << " | " << candidate.trade_name
                    << " | 拼音=" << candidate.pinyin << " | 库存=" << candidate.stock << "\n";
            }
            return true;
        }
        case 8: {
            const auto [start, end] = ReadOptionalTimeRange(in, out);
            out << "统计医生出诊和繁忙程度：\n"
                << s.report_service.RenderDoctorWorkload(BuildDoctorWorkloadRows(s, account, start, end));
            return true;
        }
        case 9:
            out << "当前住院患者报表：\n" << RenderCurrentInpatientRows(s);
            return true;
        case 10:
            out << "药品库存报表：\n" << s.report_service.RenderDrugInventory(BuildDrugInventoryRows(s));
            return true;
        case 11:
            if (!RequireReportAccess(out, account, "查看床位使用率", ReportAudience::kMedicalOrAdmin)) return true;
            out << "床位使用率：\n" << s.report_service.RenderBedUtilization(BuildBedUtilizationRows(s));
            return true;
        case 12:
            out << RenderLowStockAlerts(s.inventory_service.TopLowStock(s.drugs, 20));
            return true;
        case 13:
            if (!RequireReportAccess(out, account, "统计医院营业额", ReportAudience::kAdminOnly)) return true;
            out << "医院营业额统计：\n" << s.report_service.RenderRevenueReport(BuildRevenue(s));
            return true;
        case 14: {
            if (!RequireReportAccess(out, account, "打印时间范围内所有诊疗信息", ReportAudience::kMedicalOrAdmin)) return true;
            const auto [start, end] = ReadOptionalTimeRange(in, out);
            out << "时间范围内诊疗信息：\n"
                << RenderTimeRangeRows(BuildTimeRangeRows(s, account, start, end));
            return true;
        }
        default:
            return true;
    }
}

}  // 匿名命名空间

vector<reports::DebtAlertRow> BuildDebtAlertsByAccess(const RuntimeState& s, const domain::Account& account) {
    auto rows = s.inpatient_service.BuildDebtAlerts(s.inpatients);
    for (auto& row : rows) {
        if (const auto* patient = FindById(s.patients, row.patient_id); patient != nullptr) {
            row.patient_name = patient->name;
        }
    }
    if (account.role == core::Role::kAdmin) {
        return rows;
    }
    if (account.role != core::Role::kDoctor && account.role != core::Role::kNurse) {
        return {};
    }

    vector<reports::DebtAlertRow> filtered;
    for (const auto& row : rows) {
        const auto* inpatient = FindById(s.inpatients, row.inpatient_id);
        if (inpatient == nullptr) {
            continue;
        }
        const string department = ResolveInpatientDepartment(s, *inpatient);
        if (!department.empty() && department == account.department) {
            auto copied = row;
            if (const auto* patient = FindById(s.patients, copied.patient_id); patient != nullptr) {
                copied.patient_name = patient->name;
            }
            filtered.push_back(copied);
        }
    }
    return filtered;
}

void PrintInpatientSummaryReport(RuntimeState& s, ostream& out, const string& inpatient_id) {
    out << "患者住院摘要："
        << s.report_service.RenderInpatientSummary(s.inpatient_service.BuildSummary(inpatient_id, s.wards, s.inpatients)) << "\n";
}

void PrintDischargeStatementReport(RuntimeState& s, ostream& out, const string& inpatient_id) {
    out << "出院记录：\n"
        << s.report_service.RenderDischargeStatement(s.inpatient_service.BuildDischargeStatement(inpatient_id, s.wards, s.inpatients));
}

void PrintPatientTimelineReport(const RuntimeState& s, ostream& out, const string& patient_key) {
    const auto* patient = detail::FindPatientByCardOrId(s, patient_key);
    if (patient == nullptr) {
        out << "未找到患者。\n";
        return;
    }

    out << "患者：" << patient->name << " " << patient->id << "\n";
    out << "\n[就医时间线]\n";
    if (patient->medical_records.empty()) {
        out << "暂无就医时间线记录。\n";
        return;
    }

    int index = 1;
    for (const auto& record : patient->medical_records) {
        out << index++ << ". "
            << (record.created_at.empty() ? "-" : record.created_at) << " "
            << RecordTypeLabel(record.type) << "    "
            << record.summary << "\n";
    }
}

bool RunReportsMenu(RuntimeState& s, istream& in, ostream& out, const domain::Account& account) {
    while (true) {
        out << "\n[报表查询中心]\n"
            << "1. 按患者查看就医时间线\n"
            << "2. 查看患者费用清单\n"
            << "3. 查看患者住院摘要\n"
            << "4. 按患者查看历史诊疗信息\n"
            << "5. 按医生工号查看诊疗信息\n"
            << "6. 按科室查看诊疗信息\n"
            << "7. 按药品名称查询\n"
            << "8. 统计医生出诊和繁忙程度\n"
            << "9. 查看当前住院患者报表\n"
            << "10. 查看药品库存报表\n"
            << "11. 查看床位使用率\n"
            << "12. 查看低库存预警\n"
            << "13. 统计医院营业额\n"
            << "14. 打印时间范围内所有诊疗信息\n"
            << "0. 返回\n";
        const auto choice = ReadMenuChoice(in, out, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14}, "请选择操作：");
        if (!choice.has_value()) return false;
        if (choice.value() == 0) return true;
        if (!HandleReportMenuChoice(s, in, out, account, choice.value())) return false;
    }
}

}  // namespace hospital::app::runtime
