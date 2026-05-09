#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "core/operation_result.h"
#include "domain/entities.h"

namespace hospital::app::runtime {

struct AuditLogEntry {
    std::string timestamp;
    std::string account_id;
    std::string account_name;
    std::string role;
    std::string action;
    std::string object_type;
    std::string object_id;
    std::string result;
    std::string message;
};

class AuditLogger {
public:
    explicit AuditLogger(std::string file_path);

    core::OperationResult Append(const AuditLogEntry& entry) const;
    std::vector<std::string> Tail(std::size_t max_lines) const;
    const std::string& FilePath() const;

private:
    std::string file_path_;
};

AuditLogEntry BuildAuditLogEntry(const domain::Account* account,
                                 const std::string& action,
                                 const std::string& object_type,
                                 const std::string& object_id,
                                 bool success,
                                 const std::string& message);

}  // namespace hospital::app::runtime
