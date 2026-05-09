#include "modules/inventory/inventory_service.h"

#include <algorithm>
#include <climits>
#include <iterator>

#include "core/time_utils.h"

using namespace std;

namespace hospital::modules::inventory {

InventoryService::InventoryService(core::IdGenerator* id_generator) : id_generator_(id_generator) {}

void InventoryService::SetTimestampProvider(TimestampProvider provider) {
    timestamp_provider_ = std::move(provider);
}

string InventoryService::NowSecond() const {
    if (timestamp_provider_) {
        return timestamp_provider_();
    }
    return core::BuildCurrentSecondTimestamp();
}

namespace {

// 以下为药房写操作辅助函数
// 先找齐关联对象，再执行库存变更
domain::Drug* FindDrugMutable(const string& drug_id, core::LinkedList<domain::Drug>* drugs) {
    if (drugs == nullptr) {
        return nullptr;
    }
    for (domain::Drug& drug : *drugs) {
        if (drug.id == drug_id) {
            return &drug;
        }
    }
    return nullptr;
}

domain::Prescription* FindPrescriptionMutable(const string& prescription_id,
                                              core::LinkedList<domain::Prescription>* prescriptions) {
    if (prescriptions == nullptr) {
        return nullptr;
    }
    for (domain::Prescription& prescription : *prescriptions) {
        if (prescription.id == prescription_id) {
            return &prescription;
        }
    }
    return nullptr;
}

}  // 匿名命名空间

const domain::Drug* InventoryService::FindDrugById(const string& drug_id, const core::LinkedList<domain::Drug>& drugs) const {
    for (const domain::Drug& drug : drugs) {
        if (drug.id == drug_id) {
            return &drug;
        }
    }
    return nullptr;
}

core::OperationResult InventoryService::StockIn(const StockInInput& input,
                                                core::LinkedList<domain::Drug>* drugs,
                                                core::LinkedList<domain::StockInRecord>* stock_ins) const {
    if (stock_ins == nullptr || id_generator_ == nullptr) {
        return {core::ErrorCode::kInvalidInput, "入库记录存储未初始化"};
    }
    if (input.drug_id.empty() || input.quantity <= 0) {
        return {core::ErrorCode::kInvalidInput, "数量必须为正数"};
    }
    if (input.supplier.empty()) {
        return {core::ErrorCode::kInvalidInput, "供应商不能为空"};
    }
    domain::Drug* drug = FindDrugMutable(input.drug_id, drugs);
    if (drug == nullptr) {
        return {core::ErrorCode::kNotFound, "未找到药品"};
    }
    if (drug->stock > INT_MAX - input.quantity) {
        return {core::ErrorCode::kInvalidInput, "库存数量超出允许范围"};
    }
    drug->stock += input.quantity;
    domain::StockInRecord record;
    record.id = id_generator_->Next("SIN");
    record.drug_id = input.drug_id;
    record.quantity = input.quantity;
    record.supplier = input.supplier;
    record.created_at = NowSecond();
    record.operator_id = input.operator_id;
    stock_ins->push_back(std::move(record));
    return {core::ErrorCode::kOk, "药品入库成功"};
}

core::OperationResult InventoryService::DispensePrescription(const string& prescription_id,
                                                             core::LinkedList<domain::Prescription>* prescriptions,
                                                             core::LinkedList<domain::Drug>* drugs) const {
    if (prescriptions == nullptr || drugs == nullptr) {
        return {core::ErrorCode::kInvalidInput, "药房数据存储未初始化"};
    }
    for (domain::Prescription& prescription : *prescriptions) {
        if (prescription.id != prescription_id) {
            continue;
        }
        if (prescription.status != core::PrescriptionStatus::kPendingDispense) {
            return {core::ErrorCode::kConflict, "处方不是待发药状态"};
        }
        // 先检查整张处方库存
        // 任何一种药不足都直接失败
        for (const domain::PrescriptionItem& item : prescription.items) {
            if (item.quantity <= 0 || item.quantity > 100) {
                return {core::ErrorCode::kInvalidInput, "处方药品数量无效"};
            }
            domain::Drug* drug = FindDrugMutable(item.drug_id, drugs);
            if (drug == nullptr) {
                return {core::ErrorCode::kNotFound, "处方中的药品不存在"};
            }
            if (drug->stock < item.quantity) {
                prescription.status = core::PrescriptionStatus::kPendingDispense;
                return {core::ErrorCode::kInsufficientInventory, "库存不足，不能部分发药"};
            }
        }
        for (const domain::PrescriptionItem& item : prescription.items) {
            domain::Drug* drug = FindDrugMutable(item.drug_id, drugs);
            drug->stock -= item.quantity;
        }
        prescription.status = core::PrescriptionStatus::kDispensed;
        prescription.dispensed_at = NowSecond();
        return {core::ErrorCode::kOk, "发药完成"};
    }
    return {core::ErrorCode::kNotFound, "未找到处方"};
}

core::OperationResult InventoryService::ReturnDispensedPrescription(const DrugReturnInput& input,
                                                                    core::LinkedList<domain::Prescription>* prescriptions,
                                                                    const core::LinkedList<domain::Consultation>& consultations,
                                                                    core::LinkedList<domain::Drug>* drugs,
                                                                    core::LinkedList<domain::DrugReturnRecord>* drug_returns) const {
    if (prescriptions == nullptr || drugs == nullptr || drug_returns == nullptr || id_generator_ == nullptr) {
        return {core::ErrorCode::kInvalidInput, "药房数据存储未初始化"};
    }
    if (input.prescription_id.empty() || input.reason.empty()) {
        return {core::ErrorCode::kInvalidInput, "退药原因不能为空"};
    }
    domain::Prescription* prescription = FindPrescriptionMutable(input.prescription_id, prescriptions);
    if (prescription == nullptr) {
        return {core::ErrorCode::kNotFound, "未找到处方"};
    }
    if (prescription->status != core::PrescriptionStatus::kDispensed) {
        return {core::ErrorCode::kConflict, "只有已发药处方可以退药"};
    }
    // 退药前先校验整张处方
    // 校验通过后再统一回补库存和生成退药记录
    for (const domain::PrescriptionItem& item : prescription->items) {
        if (item.quantity <= 0 || item.quantity > 100) {
            return {core::ErrorCode::kInvalidInput, "处方药品数量无效"};
        }
        if (FindDrugMutable(item.drug_id, drugs) == nullptr) {
            return {core::ErrorCode::kNotFound, "处方中的药品不存在"};
        }
    }
    for (const domain::PrescriptionItem& item : prescription->items) {
        domain::Drug* drug = FindDrugMutable(item.drug_id, drugs);
        if (drug->stock > INT_MAX - item.quantity) {
            return {core::ErrorCode::kInvalidInput, "库存数量超出允许范围"};
        }
        drug->stock += item.quantity;
    }

    string patient_id;
    for (const auto& consultation : consultations) {
        if (consultation.id == prescription->consultation_id) {
            patient_id = consultation.patient_id;
            break;
        }
    }

    prescription->status = core::PrescriptionStatus::kReturned;
    domain::DrugReturnRecord record;
    record.id = id_generator_->Next("DRET");
    record.prescription_id = input.prescription_id;
    record.patient_id = patient_id;
    record.reason = input.reason;
    record.returned_at = NowSecond();
    record.operator_id = input.operator_id;
    drug_returns->push_back(std::move(record));
    return {core::ErrorCode::kOk, "退药完成"};
}

core::OperationResult InventoryService::RollbackPrescription(const string& prescription_id,
                                                             core::LinkedList<domain::Prescription>* prescriptions,
                                                             core::LinkedList<domain::Drug>* drugs) const {
    if (prescriptions == nullptr || drugs == nullptr) {
        return {core::ErrorCode::kInvalidInput, "药房数据存储未初始化"};
    }
    for (domain::Prescription& prescription : *prescriptions) {
        if (prescription.id != prescription_id) {
            continue;
        }
        if (prescription.status != core::PrescriptionStatus::kDispensed) {
            return {core::ErrorCode::kConflict, "处方不是已发药状态"};
        }
        for (const domain::PrescriptionItem& item : prescription.items) {
            if (item.quantity <= 0 || item.quantity > 100) {
                return {core::ErrorCode::kInvalidInput, "处方药品数量无效"};
            }
            if (FindDrugMutable(item.drug_id, drugs) == nullptr) {
                return {core::ErrorCode::kNotFound, "处方中的药品不存在"};
            }
        }
        for (const domain::PrescriptionItem& item : prescription.items) {
            domain::Drug* drug = FindDrugMutable(item.drug_id, drugs);
            if (drug->stock > INT_MAX - item.quantity) {
                return {core::ErrorCode::kInvalidInput, "库存数量超出允许范围"};
            }
            drug->stock += item.quantity;
        }
        prescription.status = core::PrescriptionStatus::kRolledBack;
        prescription.rolled_back_at = NowSecond();
        prescription.active = false;
        return {core::ErrorCode::kOk, "处方发药已回滚"};
    }
    return {core::ErrorCode::kNotFound, "未找到处方"};
}

vector<domain::Drug> InventoryService::TopLowStock(const core::LinkedList<domain::Drug>& drugs, size_t limit) const {
    // 低库存排序先看低于阈值多少
    // 再看当前库存数量
    vector<domain::Drug> result;
    copy_if(drugs.begin(), drugs.end(), back_inserter(result), [](const domain::Drug& drug) {
        return drug.stock <= drug.low_stock_threshold;
    });
    sort(result.begin(), result.end(), [](const domain::Drug& left, const domain::Drug& right) {
        const int left_gap = left.stock - left.low_stock_threshold;
        const int right_gap = right.stock - right.low_stock_threshold;
        if (left_gap != right_gap) {
            return left_gap < right_gap;
        }
        if (left.stock != right.stock) {
            return left.stock < right.stock;
        }
        return left.id < right.id;
    });
    if (result.size() > limit) {
        result.resize(limit);
    }
    return result;
}

}  // namespace hospital::modules::inventory
