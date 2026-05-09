#pragma once

#include <functional>
#include <string>
#include <vector>

#include "core/id_generator.h"
#include "core/linked_list.h"
#include "core/operation_result.h"
#include "domain/entities.h"

using namespace std;

namespace hospital::modules::inventory {

struct StockInInput {
    string drug_id;
    int quantity = 0;
    string supplier;
    string operator_id;
};

struct DrugReturnInput {
    string prescription_id;
    string reason;
    string operator_id;
};

class InventoryService {
public:
    using TimestampProvider = std::function<std::string()>;

    explicit InventoryService(core::IdGenerator* id_generator = nullptr);
    void SetTimestampProvider(TimestampProvider provider);

    const domain::Drug* FindDrugById(const string& drug_id, const core::LinkedList<domain::Drug>& drugs) const;
    core::OperationResult StockIn(const StockInInput& input,
                                  core::LinkedList<domain::Drug>* drugs,
                                  core::LinkedList<domain::StockInRecord>* stock_ins) const;
    core::OperationResult DispensePrescription(const string& prescription_id, core::LinkedList<domain::Prescription>* prescriptions,
                                               core::LinkedList<domain::Drug>* drugs) const;
    core::OperationResult ReturnDispensedPrescription(const DrugReturnInput& input,
                                                      core::LinkedList<domain::Prescription>* prescriptions,
                                                      const core::LinkedList<domain::Consultation>& consultations,
                                                      core::LinkedList<domain::Drug>* drugs,
                                                      core::LinkedList<domain::DrugReturnRecord>* drug_returns) const;
    core::OperationResult RollbackPrescription(const string& prescription_id, core::LinkedList<domain::Prescription>* prescriptions,
                                               core::LinkedList<domain::Drug>* drugs) const;
    vector<domain::Drug> TopLowStock(const core::LinkedList<domain::Drug>& drugs, size_t limit = 10) const;

private:
    std::string NowSecond() const;

    core::IdGenerator* id_generator_ = nullptr;
    TimestampProvider timestamp_provider_;
};

}  // namespace hospital::modules::inventory
