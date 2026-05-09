#include "app/runtime/console_patient.h"

#include <fstream>
#include <string>
#include <vector>

#include "app/runtime/console_io.h"
#include "app/runtime/console_menu_helpers.h"
#include "app/runtime/console_reports.h"
#include "app/runtime/runtime_codec.h"
#include "app/runtime/runtime_lookup.h"
#include "app/runtime/runtime_state_internal.h"
#include "core/time_utils.h"
#include "modules/auth/password_hash.h"

using namespace std;

namespace hospital::app::runtime {

namespace {

constexpr const char* kAccountPasswordPath = "data/account_passwords.txt";
constexpr const char* kSeedPasswordMd5 = "5b6329991c171e75ddc41089661e5a93";

domain::Account* FindAccount(vector<domain::Account>* accounts, const string& account_id) {
    if (accounts == nullptr) {
        return nullptr;
    }
    for (domain::Account& account : *accounts) {
        if (account.id == account_id) {
            return &account;
        }
    }
    return nullptr;
}

bool AppendAccountPasswordHash(const string& account_id, const string& password_md5) {
    if (account_id.empty() || !modules::auth::IsMd5Hex(password_md5)) {
        return false;
    }
    ofstream output(kAccountPasswordPath, ios::app);
    if (!output.is_open()) {
        return false;
    }
    output << account_id << '|' << password_md5 << "\n";
    return static_cast<bool>(output);
}

const domain::Patient* FindPatientByPortalKey(const RuntimeState& s, const string& patient_key) {
    return detail::FindPatientByCardOrId(s, patient_key);
}

string PortalPrescriptionStatusText(core::PrescriptionStatus status) {
    switch (status) {
        case core::PrescriptionStatus::kPendingDispense: return "PENDING";
        case core::PrescriptionStatus::kDispensed: return "DISPENSED";
        case core::PrescriptionStatus::kReturned: return "RETURNED";
        case core::PrescriptionStatus::kRolledBack: return "ROLLED_BACK";
    }
    return "UNKNOWN";
}

bool IsPatientConsultation(const RuntimeState& s, const string& patient_id, const domain::Consultation& consultation) {
    if (consultation.patient_id == patient_id) {
        return true;
    }
    const auto* registration = FindById(s.registrations, consultation.registration_id);
    return registration != nullptr && registration->patient_id == patient_id;
}

string BuildConsultationExamSummary(const RuntimeState& s, const domain::Consultation& consultation) {
    string summary;
    bool first = true;
    for (const auto& exam : s.exams) {
        if (!exam.active || exam.consultation_id != consultation.id) {
            continue;
        }
        for (const auto& item : exam.items) {
            if (!first) {
                summary += ", ";
            }
            summary += item.name;
            first = false;
        }
    }
    if (!summary.empty()) {
        return summary;
    }
    return consultation.exam_items.empty() ? "-" : JoinFields(consultation.exam_items, ',');
}

void AppendAuditWarning(ostream& out, const core::OperationResult& result) {
    if (!result.Ok()) {
        out << "警告：写入审计日志失败：" << result.message << "\n";
    }
}

void PrintPatientRegistrationsView(const RuntimeState& s, ostream& out, const string& patient_id) {
    out << "我的挂号记录：\n";
    bool found = false;
    for (const auto& registration : s.registrations) {
        if (registration.patient_id != patient_id) {
            continue;
        }
        found = true;
        out << "- " << registration.id
            << " | 医生工号=" << registration.doctor_id
            << " | 科室代码=" << registration.department
            << " | 日期=" << registration.date
            << " | 小时号源=" << registration.slot_start_hour << ":00-" << registration.slot_end_hour << ":00"
            << " | 预约时间=" << registration.created_at
            << " | 挂号时间=" << registration.registered_at
            << " | status=" << RegistrationStatusToText(registration.status) << "\n";
    }
    if (!found) {
        out << "暂无挂号记录。\n";
    }
}

void PrintPatientConsultationsView(const RuntimeState& s, ostream& out, const string& patient_id) {
    out << "我的看诊记录：\n";
    bool found = false;
    for (const auto& consultation : s.consultations) {
        if (!IsPatientConsultation(s, patient_id, consultation)) {
            continue;
        }
        found = true;
        const auto* prescription =
            consultation.prescription_id.empty() ? nullptr : FindById(s.prescriptions, consultation.prescription_id);
        out << "- " << consultation.id
            << " | 挂号编号=" << consultation.registration_id
            << " | 主诉=" << consultation.chief_complaint
            << " | 诊断=" << consultation.diagnosis
            << " | 建议=" << consultation.advice
            << " | 检查项目=" << BuildConsultationExamSummary(s, consultation)
            << " | 处方编号=" << (consultation.prescription_id.empty() ? "-" : consultation.prescription_id)
            << " | 处方状态=" << (prescription == nullptr ? "-" : PortalPrescriptionStatusText(prescription->status)) << "\n";
    }
    if (!found) {
        out << "暂无看诊记录。\n";
    }
}

vector<reports::FeeItem> BuildPortalFeeItems(const RuntimeState& s, const string& patient_id) {
    vector<reports::FeeItem> items;
    for (const auto& registration : s.registrations) {
        if (registration.patient_id == patient_id && registration.active) {
            items.push_back({"REG(" + registration.id + ")", 2000, true});
        }
    }
    for (const auto& consultation : s.consultations) {
        if (!IsPatientConsultation(s, patient_id, consultation)) {
            continue;
        }
        bool has_formal_exam = false;
        for (const auto& exam : s.exams) {
            if (exam.patient_id == patient_id && exam.consultation_id == consultation.id && exam.active) {
                has_formal_exam = true;
                items.push_back({"EXAM(" + exam.id + ")", exam.total_fee_cents, true});
            }
        }
        if (!has_formal_exam && !consultation.exam_items.empty()) {
            items.push_back({"EXAM(" + consultation.id + ")", static_cast<int>(consultation.exam_items.size()) * 500, true});
        }
    }
    for (const auto& prescription : s.prescriptions) {
        const auto* consultation = FindById(s.consultations, prescription.consultation_id);
        if (consultation == nullptr || !IsPatientConsultation(s, patient_id, *consultation) || !prescription.active) {
            continue;
        }
        items.push_back({"RX(" + prescription.id + "," + PortalPrescriptionStatusText(prescription.status) + ")",
                         detail::CalculatePrescriptionAmount(s, prescription),
                         prescription.status == core::PrescriptionStatus::kDispensed});
    }
    for (const auto& inpatient : s.inpatients) {
        if (inpatient.patient_id != patient_id) {
            continue;
        }
        const auto summary = s.inpatient_service.BuildSummary(inpatient.id, s.wards, s.inpatients);
        if (summary.settled_amount > 0) {
            items.push_back({"INPATIENT_SETTLED(" + inpatient.id + ")", summary.settled_amount, true});
        }
        if (summary.pending_amount > 0) {
            items.push_back({"INPATIENT_PENDING(" + inpatient.id + ")", summary.pending_amount, false});
        }
    }
    return items;
}

void PrintPatientFeesView(const RuntimeState& s, ostream& out, const string& patient_id) {
    out << "我的费用清单：\n";
    const auto items = BuildPortalFeeItems(s, patient_id);
    if (items.empty()) {
        out << "暂无费用记录。\n";
        return;
    }
    out << s.report_service.RenderFeeList(items);
}

void PrintPatientInpatientView(const RuntimeState& s, ostream& out, const string& patient_id) {
    out << "我的住院记录：\n";
    bool found = false;
    for (const auto& inpatient : s.inpatients) {
        if (inpatient.patient_id != patient_id) {
            continue;
        }
        found = true;
        const auto summary = s.inpatient_service.BuildSummary(inpatient.id, s.wards, s.inpatients);
        out << "- " << inpatient.id
            << " | 看诊记录编号=" << (inpatient.consultation_id.empty() ? "-" : inpatient.consultation_id)
            << " | 病区编号=" << (inpatient.ward_id.empty() ? "-" : inpatient.ward_id)
            << " | 床位编号=" << inpatient.bed_id
            << " | 状态=" << InpatientStatusToText(inpatient.status)
            << " | 已结算=" << core::FormatCentsAsYuan(summary.settled_amount)
            << " | 待结算=" << core::FormatCentsAsYuan(summary.pending_amount)
            << " | 押金余额=" << core::FormatCentsAsYuan(summary.deposit_balance) << "\n";
    }
    if (!found) {
        out << "暂无住院记录。\n";
    }
}

void PrintPatientOverview(const RuntimeState& s, ostream& out, const string& patient_id) {
    size_t registration_count = 0;
    size_t consultation_count = 0;
    size_t exam_count = 0;
    size_t inpatient_count = 0;
    for (const auto& registration : s.registrations) {
        if (registration.patient_id == patient_id) {
            ++registration_count;
        }
    }
    for (const auto& consultation : s.consultations) {
        if (IsPatientConsultation(s, patient_id, consultation)) {
            ++consultation_count;
        }
    }
    for (const auto& exam : s.exams) {
        if (exam.patient_id == patient_id) {
            ++exam_count;
        }
    }
    for (const auto& inpatient : s.inpatients) {
        if (inpatient.patient_id == patient_id) {
            ++inpatient_count;
        }
    }
    out << "患者概览：\n"
        << "挂号记录=" << registration_count
        << " 看诊记录=" << consultation_count
        << " 检查记录=" << exam_count
        << " 住院记录=" << inpatient_count << "\n";
}

}  // 匿名命名空间

vector<domain::Account> BuildSeedAccounts() {
    return {
        {"ADMIN001", "Admin", core::Role::kAdmin, "ALL", kSeedPasswordMd5},
        {"NK001", "Doctor NK001", core::Role::kDoctor, "INTERNAL", kSeedPasswordMd5},
        {"NURSE_INTERNAL", "Nurse Internal", core::Role::kNurse, "INTERNAL", kSeedPasswordMd5},
        {"P000001", "Patient P000001", core::Role::kPatient, "SELF", kSeedPasswordMd5},
        {"P000002", "Patient P000002", core::Role::kPatient, "SELF", kSeedPasswordMd5},
    };
}

void EnsurePatientAccounts(vector<domain::Account>* accounts, const core::LinkedList<domain::Patient>& patients) {
    if (accounts == nullptr) {
        return;
    }
    for (const auto& patient : patients) {
        if (FindAccount(accounts, patient.id) == nullptr) {
            accounts->push_back({patient.id, patient.name, core::Role::kPatient, "SELF", kSeedPasswordMd5});
        }
    }
}

void EnsureDoctorAccounts(vector<domain::Account>* accounts, const core::LinkedList<domain::Doctor>& doctors) {
    if (accounts == nullptr) {
        return;
    }
    for (const auto& doctor : doctors) {
        if (doctor.id.empty()) {
            continue;
        }
        if (FindAccount(accounts, doctor.id) == nullptr) {
            accounts->push_back({doctor.id,
                                 doctor.name.empty() ? ("Doctor " + doctor.id) : doctor.name,
                                 core::Role::kDoctor,
                                 doctor.department.empty() ? "UNKNOWN" : doctor.department,
                                 kSeedPasswordMd5});
        }
    }
}

void ApplyAccountPasswordFile(vector<domain::Account>* accounts) {
    if (accounts == nullptr) {
        return;
    }
    ifstream input(kAccountPasswordPath);
    if (!input.is_open()) {
        return;
    }
    string line;
    while (getline(input, line)) {
        if (line.empty()) {
            continue;
        }
        const vector<string> parts = SplitFields(line, '|');
        if (parts.size() != 2 || !modules::auth::IsMd5Hex(parts[1])) {
            continue;
        }
        domain::Account* account = FindAccount(accounts, parts[0]);
        if (account != nullptr) {
            account->password_md5 = parts[1];
        }
    }
}

bool RunPatientPortalEntry(RuntimeState& state,
                           modules::auth::AuthService& auth_service,
                           istream& in,
                           ostream& out,
                           const string& current_date,
                           core::TimeSlot current_slot) {
    const string patient_key = ReadRequiredText(in, out, "请输入患者编号或身份证号：");
    if (patient_key.empty()) {
        return false;
    }

    core::OperationResult login;
    const auto* portal_patient = FindPatientByPortalKey(state, patient_key);
    if (portal_patient != nullptr) {
        const string patient_password = ReadRequiredText(in, out, "请输入密码：");
        if (patient_password.empty()) {
            return false;
        }
        login = auth_service.Login(portal_patient->id, patient_password);
        if (!login.Ok()) {
            out << "患者登录失败：" << login.message << "\n";
            return true;
        }
    } else {
        login = {core::ErrorCode::kNotFound, "patient identity not found"};
    }

    if (!login.Ok()) {
        out << "未找到对应患者账号：" << login.message << "\n";
        out << "新患者可输入身份证号后选择注册。\n";
        const auto register_choice = ReadMenuChoice(in, out, {0, 1}, "是否注册新患者账号？（1=是，0=否）：");
        if (!register_choice.has_value()) {
            return false;
        }
        if (register_choice.value() == 0) {
            return true;
        }

        const string patient_name = ReadRequiredText(in, out, "请输入患者姓名：");
        const string phone = ReadRequiredText(in, out, "请输入联系电话：");
        const string initial_password = ReadRequiredText(in, out, "请输入初始密码：");
        if (initial_password.empty()) {
            return false;
        }

        domain::Patient patient;
        patient.id = state.id_generator.Next("P");
        patient.name = patient_name;
        patient.id_card = patient_key;
        patient.phone = phone;
        const auto register_result = state.registration_service.RegisterPatient(patient, &state.patients);
        PrintResult(out, "注册患者", register_result);
        AppendAuditWarning(out, state.AppendAuditLog(nullptr, "REGISTER_PATIENT", "PATIENT", patient.id, register_result));
        if (!register_result.Ok()) {
            return true;
        }

        const auto account_result = auth_service.RegisterPatientAccount(patient.id, patient_name, initial_password);
        AppendAuditWarning(out,
                           state.AppendAuditLog(nullptr,
                                                "REGISTER_PATIENT_PORTAL",
                                                "PATIENT",
                                                patient.id,
                                                account_result.Ok(),
                                                account_result.message));
        if (!account_result.Ok()) {
            PrintResult(out, "注册患者门户账号", account_result);
            return true;
        }
        if (!AppendAccountPasswordHash(patient.id, modules::auth::Md5Hex(initial_password))) {
            out << "保存患者密码摘要失败。\n";
            return true;
        }

        state.PersistIfEnabled();
        login = auth_service.Login(patient.id, initial_password);
        if (!login.Ok()) {
            out << "患者账号注册成功，但自动登录失败：" << login.message << "\n";
            return true;
        }
    }

    const auto portal = auth_service.EnterPatientPortal();
    if (!portal.Ok()) {
        out << "患者门户访问被拒绝：" << portal.message << "\n";
        auth_service.Logout();
        return true;
    }
    out << "已进入患者门户。\n";
    (void)current_date;
    (void)current_slot;
    return true;
}

bool RunPatientViewMenu(RuntimeState& s, istream& in, ostream& out, const domain::Account& account, const string& view_key) {
    (void)in;

    if (view_key == "my-registrations") {
        PrintPatientRegistrationsView(s, out, account.id);
        return true;
    }
    if (view_key == "my-consultations") {
        PrintPatientConsultationsView(s, out, account.id);
        return true;
    }
    if (view_key == "my-fees") {
        PrintPatientFeesView(s, out, account.id);
        return true;
    }
    if (view_key == "my-inpatient") {
        PrintPatientInpatientView(s, out, account.id);
        return true;
    }
    if (view_key == "my-timeline") {
        PrintPatientTimelineReport(s, out, account.id);
        return true;
    }

    PrintPatientOverview(s, out, account.id);
    return true;
}

}  // namespace hospital::app::runtime
