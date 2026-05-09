#pragma once

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "app/runtime/audit_logger.h"
#include "core/clock.h"
#include "core/id_generator.h"
#include "core/linked_list.h"
#include "core/operation_result.h"
#include "core/types.h"
#include "domain/entities.h"
#include "modules/consultation/consultation_service.h"
#include "modules/inpatient/inpatient_service.h"
#include "modules/inventory/inventory_service.h"
#include "modules/registration/registration_service.h"
#include "persistence/seed_data_loader.h"
#include "persistence/simple_file_store.h"
#include "reports/report_service.h"

namespace hospital::app::runtime {

struct RuntimeState {
    static constexpr const char* kRuntimeDataDir = "data/runtime";
    static constexpr const char* kAuditLogPath = "data/runtime/audit_logs.txt";

    core::IdGenerator id_generator;
    core::ClockProvider clock;
    modules::registration::RegistrationService registration_service;
    modules::consultation::ConsultationService consultation_service;
    modules::inpatient::InpatientService inpatient_service;
    modules::inventory::InventoryService inventory_service;
    reports::ReportService report_service;
    persistence::SimpleFileStore file_store;
    AuditLogger audit_logger;

    core::LinkedList<domain::Patient> patients;
    core::LinkedList<domain::Doctor> doctors;
    std::vector<domain::DoctorHourScheduleSlot> doctor_schedule_slots;
    core::LinkedList<domain::Registration> registrations;
    core::LinkedList<domain::Consultation> consultations;
    core::LinkedList<domain::ExamRecord> exams;
    core::LinkedList<domain::Prescription> prescriptions;
    core::LinkedList<domain::Drug> drugs;
    core::LinkedList<domain::StockInRecord> stock_ins;
    core::LinkedList<domain::DrugReturnRecord> drug_returns;
    core::LinkedList<domain::Ward> wards;
    core::LinkedList<domain::Bed> beds;
    core::LinkedList<domain::InpatientRecord> inpatients;
    std::unordered_map<std::string, int> drug_prices;
    bool persistence_enabled = false;
    persistence::SeedLoadSummary last_seed_summary;
    std::string last_seed_error;
    persistence::FileIoSummary last_load_summary;
    persistence::FileIoSummary last_save_summary;
    std::string last_import_summary = "(no import summary recorded)";
    std::string last_load_source = "seed";

    explicit RuntimeState(bool persistence);

    void ResetToSeedData();
    std::string NextTimestamp();
    std::vector<std::string> RuntimeFileOrder() const;
    std::vector<persistence::FileRecord> BuildRuntimeRecords() const;
    core::OperationResult LoadFromRuntimeRecords(const std::vector<persistence::FileRecord>& records);
    core::OperationResult SaveRuntimeData();
    core::OperationResult LoadRuntimeData();
    core::OperationResult PersistIfEnabled();
    core::OperationResult AppendAuditLog(const domain::Account* account,
                                         const std::string& action,
                                         const std::string& object_type,
                                         const std::string& object_id,
                                         const core::OperationResult& result);
    core::OperationResult AppendAuditLog(const domain::Account* account,
                                         const std::string& action,
                                         const std::string& object_type,
                                         const std::string& object_id,
                                         bool success,
                                         const std::string& message);
    std::vector<std::string> ReadRecentAuditLogs(std::size_t max_lines) const;
};

}  // namespace hospital::app::runtime
