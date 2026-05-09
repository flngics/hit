#pragma once

#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/operation_result.h"
#include "domain/entities.h"

namespace hospital::persistence {

struct SeedDepartmentRecord {
    std::string code;
    std::string name;
};

struct SeedLoadSummary {
    std::size_t loaded_patients = 0;
    std::size_t loaded_doctors = 0;
    std::size_t loaded_departments = 0;
    std::size_t loaded_drugs = 0;
    std::size_t loaded_wards = 0;
    std::size_t loaded_beds = 0;
    std::size_t loaded_doctor_schedule_slots = 0;
    std::vector<std::string> warnings;
};

struct SeedDataSet {
    std::vector<SeedDepartmentRecord> departments;
    std::vector<domain::Doctor> doctors;
    std::vector<domain::Patient> patients;
    std::vector<domain::Drug> drugs;
    std::vector<domain::Ward> wards;
    std::vector<domain::Bed> beds;
    std::vector<domain::DoctorHourScheduleSlot> doctor_schedule_slots;
    std::unordered_map<std::string, int> drug_prices;
    SeedLoadSummary summary;
};

struct SeedLoadResult {
    core::OperationResult status;
    SeedDataSet data;
};

SeedLoadResult LoadSeedData(const std::string& seed_dir = "data/seed");

}  // namespace hospital::persistence
