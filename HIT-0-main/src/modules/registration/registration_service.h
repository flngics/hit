#pragma once

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/id_generator.h"
#include "core/linked_list.h"
#include "core/operation_result.h"
#include "core/types.h"
#include "domain/entities.h"

using namespace std;

namespace hospital::modules::registration {

struct CreateRegistrationInput {
    string patient_id;
    string doctor_id;
    string date;
    core::TimeSlot slot = core::TimeSlot::kMorning;
    int slot_start_hour = 8;
    int slot_end_hour = 9;
    bool emergency = false;
    string department = "";
    bool allow_scheduled_emergency_for_import = false;
};

struct CreateEmergencyRegistrationInput {
    string patient_id;
    int triage_level = 4;
};

struct AvailableScheduleSlot {
    string doctor_id;
    string department_code;
    string date;
    int start_hour = 8;
    int end_hour = 9;
    int capacity = 5;
    int booked_count = 0;
    int remaining = 0;
    bool active = true;
};

class RegistrationService {
public:
    using TimestampProvider = std::function<std::string()>;

    explicit RegistrationService(core::IdGenerator* id_generator);
    static bool IsValidDateString(const string& date);

    void SetCurrentDate(string current_date);
    void SetTimestampProvider(TimestampProvider provider);
    void ClearDoctorSchedules();
    void SetDoctorHourSchedule(const string& doctor_id,
                               const string& department_code,
                               const string& date,
                               int start_hour,
                               int end_hour,
                               int capacity,
                               bool active);
    void SetDoctorHourSchedule(const string& doctor_id,
                               const string& date,
                               int start_hour,
                               int end_hour,
                               int capacity,
                               bool active);
    void SetDoctorSchedule(const string& doctor_id, const string& date, core::TimeSlot slot, bool available);

    core::OperationResult Create(const CreateRegistrationInput& input, core::LinkedList<domain::Registration>* registrations,
                                 const core::LinkedList<domain::Patient>* patients = nullptr) const;
    core::OperationResult CreateEmergency(const CreateEmergencyRegistrationInput& input,
                                          core::LinkedList<domain::Registration>* registrations,
                                          const core::LinkedList<domain::Patient>* patients = nullptr) const;
    core::OperationResult StopDoctorQueue(const string& doctor_id, core::LinkedList<domain::Registration>* registrations) const;
    core::OperationResult Cancel(const string& registration_id, core::LinkedList<domain::Registration>* registrations) const;
    vector<AvailableScheduleSlot> AvailableHourSlots(const string& doctor_id,
                                                     const string& date,
                                                     const core::LinkedList<domain::Registration>& registrations) const;
    vector<domain::Registration> EmergencyQueue(const core::LinkedList<domain::Registration>& registrations) const;
    vector<domain::Registration> QueueForHour(const string& doctor_id,
                                              const string& date,
                                              int start_hour,
                                              const core::LinkedList<domain::Registration>& registrations) const;
    vector<domain::Registration> QueueFor(const string& doctor_id, const string& date, core::TimeSlot slot,
                                          const core::LinkedList<domain::Registration>& registrations) const;
    core::OperationResult RegisterPatient(const domain::Patient& patient, core::LinkedList<domain::Patient>* patients) const;
    core::OperationResult UpdatePatientProfile(const string& patient_id, const string& new_name, const string& new_phone,
                                               core::Role operator_role, core::LinkedList<domain::Patient>* patients) const;
    bool PatientExists(const string& patient_id, const core::LinkedList<domain::Patient>& patients) const;
    const domain::Patient* FindPatient(const string& patient_id, const core::LinkedList<domain::Patient>& patients) const;

private:
    struct HourScheduleState {
        string department_code;
        int end_hour = 9;
        int capacity = 5;
        bool active = true;
    };

    string NowSecond() const;

    core::IdGenerator* id_generator;
    mutable unordered_map<string, string> registration_departments_;
    mutable unordered_map<string, HourScheduleState> doctor_hour_schedules_;
    mutable string current_date_;
    mutable size_t hospital_daily_limit_ = 500;
    mutable size_t doctor_daily_limit_ = 20;
    mutable size_t patient_daily_limit_ = 3;
    TimestampProvider timestamp_provider_;
};

}  // namespace hospital::modules::registration
