#pragma once

#include <functional>
#include <string>
#include <vector>

#include "core/linked_list.h"
#include "core/id_generator.h"
#include "core/operation_result.h"
#include "domain/entities.h"
#include "reports/report_contracts.h"

using namespace std;

namespace hospital::modules::inpatient {

struct AdmitRequest {
    string consultation_id;
    string patient_id;
    string department_code;
    core::WardType ward_type = core::WardType::kGeneral;
    string preferred_bed_id;
    string expected_discharge_date;
    int deposit_cents = 0;
    string admit_timestamp;
};

class InpatientService {
public:
    using TimestampProvider = std::function<std::string()>;

    explicit InpatientService(core::IdGenerator* id_generator);
    void SetCurrentDate(const string& current_date);
    void SetConsultations(const core::LinkedList<domain::Consultation>* consultations);
    void SetTimestampProvider(TimestampProvider provider);

    core::OperationResult Admit(const AdmitRequest& request,
                                const core::LinkedList<domain::Ward>& wards,
                                core::LinkedList<domain::Bed>* beds,
                                core::LinkedList<domain::InpatientRecord>* records) const;
    core::OperationResult Admit(const string& patient_id,
                                int deposit,
                                const string& requested_ward,
                                const string& admit_timestamp,
                                core::LinkedList<domain::Bed>* beds,
                                core::LinkedList<domain::InpatientRecord>* records) const;
    core::OperationResult AddCharge(const string& inpatient_id, int amount, core::LinkedList<domain::InpatientRecord>* records) const;
    core::OperationResult TopUpDeposit(const string& inpatient_id, int amount, const string& operator_id,
                                       core::LinkedList<domain::InpatientRecord>* records) const;
    core::OperationResult SettlePendingCharges(const string& inpatient_id,
                                               const core::LinkedList<domain::Ward>& wards,
                                               core::LinkedList<domain::InpatientRecord>* records) const;
    core::OperationResult SettlePendingCharges(const string& inpatient_id, core::LinkedList<domain::InpatientRecord>* records) const;
    core::OperationResult Discharge(const string& inpatient_id,
                                    const string& discharge_timestamp,
                                    const core::LinkedList<domain::Ward>& wards,
                                    core::LinkedList<domain::InpatientRecord>* records,
                                    core::LinkedList<domain::Bed>* beds) const;
    core::OperationResult Discharge(const string& inpatient_id,
                                    const core::LinkedList<domain::Ward>& wards,
                                    core::LinkedList<domain::InpatientRecord>* records,
                                    core::LinkedList<domain::Bed>* beds) const;
    core::OperationResult Discharge(const string& inpatient_id,
                                    const string& discharge_timestamp,
                                    core::LinkedList<domain::InpatientRecord>* records,
                                    core::LinkedList<domain::Bed>* beds) const;
    core::OperationResult Discharge(const string& inpatient_id,
                                    core::LinkedList<domain::InpatientRecord>* records,
                                    core::LinkedList<domain::Bed>* beds) const;
    vector<reports::DebtAlertRow> BuildDebtAlerts(const core::LinkedList<domain::InpatientRecord>& records) const;
    vector<reports::BedUtilizationRow> BuildBedUtilizationReport(const core::LinkedList<domain::Ward>& wards,
                                                                 const core::LinkedList<domain::Bed>& beds) const;
    reports::InpatientSummary BuildSummary(const string& inpatient_id,
                                           const core::LinkedList<domain::Ward>& wards,
                                           const core::LinkedList<domain::InpatientRecord>& records) const;
    reports::InpatientSummary BuildSummary(const string& inpatient_id, const core::LinkedList<domain::InpatientRecord>& records) const;
    reports::InpatientSummary BuildSummary(const string& inpatient_id,
                                           const core::LinkedList<domain::Ward>& wards,
                                           core::LinkedList<domain::InpatientRecord>* records) const;
    reports::InpatientSummary BuildSummary(const string& inpatient_id, core::LinkedList<domain::InpatientRecord>* records) const;
    reports::DischargeStatement BuildDischargeStatement(const string& inpatient_id,
                                                        const core::LinkedList<domain::Ward>& wards,
                                                        const core::LinkedList<domain::InpatientRecord>& records) const;
    reports::DischargeStatement BuildDischargeStatement(const string& inpatient_id,
                                                        const core::LinkedList<domain::InpatientRecord>& records) const;

private:
    string NowSecond() const;
    core::OperationResult AdmitInternal(const AdmitRequest& request,
                                        const core::LinkedList<domain::Ward>& wards,
                                        core::LinkedList<domain::Bed>* beds,
                                        core::LinkedList<domain::InpatientRecord>* records,
                                        bool validate_consultation) const;

    core::IdGenerator* id_generator_;
    const core::LinkedList<domain::Consultation>* consultations_ = nullptr;
    TimestampProvider timestamp_provider_;
};

}  // namespace hospital::modules::inpatient
