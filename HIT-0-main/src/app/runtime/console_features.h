#pragma once

#include <iosfwd>
#include <string>

#include "app/runtime/runtime_state.h"
#include "core/types.h"
#include "domain/entities.h"

namespace hospital::app::runtime {

bool RunRegistrationMenu(RuntimeState& s,
                         std::istream& in,
                         std::ostream& out,
                         const domain::Account& account,
                         const std::string& current_date,
                         core::TimeSlot current_slot);
bool RunConsultationMenu(RuntimeState& s,
                         std::istream& in,
                         std::ostream& out,
                         const domain::Account& account,
                         const std::string& current_date,
                         core::TimeSlot current_slot);
bool RunInventoryMenu(RuntimeState& s,
                      std::istream& in,
                      std::ostream& out,
                      const domain::Account& account,
                      const std::string& current_date,
                      core::TimeSlot current_slot);
bool RunInpatientMenu(RuntimeState& s,
                      std::istream& in,
                      std::ostream& out,
                      const domain::Account& account,
                      const std::string& current_date,
                      core::TimeSlot current_slot);
bool RunReportsMenu(RuntimeState& s,
                    std::istream& in,
                    std::ostream& out,
                    const domain::Account& account);
bool RunDataIoMenu(RuntimeState& s,
                   std::istream& in,
                   std::ostream& out,
                   const domain::Account& account,
                   const std::string& current_date,
                   core::TimeSlot current_slot);

}  // namespace hospital::app::runtime
