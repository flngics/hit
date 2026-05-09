#pragma once

#include <string>

#include "app/runtime/runtime_state.h"
#include "domain/entities.h"

namespace hospital::app::runtime::detail {

// 以下为 RuntimeState 内部辅助函数
// 避免把解析和索引维护逻辑堆回主文件
bool ParseInpatientChargeToken(const std::string& token, domain::InpatientCharge* out);
bool ParseExamItemToken(const std::string& token, domain::ExamItem* out);
bool ParseInpatientPaymentToken(const std::string& token,
                                std::string* id,
                                int* amount,
                                std::string* paid_at,
                                std::string* operator_id,
                                int* balance_after);
bool ParsePrescriptionItemsToken(const std::string& items_token, std::vector<domain::PrescriptionItem>* items);
int ResolveDrugUnitPrice(const RuntimeState& state, const std::string& drug_id);
int CalculatePrescriptionAmount(const RuntimeState& state, const domain::Prescription& prescription);
uint64_t ExtractCounterByPrefix(const std::string& id, const std::string& prefix);
void ReseedGeneratorFromCurrentData(RuntimeState* state);
domain::Patient* FindPatientById(RuntimeState* state, const std::string& patient_id);
const domain::Patient* FindPatientByCardOrId(const RuntimeState& state, const std::string& patient_key);
void AppendMedicalRecord(domain::Patient* patient, domain::MedicalRecordRef record);
void RefreshPatientMedicalRecordIndexes(RuntimeState* state);

}  // namespace hospital::app::runtime::detail
