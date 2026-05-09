#include "app/runtime/console_features.h"

#include <istream>
#include <ostream>

#include "app/runtime/console_io.h"
#include "app/runtime/console_menu_helpers.h"
#include "app/runtime/medical_record_ops.h"
#include "app/runtime/console_reports.h"
#include "app/runtime/runtime_codec.h"
#include "app/runtime/runtime_lookup.h"
#include "core/time_utils.h"

namespace hospital::app::runtime {

using namespace std;

namespace {

optional<core::WardType> ReadWardType(istream& in, ostream& out) {
    out << "1. GENERAL 普通病房（基础床位，低日费用）\n"
        << "2. SINGLE 单人病房（单人床位，较高日费用）\n"
        << "3. ICU 重症监护病房（高护理等级，高日费用）\n";
    const auto choice = ReadMenuChoice(in, out, {1, 2, 3}, "请选择病房类型/收费等级：");
    if (!choice.has_value()) {
        return nullopt;
    }
    if (choice.value() == 1) return core::WardType::kGeneral;
    if (choice.value() == 2) return core::WardType::kSingle;
    return core::WardType::kIcu;
}

string BedStatusLabel(core::BedStatus status) {
    switch (status) {
        case core::BedStatus::kAvailable: return "AVAILABLE";
        case core::BedStatus::kOccupied: return "OCCUPIED";
        case core::BedStatus::kMaintenance: return "MAINTENANCE";
        case core::BedStatus::kCleaning: return "CLEANING";
    }
    return "UNKNOWN";
}

void AppendAuditWarning(ostream& out, const core::OperationResult& result) {
    if (!result.Ok()) {
        out << "警告：写入审计日志失败：" << result.message << "\n";
    }
}

}

bool RunInpatientMenu(RuntimeState& s,
                      istream& in,
                      ostream& out,
                      const domain::Account& account,
                      const string& current_date,
                      core::TimeSlot current_slot) {
    while (true) {
        out << "\n[住院与床位管理]\n"
            << "1. 办理入院\n"
            << "2. 登记住院费用\n"
            << "3. 补交押金\n"
            << "4. 结算待缴费用\n"
            << "5. 查看患者住院摘要\n"
            << "6. 查看欠费预警\n"
            << "7. 查看出院结算单\n"
            << "8. 办理出院\n"
            << "9. 修改住院记录\n"
            << "10. 删除住院记录\n"
            << "11. 标记床位维护\n"
            << "12. 恢复床位可用\n"
            << "0. 返回\n";
        const auto choice = ReadMenuChoice(in, out, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}, "请选择操作：");
        if (!choice.has_value()) return false;
        if (choice.value() == 0) return true;

        if (choice.value() == 1) {
            const string patient_id = ReadRequiredText(in, out, "请输入患者编号：");
            const string consultation_id = ReadRequiredText(in, out, "请输入看诊记录编号：");
            const string department = ReadRequiredText(in, out, "请输入住院科室代码（用于匹配该科室管理的病区）：");
            const auto ward_type = ReadWardType(in, out);
            if (!ward_type.has_value()) return false;
            string preferred_bed_id;
            if (ward_type.value() == core::WardType::kIcu) {
                preferred_bed_id = ReadOptionalText(in, out, "请输入优先 ICU 床位编号（可选）：");
            }
            const string admit_time = ReadOptionalText(in, out, "请输入入院时间（支持 YYYY-MM-DD、YYYY-MM-DD HH:MM 或 YYYY-MM-DD HH:MM:SS，可留空）：");
            const string expected_discharge = ReadOptionalText(in, out, "请输入预计出院日期（YYYY-MM-DD，可留空）：");
            if (!expected_discharge.empty() && !core::IsValidDate(expected_discharge)) {
                out << "预计出院日期格式无效。\n";
                continue;
            }
            const string admit_date_for_range =
                admit_time.size() >= 10 ? admit_time.substr(0, 10) : "";
            if (!expected_discharge.empty() && core::IsValidDate(admit_date_for_range)) {
                const auto diff = core::DaysBetweenDates(admit_date_for_range, expected_discharge);
                if (!diff.has_value() || diff.value() < 0) {
                    out << "预计出院日期不能早于入院日期。\n";
                    continue;
                }
            }
            const int deposit = ReadMoneyCents(in, out, "请输入押金金额（元，最多两位小数）：");
            const auto result = s.inpatient_service.Admit({consultation_id,
                                                           patient_id,
                                                           department,
                                                           ward_type.value(),
                                                           preferred_bed_id,
                                                           expected_discharge,
                                                           deposit,
                                                           admit_time},
                                                          s.wards,
                                                          &s.beds,
                                                          &s.inpatients);
            PrintResult(out, "办理入院", result);
            AppendAuditWarning(out,
                               s.AppendAuditLog(&account, "ADMIT_PATIENT", "INPATIENT", result.Ok() ? result.message : "", result));
            if (result.Ok()) {
                const auto* inpatient = FindById(s.inpatients, result.message);
                const auto* bed = inpatient == nullptr ? nullptr : FindById(s.beds, inpatient->bed_id);
                if (inpatient != nullptr) {
                    out << "入院时间：" << inpatient->admitted_at << "\n";
                    out << "已分配床位：" << inpatient->bed_id << "\n";
                }
                if (bed != nullptr) {
                    out << "床位状态：AVAILABLE -> " << BedStatusLabel(bed->status) << "\n";
                }
                s.PersistIfEnabled();
            }
            continue;
        }

        if (choice.value() == 2) {
            const string inpatient_id = ReadRequiredText(in, out, "请输入住院记录编号：");
            const int charge = ReadMoneyCents(in, out, "请输入住院费用金额（元，最多两位小数）：");
            const auto result = s.inpatient_service.AddCharge(inpatient_id, charge, &s.inpatients);
            PrintResult(out, "登记住院费用", result);
            AppendAuditWarning(out, s.AppendAuditLog(&account, "ADD_INPATIENT_CHARGE", "INPATIENT", inpatient_id, result));
            if (result.Ok()) s.PersistIfEnabled();
            continue;
        }

        if (choice.value() == 3) {
            const string inpatient_id = ReadRequiredText(in, out, "请输入住院记录编号：");
            const int amount = ReadMoneyCents(in, out, "请输入补交押金金额（元，最多两位小数）：");
            const auto result = s.inpatient_service.TopUpDeposit(inpatient_id, amount, account.id, &s.inpatients);
            PrintResult(out, "补交押金", result);
            AppendAuditWarning(out, s.AppendAuditLog(&account, "TOP_UP_DEPOSIT", "INPATIENT", inpatient_id, result));
            if (result.Ok()) s.PersistIfEnabled();
            continue;
        }

        if (choice.value() == 4) {
            const string inpatient_id = ReadRequiredText(in, out, "请输入住院记录编号：");
            const auto result = s.inpatient_service.SettlePendingCharges(inpatient_id, s.wards, &s.inpatients);
            PrintResult(out, "结算待缴费用", result);
            AppendAuditWarning(out, s.AppendAuditLog(&account, "SETTLE_INPATIENT_CHARGES", "INPATIENT", inpatient_id, result));
            if (result.Ok()) s.PersistIfEnabled();
            continue;
        }

        if (choice.value() == 5) {
            PrintInpatientSummaryReport(s, out, ReadRequiredText(in, out, "请输入住院记录编号："));
            continue;
        }

        if (choice.value() == 6) {
            if (account.role == core::Role::kPatient) {
                out << "患者账号不能查看欠费预警。\n";
                continue;
            }
            out << "欠费预警：\n" << s.report_service.RenderDebtAlerts(BuildDebtAlertsByAccess(s, account));
            continue;
        }

        if (choice.value() == 7) {
            PrintDischargeStatementReport(s, out, ReadRequiredText(in, out, "请输入住院记录编号："));
            continue;
        }

        if (choice.value() == 8) {
            const string inpatient_id = ReadRequiredText(in, out, "请输入住院记录编号：");
            const string discharge_time = ReadOptionalText(in, out, "请输入出院时间（支持 YYYY-MM-DD、YYYY-MM-DD HH:MM 或 YYYY-MM-DD HH:MM:SS，可留空）：");
            const auto result = s.inpatient_service.Discharge(inpatient_id,
                                                              discharge_time,
                                                              s.wards,
                                                              &s.inpatients,
                                                              &s.beds);
            PrintResult(out, "办理出院", result);
            AppendAuditWarning(out, s.AppendAuditLog(&account, "DISCHARGE_PATIENT", "INPATIENT", inpatient_id, result));
            if (result.Ok()) {
                if (const auto* inpatient = FindById(s.inpatients, inpatient_id); inpatient != nullptr) {
                    out << "出院时间：" << inpatient->actual_discharge_at << "\n";
                }
                s.PersistIfEnabled();
            }
            continue;
        }
        if (choice.value() == 9) {
            const string inpatient_id = ReadRequiredText(in, out, "请输入原住院记录编号：");
            const string void_reason = ReadRequiredText(in, out, "请输入作废原因：");
            const string patient_id = ReadRequiredText(in, out, "请输入患者编号：");
            const string consultation_id = ReadRequiredText(in, out, "请输入看诊记录编号：");
            const string department = ReadRequiredText(in, out, "请输入住院科室代码：");
            const auto ward_type = ReadWardType(in, out);
            if (!ward_type.has_value()) return false;
            const string preferred_bed_id = ReadOptionalText(in, out, "请输入优先床位编号（可选）：");
            const string admit_time = ReadOptionalText(in, out, "请输入入院时间（支持 YYYY-MM-DD、YYYY-MM-DD HH:MM 或 YYYY-MM-DD HH:MM:SS，可留空）：");
            const string expected_discharge = ReadOptionalText(in, out, "请输入预计出院日期（YYYY-MM-DD，可留空）：");
            if (!expected_discharge.empty() && !core::IsValidDate(expected_discharge)) {
                out << "预计出院日期格式无效。\n";
                continue;
            }
            const string admit_date_for_range =
                admit_time.size() >= 10 ? admit_time.substr(0, 10) : "";
            if (!expected_discharge.empty() && core::IsValidDate(admit_date_for_range)) {
                const auto diff = core::DaysBetweenDates(admit_date_for_range, expected_discharge);
                if (!diff.has_value() || diff.value() < 0) {
                    out << "预计出院日期不能早于入院日期。\n";
                    continue;
                }
            }
            const int deposit = ReadMoneyCents(in, out, "请输入押金金额（元，最多两位小数）：");
            const auto result = ReplaceInpatient(&s,
                                                 inpatient_id,
                                                 void_reason,
                                                 {consultation_id,
                                                  patient_id,
                                                  department,
                                                  ward_type.value(),
                                                  preferred_bed_id,
                                                  expected_discharge,
                                                  deposit,
                                                  admit_time});
            PrintResult(out, "修改住院记录", result);
            AppendAuditWarning(out, s.AppendAuditLog(&account, "MODIFY_INPATIENT", "INPATIENT", inpatient_id, result));
            if (result.Ok()) {
                if (const auto* inpatient = FindById(s.inpatients, result.message); inpatient != nullptr) {
                    out << "新住院时间：" << inpatient->admitted_at << "\n";
                }
                s.PersistIfEnabled();
            }
            continue;
        }
        if (choice.value() == 10) {
            const string inpatient_id = ReadRequiredText(in, out, "请输入住院记录编号：");
            const string reason = ReadRequiredText(in, out, "请输入删除原因：");
            const auto result = DeleteMedicalRecord(&s, MutableMedicalRecordType::kInpatient, inpatient_id, reason);
            PrintResult(out, "逻辑删除住院记录", result);
            AppendAuditWarning(out, s.AppendAuditLog(&account, "DELETE_INPATIENT", "INPATIENT", inpatient_id, result));
            if (result.Ok()) s.PersistIfEnabled();
            continue;
        }

        const string bed_id = ReadRequiredText(in, out, "请输入床位编号：");
        auto* bed = FindById(&s.beds, bed_id);
        if (bed == nullptr) {
            out << "未找到床位。\n";
            AppendAuditWarning(out, s.AppendAuditLog(&account, "UPDATE_BED_STATUS", "BED", bed_id, false, "bed not found"));
            continue;
        }
        if (choice.value() == 11) {
            if (bed->status == core::BedStatus::kOccupied) {
                out << "已占用床位不能标记为维护。\n";
                AppendAuditWarning(out,
                                   s.AppendAuditLog(&account,
                                                    "MARK_BED_MAINTENANCE",
                                                    "BED",
                                                    bed_id,
                                                    false,
                                                    "occupied beds cannot be marked as maintenance"));
                continue;
            }
            bed->status = core::BedStatus::kMaintenance;
            out << "床位 " << bed->id << " 已标记为维护。\n";
            AppendAuditWarning(out,
                               s.AppendAuditLog(&account,
                                                "MARK_BED_MAINTENANCE",
                                                "BED",
                                                bed_id,
                                                true,
                                                "bed marked as maintenance"));
            s.PersistIfEnabled();
            continue;
        }
        bed->status = core::BedStatus::kAvailable;
        out << "床位 " << bed->id << " 已恢复可用。\n";
        AppendAuditWarning(out,
                           s.AppendAuditLog(&account,
                                            "RESTORE_BED_AVAILABLE",
                                            "BED",
                                            bed_id,
                                            true,
                                            "bed restored to available"));
        s.PersistIfEnabled();
    }
}

}  // namespace hospital::app::runtime
