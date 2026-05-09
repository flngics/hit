#include "app/runtime/console_features.h"

#include <istream>
#include <ostream>
#include <string>

#include "app/runtime/console_io.h"
#include "app/runtime/console_menu_helpers.h"
#include "app/runtime/console_reports.h"
#include "persistence/medical_record_importer.h"

namespace hospital::app::runtime {

using namespace std;

namespace {

string BuildFileSummary(const persistence::FileIoSummary& summary) {
    string text = "文件数=" + to_string(summary.files.size());
    if (!summary.files.empty()) {
        text += "|首个文件=" + summary.files.front().file_name;
    }
    return text;
}

void PrintFileSummaryTable(ostream& out, const persistence::FileIoSummary& summary) {
    out << "文件 | 行数\n";
    for (const auto& item : summary.files) {
        out << item.file_name << " | " << item.line_count << "\n";
    }
    if (summary.files.empty()) {
        out << "（暂无已保存文件记录）\n";
    }
}

void AppendAuditWarning(ostream& out, const core::OperationResult& result) {
    if (!result.Ok()) {
        out << "警告：写入审计日志失败：" << result.message << "\n";
    }
}

}  // 匿名命名空间

bool RunDataIoMenu(RuntimeState& s,
                   istream& in,
                   ostream& out,
                   const domain::Account& account,
                   const string& current_date,
                   core::TimeSlot current_slot) {
    (void)current_date;
    (void)current_slot;

    if (account.role != core::Role::kAdmin) {
        out << "数据导入、保存与读取仅对管理员账号开放。\n";
        return true;
    }

    while (true) {
        out << "\n[数据导入、保存与读取]\n"
            << "1. 从文件导入诊疗记录\n"
            << "2. 保存当前所有信息\n"
            << "3. 读取已保存信息\n"
            << "4. 查看最近一次导入/保存/读取摘要\n"
            << "5. 查看操作审计日志\n"
            << "0. 返回\n";
        const auto choice = ReadMenuChoice(in, out, {0, 1, 2, 3, 4, 5}, "请选择操作：");
        if (!choice.has_value()) {
            return false;
        }
        if (choice.value() == 0) {
            return true;
        }

        if (choice.value() == 1) {
            out << "说明：手动输入金额使用元，支持两位小数；导入文件中的 amount_cents 仍然使用整数分。\n";
            const string path = ReadRequiredText(in, out, "请输入导入文件路径：");
            persistence::MedicalRecordImportSummary summary;
            const auto result = persistence::ImportMedicalRecordsFromFile(path, &s, &summary);
            s.last_import_summary = persistence::FormatMedicalRecordImportSummary(summary);
            PrintResult(out, "从文件导入诊疗记录", result);
            AppendAuditWarning(out, s.AppendAuditLog(&account, "IMPORT_MEDICAL_RECORDS", "FILE", path, result));
            out << s.last_import_summary << "\n";
            if (result.Ok()) {
                s.PersistIfEnabled();
            }
            continue;
        }

        if (choice.value() == 2) {
            const auto result = s.SaveRuntimeData();
            PrintResult(out, "保存当前所有信息", result);
            AppendAuditWarning(out, s.AppendAuditLog(&account, "SAVE_RUNTIME_DATA", "RUNTIME", "data/runtime", result));
            PrintFileSummaryTable(out, s.last_save_summary);
            continue;
        }

        if (choice.value() == 3) {
            const auto result = s.LoadRuntimeData();
            PrintResult(out, "读取已保存信息", result);
            AppendAuditWarning(out, s.AppendAuditLog(&account, "LOAD_RUNTIME_DATA", "RUNTIME", "data/runtime", result));
            PrintFileSummaryTable(out, s.last_load_summary);
            out << "缺失文件数：" << s.last_load_summary.missing_files << "\n";
            continue;
        }

        if (choice.value() == 5) {
            out << "[操作审计日志]\n";
            const auto lines = s.ReadRecentAuditLogs(50);
            if (lines.empty()) {
                out << "暂无审计日志。\n";
            } else {
                for (const auto& line : lines) {
                    out << line << "\n";
                }
            }
            continue;
        }

        out << "最近一次导入摘要：\n";
        out << s.last_import_summary << "\n";
        out << "最近一次保存摘要：\n";
        PrintFileSummaryTable(out, s.last_save_summary);
        out << "最近一次读取摘要：\n";
        PrintFileSummaryTable(out, s.last_load_summary);
        out << "最近一次读取缺失文件数：" << s.last_load_summary.missing_files << "\n";
    }
}

}  // namespace hospital::app::runtime
