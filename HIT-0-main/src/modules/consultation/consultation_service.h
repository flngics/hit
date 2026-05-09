#pragma once

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/id_generator.h"
#include "core/linked_list.h"
#include "core/operation_result.h"
#include "domain/entities.h"

using namespace std;

namespace hospital::modules::consultation {

struct CreateConsultationInput {
    string registration_id;
    string chief_complaint;
    string diagnosis;
    string advice;
};

struct CreateExamRecordInput {
    string consultation_id;
    vector<domain::ExamItem> items;
};

struct DrugSearchResult {
    string drug_id;
    string generic_name;
    string trade_name;
    string pinyin;
    int stock = 0;
};

class ConsultationService {
public:
    using TimestampProvider = std::function<std::string()>;

    explicit ConsultationService(core::IdGenerator* id_generator);
    void SetTimestampProvider(TimestampProvider provider);

    core::OperationResult CreateConsultation(const CreateConsultationInput& input,
                                             core::LinkedList<domain::Consultation>* consultations,
                                             core::LinkedList<domain::Registration>* registrations = nullptr) const;
    core::OperationResult CreateExamRecord(const CreateExamRecordInput& input,
                                           core::LinkedList<domain::Consultation>* consultations,
                                           core::LinkedList<domain::ExamRecord>* exams) const;
    core::OperationResult AddExamItem(const string& consultation_id, string exam_item,
                                      core::LinkedList<domain::Consultation>* consultations) const;
    core::OperationResult CreatePrescription(const string& consultation_id, vector<domain::PrescriptionItem> items,
                                             core::LinkedList<domain::Consultation>* consultations,
                                             core::LinkedList<domain::Prescription>* prescriptions,
                                             const core::LinkedList<domain::Drug>* drugs = nullptr,
                                             const std::unordered_map<std::string, int>* drug_prices = nullptr,
                                             const core::LinkedList<domain::Doctor>* doctors = nullptr,
                                             const core::LinkedList<domain::Registration>* registrations = nullptr) const;
    core::OperationResult MarkPendingDispense(const string& prescription_id,
                                              core::LinkedList<domain::Prescription>* prescriptions) const;
    vector<DrugSearchResult> SearchDrugCandidates(const string& keyword, const core::LinkedList<domain::Drug>& drugs,
                                                  size_t limit = 10) const;

private:
    std::string NowSecond() const;

    core::IdGenerator* id_generator_;
    TimestampProvider timestamp_provider_;
};

}  // namespace hospital::modules::consultation
