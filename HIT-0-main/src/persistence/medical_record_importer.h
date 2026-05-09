#pragma once

#include <string>
#include <vector>

#include "app/runtime/runtime_state.h"

namespace hospital::persistence {

struct MedicalRecordImportWarning {
    int line_number = 0;
    std::string message;
};

struct MedicalRecordImportSummary {
    int total_lines = 0;
    int imported_count = 0;
    int skipped_count = 0;
    int warning_count = 0;
    std::vector<MedicalRecordImportWarning> warnings;
};

core::OperationResult ImportMedicalRecordsFromFile(const std::string& path,
                                                   app::runtime::RuntimeState* state,
                                                   MedicalRecordImportSummary* summary);

std::string FormatMedicalRecordImportSummary(const MedicalRecordImportSummary& summary);

}  // namespace hospital::persistence
