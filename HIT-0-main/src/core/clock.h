#pragma once

#include <string>

#include "core/types.h"

namespace hospital::core {

class ClockProvider {
public:
    std::string NowSecond() const;
    std::string Today() const;
    TimeSlot CurrentSlot() const;
};

}  // namespace hospital::core
