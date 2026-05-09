#include "persistence/medical_record_importer.h"

#include <fstream>
#include <sstream>

#include "app/runtime/runtime_codec.h"
#include "app/runtime/runtime_lookup.h"
#include "app/runtime/runtime_state_internal.h"
#include "core/time_utils.h"

namespace hospital::persistence {

using namespace std;

namespace {

// 以下为导入辅助函数
// 坏行跳过并累计 warning
void AddWarning(MedicalRecordImportSummary* summary, int line_number, const string& message) {
    if (summary == nullptr) {
        return;
    }
    ++summary->warning_count;
    summary->warnings.push_back({line_number, message});
}

bool DoctorExists(const app::runtime::RuntimeState& state, const string& doctor_id) {
    return app::runtime::FindById(state.doctors, doctor_id) != nullptr;
}

bool DepartmentExists(const app::runtime::RuntimeState& state, const string& department) {
    if (department.empty()) {
        return false;
    }
    for (const auto& doctor : state.doctors) {
        if (doctor.department == department) {
            return true;
        }
    }
    return false;
}

bool PatientExists(const app::runtime::RuntimeState& state, const string& patient_id) {
    return app::runtime::FindById(state.patients, patient_id) != nullptr;
}

bool ParseActive(const string& token, bool* out) {
    if (out == nullptr) {
        return false;
    }
    const auto parsed = app::runtime::ParseBoolToken(token);
    if (!parsed.has_value()) {
        return false;
    }
    *out = parsed.value();
    return true;
}

bool IsHeaderLine(const vector<string>& fields) {
    return !fields.empty() && fields[0] == "type";
}

core::OperationResult ImportRegistration(const vector<string>& fields,
                                         app::runtime::RuntimeState* state,
                                         MedicalRecordImportSummary* summary,
                                         int line_number) {
    if (fields.size() != 12) {
        AddWarning(summary, line_number, "挂号记录字段数量不匹配");
        ++summary->skipped_count;
        return {core::ErrorCode::kParseFailure, "已跳过"};
    }

    // 挂号导入先走正常服务层
    // 创建后再回填历史时间和状态
    const string& patient_id = fields[1];
    const string& doctor_id = fields[2];
    const string& department = fields[3];
    const string& created_at_raw = fields[4];
    const string& status_note = fields[10];
    bool active = false;

    if (!PatientExists(*state, patient_id)) {
        AddWarning(summary, line_number, "患者编号不存在");
        ++summary->skipped_count;
        return {core::ErrorCode::kNotFound, "已跳过"};
    }
    if (!DoctorExists(*state, doctor_id)) {
        AddWarning(summary, line_number, "医生编号不存在");
        ++summary->skipped_count;
        return {core::ErrorCode::kNotFound, "skipped"};
    }
    if (!DepartmentExists(*state, department)) {
        AddWarning(summary, line_number, "科室不存在");
        ++summary->skipped_count;
        return {core::ErrorCode::kNotFound, "已跳过"};
    }
    const auto created_at = core::NormalizeToSecondTimestamp(created_at_raw);
    if (!created_at.has_value()) {
        AddWarning(summary, line_number, "挂号记录格式无效");
        ++summary->skipped_count;
        return {core::ErrorCode::kParseFailure, "已跳过"};
    }

    const string visit_date = created_at->substr(0, 10);
    const auto parsed_start_hour = app::runtime::ParseIntToken(fields[5]);
    const auto parsed_end_hour = app::runtime::ParseIntToken(fields[6]);
    const auto parsed_registered_at = core::NormalizeToSecondTimestamp(fields[7]);
    const auto parsed_emergency = app::runtime::ParseBoolToken(fields[8]);
    const auto parsed_amount = app::runtime::ParseIntToken(fields[9]);
    if (!parsed_start_hour.has_value() || !parsed_end_hour.has_value() ||
        !core::IsValidHourSlot(parsed_start_hour.value(), parsed_end_hour.value()) ||
        !parsed_registered_at.has_value() || !parsed_emergency.has_value() ||
        !parsed_amount.has_value() || !ParseActive(fields[11], &active)) {
        AddWarning(summary, line_number, "挂号记录格式无效");
        ++summary->skipped_count;
        return {core::ErrorCode::kParseFailure, "已跳过"};
    }

    modules::registration::CreateRegistrationInput input;
    input.patient_id = patient_id;
    input.doctor_id = doctor_id;
    input.department = department;
    input.date = visit_date;
    input.slot = parsed_start_hour.value() < 12 ? core::TimeSlot::kMorning : core::TimeSlot::kAfternoon;
    input.slot_start_hour = parsed_start_hour.value();
    input.slot_end_hour = parsed_end_hour.value();
    input.emergency = parsed_emergency.value();
    input.allow_scheduled_emergency_for_import = true;
    auto result = state->registration_service.Create(input,
                                                     &state->registrations,
                                                     &state->patients);
    if (!result.Ok()) {
        AddWarning(summary, line_number, "挂号记录创建失败：" + result.message);
        ++summary->skipped_count;
        return result;
    }
    if (auto* created = app::runtime::FindById(&state->registrations, result.message); created != nullptr) {
        created->active = active;
        created->created_at = created_at.value();
        created->registered_at = parsed_registered_at.value();
        if (!status_note.empty()) {
            created->status_note = status_note;
        }
        if (!active) {
            created->status = core::RegistrationStatus::kDeleted;
            created->status_note =
                created->status_note.empty() ? "导入的非活动记录" : created->status_note + " | inactive";
        }
    }
    ++summary->imported_count;
    return {core::ErrorCode::kOk, result.message};
}

core::OperationResult ImportConsultation(const vector<string>& fields,
                                         app::runtime::RuntimeState* state,
                                         MedicalRecordImportSummary* summary,
                                         int line_number) {
    if (fields.size() != 10) {
        AddWarning(summary, line_number, "看诊记录字段数量不匹配");
        ++summary->skipped_count;
        return {core::ErrorCode::kParseFailure, "已跳过"};
    }
    const string& patient_id = fields[1];
    const string& doctor_id = fields[2];
    const string& department = fields[3];
    const string& created_at = fields[4];
    bool active = false;

    if (!PatientExists(*state, patient_id) || !DoctorExists(*state, doctor_id) || !DepartmentExists(*state, department) ||
        !core::NormalizeToSecondTimestamp(created_at).has_value() || !app::runtime::ParseIntToken(fields[8]).has_value() ||
        !ParseActive(fields[9], &active)) {
        AddWarning(summary, line_number, "看诊记录行无效");
        ++summary->skipped_count;
        return {core::ErrorCode::kParseFailure, "已跳过"};
    }

    // 看诊导入依赖已存在的挂号记录
    // 保证时间线和后续关联完整
    domain::Registration* registration = nullptr;
    for (auto& item : state->registrations) {
        if (item.patient_id == patient_id && item.doctor_id == doctor_id && item.department == department && item.active) {
            registration = &item;
            break;
        }
    }
    if (registration == nullptr) {
        AddWarning(summary, line_number, "看诊记录缺少对应挂号");
        ++summary->skipped_count;
        return {core::ErrorCode::kNotFound, "已跳过"};
    }

    auto result = state->consultation_service.CreateConsultation({registration->id, fields[5], fields[6], fields[7]},
                                                                 &state->consultations,
                                                                 &state->registrations);
    if (!result.Ok()) {
        AddWarning(summary, line_number, "看诊记录创建失败：" + result.message);
        ++summary->skipped_count;
        return result;
    }
    if (auto* created = app::runtime::FindById(&state->consultations, result.message); created != nullptr) {
        created->created_at = created_at;
        created->active = active;
        if (!active) {
            created->status_note = "导入的非活动记录";
        }
    }
    ++summary->imported_count;
    return {core::ErrorCode::kOk, result.message};
}

core::OperationResult ImportExam(const vector<string>& fields,
                                 app::runtime::RuntimeState* state,
                                 MedicalRecordImportSummary* summary,
                                 int line_number) {
    if (fields.size() != 9) {
        AddWarning(summary, line_number, "检查记录字段数量不匹配");
        ++summary->skipped_count;
        return {core::ErrorCode::kParseFailure, "已跳过"};
    }
    const string& patient_id = fields[1];
    const string& doctor_id = fields[2];
    const string& department = fields[3];
    const string& created_at = fields[4];
    const auto fee = app::runtime::ParseIntToken(fields[7]);
    bool active = false;

    if (!PatientExists(*state, patient_id) || !DoctorExists(*state, doctor_id) || !DepartmentExists(*state, department) ||
        !core::NormalizeToSecondTimestamp(created_at).has_value() || !fee.has_value() || !ParseActive(fields[8], &active)) {
        AddWarning(summary, line_number, "检查记录行无效");
        ++summary->skipped_count;
        return {core::ErrorCode::kParseFailure, "已跳过"};
    }

    // 检查导入同样依赖看诊记录
    // 这样费用和报表关系链保持一致
    domain::Consultation* consultation = nullptr;
    for (auto& item : state->consultations) {
        if (item.patient_id == patient_id && item.doctor_id == doctor_id && item.active) {
            consultation = &item;
            break;
        }
    }
    if (consultation == nullptr) {
        AddWarning(summary, line_number, "检查记录缺少对应看诊");
        ++summary->skipped_count;
        return {core::ErrorCode::kNotFound, "已跳过"};
    }

    vector<domain::ExamItem> items = {{fields[5], fee.value()}};
    auto result = state->consultation_service.CreateExamRecord({consultation->id, items}, &state->consultations, &state->exams);
    if (!result.Ok()) {
        AddWarning(summary, line_number, "检查记录创建失败：" + result.message);
        ++summary->skipped_count;
        return result;
    }
    if (auto* created = app::runtime::FindById(&state->exams, result.message); created != nullptr) {
        created->created_at = created_at;
        created->active = active;
        if (!fields[6].empty()) {
            created->status_note = "检查结果：" + fields[6];
        }
        if (!active) {
            created->status_note = created->status_note.empty() ? "导入的非活动记录" : created->status_note + " | inactive";
        }
    }
    ++summary->imported_count;
    return {core::ErrorCode::kOk, result.message};
}

}  // 匿名命名空间

core::OperationResult ImportMedicalRecordsFromFile(const string& path,
                                                   app::runtime::RuntimeState* state,
                                                   MedicalRecordImportSummary* summary) {
    if (state == nullptr || summary == nullptr) {
        return {core::ErrorCode::kInvalidInput, "导入运行状态未初始化"};
    }

    *summary = {};
    ifstream input(path);
    if (!input.is_open()) {
        return {core::ErrorCode::kNotFound, "导入文件不存在"};
    }

    string line;
    int line_number = 0;
    while (getline(input, line)) {
        ++line_number;
        if (line.empty()) {
            continue;
        }
        ++summary->total_lines;
        const auto fields = app::runtime::SplitFields(line, '|');
        if (IsHeaderLine(fields)) {
            continue;
        }
        if (fields.empty()) {
            continue;
        }

        const string type = fields[0];
        if (type == "REGISTRATION") {
            ImportRegistration(fields, state, summary, line_number);
            continue;
        }
        if (type == "CONSULTATION") {
            ImportConsultation(fields, state, summary, line_number);
            continue;
        }
        if (type == "EXAM") {
            ImportExam(fields, state, summary, line_number);
            continue;
        }
        if (type == "INPATIENT") {
            AddWarning(summary, line_number, "识别到住院导入记录，但当前版本暂不导入住院记录");
            ++summary->skipped_count;
            continue;
        }
        AddWarning(summary, line_number, "不支持的导入类型");
        ++summary->skipped_count;
    }

    app::runtime::detail::RefreshPatientMedicalRecordIndexes(state);
    return {core::ErrorCode::kOk, "诊疗记录导入完成"};
}

string FormatMedicalRecordImportSummary(const MedicalRecordImportSummary& summary) {
    ostringstream oss;
    oss << "total_lines=" << summary.total_lines
        << " imported_count=" << summary.imported_count
        << " skipped_count=" << summary.skipped_count
        << " warning_count=" << summary.warning_count;
    for (const auto& warning : summary.warnings) {
        oss << "\nline " << warning.line_number << ": " << warning.message;
    }
    return oss.str();
}

}  // namespace hospital::persistence
