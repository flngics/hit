#include "app/runtime/runtime_state_internal.h"

#include <algorithm>
#include <cctype>
#include <unordered_map>
#include <vector>

#include "app/runtime/runtime_codec.h"
#include "app/runtime/runtime_lookup.h"
#include "core/time_utils.h"

namespace hospital::app::runtime::detail {

using namespace std;

bool ParseInpatientChargeToken(const string& token, domain::InpatientCharge* out) {
    if (out == nullptr) {
        return false;
    }
    const size_t p1 = token.find(':');
    if (p1 == string::npos) {
        return false;
    }
    const size_t p2 = token.find(':', p1 + 1);
    if (p2 == string::npos) {
        return false;
    }
    const size_t p3 = token.find(':', p2 + 1);

    const string id = token.substr(0, p1);
    const string amount_token = token.substr(p1 + 1, p2 - p1 - 1);
    const string settled_token = p3 == string::npos
        ? token.substr(p2 + 1)
        : token.substr(p2 + 1, p3 - p2 - 1);
    const string created_at = p3 == string::npos ? "" : token.substr(p3 + 1);

    const auto amount = ParseIntToken(amount_token);
    const auto settled = ParseBoolToken(settled_token);
    if (!amount.has_value() || !settled.has_value()) {
        return false;
    }

    out->id = id;
    out->amount = amount.value();
    out->settled = settled.value();
    out->created_at = created_at;
    return true;
}

bool ParseExamItemToken(const string& token, domain::ExamItem* out) {
    if (out == nullptr) {
        return false;
    }
    const size_t separator = token.rfind(':');
    if (separator == string::npos) {
        return false;
    }
    const auto fee = ParseIntToken(token.substr(separator + 1));
    if (!fee.has_value()) {
        return false;
    }
    out->name = token.substr(0, separator);
    out->fee_cents = fee.value();
    return !out->name.empty();
}

bool ParseInpatientPaymentToken(const string& token,
                                string* id,
                                int* amount,
                                string* paid_at,
                                string* operator_id,
                                int* balance_after) {
    if (id == nullptr || amount == nullptr || paid_at == nullptr || operator_id == nullptr || balance_after == nullptr) {
        return false;
    }

    const size_t p1 = token.find(':');
    if (p1 == string::npos) {
        return false;
    }
    const size_t p2 = token.find(':', p1 + 1);
    if (p2 == string::npos) {
        return false;
    }
    const size_t p_last = token.rfind(':');
    if (p_last == string::npos || p_last <= p2) {
        return false;
    }
    const size_t p_prev = token.rfind(':', p_last - 1);
    if (p_prev == string::npos || p_prev <= p2) {
        return false;
    }

    const string id_token = token.substr(0, p1);
    const string amount_token = token.substr(p1 + 1, p2 - p1 - 1);
    const string paid_at_token = token.substr(p2 + 1, p_prev - p2 - 1);
    const string operator_token = token.substr(p_prev + 1, p_last - p_prev - 1);
    const string balance_token = token.substr(p_last + 1);

    const auto parsed_amount = ParseIntToken(amount_token);
    const auto parsed_balance = ParseIntToken(balance_token);
    if (!parsed_amount.has_value() || !parsed_balance.has_value()) {
        return false;
    }

    *id = id_token;
    *amount = parsed_amount.value();
    *paid_at = paid_at_token;
    *operator_id = operator_token;
    *balance_after = parsed_balance.value();
    return true;
}

bool ParsePrescriptionItemsToken(const string& items_token, vector<domain::PrescriptionItem>* items) {
    if (items == nullptr) {
        return false;
    }
    items->clear();
    if (items_token.empty()) {
        return true;
    }
    for (const string& token : SplitFields(items_token, ',')) {
        if (token.find('^') != string::npos) {
            const vector<string> parts = SplitFields(token, '^');
            if (parts.size() != 5) {
                return false;
            }
            const auto quantity = ParseIntToken(parts[2]);
            const auto unit_price = ParseIntToken(parts[3]);
            const auto subtotal = ParseIntToken(parts[4]);
            if (!quantity.has_value() || !unit_price.has_value() || !subtotal.has_value()) {
                return false;
            }
            domain::PrescriptionItem item;
            item.drug_id = parts[0];
            item.drug_name_snapshot = parts[1];
            item.quantity = quantity.value();
            item.unit_price_cents = unit_price.value();
            item.subtotal_cents = subtotal.value();
            items->push_back(std::move(item));
            continue;
        }

        const vector<string> parts = SplitFields(token, ':');
        if (parts.size() != 2) {
            return false;
        }
        const auto quantity = ParseIntToken(parts[1]);
        if (!quantity.has_value()) {
            return false;
        }
        domain::PrescriptionItem item;
        item.drug_id = parts[0];
        item.quantity = quantity.value();
        items->push_back(std::move(item));
    }
    return true;
}

int ResolveDrugUnitPrice(const RuntimeState& state, const string& drug_id) {
    const auto it = state.drug_prices.find(drug_id);
    return it == state.drug_prices.end() ? 1000 : it->second;
}

int CalculatePrescriptionAmount(const RuntimeState& state, const domain::Prescription& prescription) {
    if (prescription.total_amount_cents > 0) {
        return prescription.total_amount_cents;
    }
    int amount = 0;
    for (const auto& item : prescription.items) {
        if (item.subtotal_cents > 0) {
            amount += item.subtotal_cents;
            continue;
        }
        const int unit_price = item.unit_price_cents > 0 ? item.unit_price_cents : ResolveDrugUnitPrice(state, item.drug_id);
        amount += unit_price * item.quantity;
    }
    return amount;
}

uint64_t ExtractCounterByPrefix(const string& id, const string& prefix) {
    if (id.rfind(prefix, 0) != 0) {
        return 0;
    }
    string suffix = id.substr(prefix.size());
    if (!suffix.empty() && suffix.front() == '-') {
        suffix.erase(suffix.begin());
    }
    if (suffix.empty()) {
        return 0;
    }
    for (char ch : suffix) {
        if (!isdigit(static_cast<unsigned char>(ch))) {
            return 0;
        }
    }
    try {
        return static_cast<uint64_t>(stoull(suffix));
    } catch (...) {
        return 0;
    }
}

void ReseedGeneratorFromCurrentData(RuntimeState* state) {
    if (state == nullptr) {
        return;
    }
    uint64_t p_max = 0;
    for (const auto& patient : state->patients) {
        p_max = max(p_max, ExtractCounterByPrefix(patient.id, "P"));
    }
    uint64_t cons_max = 0;
    for (const auto& consultation : state->consultations) {
        cons_max = max(cons_max, ExtractCounterByPrefix(consultation.id, "CONS"));
    }
    uint64_t rx_max = 0;
    for (const auto& prescription : state->prescriptions) {
        rx_max = max(rx_max, ExtractCounterByPrefix(prescription.id, "RX"));
    }
    uint64_t exam_max = 0;
    for (const auto& exam : state->exams) {
        exam_max = max(exam_max, ExtractCounterByPrefix(exam.id, "EXAM"));
    }
    uint64_t ip_max = 0;
    for (const auto& inpatient : state->inpatients) {
        ip_max = max(ip_max, ExtractCounterByPrefix(inpatient.id, "IP"));
    }
    uint64_t stock_in_max = 0;
    for (const auto& record : state->stock_ins) {
        stock_in_max = max(stock_in_max, ExtractCounterByPrefix(record.id, "SIN"));
    }
    uint64_t drug_return_max = 0;
    for (const auto& record : state->drug_returns) {
        drug_return_max = max(drug_return_max, ExtractCounterByPrefix(record.id, "DRET"));
    }
    state->id_generator.Seed("P", p_max);
    state->id_generator.Seed("CONS", cons_max);
    state->id_generator.Seed("RX", rx_max);
    state->id_generator.Seed("EXAM", exam_max);
    state->id_generator.Seed("IP", ip_max);
    state->id_generator.Seed("SIN", stock_in_max);
    state->id_generator.Seed("DRET", drug_return_max);
}

domain::Patient* FindPatientById(RuntimeState* state, const string& patient_id) {
    if (state == nullptr) {
        return nullptr;
    }
    return state->patients.FindIf([&](const domain::Patient& patient) {
        return patient.id == patient_id;
    });
}

const domain::Patient* FindPatientByCardOrId(const RuntimeState& state, const string& patient_key) {
    return state.patients.FindIf([&](const domain::Patient& patient) {
        return patient.id == patient_key || patient.id_card == patient_key;
    });
}

void AppendMedicalRecord(domain::Patient* patient, domain::MedicalRecordRef record) {
    if (patient == nullptr) {
        return;
    }
    patient->medical_records.push_back(std::move(record));
}

namespace {

int RecordTypeSortKey(domain::RecordType type) {
    switch (type) {
        case domain::RecordType::kRegistration: return 0;
        case domain::RecordType::kConsultation: return 1;
        case domain::RecordType::kExam: return 2;
        case domain::RecordType::kPrescription: return 3;
        case domain::RecordType::kInpatient: return 4;
    }
    return 9;
}

string NormalizeTimelineTimestamp(const string& timestamp) {
    if (timestamp.empty()) {
        return "9999-12-31 23:59:59";
    }
    if (const auto normalized = core::NormalizeToSecondTimestamp(timestamp); normalized.has_value()) {
        return normalized.value();
    }
    return timestamp;
}

string BuildRegistrationSummary(const domain::Registration& registration) {
    string summary = registration.department + " / " + registration.doctor_id + " / " +
                     to_string(registration.slot_start_hour) + ":00-" + to_string(registration.slot_end_hour) + ":00";
    if (!registration.status_note.empty()) {
        summary += " / " + registration.status_note;
    }
    return summary;
}

string BuildConsultationSummary(const domain::Consultation& consultation) {
    string summary = "主诉：" + consultation.chief_complaint + "；诊断：" + consultation.diagnosis;
    if (!consultation.status_note.empty()) {
        summary += "; " + consultation.status_note;
    }
    return summary;
}

string BuildExamSummary(const domain::ExamRecord& exam) {
    string names;
    bool first = true;
    for (const auto& item : exam.items) {
        if (!first) {
            names += ", ";
        }
        names += item.name;
        first = false;
    }
    string summary = names + ", 总费用 " + core::FormatCentsAsYuan(exam.total_fee_cents);
    if (!exam.status_note.empty()) {
        summary += ", " + exam.status_note;
    }
    return summary;
}

string BuildPrescriptionSummary(const RuntimeState& state, const domain::Prescription& prescription) {
    string names;
    bool first = true;
    for (const auto& item : prescription.items) {
        if (!first) {
            names += ", ";
        }
        names += item.drug_name_snapshot.empty() ? item.drug_id : item.drug_name_snapshot;
        first = false;
    }
    return names + ", 总费用 " + core::FormatCentsAsYuan(CalculatePrescriptionAmount(state, prescription));
}

string BuildInpatientSummary(const RuntimeState& state, const domain::InpatientRecord& record) {
    const auto* bed = FindById(state.beds, record.bed_id);
    string bed_label = record.bed_id;
    if (bed != nullptr) {
        bed_label = app::runtime::WardTypeToText(bed->type) + " " + bed->id;
    }
    string summary = bed_label + ", deposit " + core::FormatCentsAsYuan(record.deposit_cents);
    if (!record.status_note.empty()) {
        summary += ", " + record.status_note;
    }
    return summary;
}

}  // 匿名命名空间

void RefreshPatientMedicalRecordIndexes(RuntimeState* state) {
    if (state == nullptr) {
        return;
    }
    for (auto& patient : state->patients) {
        patient.medical_records.clear();
    }

    unordered_map<string, vector<domain::MedicalRecordRef>> grouped_records;
    const auto append_record = [&](const string& patient_id, domain::MedicalRecordRef record) {
        if (patient_id.empty()) {
            return;
        }
        grouped_records[patient_id].push_back(std::move(record));
    };

    for (const auto& registration : state->registrations) {
        if (registration.status == core::RegistrationStatus::kCancelled ||
            registration.status == core::RegistrationStatus::kStopped) {
            continue;
        }
        append_record(registration.patient_id,
                      {domain::RecordType::kRegistration,
                       registration.id,
                       registration.created_at,
                       BuildRegistrationSummary(registration)});
    }

    for (const auto& consultation : state->consultations) {
        if (!consultation.active && consultation.status_note.empty()) {
            continue;
        }
        const auto* registration = FindById(state->registrations, consultation.registration_id);
        const string patient_id = consultation.patient_id.empty() && registration != nullptr
            ? registration->patient_id
            : consultation.patient_id;
        const string created_at = consultation.created_at.empty() && registration != nullptr
            ? registration->created_at
            : consultation.created_at;
        append_record(patient_id,
                      {domain::RecordType::kConsultation,
                       consultation.id,
                       created_at,
                       BuildConsultationSummary(consultation)});
    }

    for (const auto& exam : state->exams) {
        if (!exam.active && exam.status_note.empty()) {
            continue;
        }
        append_record(exam.patient_id,
                      {domain::RecordType::kExam,
                       exam.id,
                       exam.created_at,
                       BuildExamSummary(exam)});
    }

    for (const auto& prescription : state->prescriptions) {
        if (!prescription.active) {
            continue;
        }
        const auto* consultation = FindById(state->consultations, prescription.consultation_id);
        if (consultation == nullptr) {
            continue;
        }
        const auto* registration = FindById(state->registrations, consultation->registration_id);
        const string patient_id = consultation->patient_id.empty() && registration != nullptr
            ? registration->patient_id
            : consultation->patient_id;
        append_record(patient_id,
                      {domain::RecordType::kPrescription,
                       prescription.id,
                       prescription.created_at,
                       BuildPrescriptionSummary(*state, prescription)});
    }

    for (const auto& record : state->inpatients) {
        if (record.patient_id.empty()) {
            continue;
        }
        append_record(record.patient_id,
                      {domain::RecordType::kInpatient,
                       record.id,
                       record.admitted_at,
                       BuildInpatientSummary(*state, record)});
    }

    for (auto& patient : state->patients) {
        auto found = grouped_records.find(patient.id);
        if (found == grouped_records.end()) {
            continue;
        }
        auto& records = found->second;
        stable_sort(records.begin(), records.end(), [](const domain::MedicalRecordRef& left, const domain::MedicalRecordRef& right) {
            const string left_key = NormalizeTimelineTimestamp(left.created_at);
            const string right_key = NormalizeTimelineTimestamp(right.created_at);
            if (left_key != right_key) {
                return left_key < right_key;
            }
            const int left_type = RecordTypeSortKey(left.type);
            const int right_type = RecordTypeSortKey(right.type);
            if (left_type != right_type) {
                return left_type < right_type;
            }
            return left.record_id < right.record_id;
        });
        for (auto& record : records) {
            AppendMedicalRecord(&patient, std::move(record));
        }
    }
}

}  // namespace hospital::app::runtime::detail
