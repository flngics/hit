#include "app/runtime/runtime_state.h"

namespace hospital::app::runtime {

core::OperationResult RuntimeState::AppendAuditLog(const domain::Account* account,
                                                   const std::string& action,
                                                   const std::string& object_type,
                                                   const std::string& object_id,
                                                   const core::OperationResult& result) {
    return AppendAuditLog(account, action, object_type, object_id, result.Ok(), result.message);
}

core::OperationResult RuntimeState::AppendAuditLog(const domain::Account* account,
                                                   const std::string& action,
                                                   const std::string& object_type,
                                                   const std::string& object_id,
                                                   bool success,
                                                   const std::string& message) {
    const auto entry = BuildAuditLogEntry(account, action, object_type, object_id, success, message);
    return audit_logger.Append(entry);
}

std::vector<std::string> RuntimeState::ReadRecentAuditLogs(std::size_t max_lines) const {
    return audit_logger.Tail(max_lines);
}

}  // namespace hospital::app::runtime
