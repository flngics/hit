#include "modules/consultation/consultation_service.h"

#include <algorithm>
#include <cctype>
#include <numeric>
#include <unordered_set>

#include "core/time_utils.h"

using namespace std;

namespace hospital::modules::consultation {

ConsultationService::ConsultationService(core::IdGenerator* id_generator) : id_generator_(id_generator) {}

void ConsultationService::SetTimestampProvider(TimestampProvider provider) {
    timestamp_provider_ = std::move(provider);
}

string ConsultationService::NowSecond() const {
    if (timestamp_provider_) {
        return timestamp_provider_();
    }
    return core::BuildCurrentSecondTimestamp();
}

namespace {

// 以下为药品检索辅助函数
// 支持商品名、通用名、别名和拼音混合匹配
string NormalizeKeyword(string text) {
    transform(text.begin(), text.end(), text.begin(), [](unsigned char ch) {
        if (ch >= 'a' && ch <= 'z') {
            return static_cast<char>(ch - ('a' - 'A'));
        }
        return static_cast<char>(ch);
    });
    return text;
}

bool ContainsNormalized(const string& haystack, const string& needle) {
    if (needle.empty()) {
        return false;
    }
    return NormalizeKeyword(haystack).find(needle) != string::npos;
}

bool IsPureAlphabetic(const string& text) {
    if (text.empty()) {
        return false;
    }
    return all_of(text.begin(), text.end(), [](unsigned char ch) {
        return isalpha(ch) != 0;
    });
}

bool MatchedByPinyin(const domain::Drug& drug, const string& normalized_keyword) {
    return ContainsNormalized(drug.pinyin, normalized_keyword);
}

bool MatchedByFallbackFields(const domain::Drug& drug, const string& normalized_keyword) {
    if (ContainsNormalized(drug.name, normalized_keyword) ||
        ContainsNormalized(drug.generic_name, normalized_keyword) ||
        ContainsNormalized(drug.trade_name, normalized_keyword)) {
        return true;
    }
    for (const string& alias : drug.aliases) {
        if (ContainsNormalized(alias, normalized_keyword)) {
            return true;
        }
    }
    return false;
}

string ResolvePrescriptionDrugName(const domain::Drug& drug) {
    if (!drug.generic_name.empty()) {
        return drug.generic_name;
    }
    if (!drug.name.empty()) {
        return drug.name;
    }
    return drug.trade_name;
}

int ResolveDrugUnitPrice(const string& drug_id, const unordered_map<string, int>* drug_prices) {
    if (drug_prices == nullptr) {
        return 1000;
    }
    const auto it = drug_prices->find(drug_id);
    return it == drug_prices->end() ? 1000 : it->second;
}

string ResolveConsultationDepartment(const domain::Consultation& consultation,
                                     const core::LinkedList<domain::Doctor>* doctors,
                                     const core::LinkedList<domain::Registration>* registrations) {
    if (doctors != nullptr) {
        for (const auto& doctor : *doctors) {
            if (doctor.id == consultation.doctor_id) {
                return doctor.department;
            }
        }
    }
    if (registrations == nullptr) {
        return "";
    }
    for (const auto& registration : *registrations) {
        if (registration.id == consultation.registration_id) {
            return registration.department;
        }
    }
    return "";
}

bool DrugAllowedForDepartment(const domain::Drug& drug, const string& department) {
    if (drug.departments.empty()) {
        return true;
    }
    if (department.empty()) {
        return false;
    }
    return find(drug.departments.begin(), drug.departments.end(), department) != drug.departments.end();
}

}  // 匿名命名空间

core::OperationResult ConsultationService::CreateConsultation(const CreateConsultationInput& input,
                                                              core::LinkedList<domain::Consultation>* consultations,
                                                              core::LinkedList<domain::Registration>* registrations) const {
    if (consultations == nullptr || id_generator_ == nullptr) {
        return {core::ErrorCode::kInvalidInput, "看诊记录存储未初始化"};
    }
    if (input.registration_id.empty() || input.chief_complaint.empty() || input.diagnosis.empty() || input.advice.empty()) {
        return {core::ErrorCode::kInvalidInput, "挂号编号不能为空"};
    }
    for (const domain::Consultation& consultation : *consultations) {
        // 一个挂号只能对应一条有效看诊记录
        // 这样后续检查和处方关系才稳定
        if (consultation.registration_id == input.registration_id && consultation.active) {
            return {core::ErrorCode::kConflict, "该挂号已存在看诊记录"};
        }
    }

    domain::Registration* registration = nullptr;
    if (registrations != nullptr) {
        for (domain::Registration& reg : *registrations) {
            if (reg.id == input.registration_id) {
                registration = &reg;
                break;
            }
        }
        if (registration == nullptr) {
            return {core::ErrorCode::kNotFound, "未找到挂号记录"};
        }
        if (registration->status != core::RegistrationStatus::kQueued) {
            return {core::ErrorCode::kConflict, "挂号不在候诊状态"};
        }
    }

    domain::Consultation consultation;
    consultation.id = id_generator_->Next("CONS");
    consultation.registration_id = input.registration_id;
    consultation.patient_id = registration == nullptr ? "" : registration->patient_id;
    consultation.doctor_id = registration == nullptr ? "" : registration->doctor_id;
    consultation.created_at = NowSecond();
    consultation.chief_complaint = input.chief_complaint;
    consultation.diagnosis = input.diagnosis;
    consultation.advice = input.advice;
    consultation.active = true;
    consultations->push_back(consultation);
    if (registration != nullptr) {
        registration->status = core::RegistrationStatus::kCompleted;
    }
    return {core::ErrorCode::kOk, consultation.id};
}

core::OperationResult ConsultationService::CreateExamRecord(const CreateExamRecordInput& input,
                                                            core::LinkedList<domain::Consultation>* consultations,
                                                            core::LinkedList<domain::ExamRecord>* exams) const {
    if (consultations == nullptr || exams == nullptr || id_generator_ == nullptr) {
        return {core::ErrorCode::kInvalidInput, "检查记录存储未初始化"};
    }
    if (input.consultation_id.empty() || input.items.empty()) {
        return {core::ErrorCode::kInvalidInput, "检查信息不完整"};
    }

    domain::Consultation* consultation_ptr = nullptr;
    for (domain::Consultation& consultation : *consultations) {
        if (consultation.id == input.consultation_id) {
            consultation_ptr = &consultation;
            break;
        }
    }
    if (consultation_ptr == nullptr) {
        return {core::ErrorCode::kNotFound, "未找到看诊记录"};
    }

    unordered_set<string> names;
    // 检查项名称需要去重
    // 避免同一次检查重复收费
    for (const auto& item : input.items) {
        if (item.name.empty() || item.fee_cents <= 0) {
            return {core::ErrorCode::kInvalidInput, "检查项目无效"};
        }
        if (!names.insert(item.name).second) {
            return {core::ErrorCode::kConflict, "检查项目重复"};
        }
    }

    domain::ExamRecord exam;
    exam.id = id_generator_->Next("EXAM");
    exam.consultation_id = input.consultation_id;
    exam.patient_id = consultation_ptr->patient_id;
    exam.doctor_id = consultation_ptr->doctor_id;
    exam.created_at = NowSecond();
    for (const auto& item : input.items) {
        exam.items.push_back(item);
        exam.total_fee_cents += item.fee_cents;
        consultation_ptr->exam_items.push_back(item.name);
    }
    exam.active = true;
    exams->push_back(std::move(exam));
    return {core::ErrorCode::kOk, exams->back().id};
}

core::OperationResult ConsultationService::AddExamItem(const string& consultation_id, string exam_item,
                                                       core::LinkedList<domain::Consultation>* consultations) const {
    if (consultations == nullptr) {
        return {core::ErrorCode::kInvalidInput, "看诊记录存储未初始化"};
    }
    if (consultation_id.empty() || exam_item.empty() || exam_item.size() > 200) {
        return {core::ErrorCode::kInvalidInput, "检查项目信息无效"};
    }
    for (domain::Consultation& consultation : *consultations) {
        if (consultation.id == consultation_id) {
            for (const string& existing : consultation.exam_items) {
                if (existing == exam_item) {
                    return {core::ErrorCode::kConflict, "检查项目重复"};
                }
            }
            consultation.exam_items.push_back(move(exam_item));
            return {core::ErrorCode::kOk, "检查项目追加成功"};
        }
    }
    return {core::ErrorCode::kNotFound, "未找到看诊记录"};
}

core::OperationResult ConsultationService::CreatePrescription(const string& consultation_id,
                                                              vector<domain::PrescriptionItem> items,
                                                              core::LinkedList<domain::Consultation>* consultations,
                                                              core::LinkedList<domain::Prescription>* prescriptions,
                                                              const core::LinkedList<domain::Drug>* drugs,
                                                              const unordered_map<string, int>* drug_prices,
                                                              const core::LinkedList<domain::Doctor>* doctors,
                                                              const core::LinkedList<domain::Registration>* registrations) const {
    if (consultations == nullptr || prescriptions == nullptr || id_generator_ == nullptr) {
        return {core::ErrorCode::kInvalidInput, "处方记录存储未初始化"};
    }
    if (consultation_id.empty() || items.empty() || items.size() > 10) {
        return {core::ErrorCode::kInvalidInput, "处方明细无效"};
    }
    for (const domain::PrescriptionItem& item : items) {
        if (item.drug_id.empty() || item.quantity <= 0 || item.quantity > 100) {
            return {core::ErrorCode::kInvalidInput, "处方项目无效"};
        }
    }

    domain::Consultation* consultation_ptr = nullptr;
    for (domain::Consultation& consultation : *consultations) {
        if (consultation.id == consultation_id) {
            consultation_ptr = &consultation;
            break;
        }
    }
    if (consultation_ptr == nullptr) {
        return {core::ErrorCode::kNotFound, "未找到看诊记录"};
    }
    if (!consultation_ptr->prescription_id.empty()) {
        return {core::ErrorCode::kConflict, "一次看诊只能开具一张处方"};
    }
    const string consultation_department = ResolveConsultationDepartment(*consultation_ptr, doctors, registrations);

    // 创建处方时固化药名和价格快照
    // 后续价格变化不能影响历史费用
    for (domain::PrescriptionItem& item : items) {
        const domain::Drug* matched_drug = nullptr;
        if (drugs != nullptr) {
            for (const auto& drug : *drugs) {
                if (drug.id == item.drug_id) {
                    matched_drug = &drug;
                    break;
                }
            }
            if (matched_drug == nullptr) {
                return {core::ErrorCode::kNotFound, "处方项目中的药品不存在"};
            }
            if (!DrugAllowedForDepartment(*matched_drug, consultation_department)) {
                if (consultation_department.empty()) {
                    return {core::ErrorCode::kInvalidInput, "科室限定药品需要看诊科室信息"};
                }
                return {core::ErrorCode::kInvalidInput, "该药品不适用于当前看诊科室"};
            }
        }
        if (item.drug_name_snapshot.empty()) {
            item.drug_name_snapshot = matched_drug == nullptr ? item.drug_id : ResolvePrescriptionDrugName(*matched_drug);
        }
        if (item.unit_price_cents <= 0) {
            item.unit_price_cents = ResolveDrugUnitPrice(item.drug_id, drug_prices);
        }
        if (item.subtotal_cents <= 0) {
            item.subtotal_cents = item.quantity * item.unit_price_cents;
        }
        if (item.subtotal_cents != item.quantity * item.unit_price_cents) {
            return {core::ErrorCode::kInvalidInput, "处方金额计算异常"};
        }
    }

    domain::Prescription prescription;
    prescription.id = id_generator_->Next("RX");
    prescription.consultation_id = consultation_id;
    prescription.items = move(items);
    prescription.total_amount_cents = accumulate(prescription.items.begin(), prescription.items.end(), 0,
                                                 [](int total, const domain::PrescriptionItem& item) {
                                                     return total + item.subtotal_cents;
                                                 });
    prescription.status = core::PrescriptionStatus::kPendingDispense;
    prescription.created_at = NowSecond();
    prescription.active = true;
    prescriptions->push_back(prescription);
    consultation_ptr->prescription_id = prescription.id;
    return {core::ErrorCode::kOk, prescription.id};
}

core::OperationResult ConsultationService::MarkPendingDispense(const string& prescription_id,
                                                               core::LinkedList<domain::Prescription>* prescriptions) const {
    if (prescriptions == nullptr) {
        return {core::ErrorCode::kInvalidInput, "处方记录存储未初始化"};
    }
    for (domain::Prescription& prescription : *prescriptions) {
        if (prescription.id == prescription_id) {
            prescription.status = core::PrescriptionStatus::kPendingDispense;
            prescription.rolled_back_at.clear();
            return {core::ErrorCode::kOk, "处方待发药"};
        }
    }
    return {core::ErrorCode::kNotFound, "未找到处方"};
}

vector<DrugSearchResult> ConsultationService::SearchDrugCandidates(const string& keyword,
                                                                   const core::LinkedList<domain::Drug>& drugs,
                                                                   size_t limit) const {
    vector<DrugSearchResult> results;
    const string normalized = NormalizeKeyword(keyword);
    if (normalized.empty() || limit == 0) {
        return results;
    }

    unordered_set<string> emitted_ids;
    const auto emit_if_needed = [&](const domain::Drug& drug) -> bool {
        if (emitted_ids.count(drug.id) > 0) {
            return true;
        }
        emitted_ids.insert(drug.id);
        results.push_back({drug.id,
                           drug.generic_name.empty() ? drug.name : drug.generic_name,
                           drug.trade_name,
                           drug.pinyin,
                           drug.stock});
        if (results.size() >= limit) {
            return false;
        }
        return true;
    };

    for (const domain::Drug& drug : drugs) {
        const bool matched = (IsPureAlphabetic(keyword) && MatchedByPinyin(drug, normalized)) ||
            MatchedByFallbackFields(drug, normalized);
        if (!matched) {
            continue;
        }
        if (!emit_if_needed(drug)) {
            return results;
        }
    }
    return results;
}

}  // namespace hospital::modules::consultation
