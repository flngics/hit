#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/operation_result.h"
#include "domain/entities.h"

using namespace std;

namespace hospital::modules::auth {

class AuthService {
public:
    explicit AuthService(vector<domain::Account>* accounts);

    core::OperationResult Login(const string& account_id, const string& password);
    core::OperationResult EnterPatientPortal() const;
    core::OperationResult RegisterPatientAccount(const string& patient_id,
                                                 const string& patient_name,
                                                 const string& initial_password);
    bool HasAccount(const string& account_id) const;
    void Logout();
    vector<pair<int, string>> BuildMainMenu() const;
    optional<domain::Account> CurrentAccount() const;

private:
    vector<domain::Account>* accounts_;
    optional<domain::Account> current_;
};

}  // namespace hospital::modules::auth
