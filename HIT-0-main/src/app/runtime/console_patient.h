#pragma once

#include <iosfwd>
#include <string>
#include <vector>

#include "app/runtime/runtime_state.h"
#include "core/linked_list.h"
#include "core/types.h"
#include "domain/entities.h"
#include "modules/auth/auth_service.h"

namespace hospital::app::runtime {

std::vector<domain::Account> BuildSeedAccounts();
void EnsurePatientAccounts(std::vector<domain::Account>* accounts, const core::LinkedList<domain::Patient>& patients);
void EnsureDoctorAccounts(std::vector<domain::Account>* accounts, const core::LinkedList<domain::Doctor>& doctors);
void ApplyAccountPasswordFile(std::vector<domain::Account>* accounts);
bool RunPatientPortalEntry(RuntimeState& state,
                           modules::auth::AuthService& auth_service,
                           std::istream& in,
                           std::ostream& out,
                           const std::string& current_date,
                           core::TimeSlot current_slot);
bool RunPatientViewMenu(RuntimeState& s,
                        std::istream& in,
                        std::ostream& out,
                        const domain::Account& account,
                        const std::string& view_key);

}  // namespace hospital::app::runtime

