#include "app/runtime/console_features.h"

#include <algorithm>
#include <istream>
#include <ostream>
#include <vector>

#include "app/runtime/console_io.h"
#include "app/runtime/console_menu_helpers.h"
#include "app/runtime/runtime_lookup.h"
#include "core/time_utils.h"

namespace hospital::app::runtime {

using namespace std;

namespace {

struct PendingPrescriptionOption {
    int menu_no = 0;
    string prescription_id;
    string patient_display;
    string doctor_display;
    int total_amount_cents = 0;
    string created_at;
};

string DisplayNameWithId(const string& name, const string& id) {
    if (!name.empty() && !id.empty()) return name + "（" + id + "）";
    if (!name.empty()) return name;
    if (!id.empty()) return id;
    return "-";
}

vector<PendingPrescriptionOption> BuildPendingPrescriptionOptions(const RuntimeState& s) {
    vector<PendingPrescriptionOption> rows;
    for (const auto& rx : s.prescriptions) {
        if (!rx.active || rx.status != core::PrescriptionStatus::kPendingDispense) continue;
        const auto* consultation = FindById(s.consultations, rx.consultation_id);
        const string patient_id = consultation == nullptr ? "" : consultation->patient_id;
        const string doctor_id = consultation == nullptr ? "" : consultation->doctor_id;
        const auto* patient = FindById(s.patients, patient_id);
        const auto* doctor = FindById(s.doctors, doctor_id);
        rows.push_back({0,
                        rx.id,
                        DisplayNameWithId(patient == nullptr ? "" : patient->name, patient_id),
                        DisplayNameWithId(doctor == nullptr ? "" : doctor->name, doctor_id),
                        rx.total_amount_cents,
                        rx.created_at});
    }
    sort(rows.begin(), rows.end(), [](const PendingPrescriptionOption& a, const PendingPrescriptionOption& b) {
        if (a.created_at == b.created_at) return a.prescription_id > b.prescription_id;
        return a.created_at > b.created_at;
    });
    for (size_t i = 0; i < rows.size(); ++i) rows[i].menu_no = static_cast<int>(i + 1);
    return rows;
}

void PrintLowStockList(RuntimeState& s, ostream& out) {
    const auto lows = s.inventory_service.TopLowStock(s.drugs, 20);
    out << "[低库存预警]\n";
    if (lows.empty()) {
        out << "暂无低库存预警。\n";
        return;
    }
    for (size_t i = 0; i < lows.size(); ++i) {
        out << (i + 1) << ". 药品：" << (lows[i].generic_name.empty() ? lows[i].name : lows[i].generic_name)
            << "（" << lows[i].id << "）"
            << " | 库存=" << lows[i].stock
            << " | 预警阈值=" << lows[i].low_stock_threshold << "\n";
    }
}

void PrintStockInHistory(RuntimeState& s, istream& in, ostream& out) {
    const string keyword = ReadRequiredText(in, out, "请输入药品编号或关键字：");
    if (keyword.empty()) return;

    string drug_id = keyword;
    if (s.inventory_service.FindDrugById(drug_id, s.drugs) == nullptr) {
        const auto selected = SelectDrugIdByKeyword(s.drugs, in, out, "请输入药品关键字：");
        if (!selected.has_value()) return;
        drug_id = selected.value();
    }

    out << "入库历史：\n";
    int index = 1;
    for (const auto& record : s.stock_ins) {
        if (record.drug_id != drug_id) continue;
        out << index++ << ". " << record.id
            << " | 数量=" << record.quantity
            << " | 供应商=" << record.supplier
            << " | 时间=" << (record.created_at.empty() ? "-" : record.created_at)
            << " | 操作人=" << record.operator_id << "\n";
    }
    if (index == 1) out << "该药品暂无入库记录。\n";
}

void AppendAuditWarning(ostream& out, const core::OperationResult& result) {
    if (!result.Ok()) out << "警告：写入审计日志失败：" << result.message << "\n";
}

}  // namespace

bool RunInventoryMenu(RuntimeState& s,
                      istream& in,
                      ostream& out,
                      const domain::Account& account,
                      const string& current_date,
                      core::TimeSlot current_slot) {
    (void)current_date;
    (void)current_slot;
    while (true) {
        out << "\n[药房库存与发药管理]\n"
            << "1. 药品入库\n"
            << "2. 发药\n"
            << "3. 退回已发药处方\n"
            << "4. 查看入库历史\n"
            << "5. 查看低库存药品\n"
            << "0. 返回\n";
        const auto choice = ReadMenuChoice(in, out, {0, 1, 2, 3, 4, 5}, "请选择操作：");
        if (!choice.has_value()) return false;
        if (choice.value() == 0) return true;

        if (choice.value() == 1) {
            const string input_key = ReadRequiredText(in, out, "请输入药品编号或关键字：");
            if (input_key.empty()) return false;
            string drug_id = input_key;
            if (s.inventory_service.FindDrugById(drug_id, s.drugs) == nullptr) {
                const auto selected = SelectDrugIdByKeyword(s.drugs, in, out, "请输入药品关键字：");
                if (!selected.has_value()) return false;
                drug_id = selected.value();
            }
            const auto qty = ReadSignedInt(in, out, "请输入入库数量：");
            if (!qty.has_value()) return false;
            const string supplier = ReadRequiredText(in, out, "请输入供应商：");
            const auto result = s.inventory_service.StockIn({drug_id, qty.value(), supplier, account.id}, &s.drugs, &s.stock_ins);
            PrintResult(out, "药品入库", result);
            AppendAuditWarning(out, s.AppendAuditLog(&account, "STOCK_IN_DRUG", "DRUG", drug_id, result));
            if (result.Ok()) s.PersistIfEnabled();
            continue;
        }

        if (choice.value() == 2) {
            const auto options = BuildPendingPrescriptionOptions(s);
            if (options.empty()) {
                out << "当前没有待发药处方。\n";
                continue;
            }
            out << "待发药处方：\n";
            for (const auto& option : options) {
                out << option.menu_no << ". 处方号=" << option.prescription_id
                    << " | 患者=" << option.patient_display
                    << " | 医生=" << option.doctor_display
                    << " | 金额=" << core::FormatCentsAsYuan(option.total_amount_cents) << "\n";
            }
            const auto selected = ReadSignedInt(in, out, "请选择处方：");
            if (!selected.has_value()) return false;
            auto it = find_if(options.begin(), options.end(), [&](const PendingPrescriptionOption& row) {
                return row.menu_no == selected.value();
            });
            if (it == options.end()) {
                out << "处方序号无效。\n";
                continue;
            }
            const auto result = s.inventory_service.DispensePrescription(it->prescription_id, &s.prescriptions, &s.drugs);
            PrintResult(out, "处方发药", result);
            AppendAuditWarning(out, s.AppendAuditLog(&account, "DISPENSE_PRESCRIPTION", "PRESCRIPTION", it->prescription_id, result));
            if (result.Ok()) s.PersistIfEnabled();
            continue;
        }

        if (choice.value() == 3) {
            const string rx_id = ReadRequiredText(in, out, "请输入处方编号：");
            const auto* rx = FindById(s.prescriptions, rx_id);
            if (rx == nullptr) {
                out << "未找到处方记录。\n";
                continue;
            }
            if (rx->status != core::PrescriptionStatus::kDispensed) {
                out << "该处方不是已发药状态。\n";
                continue;
            }
            const string reason = ReadRequiredText(in, out, "请输入退回原因：");
            const auto result = s.inventory_service.ReturnDispensedPrescription(
                {rx_id, reason, account.id}, &s.prescriptions, s.consultations, &s.drugs, &s.drug_returns);
            PrintResult(out, "退回已发药处方", result);
            AppendAuditWarning(out, s.AppendAuditLog(&account, "RETURN_PRESCRIPTION", "PRESCRIPTION", rx_id, result));
            if (result.Ok()) s.PersistIfEnabled();
            continue;
        }

        if (choice.value() == 4) {
            PrintStockInHistory(s, in, out);
            continue;
        }

        PrintLowStockList(s, out);
    }
}

}  // namespace hospital::app::runtime
