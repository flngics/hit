#include <iostream>
#include <string>
#include <vector>

#include "core/id_generator.h"
#include "core/linked_list.h"
#include "core/types.h"
#include "domain/entities.h"
#include "modules/registration/registration_service.h"

using namespace std;

namespace {

using hospital::core::ErrorCode;
using hospital::core::LinkedList;
using hospital::domain::Patient;
using hospital::domain::Registration;
using hospital::modules::registration::CreateEmergencyRegistrationInput;
using hospital::modules::registration::CreateRegistrationInput;
using hospital::modules::registration::RegistrationService;

bool Expect(bool condition, const string& message) {
    if (!condition) {
        cerr << message << endl;
    }
    return condition;
}

Patient MakePatient(const string& id, const string& name) {
    Patient patient;
    patient.id = id;
    patient.name = name;
    patient.id_card = id + "-CARD";
    patient.phone = "1380000" + id.substr(id.size() - 4);
    patient.active = true;
    return patient;
}

CreateRegistrationInput MakeInput(const string& patient_id,
                                  const string& doctor_id,
                                  const string& department,
                                  const string& date,
                                  int start_hour,
                                  bool emergency) {
    CreateRegistrationInput input;
    input.patient_id = patient_id;
    input.doctor_id = doctor_id;
    input.department = department;
    input.date = date;
    input.slot_start_hour = start_hour;
    input.slot_end_hour = start_hour + 1;
    input.slot = start_hour < 12 ? hospital::core::TimeSlot::kMorning : hospital::core::TimeSlot::kAfternoon;
    input.emergency = emergency;
    return input;
}

CreateEmergencyRegistrationInput MakeEmergencyInput(const string& patient_id, int triage_level) {
    CreateEmergencyRegistrationInput input;
    input.patient_id = patient_id;
    input.triage_level = triage_level;
    return input;
}

}  // namespace

int main() {
    hospital::core::IdGenerator id_generator;
    RegistrationService service(&id_generator);
    service.SetCurrentDate("2026-05-09");
    vector<string> timestamps = {
        "2026-05-09 00:30:00",
        "2026-05-09 00:30:01",
        "2026-05-09 00:30:02",
        "2026-05-09 00:30:03"
    };
    size_t timestamp_index = 0;
    service.SetTimestampProvider([&] {
        if (timestamp_index < timestamps.size()) {
            return timestamps[timestamp_index++];
        }
        return timestamps.back();
    });

    LinkedList<Patient> patients;
    patients.push_back(MakePatient("P000001", "患者一"));
    patients.push_back(MakePatient("P000002", "患者二"));
    patients.push_back(MakePatient("P000003", "患者三"));
    patients.push_back(MakePatient("P000004", "患者四"));

    LinkedList<Registration> registrations;
    service.SetDoctorHourSchedule("NK001", "INTERNAL", "2026-05-09", 8, 9, 5, true);
    service.SetDoctorHourSchedule("JZ001", "EMERGENCY", "2026-05-09", 0, 1, 5, true);

    bool ok = true;

    const auto normal_ok = service.Create(
        MakeInput("P000001", "NK001", "INTERNAL", "2026-05-09", 8, false),
        &registrations,
        &patients);
    ok = Expect(normal_ok.Ok(), "normal registration should succeed") && ok;

    const auto blocked_emergency = service.Create(
        MakeInput("P000002", "JZ001", "EMERGENCY", "2026-05-09", 0, true),
        &registrations,
        &patients);
    ok = Expect(!blocked_emergency.Ok() &&
                    blocked_emergency.code == ErrorCode::kInvalidInput &&
                    blocked_emergency.message == "急诊挂号请使用急诊登记流程",
                "legacy emergency Create path should be blocked") && ok;

    const auto emergency_ok = service.CreateEmergency(MakeEmergencyInput("P000002", 2), &registrations, &patients);
    ok = Expect(emergency_ok.Ok(), "emergency registration should succeed") && ok;
    if (emergency_ok.Ok()) {
        const auto* created = registrations.empty() ? nullptr : &registrations.back();
        ok = Expect(created != nullptr, "created emergency registration should exist") && ok;
        if (created != nullptr) {
            ok = Expect(created->emergency, "created emergency should be marked emergency") && ok;
            ok = Expect(created->department == "EMERGENCY", "created emergency should use EMERGENCY department") && ok;
            ok = Expect(created->status_note == "TRIAGE=2", "created emergency should record triage") && ok;
            ok = Expect(created->created_at == created->registered_at, "created emergency timestamps should match") && ok;
            ok = Expect(created->doctor_id == "JZ001", "created emergency should auto-assign JZ001") && ok;
            ok = Expect(created->slot_start_hour == 0 && created->slot_end_hour == 1, "created emergency should use current hour slot") && ok;
        }
    }

    const auto wrong_normal_doctor = service.Create(
        MakeInput("P000003", "JZ001", "EMERGENCY", "2026-05-09", 0, false),
        &registrations,
        &patients);
    ok = Expect(!wrong_normal_doctor.Ok() &&
                    wrong_normal_doctor.code == ErrorCode::kConflict &&
                    wrong_normal_doctor.message == "普通门诊不能选择急诊科医生",
                "emergency doctor must reject normal registration") && ok;

    const auto second_emergency = service.CreateEmergency(MakeEmergencyInput("P000004", 1), &registrations, &patients);
    ok = Expect(second_emergency.Ok(), "second emergency registration should succeed") && ok;

    const auto queue = service.EmergencyQueue(registrations);
    ok = Expect(queue.size() == 2, "emergency queue should contain two registrations") && ok;
    if (queue.size() == 2) {
        ok = Expect(queue[0].patient_id == "P000004", "lower triage emergency patient should come first") && ok;
        ok = Expect(queue[1].patient_id == "P000002", "higher triage emergency patient should come second") && ok;
        ok = Expect(queue[0].emergency && queue[1].emergency, "queue registrations should remain emergency") && ok;
        ok = Expect(queue[0].status_note == "TRIAGE=1", "first queue item should preserve triage") && ok;
        ok = Expect(queue[1].status_note == "TRIAGE=2", "second queue item should preserve triage") && ok;
    }

    return ok ? 0 : 1;
}
