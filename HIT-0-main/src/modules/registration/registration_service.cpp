#include "modules/registration/registration_service.h"

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <optional>
#include <sstream>
#include <utility>

#include "core/time_utils.h"

using namespace std;

namespace hospital::modules::registration {

namespace {

constexpr const char* kEmergencyDepartment = "EMERGENCY";

// 以下为挂号辅助判断函数
// 统一判断哪些挂号仍占用号源
string ResolveDepartment(const domain::Registration& registration,
                         const unordered_map<string, string>& registration_departments) {
    const auto found = registration_departments.find(registration.id);
    if (found != registration_departments.end()) {
        return found->second;
    }
    return registration.department;
}

bool CountsTowardHourCapacity(const domain::Registration& registration) {
    if (!registration.active) {
        return false;
    }
    return registration.status != core::RegistrationStatus::kCancelled &&
           registration.status != core::RegistrationStatus::kStopped &&
           registration.status != core::RegistrationStatus::kDeleted &&
           registration.status != core::RegistrationStatus::kVoided;
}

bool IsActiveRegistration(const domain::Registration& registration) {
    if (!registration.active) {
        return false;
    }
    return registration.status != core::RegistrationStatus::kCancelled &&
           registration.status != core::RegistrationStatus::kStopped &&
           registration.status != core::RegistrationStatus::kDeleted &&
           registration.status != core::RegistrationStatus::kVoided;
}

string BuildHourScheduleKey(const string& doctor_id, const string& date, int start_hour) {
    return doctor_id + "|" + date + "|" + to_string(start_hour);
}

core::TimeSlot DeriveSlotByHour(int start_hour) {
    return start_hour < 12 ? core::TimeSlot::kMorning : core::TimeSlot::kAfternoon;
}

string BuildDepartmentCode(const string& doctor_id, const string& department) {
    if (doctor_id.size() >= 2) {
        return doctor_id.substr(0, 2);
    }
    if (department.size() >= 2) {
        return department.substr(0, 2);
    }
    return "UN";
}

string BuildDoctorSuffix(const string& doctor_id) {
    if (doctor_id.size() >= 3) {
        return doctor_id.substr(doctor_id.size() - 3);
    }
    if (doctor_id.empty()) {
        return "000";
    }
    if (doctor_id.size() == 1) {
        return "00" + doctor_id;
    }
    return "0" + doctor_id;
}

bool RegistrationIdExists(const string& id, const core::LinkedList<domain::Registration>& registrations) {
    return any_of(registrations.begin(), registrations.end(), [&](const domain::Registration& reg) {
        return reg.id == id;
    });
}

string BuildRegistrationId(const CreateRegistrationInput& input, int daily_sequence) {
    // 挂号编号使用固定可读格式
    // 便于展示和追踪编号来源
    ostringstream oss;
    oss << BuildDepartmentCode(input.doctor_id, input.department)
        << input.date.substr(5, 2)
        << input.date.substr(8, 2)
        << setw(3) << setfill('0') << daily_sequence
        << BuildDoctorSuffix(input.doctor_id);
    return oss.str();
}

optional<int> ParseHourToken(const string& token) {
    try {
        size_t consumed = 0;
        const int value = stoi(token, &consumed);
        if (consumed != token.size()) {
            return nullopt;
        }
        return value;
    } catch (...) {
        return nullopt;
    }
}

bool ParseHourScheduleKeyToken(const string& key, string* doctor_id, string* date, int* start_hour) {
    const size_t first_sep = key.find('|');
    if (first_sep == string::npos) {
        return false;
    }
    const size_t second_sep = key.find('|', first_sep + 1);
    if (second_sep == string::npos) {
        return false;
    }
    if (doctor_id != nullptr) {
        *doctor_id = key.substr(0, first_sep);
    }
    if (date != nullptr) {
        *date = key.substr(first_sep + 1, second_sep - first_sep - 1);
    }
    if (start_hour != nullptr) {
        const auto parsed = ParseHourToken(key.substr(second_sep + 1));
        if (!parsed.has_value()) {
            return false;
        }
        *start_hour = parsed.value();
    }
    return true;
}

int ParseHourFromSecondTimestampOrDefault(const string& timestamp, int fallback_hour) {
    if (timestamp.size() < 13) {
        return fallback_hour;
    }
    const auto parsed = ParseHourToken(timestamp.substr(11, 2));
    return parsed.has_value() ? parsed.value() : fallback_hour;
}

template <typename ScheduleT>
bool IsEmergencySchedule(const ScheduleT& schedule) {
    return schedule.active && schedule.department_code == kEmergencyDepartment;
}

int ExtractTriageLevel(const domain::Registration& registration) {
    const string& note = registration.status_note;
    const string prefix = "TRIAGE=";
    const auto pos = note.find(prefix);
    if (pos == string::npos) {
        return 4;
    }
    const auto token = note.substr(pos + prefix.size());
    const auto parsed = ParseHourToken(token);
    if (!parsed.has_value() || parsed.value() < 1 || parsed.value() > 4) {
        return 4;
    }
    return parsed.value();
}

template <typename ScheduleMapT>
optional<string> FindLeastBusyEmergencyDoctorForHour(
    const ScheduleMapT& doctor_hour_schedules,
    const string& date,
    int current_hour,
    const core::LinkedList<domain::Registration>& registrations) {
    vector<pair<string, int>> candidates;
    for (const auto& entry : doctor_hour_schedules) {
        string doctor_id;
        string schedule_date;
        int start_hour = 0;
        if (!ParseHourScheduleKeyToken(entry.first, &doctor_id, &schedule_date, &start_hour)) {
            continue;
        }
        if (schedule_date != date || start_hour != current_hour || !IsEmergencySchedule(entry.second)) {
            continue;
        }
        int queued_count = 0;
        for (const auto& reg : registrations) {
            if (reg.active &&
                reg.status == core::RegistrationStatus::kQueued &&
                reg.emergency &&
                reg.doctor_id == doctor_id) {
                ++queued_count;
            }
        }
        candidates.push_back({doctor_id, queued_count});
    }
    if (candidates.empty()) {
        return nullopt;
    }
    sort(candidates.begin(), candidates.end(), [](const auto& left, const auto& right) {
        if (left.second != right.second) {
            return left.second < right.second;
        }
        return left.first < right.first;
    });
    return candidates.front().first;
}

}  // 匿名命名空间

RegistrationService::RegistrationService(core::IdGenerator* id_generator) : id_generator(id_generator) {}

bool RegistrationService::IsValidDateString(const string& date) {
    return core::IsValidDate(date);
}

void RegistrationService::SetCurrentDate(string current_date) {
    if (core::IsValidDate(current_date)) {
        current_date_ = move(current_date);
    }
}

void RegistrationService::SetTimestampProvider(TimestampProvider provider) {
    timestamp_provider_ = std::move(provider);
}

string RegistrationService::NowSecond() const {
    if (timestamp_provider_) {
        return timestamp_provider_();
    }
    return core::BuildCurrentSecondTimestamp();
}

void RegistrationService::ClearDoctorSchedules() {
    doctor_hour_schedules_.clear();
}

void RegistrationService::SetDoctorHourSchedule(const string& doctor_id,
                                                const string& department_code,
                                                const string& date,
                                                int start_hour,
                                                int end_hour,
                                                int capacity,
                                                bool active) {
    if (doctor_id.empty() || !core::IsValidDate(date) || !core::IsValidHourSlot(start_hour, end_hour) || capacity <= 0) {
        return;
    }
    doctor_hour_schedules_[BuildHourScheduleKey(doctor_id, date, start_hour)] = {department_code, end_hour, capacity, active};
}

void RegistrationService::SetDoctorHourSchedule(const string& doctor_id,
                                                const string& date,
                                                int start_hour,
                                                int end_hour,
                                                int capacity,
                                                bool active) {
    SetDoctorHourSchedule(doctor_id, "", date, start_hour, end_hour, capacity, active);
}

void RegistrationService::SetDoctorSchedule(const string& doctor_id,
                                            const string& date,
                                            core::TimeSlot slot,
                                            bool available) {
    if (doctor_id.empty() || !core::IsValidDate(date)) {
        return;
    }
    const int hours[] = {slot == core::TimeSlot::kMorning ? 8 : 14,
                         slot == core::TimeSlot::kMorning ? 9 : 15,
                         slot == core::TimeSlot::kMorning ? 10 : 16};
    for (const int start_hour : hours) {
        SetDoctorHourSchedule(doctor_id, date, start_hour, start_hour + 1, 5, available);
    }
}

core::OperationResult RegistrationService::Create(const CreateRegistrationInput& raw_input,
                                                  core::LinkedList<domain::Registration>* registrations,
                                                  const core::LinkedList<domain::Patient>* patients) const {
    if (registrations == nullptr) {
        return {core::ErrorCode::kInvalidInput, "挂号记录存储未初始化"};
    }
    if (raw_input.emergency && !raw_input.allow_scheduled_emergency_for_import) {
        return {core::ErrorCode::kInvalidInput, "急诊挂号请使用急诊登记流程"};
    }
    if (raw_input.patient_id.empty() || raw_input.doctor_id.empty() || raw_input.date.empty()) {
        return {core::ErrorCode::kInvalidInput, "挂号信息不完整"};
    }
    if (!raw_input.emergency && raw_input.department.empty()) {
        return {core::ErrorCode::kInvalidInput, "挂号信息不完整"};
    }
    if (patients != nullptr && !PatientExists(raw_input.patient_id, *patients)) {
        return {core::ErrorCode::kNotFound, "患者不存在或未登记"};
    }
    if (!core::IsValidDate(raw_input.date)) {
        return {core::ErrorCode::kInvalidInput, "挂号日期格式无效"};
    }
    if (!core::IsValidHourSlot(raw_input.slot_start_hour, raw_input.slot_end_hour)) {
        return {core::ErrorCode::kInvalidInput, "小时号源无效"};
    }

    CreateRegistrationInput input = raw_input;
    input.slot = DeriveSlotByHour(input.slot_start_hour);

    // 这里一次性统计所有约束
    // 保证判断基于同一份数据快照
    const auto schedule_it = doctor_hour_schedules_.find(BuildHourScheduleKey(input.doctor_id, input.date, input.slot_start_hour));
    if (schedule_it == doctor_hour_schedules_.end() || !schedule_it->second.active) {
        return {core::ErrorCode::kConflict, "医生在所选日期和小时段没有排班"};
    }
    if (schedule_it->second.end_hour != input.slot_end_hour) {
        return {core::ErrorCode::kInvalidInput, "小时号源结束时间与排班不一致"};
    }

    const string schedule_department = schedule_it->second.department_code;
    const bool is_emergency_doctor = schedule_department == "EMERGENCY";
    if (schedule_department.empty()) {
        return {core::ErrorCode::kConflict, "医生排班缺少科室信息"};
    }
    if (!input.emergency && is_emergency_doctor) {
        return {core::ErrorCode::kConflict, "普通门诊不能选择急诊科医生"};
    }
    if (input.emergency && !is_emergency_doctor) {
        return {core::ErrorCode::kConflict, "急诊挂号必须选择急诊科医生"};
    }
    if (!input.department.empty() && input.department != schedule_department) {
        return {core::ErrorCode::kConflict, "挂号科室与医生排班科室不一致"};
    }

    const string department = schedule_department;
    input.department = department;
    size_t hospital_daily_count = 0;
    size_t doctor_daily_count = 0;
    size_t patient_daily_count = 0;
    size_t booked_count = 0;
    bool duplicated_department = false;
    for (const domain::Registration& reg : *registrations) {
        if (reg.date != input.date) {
            continue;
        }
        if (CountsTowardHourCapacity(reg) &&
            reg.doctor_id == input.doctor_id &&
            reg.slot_start_hour == input.slot_start_hour) {
            ++booked_count;
        }
        if (!IsActiveRegistration(reg)) {
            continue;
        }
        if (!reg.emergency) {
            ++hospital_daily_count;
        }
        if (reg.doctor_id == input.doctor_id) {
            ++doctor_daily_count;
        }
        if (reg.patient_id == input.patient_id) {
            ++patient_daily_count;
            if (ResolveDepartment(reg, registration_departments_) == department) {
                duplicated_department = true;
            }
        }
    }

    if (booked_count >= static_cast<size_t>(schedule_it->second.capacity)) {
        return {core::ErrorCode::kConflict, "该小时号源已满"};
    }
    if (!input.emergency && hospital_daily_count >= hospital_daily_limit_) {
        return {core::ErrorCode::kConflict, "医院当日普通门诊挂号量已达上限"};
    }
    if (!input.emergency && doctor_daily_count >= doctor_daily_limit_) {
        return {core::ErrorCode::kConflict, "医生当日普通门诊挂号量已达上限"};
    }
    if (patient_daily_count >= patient_daily_limit_) {
        return {core::ErrorCode::kConflict, "患者当日挂号次数已达上限"};
    }
    if (duplicated_department) {
        return {core::ErrorCode::kConflict, "患者当日已挂过同一科室号源"};
    }

    int daily_sequence = static_cast<int>(count_if(registrations->begin(), registrations->end(), [&](const domain::Registration& reg) {
        return reg.date == input.date;
    })) + 1;
    // 如果序号冲突
    // 则继续递增并重试
    string registration_id = BuildRegistrationId(input, daily_sequence);
    while (RegistrationIdExists(registration_id, *registrations)) {
        ++daily_sequence;
        registration_id = BuildRegistrationId(input, daily_sequence);
    }

    domain::Registration registration;
    registration.id = registration_id;
    registration.patient_id = input.patient_id;
    registration.doctor_id = input.doctor_id;
    registration.date = input.date;
    registration.slot = input.slot;
    registration.slot_start_hour = input.slot_start_hour;
    registration.slot_end_hour = input.slot_end_hour;
    registration.emergency = input.emergency;
    registration.status = core::RegistrationStatus::kQueued;
    registration.department = department;
    registration.created_at = core::BuildHourSlotAppointmentTimestamp(input.date, input.slot_start_hour).value_or("");
    registration.registered_at = NowSecond();
    registration.active = true;

    registrations->push_back(registration);
    registration_departments_[registration.id] = department;
    return {core::ErrorCode::kOk, registration.id};
}

core::OperationResult RegistrationService::CreateEmergency(const CreateEmergencyRegistrationInput& input,
                                                           core::LinkedList<domain::Registration>* registrations,
                                                           const core::LinkedList<domain::Patient>* patients) const {
    if (registrations == nullptr) {
        return {core::ErrorCode::kInvalidInput, "挂号记录存储未初始化"};
    }
    if (input.patient_id.empty()) {
        return {core::ErrorCode::kInvalidInput, "挂号信息不完整"};
    }
    if (input.triage_level < 1 || input.triage_level > 4) {
        return {core::ErrorCode::kInvalidInput, "分诊级别无效"};
    }
    if (patients != nullptr && !PatientExists(input.patient_id, *patients)) {
        return {core::ErrorCode::kNotFound, "患者不存在或未登记"};
    }

    const string now = NowSecond();
    const string date = now.substr(0, 10);
    const int start_hour = ParseHourFromSecondTimestampOrDefault(now, 0);
    const int end_hour = start_hour == 23 ? 24 : start_hour + 1;
    const auto doctor_id = FindLeastBusyEmergencyDoctorForHour(doctor_hour_schedules_, date, start_hour, *registrations);
    if (!doctor_id.has_value()) {
        return {core::ErrorCode::kConflict, "当前无急诊值班医生"};
    }

    CreateRegistrationInput build_input;
    build_input.patient_id = input.patient_id;
    build_input.doctor_id = doctor_id.value();
    build_input.date = date;
    build_input.department = kEmergencyDepartment;
    build_input.emergency = true;
    build_input.slot_start_hour = start_hour;
    build_input.slot_end_hour = end_hour;
    build_input.slot = DeriveSlotByHour(start_hour);
    build_input.allow_scheduled_emergency_for_import = true;

    int daily_sequence = static_cast<int>(count_if(registrations->begin(), registrations->end(), [&](const domain::Registration& reg) {
        return reg.date == build_input.date;
    })) + 1;
    string registration_id = BuildRegistrationId(build_input, daily_sequence);
    while (RegistrationIdExists(registration_id, *registrations)) {
        ++daily_sequence;
        registration_id = BuildRegistrationId(build_input, daily_sequence);
    }

    domain::Registration registration;
    registration.id = registration_id;
    registration.patient_id = input.patient_id;
    registration.doctor_id = doctor_id.value();
    registration.date = date;
    registration.slot = DeriveSlotByHour(start_hour);
    registration.slot_start_hour = start_hour;
    registration.slot_end_hour = end_hour;
    registration.emergency = true;
    registration.status = core::RegistrationStatus::kQueued;
    registration.department = kEmergencyDepartment;
    registration.created_at = now;
    registration.registered_at = now;
    registration.active = true;
    registration.status_note = "TRIAGE=" + to_string(input.triage_level);

    registrations->push_back(registration);
    registration_departments_[registration.id] = kEmergencyDepartment;
    return {core::ErrorCode::kOk, registration.id};
}

core::OperationResult RegistrationService::StopDoctorQueue(const string& doctor_id,
                                                           core::LinkedList<domain::Registration>* registrations) const {
    if (registrations == nullptr) {
        return {core::ErrorCode::kInvalidInput, "挂号记录存储未初始化"};
    }
    for (domain::Registration& reg : *registrations) {
        if (reg.doctor_id == doctor_id && reg.status == core::RegistrationStatus::kQueued) {
            reg.status = core::RegistrationStatus::kStopped;
            reg.active = false;
        }
    }
    return {core::ErrorCode::kOk, "医生候诊队列已停诊"};
}

core::OperationResult RegistrationService::Cancel(const string& registration_id,
                                                  core::LinkedList<domain::Registration>* registrations) const {
    if (registrations == nullptr) {
        return {core::ErrorCode::kInvalidInput, "挂号记录存储未初始化"};
    }
    for (domain::Registration& reg : *registrations) {
        if (reg.id == registration_id) {
            if (reg.status == core::RegistrationStatus::kInConsultation) {
                return {core::ErrorCode::kConflict, "正在看诊的挂号不能取消"};
            }
            if (reg.status == core::RegistrationStatus::kCompleted) {
                return {core::ErrorCode::kConflict, "已完成的挂号不能取消"};
            }
            if (reg.status == core::RegistrationStatus::kStopped) {
                return {core::ErrorCode::kConflict, "已停诊的挂号不能取消"};
            }
            if (reg.status == core::RegistrationStatus::kCancelled) {
                return {core::ErrorCode::kConflict, "挂号已取消，不能重复取消"};
            }
            reg.status = core::RegistrationStatus::kCancelled;
            reg.active = false;
            return {core::ErrorCode::kOk, "挂号取消成功"};
        }
    }
    return {core::ErrorCode::kNotFound, "未找到挂号记录"};
}

vector<AvailableScheduleSlot> RegistrationService::AvailableHourSlots(const string& doctor_id,
                                                                      const string& date,
                                                                      const core::LinkedList<domain::Registration>& registrations) const {
    vector<AvailableScheduleSlot> result;
    for (const auto& entry : doctor_hour_schedules_) {
        const string prefix = doctor_id + "|" + date + "|";
        if (entry.first.rfind(prefix, 0) != 0) {
            continue;
        }
        const size_t last_sep = entry.first.rfind('|');
        if (last_sep == string::npos) {
            continue;
        }
        const auto start_hour = ParseHourToken(entry.first.substr(last_sep + 1));
        if (!start_hour.has_value()) {
            continue;
        }
        AvailableScheduleSlot slot;
        slot.doctor_id = doctor_id;
        slot.department_code = entry.second.department_code;
        slot.date = date;
        slot.start_hour = start_hour.value();
        slot.end_hour = entry.second.end_hour;
        slot.capacity = entry.second.capacity;
        slot.active = entry.second.active;
        for (const auto& reg : registrations) {
            if (CountsTowardHourCapacity(reg) &&
                reg.doctor_id == doctor_id &&
                reg.date == date &&
                reg.slot_start_hour == slot.start_hour) {
                ++slot.booked_count;
            }
        }
        slot.remaining = max(0, slot.capacity - slot.booked_count);
        result.push_back(slot);
    }
    sort(result.begin(), result.end(), [](const AvailableScheduleSlot& left, const AvailableScheduleSlot& right) {
        return left.start_hour < right.start_hour;
    });
    return result;
}

vector<domain::Registration> RegistrationService::EmergencyQueue(const core::LinkedList<domain::Registration>& registrations) const {
    vector<domain::Registration> result;
    for (const auto& reg : registrations) {
        if (reg.emergency &&
            reg.active &&
            reg.status == core::RegistrationStatus::kQueued) {
            result.push_back(reg);
        }
    }
    sort(result.begin(), result.end(), [](const domain::Registration& left, const domain::Registration& right) {
        const int left_triage = ExtractTriageLevel(left);
        const int right_triage = ExtractTriageLevel(right);
        if (left_triage != right_triage) {
            return left_triage < right_triage;
        }
        return left.registered_at < right.registered_at;
    });
    return result;
}

vector<domain::Registration> RegistrationService::QueueForHour(const string& doctor_id,
                                                               const string& date,
                                                               int start_hour,
                                                               const core::LinkedList<domain::Registration>& registrations) const {
    vector<domain::Registration> result;
    for (const domain::Registration& reg : registrations) {
        if (reg.doctor_id == doctor_id &&
            reg.date == date &&
            reg.slot_start_hour == start_hour &&
            reg.status == core::RegistrationStatus::kQueued &&
            reg.active) {
            result.push_back(reg);
        }
    }
    return result;
}

vector<domain::Registration> RegistrationService::QueueFor(const string& doctor_id,
                                                           const string& date,
                                                           core::TimeSlot slot,
                                                           const core::LinkedList<domain::Registration>& registrations) const {
    vector<domain::Registration> result;
    for (const domain::Registration& reg : registrations) {
        if (reg.doctor_id != doctor_id ||
            reg.date != date ||
            reg.status != core::RegistrationStatus::kQueued ||
            !reg.active) {
            continue;
        }
        if ((slot == core::TimeSlot::kMorning && reg.slot_start_hour < 12) ||
            (slot == core::TimeSlot::kAfternoon && reg.slot_start_hour >= 12)) {
            result.push_back(reg);
        }
    }
    return result;
}

core::OperationResult RegistrationService::RegisterPatient(const domain::Patient& patient,
                                                           core::LinkedList<domain::Patient>* patients) const {
    if (patients == nullptr) {
        return {core::ErrorCode::kInvalidInput, "患者记录存储未初始化"};
    }
    if (patient.id.empty() || patient.name.empty()) {
        return {core::ErrorCode::kInvalidInput, "患者编号和姓名不能为空"};
    }
    if (PatientExists(patient.id, *patients)) {
        return {core::ErrorCode::kAlreadyExists, "患者已存在"};
    }
    patients->push_back(patient);
    return {core::ErrorCode::kOk, patient.id};
}

core::OperationResult RegistrationService::UpdatePatientProfile(const string& patient_id,
                                                                const string& new_name,
                                                                const string& new_phone,
                                                                core::Role operator_role,
                                                                core::LinkedList<domain::Patient>* patients) const {
    if (patients == nullptr) {
        return {core::ErrorCode::kInvalidInput, "患者记录存储未初始化"};
    }
    if (operator_role != core::Role::kAdmin) {
        return {core::ErrorCode::kPermissionDenied, "只有管理员可以修改患者信息"};
    }
    if (patient_id.empty()) {
        return {core::ErrorCode::kInvalidInput, "患者编号不能为空"};
    }
    for (domain::Patient& patient : *patients) {
        if (patient.id != patient_id) {
            continue;
        }
        if (!new_name.empty()) {
            patient.name = new_name;
        }
        if (!new_phone.empty()) {
            patient.phone = new_phone;
        }
        return {core::ErrorCode::kOk, patient_id};
    }
    return {core::ErrorCode::kNotFound, "未找到患者"};
}

bool RegistrationService::PatientExists(const string& patient_id, const core::LinkedList<domain::Patient>& patients) const {
    return FindPatient(patient_id, patients) != nullptr;
}

const domain::Patient* RegistrationService::FindPatient(const string& patient_id,
                                                        const core::LinkedList<domain::Patient>& patients) const {
    for (const domain::Patient& patient : patients) {
        if (patient.id == patient_id) {
            return &patient;
        }
    }
    return nullptr;
}

}  // namespace hospital::modules::registration
