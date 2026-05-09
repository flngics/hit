#include "app/runtime/medical_record_ops.h"

#include "app/runtime/runtime_lookup.h"
#include "app/runtime/runtime_state_internal.h"

namespace hospital::app::runtime {

using namespace std;

namespace {

string ComposeStatusNote(const string& action, const string& reason, const string& replacement_id = "") {
    string note = action;
    if (!reason.empty()) {
        note += ": " + reason;
    }
    if (!replacement_id.empty()) {
        note += " | replacement=" + replacement_id;
    }
    return note;
}

bool IsDeletedOrVoided(core::RegistrationStatus status) {
    return status == core::RegistrationStatus::kDeleted || status == core::RegistrationStatus::kVoided;
}

}  // 匿名命名空间

string MutableMedicalRecordTypeLabel(MutableMedicalRecordType type) {
    switch (type) {
        case MutableMedicalRecordType::kRegistration: return "REGISTRATION";
        case MutableMedicalRecordType::kConsultation: return "CONSULTATION";
        case MutableMedicalRecordType::kExam: return "EXAM";
        case MutableMedicalRecordType::kInpatient: return "INPATIENT";
    }
    return "UNKNOWN";
}

bool TryParseMutableMedicalRecordType(const string& text, MutableMedicalRecordType* out) {
    if (out == nullptr) {
        return false;
    }
    if (text == "REGISTRATION") {
        *out = MutableMedicalRecordType::kRegistration;
        return true;
    }
    if (text == "CONSULTATION") {
        *out = MutableMedicalRecordType::kConsultation;
        return true;
    }
    if (text == "EXAM") {
        *out = MutableMedicalRecordType::kExam;
        return true;
    }
    if (text == "INPATIENT") {
        *out = MutableMedicalRecordType::kInpatient;
        return true;
    }
    return false;
}

core::OperationResult DeleteMedicalRecord(RuntimeState* state,
                                          MutableMedicalRecordType type,
                                          const string& record_id,
                                          const string& reason) {
    if (state == nullptr || record_id.empty()) {
        return {core::ErrorCode::kInvalidInput, "删除记录信息不完整"};
    }

    switch (type) {
        case MutableMedicalRecordType::kRegistration: {
            auto* record = FindById(&state->registrations, record_id);
            if (record == nullptr) {
                return {core::ErrorCode::kNotFound, "未找到挂号记录"};
            }
            if (IsDeletedOrVoided(record->status)) {
                return {core::ErrorCode::kConflict, "挂号记录已关闭"};
            }
            record->status = core::RegistrationStatus::kDeleted;
            record->active = false;
            record->status_note = ComposeStatusNote("DELETED", reason);
            break;
        }
        case MutableMedicalRecordType::kConsultation: {
            auto* record = FindById(&state->consultations, record_id);
            if (record == nullptr) {
                return {core::ErrorCode::kNotFound, "未找到看诊记录"};
            }
            if (!record->active) {
                return {core::ErrorCode::kConflict, "看诊记录已失效"};
            }
            record->active = false;
            record->status_note = ComposeStatusNote("DELETED", reason);
            break;
        }
        case MutableMedicalRecordType::kExam: {
            auto* record = FindById(&state->exams, record_id);
            if (record == nullptr) {
                return {core::ErrorCode::kNotFound, "未找到检查记录"};
            }
            if (!record->active) {
                return {core::ErrorCode::kConflict, "检查记录已失效"};
            }
            record->active = false;
            record->status_note = ComposeStatusNote("DELETED", reason);
            break;
        }
        case MutableMedicalRecordType::kInpatient: {
            auto* record = FindById(&state->inpatients, record_id);
            if (record == nullptr) {
                return {core::ErrorCode::kNotFound, "未找到住院记录"};
            }
            if (record->status == core::InpatientStatus::kDeleted || record->status == core::InpatientStatus::kVoided) {
                return {core::ErrorCode::kConflict, "住院记录已关闭"};
            }
            record->status = core::InpatientStatus::kDeleted;
            record->active = false;
            record->status_note = ComposeStatusNote("DELETED", reason);
            if (auto* bed = FindById(&state->beds, record->bed_id); bed != nullptr) {
                bed->status = core::BedStatus::kAvailable;
                bed->current_patient_id.clear();
            }
            break;
        }
    }

    detail::RefreshPatientMedicalRecordIndexes(state);
    return {core::ErrorCode::kOk, "记录已逻辑删除"};
}

core::OperationResult ReplaceRegistration(RuntimeState* state,
                                          const string& registration_id,
                                          const string& void_reason,
                                          const modules::registration::CreateRegistrationInput& replacement) {
    if (state == nullptr) {
        return {core::ErrorCode::kInvalidInput, "运行状态未初始化"};
    }
    auto* record = FindById(&state->registrations, registration_id);
    if (record == nullptr) {
        return {core::ErrorCode::kNotFound, "未找到挂号记录"};
    }
    if (IsDeletedOrVoided(record->status)) {
        return {core::ErrorCode::kConflict, "挂号记录已关闭"};
    }

    const auto old_status = record->status;
    const bool old_active = record->active;
    const string old_note = record->status_note;
    record->status = core::RegistrationStatus::kVoided;
    record->active = false;
    record->status_note = ComposeStatusNote("VOIDED", void_reason);

    const auto create_result = state->registration_service.Create(replacement, &state->registrations, &state->patients);
    if (!create_result.Ok()) {
        record->status = old_status;
        record->active = old_active;
        record->status_note = old_note;
        return create_result;
    }

    record->status_note = ComposeStatusNote("VOIDED", void_reason, create_result.message);
    if (auto* new_record = FindById(&state->registrations, create_result.message); new_record != nullptr) {
        new_record->source_registration_id = registration_id;
    }
    detail::RefreshPatientMedicalRecordIndexes(state);
    return {core::ErrorCode::kOk, create_result.message};
}

core::OperationResult ReplaceRegistrationWithEmergency(
    RuntimeState* state,
    const string& registration_id,
    const string& void_reason,
    const modules::registration::CreateEmergencyRegistrationInput& replacement) {
    if (state == nullptr) {
        return {core::ErrorCode::kInvalidInput, "运行状态未初始化"};
    }
    auto* record = FindById(&state->registrations, registration_id);
    if (record == nullptr) {
        return {core::ErrorCode::kNotFound, "未找到挂号记录"};
    }
    if (IsDeletedOrVoided(record->status)) {
        return {core::ErrorCode::kConflict, "挂号记录已关闭"};
    }

    const auto old_status = record->status;
    const bool old_active = record->active;
    const string old_note = record->status_note;
    record->status = core::RegistrationStatus::kVoided;
    record->active = false;
    record->status_note = ComposeStatusNote("VOIDED", void_reason);

    const auto create_result = state->registration_service.CreateEmergency(replacement, &state->registrations, &state->patients);
    if (!create_result.Ok()) {
        record->status = old_status;
        record->active = old_active;
        record->status_note = old_note;
        return create_result;
    }

    record->status_note = ComposeStatusNote("VOIDED", void_reason, create_result.message);
    if (auto* new_record = FindById(&state->registrations, create_result.message); new_record != nullptr) {
        new_record->source_registration_id = registration_id;
    }
    detail::RefreshPatientMedicalRecordIndexes(state);
    return {core::ErrorCode::kOk, create_result.message};
}

core::OperationResult ReplaceConsultation(RuntimeState* state,
                                          const string& consultation_id,
                                          const string& void_reason,
                                          const modules::consultation::CreateConsultationInput& replacement) {
    if (state == nullptr) {
        return {core::ErrorCode::kInvalidInput, "运行状态未初始化"};
    }
    auto* record = FindById(&state->consultations, consultation_id);
    if (record == nullptr) {
        return {core::ErrorCode::kNotFound, "未找到看诊记录"};
    }
    if (!record->active) {
        return {core::ErrorCode::kConflict, "看诊记录已失效"};
    }

    const auto create_result = state->consultation_service.CreateConsultation(replacement, &state->consultations, &state->registrations);
    if (!create_result.Ok()) {
        return create_result;
    }

    record->active = false;
    record->status_note = ComposeStatusNote("VOIDED", void_reason, create_result.message);
    if (auto* new_record = FindById(&state->consultations, create_result.message); new_record != nullptr) {
        new_record->source_consultation_id = consultation_id;
    }
    detail::RefreshPatientMedicalRecordIndexes(state);
    return {core::ErrorCode::kOk, create_result.message};
}

core::OperationResult ReplaceExam(RuntimeState* state,
                                  const string& exam_id,
                                  const string& void_reason,
                                  const modules::consultation::CreateExamRecordInput& replacement) {
    if (state == nullptr) {
        return {core::ErrorCode::kInvalidInput, "运行状态未初始化"};
    }
    auto* record = FindById(&state->exams, exam_id);
    if (record == nullptr) {
        return {core::ErrorCode::kNotFound, "未找到检查记录"};
    }
    if (!record->active) {
        return {core::ErrorCode::kConflict, "检查记录已失效"};
    }

    const auto create_result = state->consultation_service.CreateExamRecord(replacement, &state->consultations, &state->exams);
    if (!create_result.Ok()) {
        return create_result;
    }

    record->active = false;
    record->status_note = ComposeStatusNote("VOIDED", void_reason, create_result.message);
    detail::RefreshPatientMedicalRecordIndexes(state);
    return {core::ErrorCode::kOk, create_result.message};
}

core::OperationResult ReplaceInpatient(RuntimeState* state,
                                       const string& inpatient_id,
                                       const string& void_reason,
                                       const modules::inpatient::AdmitRequest& replacement) {
    if (state == nullptr) {
        return {core::ErrorCode::kInvalidInput, "运行状态未初始化"};
    }
    auto* record = FindById(&state->inpatients, inpatient_id);
    if (record == nullptr) {
        return {core::ErrorCode::kNotFound, "未找到住院记录"};
    }
    if (record->status == core::InpatientStatus::kDeleted || record->status == core::InpatientStatus::kVoided) {
        return {core::ErrorCode::kConflict, "住院记录已关闭"};
    }

    const auto old_status = record->status;
    const bool old_active = record->active;
    const string old_note = record->status_note;
    domain::Bed* old_bed = FindById(&state->beds, record->bed_id);
    const auto old_bed_status = old_bed != nullptr ? old_bed->status : core::BedStatus::kAvailable;
    const string old_bed_patient_id = old_bed != nullptr ? old_bed->current_patient_id : string();

    if (old_bed != nullptr) {
        old_bed->status = core::BedStatus::kAvailable;
        old_bed->current_patient_id.clear();
    }

    const auto create_result = state->inpatient_service.Admit(replacement, state->wards, &state->beds, &state->inpatients);
    if (!create_result.Ok()) {
        record->status = old_status;
        record->active = old_active;
        record->status_note = old_note;
        if (old_bed != nullptr) {
            old_bed->status = old_bed_status;
            old_bed->current_patient_id = old_bed_patient_id;
        }
        return create_result;
    }

    record->status = core::InpatientStatus::kVoided;
    record->active = false;
    record->status_note = ComposeStatusNote("VOIDED", void_reason, create_result.message);
    if (auto* new_record = FindById(&state->inpatients, create_result.message); new_record != nullptr) {
        new_record->source_inpatient_id = inpatient_id;
    }
    detail::RefreshPatientMedicalRecordIndexes(state);
    return {core::ErrorCode::kOk, create_result.message};
}

}  // namespace hospital::app::runtime
