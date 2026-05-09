#pragma once

#include <string>

#include "app/runtime/runtime_state.h"

namespace hospital::app::runtime {

enum class MutableMedicalRecordType {
    kRegistration,
    kConsultation,
    kExam,
    kInpatient,
};

std::string MutableMedicalRecordTypeLabel(MutableMedicalRecordType type);
bool TryParseMutableMedicalRecordType(const std::string& text, MutableMedicalRecordType* out);

core::OperationResult DeleteMedicalRecord(RuntimeState* state,
                                          MutableMedicalRecordType type,
                                          const std::string& record_id,
                                          const std::string& reason);

core::OperationResult ReplaceRegistration(RuntimeState* state,
                                          const std::string& registration_id,
                                          const std::string& void_reason,
                                          const modules::registration::CreateRegistrationInput& replacement);

core::OperationResult ReplaceRegistrationWithEmergency(
    RuntimeState* state,
    const std::string& registration_id,
    const std::string& void_reason,
    const modules::registration::CreateEmergencyRegistrationInput& replacement);

core::OperationResult ReplaceConsultation(RuntimeState* state,
                                          const std::string& consultation_id,
                                          const std::string& void_reason,
                                          const modules::consultation::CreateConsultationInput& replacement);

core::OperationResult ReplaceExam(RuntimeState* state,
                                  const std::string& exam_id,
                                  const std::string& void_reason,
                                  const modules::consultation::CreateExamRecordInput& replacement);

core::OperationResult ReplaceInpatient(RuntimeState* state,
                                       const std::string& inpatient_id,
                                       const std::string& void_reason,
                                       const modules::inpatient::AdmitRequest& replacement);

}  // namespace hospital::app::runtime
