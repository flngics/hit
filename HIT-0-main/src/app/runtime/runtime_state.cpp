#include "app/runtime/runtime_state.h"

#include <algorithm>
#include <unordered_set>
#include <utility>

#include "app/runtime/runtime_state_internal.h"
#include "persistence/seed_data_loader.h"

namespace hospital::app::runtime {

using namespace std;

namespace {

constexpr const char* kSeedDataDir = "data/seed";

vector<string> BuildRequiredSeedFiles(const RuntimeState& state) {
    vector<string> required = state.RuntimeFileOrder();
    required.push_back("departments.txt");
    required.push_back("doctor_schedule_slots.txt");
    sort(required.begin(), required.end());
    required.erase(unique(required.begin(), required.end()), required.end());
    return required;
}

bool EnsureRequiredSeedFilesPresent(RuntimeState* state) {
    if (state == nullptr) {
        return false;
    }
    const vector<string> required = BuildRequiredSeedFiles(*state);
    persistence::SimpleFileStore seed_store(kSeedDataDir);
    persistence::FileIoSummary summary;
    const auto records = seed_store.LoadAll(required, &summary);
    if (summary.missing_files == 0 && records.size() == required.size()) {
        return true;
    }

    unordered_set<string> loaded_names;
    for (const auto& file_summary : summary.files) {
        loaded_names.insert(file_summary.file_name);
    }
    vector<string> missing;
    for (const auto& file_name : required) {
        if (loaded_names.count(file_name) == 0) {
            missing.push_back(file_name);
        }
    }

    state->last_seed_summary = {};
    state->last_seed_summary.warnings.push_back("required seed files missing");
    string message = "required seed files missing:";
    for (const auto& file_name : missing) {
        message += " " + file_name;
    }
    state->last_seed_error = message;
    return false;
}

void PopulateRuntimeSeedSummary(RuntimeState* state) {
    if (state == nullptr) {
        return;
    }
    persistence::SeedLoadSummary summary;
    summary.loaded_patients = state->patients.Size();
    summary.loaded_doctors = state->doctors.Size();
    summary.loaded_drugs = state->drugs.Size();
    summary.loaded_wards = state->wards.Size();
    summary.loaded_beds = state->beds.Size();
    summary.loaded_doctor_schedule_slots = state->doctor_schedule_slots.size();
    unordered_set<string> departments;
    for (const auto& doctor : state->doctors) {
        if (!doctor.department.empty()) {
            departments.insert(doctor.department);
        }
    }
    for (const auto& ward : state->wards) {
        if (!ward.department_code.empty()) {
            departments.insert(ward.department_code);
        }
    }
    summary.loaded_departments = departments.size();
    state->last_seed_summary = move(summary);
}

bool TryLoadRuntimeStyleSeedData(RuntimeState* state) {
    if (state == nullptr) {
        return false;
    }
    persistence::SimpleFileStore seed_store(kSeedDataDir);
    persistence::FileIoSummary seed_runtime_summary;
    const auto records = seed_store.LoadAll(state->RuntimeFileOrder(), &seed_runtime_summary);
    if (records.empty() || seed_runtime_summary.missing_files > 0) {
        return false;
    }
    const auto load_result = state->LoadFromRuntimeRecords(records);
    if (!load_result.Ok()) {
        return false;
    }
    state->last_load_summary = seed_runtime_summary;
    state->last_load_source = "seed";
    PopulateRuntimeSeedSummary(state);
    state->last_seed_error.clear();
    return true;
}

bool LoadDoctorSchedulesFromSeed(RuntimeState* state) {
    if (state == nullptr) {
        return false;
    }
    const auto seed_result = persistence::LoadSeedData(kSeedDataDir);
    if (!seed_result.status.Ok()) {
        state->last_seed_summary = {};
        state->last_seed_summary.warnings.push_back(seed_result.status.message);
        state->last_seed_error = seed_result.status.message;
        return false;
    }
    state->doctor_schedule_slots = seed_result.data.doctor_schedule_slots;
    if (state->last_seed_summary.loaded_doctor_schedule_slots == 0) {
        state->last_seed_summary.loaded_doctor_schedule_slots = state->doctor_schedule_slots.size();
    }
    state->last_seed_error.clear();
    return true;
}

}  // 匿名命名空间

RuntimeState::RuntimeState(bool persistence)
    : registration_service(&id_generator),
      consultation_service(&id_generator),
      inpatient_service(&id_generator),
      inventory_service(&id_generator),
      file_store(kRuntimeDataDir),
      audit_logger(kAuditLogPath),
      persistence_enabled(persistence) {
    registration_service.SetTimestampProvider([this]() { return this->clock.NowSecond(); });
    consultation_service.SetTimestampProvider([this]() { return this->clock.NowSecond(); });
    inpatient_service.SetTimestampProvider([this]() { return this->clock.NowSecond(); });
    inventory_service.SetTimestampProvider([this]() { return this->clock.NowSecond(); });
    inpatient_service.SetConsultations(&consultations);
    ResetToSeedData();
    if (!last_seed_error.empty()) {
        return;
    }
    if (!persistence_enabled) {
        return;
    }
    const auto load_result = LoadRuntimeData();
    if (!load_result.Ok()) {
        ResetToSeedData();
        SaveRuntimeData();
    }
}

void RuntimeState::ResetToSeedData() {
    inpatient_service.SetConsultations(&consultations);
    id_generator = core::IdGenerator();
    patients.clear();
    doctors.clear();
    doctor_schedule_slots.clear();
    registrations.clear();
    consultations.clear();
    exams.clear();
    prescriptions.clear();
    drugs.clear();
    stock_ins.clear();
    drug_returns.clear();
    wards.clear();
    beds.clear();
    inpatients.clear();
    last_load_summary = {};
    last_save_summary = {};
    last_seed_summary = {};
    last_seed_error.clear();
    last_import_summary = "(no import summary recorded)";
    last_load_source = "seed";

    drug_prices.clear();
    if (!EnsureRequiredSeedFilesPresent(this)) {
        return;
    }
    if (TryLoadRuntimeStyleSeedData(this)) {
        if (!LoadDoctorSchedulesFromSeed(this)) {
            return;
        }
    } else {
        const auto seed_result = persistence::LoadSeedData(kSeedDataDir);
        if (seed_result.status.Ok()) {
            patients.assign(seed_result.data.patients.begin(), seed_result.data.patients.end());
            doctors.assign(seed_result.data.doctors.begin(), seed_result.data.doctors.end());
            drugs.assign(seed_result.data.drugs.begin(), seed_result.data.drugs.end());
            wards.assign(seed_result.data.wards.begin(), seed_result.data.wards.end());
            beds.assign(seed_result.data.beds.begin(), seed_result.data.beds.end());
            doctor_schedule_slots = seed_result.data.doctor_schedule_slots;
            drug_prices = seed_result.data.drug_prices;
            last_seed_summary = seed_result.data.summary;
            last_seed_error.clear();
        } else {
            last_seed_summary = {};
            last_seed_summary.warnings.push_back(seed_result.status.message);
            last_seed_error = seed_result.status.message;
        }
    }

    registration_service.ClearDoctorSchedules();
    for (const auto& slot : doctor_schedule_slots) {
        registration_service.SetDoctorHourSchedule(slot.doctor_id,
                                                   slot.department_code,
                                                   slot.date,
                                                   slot.start_hour,
                                                   slot.end_hour,
                                                   slot.capacity,
                                                   slot.active);
    }
    const string today = clock.Today();
    registration_service.SetCurrentDate(today);
    inpatient_service.SetCurrentDate(today);
    detail::ReseedGeneratorFromCurrentData(this);
    detail::RefreshPatientMedicalRecordIndexes(this);
}

string RuntimeState::NextTimestamp() {
    return clock.NowSecond();
}

}  // namespace hospital::app::runtime
