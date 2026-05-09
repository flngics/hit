#pragma once

#include <string>

#include "core/error_codes.h"

using namespace std;

namespace hospital::core {

struct OperationResult {
    ErrorCode code = ErrorCode::kOk;
    string message;

    bool Ok() const {
        return code == ErrorCode::kOk;
    }
};

}  // namespace hospital::core
