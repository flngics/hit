#pragma once

namespace hospital::core {

enum class ErrorCode {
    kOk = 0,
    kInvalidInput,
    kAlreadyExists,
    kNotFound,
    kPermissionDenied,
    kConflict,
    kInsufficientInventory,
    kFinalStateViolation,
    kParseFailure,
    kPersistenceFailure,
    kPersistenceReplayFailure,
    kRollbackFailure
};

}  // namespace hospital::core
