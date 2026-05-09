#include "app/runtime/console_features.h"

#include <algorithm>
#include <iomanip>
#include <istream>
#include <optional>
#include <ostream>
#include <sstream>
#include <string>
#include <vector>

#include "app/runtime/console_io.h"
#include "app/runtime/console_menu_helpers.h"
#include "app/runtime/medical_record_ops.h"
#include "app/runtime/runtime_lookup.h"
#include "app/runtime/runtime_state_internal.h"
#include "core/time_utils.h"

namespace hospital::app::runtime {

using namespace std;

namespace {

struct RegistrationSlotOption {
    int menu_no = 0;
    string doctor_id;
    string doctor_name;
    string department;
    string date;
    int start_hour = 0;
    int end_hour = 0;
    int remaining = 0;
};

struct QueueRegistrationOption {
    int menu_no = 0;
    string registration_id;
    string patient_id;
    string patient_display;
    string doctor_id;
    string doctor_display;
    string department;
    string date;
    int start_hour = 0;
    int end_hour = 0;
    bool emergency = false;
    string registered_at;
    string status_note;
    bool expired = false;
};

string DisplayNameWithId(const string& name, const string& id) {
    if (!name.empty() && !id.empty()) return name + "（" + id + "）";
    if (!name.empty()) return name;
    if (!id.empty()) return id;
    return "-";
}

string ResolveDoctorDisplay(const RuntimeState& s, const string& doctor_id) {
    if (const auto* doctor = FindById(s.doctors, doctor_id); doctor != nullptr) {
        return DisplayNameWithId(doctor->name, doctor->id);
    }
    return doctor_id.empty() ? "-" : doctor_id;
}

string ResolvePatientDisplay(const RuntimeState& s, const string& patient_id) {
    if (const auto* patient = FindById(s.patients, patient_id); patient != nullptr) {
        return DisplayNameWithId(patient->name, patient->id);
    }
    return patient_id.empty() ? "-" : patient_id;
}

string FormatHourSlot(int start_hour, int end_hour) {
    ostringstream oss;
    oss << setw(2) << setfill('0') << start_hour << ":00-"
        << setw(2) << setfill('0') << end_hour << ":00";
    return oss.str();
}

int CurrentHourFromState(RuntimeState& s) {
    const string now = s.NextTimestamp();
    if (now.size() >= 13) {
        try {
            return stoi(now.substr(11, 2));
        } catch (...) {
            return 0;
        }
    }
    return 0;
}

bool IsPastAppointmentDate(const string& date, const string& current_date) {
    if (date.size() == 10 && current_date.size() == 10) return date < current_date;
    return false;
}

bool IsPastOrStartedTodaySlot(const string& date,
                              const string& current_date,
                              int start_hour,
                              int current_hour) {
    if (date != current_date) return false;
    return start_hour <= current_hour;
}

vector<RegistrationSlotOption> BuildAvailableRegistrationSlotOptions(RuntimeState& s,
                                                                     const string& department,
                                                                     const string& date,
                                                                     const string& current_date) {
    vector<RegistrationSlotOption> options;
    if (!core::IsValidDate(date)) return options;
    if (IsPastAppointmentDate(date, current_date)) return options;

    const int current_hour = CurrentHourFromState(s);
    for (const auto& doctor : s.doctors) {
        if (doctor.department != department) continue;
        const auto slots = s.registration_service.AvailableHourSlots(doctor.id, date, s.registrations);
        for (const auto& slot : slots) {
            if (!slot.active || slot.remaining <= 0 || slot.department_code != department) continue;
            if (IsPastOrStartedTodaySlot(date, current_date, slot.start_hour, current_hour)) continue;
            options.push_back({0, doctor.id, doctor.name, department, date, slot.start_hour, slot.end_hour, slot.remaining});
        }
    }
    sort(options.begin(), options.end(), [](const RegistrationSlotOption& a, const RegistrationSlotOption& b) {
        if (a.doctor_id == b.doctor_id) return a.start_hour < b.start_hour;
        return a.doctor_id < b.doctor_id;
    });
    for (size_t i = 0; i < options.size(); ++i) options[i].menu_no = static_cast<int>(i + 1);
    return options;
}

optional<RegistrationSlotOption> SelectRegistrationSlotOption(RuntimeState& s,
                                                              istream& in,
                                                              ostream& out,
                                                              const string& department,
                                                              const string& date,
                                                              const string& current_date) {
    if (!core::IsValidDate(date)) {
        out << "挂号日期格式无效。\n";
        return nullopt;
    }
    if (IsPastAppointmentDate(date, current_date)) {
        out << "不能预约过去日期的号源。\n";
        return nullopt;
    }

    const auto options = BuildAvailableRegistrationSlotOptions(s, department, date, current_date);
    if (options.empty()) {
        out << "该科室当前日期没有可用号源。\n";
        return nullopt;
    }

    out << "可用号源：\n";
    for (const auto& option : options) {
        out << option.menu_no << ". " << DisplayNameWithId(option.doctor_name, option.doctor_id)
            << " | " << option.department << "（" << option.department << "）"
            << " | " << FormatHourSlot(option.start_hour, option.end_hour)
            << " | 剩余=" << option.remaining << "\n";
    }
    const auto choice = ReadSignedInt(in, out, "请选择号源：");
    if (!choice.has_value()) return nullopt;
    for (const auto& option : options) {
        if (option.menu_no == choice.value()) return option;
    }
    out << "号源序号无效。\n";
    return nullopt;
}

int ExtractTriageLevel(const string& note) {
    const string key = "TRIAGE=";
    const size_t pos = note.find(key);
    if (pos == string::npos || pos + key.size() >= note.size()) return 99;
    try {
        return stoi(note.substr(pos + key.size(), 1));
    } catch (...) {
        return 99;
    }
}

vector<QueueRegistrationOption> BuildConsultationQueueOptions(RuntimeState& s,
                                                              const domain::Account& account,
                                                              const string& doctor_filter,
                                                              const string& current_date) {
    vector<QueueRegistrationOption> rows;
    const int current_hour = CurrentHourFromState(s);
    for (const auto& reg : s.registrations) {
        if (!reg.active || reg.status != core::RegistrationStatus::kQueued) continue;
        if (!doctor_filter.empty() && reg.doctor_id != doctor_filter) continue;
        if (account.role == core::Role::kDoctor && reg.doctor_id != account.id) continue;
        if (account.role == core::Role::kNurse && reg.department != account.department) continue;

        const bool expired = (!reg.emergency) &&
                             (IsPastAppointmentDate(reg.date, current_date) ||
                              IsPastOrStartedTodaySlot(reg.date, current_date, reg.slot_start_hour, current_hour));
        rows.push_back({0,
                        reg.id,
                        reg.patient_id,
                        ResolvePatientDisplay(s, reg.patient_id),
                        reg.doctor_id,
                        ResolveDoctorDisplay(s, reg.doctor_id),
                        reg.department,
                        reg.date,
                        reg.slot_start_hour,
                        reg.slot_end_hour,
                        reg.emergency,
                        reg.registered_at,
                        reg.status_note,
                        expired});
    }

    string active_outpatient_date;
    for (const auto& row : rows) {
        if (row.emergency || row.date.empty()) continue;
        if (active_outpatient_date.empty() || row.date < active_outpatient_date) {
            active_outpatient_date = row.date;
        }
    }
    if (!active_outpatient_date.empty()) {
        rows.erase(remove_if(rows.begin(), rows.end(), [&](const QueueRegistrationOption& row) {
                       return !row.emergency && row.date != active_outpatient_date;
                   }),
                   rows.end());
    }

    stable_sort(rows.begin(), rows.end(), [](const QueueRegistrationOption& a, const QueueRegistrationOption& b) {
        if (a.emergency != b.emergency) return a.emergency > b.emergency;
        if (a.emergency && b.emergency) {
            const int at = ExtractTriageLevel(a.status_note);
            const int bt = ExtractTriageLevel(b.status_note);
            if (at == bt) return a.registered_at < b.registered_at;
            return at < bt;
        }
        if (a.date == b.date) {
            if (a.start_hour == b.start_hour) return a.registered_at < b.registered_at;
            return a.start_hour < b.start_hour;
        }
        return a.date < b.date;
    });
    for (size_t i = 0; i < rows.size(); ++i) rows[i].menu_no = static_cast<int>(i + 1);
    return rows;
}

void PrintCreatedRegistrationSummary(ostream& out, const domain::Registration& registration) {
    out << "挂号ID：" << registration.id << "\n";
    out << "挂号类型：" << (registration.emergency ? "急诊" : "普通门诊") << "\n";
    out << "科室：" << registration.department << "\n";
    out << "医生ID：" << registration.doctor_id << "\n";
    out << "挂号时间：" << registration.registered_at << "\n";
    if (registration.emergency) {
        out << "分诊信息：" << registration.status_note << "\n";
        return;
    }
    out << "预约时间：" << registration.created_at << "\n";
    out << "小时号源：" << FormatHourSlot(registration.slot_start_hour, registration.slot_end_hour) << "\n";
}

void AppendAuditWarning(ostream& out, const core::OperationResult& result) {
    if (!result.Ok()) out << "审计日志写入失败：" << result.message << "\n";
}

void AppendAuditSilently(RuntimeState& s,
                         ostream& out,
                         const domain::Account& account,
                         const string& action,
                         const string& object_type,
                         const string& object_id,
                         const core::OperationResult& result) {
    AppendAuditWarning(out, s.AppendAuditLog(&account, action, object_type, object_id, result));
}

}  // namespace

bool RunRegistrationMenu(RuntimeState& s,
                         istream& in,
                         ostream& out,
                         const domain::Account& account,
                         const string& current_date,
                         core::TimeSlot current_slot) {
    (void)current_slot;
    while (true) {
        out << "\n[挂号管理]\n"
            << "1. 创建挂号（普通门诊/急诊）\n"
            << "2. 取消挂号\n"
            << "3. 停诊医生队列\n"
            << "4. 查看医生小时候诊队列（普通门诊）\n"
            << "5. 修改挂号\n"
            << "6. 删除挂号\n"
            << "7. 更新患者资料\n"
            << "8. 查看急诊候诊队列\n"
            << "0. 返回\n";
        const auto choice = ReadMenuChoice(in, out, {0, 1, 2, 3, 4, 5, 6, 7, 8}, "请选择菜单：");
        if (!choice.has_value()) return false;
        if (choice.value() == 0) return true;

        if (choice.value() == 1) {
            s.registration_service.SetCurrentDate(current_date);
            const string patient_id = ReadRequiredText(in, out, "请输入患者ID：");
            const auto type = ReadMenuChoice(in, out, {0, 1}, "挂号类型？（0=普通门诊，1=急诊）：");
            if (!type.has_value()) return false;

            if (type.value() == 1) {
                const auto triage = ReadMenuChoice(in, out, {1, 2, 3, 4}, "请输入分诊级别（1=濒危，2=危重，3=急症，4=非急症）：");
                if (!triage.has_value()) return false;
                modules::registration::CreateEmergencyRegistrationInput input;
                input.patient_id = patient_id;
                input.triage_level = triage.value();
                const auto result = s.registration_service.CreateEmergency(input, &s.registrations, &s.patients);
                PrintResult(out, "创建急诊挂号", result);
                AppendAuditSilently(s, out, account, "CREATE_EMERGENCY_REGISTRATION", "REGISTRATION", result.Ok() ? result.message : "", result);
                if (result.Ok()) {
                    if (const auto* registration = FindById(s.registrations, result.message); registration != nullptr) {
                        PrintCreatedRegistrationSummary(out, *registration);
                    }
                    detail::RefreshPatientMedicalRecordIndexes(&s);
                    s.PersistIfEnabled();
                }
                continue;
            }

            string department;
            if (account.role == core::Role::kNurse && !account.department.empty()) {
                department = account.department;
                out << "科室编码：" << department << "\n";
            } else {
                department = ReadRequiredText(in, out, "请输入科室编码：");
            }
            if (department == "EMERGENCY") {
                out << "急诊挂号请使用急诊登记流程。\n";
                continue;
            }
            const string date = ReadRequiredText(in, out, "请输入挂号日期（YYYY-MM-DD）：");
            const auto selected = SelectRegistrationSlotOption(s, in, out, department, date, current_date);
            if (!selected.has_value()) continue;

            modules::registration::CreateRegistrationInput input;
            input.patient_id = patient_id;
            input.department = department;
            input.doctor_id = selected->doctor_id;
            input.date = date;
            input.slot_start_hour = selected->start_hour;
            input.slot_end_hour = selected->end_hour;
            input.slot = selected->start_hour < 12 ? core::TimeSlot::kMorning : core::TimeSlot::kAfternoon;
            input.emergency = false;
            const auto result = s.registration_service.Create(input, &s.registrations, &s.patients);
            PrintResult(out, "创建普通门诊挂号", result);
            AppendAuditSilently(s, out, account, "CREATE_REGISTRATION", "REGISTRATION", result.Ok() ? result.message : "", result);
            if (result.Ok()) {
                if (const auto* registration = FindById(s.registrations, result.message); registration != nullptr) {
                    PrintCreatedRegistrationSummary(out, *registration);
                }
                detail::RefreshPatientMedicalRecordIndexes(&s);
                s.PersistIfEnabled();
            }
            continue;
        }

        if (choice.value() == 2) {
            const string id = ReadRequiredText(in, out, "请输入挂号ID：");
            if (FindById(s.registrations, id) == nullptr) {
                out << "未找到挂号记录。\n";
                continue;
            }
            const auto result = s.registration_service.Cancel(id, &s.registrations);
            PrintResult(out, "取消挂号", result);
            AppendAuditSilently(s, out, account, "CANCEL_REGISTRATION", "REGISTRATION", id, result);
            if (result.Ok()) s.PersistIfEnabled();
            continue;
        }

        if (choice.value() == 3) {
            const string doctor_id = ReadRequiredText(in, out, "请输入要停诊的医生ID：");
            if (FindById(s.doctors, doctor_id) == nullptr) {
                out << "未找到医生。\n";
                continue;
            }
            const auto result = s.registration_service.StopDoctorQueue(doctor_id, &s.registrations);
            PrintResult(out, "停诊医生队列", result);
            AppendAuditSilently(s, out, account, "STOP_DOCTOR_QUEUE", "DOCTOR", doctor_id, result);
            if (result.Ok()) s.PersistIfEnabled();
            continue;
        }

        if (choice.value() == 4) {
            string doctor_id;
            if (account.role == core::Role::kDoctor) {
                doctor_id = account.id;
            } else {
                doctor_id = ReadRequiredText(in, out, "请输入医生ID：");
            }
            const string date = ReadRequiredText(in, out, "请输入日期（YYYY-MM-DD）：");
            const auto start_hour = ReadHourSlotStart(in, out);
            if (!start_hour.has_value()) return false;
            const auto queue = s.registration_service.QueueForHour(doctor_id, date, start_hour.value(), s.registrations);
            out << "候诊队列人数：" << queue.size() << "\n";
            for (const auto& reg : queue) {
                out << "- " << reg.id
                    << " | 患者=" << ResolvePatientDisplay(s, reg.patient_id)
                    << " | 急诊=" << (reg.emergency ? "1" : "0")
                    << " | 预约时间=" << reg.created_at
                    << " | 挂号时间=" << reg.registered_at << "\n";
            }
            continue;
        }

        if (choice.value() == 5) {
            const string registration_id = ReadRequiredText(in, out, "请输入要修改的挂号ID：");
            const auto* old = FindById(s.registrations, registration_id);
            if (old == nullptr) {
                out << "未找到挂号记录。\n";
                continue;
            }
            if (!old->active || old->status == core::RegistrationStatus::kDeleted || old->status == core::RegistrationStatus::kVoided) {
                out << "挂号记录已关闭。\n";
                continue;
            }

            const string void_reason = ReadRequiredText(in, out, "请输入作废原因：");
            const string patient_id = ReadRequiredText(in, out, "请输入新的患者ID：");
            const auto type = ReadMenuChoice(in, out, {0, 1}, "新挂号类型？（0=普通门诊，1=急诊）：");
            if (!type.has_value()) return false;

            if (type.value() == 1) {
                const auto triage = ReadMenuChoice(in, out, {1, 2, 3, 4}, "请输入分诊级别（1=濒危，2=危重，3=急症，4=非急症）：");
                if (!triage.has_value()) return false;
                modules::registration::CreateEmergencyRegistrationInput replacement;
                replacement.patient_id = patient_id;
                replacement.triage_level = triage.value();
                const auto result = ReplaceRegistrationWithEmergency(&s, registration_id, void_reason, replacement);
                PrintResult(out, "修改挂号", result);
                AppendAuditSilently(s, out, account, "MODIFY_REGISTRATION_TO_EMERGENCY", "REGISTRATION", registration_id, result);
                if (result.Ok()) s.PersistIfEnabled();
                continue;
            }

            string department;
            if (account.role == core::Role::kNurse && !account.department.empty()) {
                department = account.department;
                out << "新科室编码：" << department << "\n";
            } else {
                department = ReadRequiredText(in, out, "请输入新的科室编码：");
            }
            if (department == "EMERGENCY") {
                out << "急诊挂号请使用急诊登记流程。\n";
                continue;
            }
            const string date = ReadRequiredText(in, out, "请输入新的挂号日期（YYYY-MM-DD）：");
            const auto selected = SelectRegistrationSlotOption(s, in, out, department, date, current_date);
            if (!selected.has_value()) continue;

            modules::registration::CreateRegistrationInput replacement;
            replacement.patient_id = patient_id;
            replacement.doctor_id = selected->doctor_id;
            replacement.department = department;
            replacement.date = date;
            replacement.slot_start_hour = selected->start_hour;
            replacement.slot_end_hour = selected->end_hour;
            replacement.slot = selected->start_hour < 12 ? core::TimeSlot::kMorning : core::TimeSlot::kAfternoon;
            replacement.emergency = false;
            const auto result = ReplaceRegistration(&s, registration_id, void_reason, replacement);
            PrintResult(out, "修改挂号", result);
            AppendAuditSilently(s, out, account, "MODIFY_REGISTRATION", "REGISTRATION", registration_id, result);
            if (result.Ok()) s.PersistIfEnabled();
            continue;
        }

        if (choice.value() == 6) {
            const string registration_id = ReadRequiredText(in, out, "请输入挂号ID：");
            if (FindById(s.registrations, registration_id) == nullptr) {
                out << "未找到挂号记录。\n";
                continue;
            }
            const string reason = ReadRequiredText(in, out, "请输入删除原因：");
            const auto result = DeleteMedicalRecord(&s, MutableMedicalRecordType::kRegistration, registration_id, reason);
            PrintResult(out, "删除挂号", result);
            AppendAuditSilently(s, out, account, "DELETE_REGISTRATION", "REGISTRATION", registration_id, result);
            if (result.Ok()) s.PersistIfEnabled();
            continue;
        }

        if (choice.value() == 8) {
            const auto queue = s.registration_service.EmergencyQueue(s.registrations);
            out << "急诊候诊队列人数：" << queue.size() << "\n";
            for (const auto& reg : queue) {
                out << "- " << reg.id
                    << " | 患者=" << ResolvePatientDisplay(s, reg.patient_id)
                    << " | 分诊=" << reg.status_note
                    << " | 医生=" << ResolveDoctorDisplay(s, reg.doctor_id)
                    << " | 挂号时间=" << reg.registered_at << "\n";
            }
            continue;
        }

        const string patient_id = ReadRequiredText(in, out, "请输入患者ID：");
        const string new_name = ReadRequiredText(in, out, "请输入新的姓名：");
        const string new_phone = ReadRequiredText(in, out, "请输入新的手机号：");
        const auto result = s.registration_service.UpdatePatientProfile(patient_id, new_name, new_phone, account.role, &s.patients);
        PrintResult(out, "更新患者资料", result);
        AppendAuditSilently(s, out, account, "UPDATE_PATIENT_PROFILE", "PATIENT", patient_id, result);
        if (result.Ok()) s.PersistIfEnabled();
    }
}

bool RunConsultationMenu(RuntimeState& s,
                         istream& in,
                         ostream& out,
                         const domain::Account& account,
                         const string& current_date,
                         core::TimeSlot current_slot) {
    (void)current_slot;
    while (true) {
        out << "\n[就诊与检查处方管理]\n"
            << "1. 创建就诊\n"
            << "2. 创建检查\n"
            << "3. 创建处方\n"
            << "4. 标记处方待发药\n"
            << "5. 修改就诊\n"
            << "6. 修改检查\n"
            << "7. 删除就诊\n"
            << "8. 删除检查\n"
            << "0. 返回\n";
        const auto choice = ReadMenuChoice(in, out, {0, 1, 2, 3, 4, 5, 6, 7, 8}, "请选择菜单：");
        if (!choice.has_value()) return false;
        if (choice.value() == 0) return true;

        if (choice.value() == 1) {
            string doctor_filter;
            if (account.role == core::Role::kDoctor) {
                doctor_filter = account.id;
            } else {
                doctor_filter = ReadOptionalText(in, out, "请输入医生ID（可选，回车查看全部候诊）：");
            }
            const auto options = BuildConsultationQueueOptions(s, account, doctor_filter, current_date);
            if (options.empty()) {
                out << "当前没有候诊患者。\n";
                continue;
            }
            out << "当前候诊患者：\n";
            for (const auto& opt : options) {
                out << opt.menu_no << ". " << opt.patient_display << " | " << opt.doctor_display << " | "
                    << (opt.emergency ? "急诊" : "普通门诊") << " | ";
                if (opt.emergency) {
                    out << "分诊=" << opt.status_note << " | 状态=候诊中 | 挂号时间=" << opt.registered_at;
                } else {
                    out << opt.date << " " << FormatHourSlot(opt.start_hour, opt.end_hour)
                        << " | 状态=" << (opt.expired ? "已过预约时间" : "候诊中");
                }
                out << "\n";
            }
            const auto selected_no = ReadSignedInt(in, out, "请选择接诊患者：");
            if (!selected_no.has_value()) return false;
            auto it = find_if(options.begin(), options.end(), [&](const QueueRegistrationOption& v) {
                return v.menu_no == selected_no.value();
            });
            if (it == options.end()) {
                out << "候诊序号无效。\n";
                continue;
            }

            const string chief_complaint = ReadRequiredText(in, out, "请输入主诉：");
            const string diagnosis = ReadRequiredText(in, out, "请输入诊断：");
            const string advice = ReadRequiredText(in, out, "请输入医嘱：");
            const auto result = s.consultation_service.CreateConsultation(
                {it->registration_id, chief_complaint, diagnosis, advice},
                &s.consultations,
                &s.registrations);
            PrintResult(out, "创建就诊", result);
            AppendAuditSilently(s, out, account, "CREATE_CONSULTATION", "CONSULTATION", result.Ok() ? result.message : "", result);
            if (result.Ok()) {
                detail::RefreshPatientMedicalRecordIndexes(&s);
                s.PersistIfEnabled();
            }
            continue;
        }

        if (choice.value() == 2) {
            const string consultation_id = ReadRequiredText(in, out, "请输入就诊ID：");
            const auto* consultation = FindById(s.consultations, consultation_id);
            if (consultation == nullptr || !consultation->active) {
                out << "未找到有效就诊记录。\n";
                continue;
            }
            const auto items = ReadExamItems(in, out);
            if (!items.has_value()) return false;
            const auto result = s.consultation_service.CreateExamRecord({consultation_id, items.value()},
                                                                        &s.consultations,
                                                                        &s.exams);
            PrintResult(out, "创建检查", result);
            AppendAuditSilently(s, out, account, "CREATE_EXAM", "EXAM", result.Ok() ? result.message : "", result);
            if (result.Ok()) {
                detail::RefreshPatientMedicalRecordIndexes(&s);
                s.PersistIfEnabled();
            }
            continue;
        }

        if (choice.value() == 3) {
            const string consultation_id = ReadRequiredText(in, out, "请输入就诊ID：");
            const auto* consultation = FindById(s.consultations, consultation_id);
            if (consultation == nullptr || !consultation->active) {
                out << "未找到有效就诊记录。\n";
                continue;
            }
            const auto items = ReadPrescriptionItems(s.drugs, s.drug_prices, in, out);
            if (!items.has_value()) return false;
            const auto result = s.consultation_service.CreatePrescription(consultation_id,
                                                                          items.value(),
                                                                          &s.consultations,
                                                                          &s.prescriptions,
                                                                          &s.drugs,
                                                                          &s.drug_prices,
                                                                          &s.doctors,
                                                                          &s.registrations);
            PrintResult(out, "创建处方", result);
            AppendAuditSilently(s, out, account, "CREATE_PRESCRIPTION", "PRESCRIPTION", result.Ok() ? result.message : "", result);
            if (result.Ok()) {
                detail::RefreshPatientMedicalRecordIndexes(&s);
                s.PersistIfEnabled();
            }
            continue;
        }

        if (choice.value() == 4) {
            const string prescription_id = ReadRequiredText(in, out, "请输入处方ID：");
            const auto* rx = FindById(s.prescriptions, prescription_id);
            if (rx == nullptr || !rx->active) {
                out << "未找到有效处方记录。\n";
                continue;
            }
            const auto result = s.consultation_service.MarkPendingDispense(prescription_id, &s.prescriptions);
            PrintResult(out, "标记处方待发药", result);
            AppendAuditSilently(s, out, account, "MARK_PRESCRIPTION_PENDING", "PRESCRIPTION", prescription_id, result);
            if (result.Ok()) s.PersistIfEnabled();
            continue;
        }

        if (choice.value() == 5) {
            const string consultation_id = ReadRequiredText(in, out, "请输入要修改的就诊ID：");
            const auto* old = FindById(s.consultations, consultation_id);
            if (old == nullptr) {
                out << "未找到就诊记录。\n";
                continue;
            }
            if (!old->active) {
                out << "未找到有效就诊记录。\n";
                continue;
            }
            const string void_reason = ReadRequiredText(in, out, "请输入作废原因：");
            const string registration_id = ReadRequiredText(in, out, "请输入新的挂号ID：");
            const auto* reg = FindById(s.registrations, registration_id);
            if (reg == nullptr || !reg->active || reg->status != core::RegistrationStatus::kQueued) {
                out << "未找到有效挂号记录。\n";
                continue;
            }
            const string chief_complaint = ReadRequiredText(in, out, "请输入新的主诉：");
            const string diagnosis = ReadRequiredText(in, out, "请输入新的诊断：");
            const string advice = ReadRequiredText(in, out, "请输入新的医嘱：");
            const auto result = ReplaceConsultation(&s,
                                                    consultation_id,
                                                    void_reason,
                                                    {registration_id, chief_complaint, diagnosis, advice});
            PrintResult(out, "修改就诊", result);
            AppendAuditSilently(s, out, account, "MODIFY_CONSULTATION", "CONSULTATION", consultation_id, result);
            if (result.Ok()) s.PersistIfEnabled();
            continue;
        }

        if (choice.value() == 6) {
            const string exam_id = ReadRequiredText(in, out, "请输入要修改的检查ID：");
            const auto* old = FindById(s.exams, exam_id);
            if (old == nullptr) {
                out << "未找到检查记录。\n";
                continue;
            }
            if (!old->active) {
                out << "未找到有效检查记录。\n";
                continue;
            }
            const string void_reason = ReadRequiredText(in, out, "请输入作废原因：");
            const string consultation_id = ReadRequiredText(in, out, "请输入新的就诊ID：");
            const auto* consultation = FindById(s.consultations, consultation_id);
            if (consultation == nullptr || !consultation->active) {
                out << "未找到有效就诊记录。\n";
                continue;
            }
            const auto items = ReadExamItems(in, out);
            if (!items.has_value()) return false;
            const auto result = ReplaceExam(&s, exam_id, void_reason, {consultation_id, items.value()});
            PrintResult(out, "修改检查", result);
            AppendAuditSilently(s, out, account, "MODIFY_EXAM", "EXAM", exam_id, result);
            if (result.Ok()) s.PersistIfEnabled();
            continue;
        }

        if (choice.value() == 7) {
            const string consultation_id = ReadRequiredText(in, out, "请输入就诊ID：");
            if (FindById(s.consultations, consultation_id) == nullptr) {
                out << "未找到就诊记录。\n";
                continue;
            }
            const string reason = ReadRequiredText(in, out, "请输入删除原因：");
            const auto result = DeleteMedicalRecord(&s, MutableMedicalRecordType::kConsultation, consultation_id, reason);
            PrintResult(out, "删除就诊", result);
            AppendAuditSilently(s, out, account, "DELETE_CONSULTATION", "CONSULTATION", consultation_id, result);
            if (result.Ok()) s.PersistIfEnabled();
            continue;
        }

        const string exam_id = ReadRequiredText(in, out, "请输入检查ID：");
        if (FindById(s.exams, exam_id) == nullptr) {
            out << "未找到检查记录。\n";
            continue;
        }
        const string reason = ReadRequiredText(in, out, "请输入删除原因：");
        const auto result = DeleteMedicalRecord(&s, MutableMedicalRecordType::kExam, exam_id, reason);
        PrintResult(out, "删除检查", result);
        AppendAuditSilently(s, out, account, "DELETE_EXAM", "EXAM", exam_id, result);
        if (result.Ok()) s.PersistIfEnabled();
    }
}

}  // namespace hospital::app::runtime
