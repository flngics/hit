#include "app/runtime/runtime_state.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "app/runtime/runtime_codec.h"
#include "app/runtime/runtime_state_internal.h"
#include "core/time_utils.h"

namespace hospital::app::runtime {

using namespace std;

namespace {

// 以下为运行态持久化辅助函数
// 先在内存中完成编解码和校验，再整体替换运行态
string NormalizeStoredTimestamp(const string& raw) {
    if (raw.empty()) {
        return "";
    }
    if (const auto normalized = core::NormalizeToSecondTimestamp(raw); normalized.has_value()) {
        return normalized.value();
    }
    return raw;
}

int DeriveLegacySlotStartHour(core::TimeSlot slot) {
    return slot == core::TimeSlot::kMorning ? 8 : 14;
}

string ResolveDrugStoredName(const vector<domain::Drug>& drugs, const string& drug_id) {
    const auto it = find_if(drugs.begin(), drugs.end(), [&](const domain::Drug& drug) {
        return drug.id == drug_id;
    });
    if (it == drugs.end()) {
        return drug_id;
    }
    if (!it->generic_name.empty()) {
        return it->generic_name;
    }
    if (!it->name.empty()) {
        return it->name;
    }
    return it->trade_name;
}

string Trim(string text) {
    while (!text.empty() && isspace(static_cast<unsigned char>(text.back())) != 0) {
        text.pop_back();
    }
    size_t begin = 0;
    while (begin < text.size() && isspace(static_cast<unsigned char>(text[begin])) != 0) {
        ++begin;
    }
    return text.substr(begin);
}

vector<string> ParseDepartmentListToken(string token) {
    const auto replace_all = [&](const string& from, const string& to) {
        size_t pos = 0;
        while ((pos = token.find(from, pos)) != string::npos) {
            token.replace(pos, from.size(), to);
            pos += to.size();
        }
    };
    replace_all("，", ";");
    replace_all("；", ";");
    for (char& ch : token) {
        if (ch == ',' || ch == ';') {
            ch = ';';
        }
    }
    vector<string> result;
    unordered_set<string> seen;
    for (const string& part : SplitFields(token, ';')) {
        const string trimmed = Trim(part);
        if (trimmed.empty()) {
            continue;
        }
        if (seen.insert(trimmed).second) {
            result.push_back(trimmed);
        }
    }
    return result;
}

string DepartmentListToken(const domain::Drug& drug) {
    vector<string> unique_departments;
    unordered_set<string> seen;
    for (const string& department : drug.departments) {
        const string trimmed = Trim(department);
        if (trimmed.empty()) {
            continue;
        }
        if (seen.insert(trimmed).second) {
            unique_departments.push_back(trimmed);
        }
    }
    return JoinFields(unique_departments, ';');
}

}  // 匿名命名空间

vector<string> RuntimeState::RuntimeFileOrder() const {
    return {"patients.txt",
            "doctors.txt",
            "registrations.txt",
            "consultations.txt",
            "exams.txt",
            "prescriptions.txt",
            "drugs.txt",
            "stock_ins.txt",
            "drug_returns.txt",
            "wards.txt",
            "beds.txt",
            "inpatients.txt"};
}

vector<persistence::FileRecord> RuntimeState::BuildRuntimeRecords() const {
    vector<persistence::FileRecord> records;

    // 运行态文件保持一文件一类记录
    // 方便联测断言和直接查看
    vector<string> patient_lines = {"id|name|id_card|phone|active"};
    for (const auto& patient : patients) {
        patient_lines.push_back(JoinFields({patient.id, patient.name, patient.id_card, patient.phone, BoolToToken(patient.active)}, '|'));
    }
    records.push_back({"patients.txt", patient_lines});

    vector<string> doctor_lines = {"id|name|department|title|schedule"};
    for (const auto& doctor : doctors) {
        doctor_lines.push_back(JoinFields({doctor.id, doctor.name, doctor.department, doctor.title, doctor.schedule}, '|'));
    }
    records.push_back({"doctors.txt", doctor_lines});

    vector<string> registration_lines = {"id|patient_id|doctor_id|date|slot|slot_start_hour|slot_end_hour|emergency|status|department|created_at|registered_at|source_registration_id|status_note|active"};
    for (const auto& registration : registrations) {
        registration_lines.push_back(JoinFields({registration.id,
                                                 registration.patient_id,
                                                 registration.doctor_id,
                                                 registration.date,
                                                 core::ToString(registration.slot),
                                                 to_string(registration.slot_start_hour),
                                                 to_string(registration.slot_end_hour),
                                                 BoolToToken(registration.emergency),
                                                 RegistrationStatusToText(registration.status),
                                                 registration.department,
                                                 registration.created_at,
                                                 registration.registered_at,
                                                 registration.source_registration_id,
                                                 registration.status_note,
                                                 BoolToToken(registration.active)},
                                                '|'));
    }
    records.push_back({"registrations.txt", registration_lines});

    vector<string> consultation_lines = {"id|registration_id|patient_id|doctor_id|created_at|chief_complaint|diagnosis|advice|exam_items|prescription_id|source_consultation_id|status_note|active"};
    for (const auto& consultation : consultations) {
        consultation_lines.push_back(JoinFields({consultation.id,
                                                 consultation.registration_id,
                                                 consultation.patient_id,
                                                 consultation.doctor_id,
                                                 consultation.created_at,
                                                 consultation.chief_complaint,
                                                 consultation.diagnosis,
                                                 consultation.advice,
                                                 JoinFields(consultation.exam_items, ','),
                                                 consultation.prescription_id,
                                                 consultation.source_consultation_id,
                                                 consultation.status_note,
                                                 BoolToToken(consultation.active)},
                                                '|'));
    }
    records.push_back({"consultations.txt", consultation_lines});

    vector<string> exam_lines = {"id|consultation_id|patient_id|doctor_id|created_at|items|total_fee_cents|status_note|active"};
    for (const auto& exam : exams) {
        exam_lines.push_back(JoinFields({exam.id,
                                         exam.consultation_id,
                                         exam.patient_id,
                                         exam.doctor_id,
                                         exam.created_at,
                                         JoinExamItems(exam.items),
                                         to_string(exam.total_fee_cents),
                                         exam.status_note,
                                         BoolToToken(exam.active)},
                                        '|'));
    }
    records.push_back({"exams.txt", exam_lines});

    vector<string> prescription_lines = {"id|consultation_id|status|items|created_at|dispensed_at|rolled_back_at|total_amount_cents|source_prescription_id|active"};
    for (const auto& prescription : prescriptions) {
        vector<string> item_tokens;
        for (const auto& item : prescription.items) {
            item_tokens.push_back(JoinFields({item.drug_id,
                                              item.drug_name_snapshot,
                                              to_string(item.quantity),
                                              to_string(item.unit_price_cents),
                                              to_string(item.subtotal_cents)},
                                             '^'));
        }
        prescription_lines.push_back(JoinFields({prescription.id,
                                                 prescription.consultation_id,
                                                 PrescriptionStatusToText(prescription.status),
                                                 JoinFields(item_tokens, ','),
                                                 prescription.created_at,
                                                 prescription.dispensed_at,
                                                 prescription.rolled_back_at,
                                                 to_string(prescription.total_amount_cents),
                                                 prescription.source_prescription_id,
                                                 BoolToToken(prescription.active)},
                                                '|'));
    }
    records.push_back({"prescriptions.txt", prescription_lines});

    vector<string> drug_lines = {"id|generic_name|trade_name|aliases|pinyin|specification|unit|unit_price_cents|stock|low_stock_threshold|departments|active"};
    for (const auto& drug : drugs) {
        const int unit_price = detail::ResolveDrugUnitPrice(*this, drug.id);
        drug_lines.push_back(JoinFields({drug.id,
                                         drug.generic_name,
                                         drug.trade_name,
                                         JoinFields(drug.aliases, ';'),
                                         drug.pinyin,
                                         "",
                                         "",
                                         to_string(unit_price),
                                         to_string(drug.stock),
                                         to_string(drug.low_stock_threshold),
                                         DepartmentListToken(drug),
                                         "1"},
                                        '|'));
    }
    records.push_back({"drugs.txt", drug_lines});

    vector<string> stock_in_lines = {"id|drug_id|quantity|supplier|created_at|operator_id"};
    for (const auto& record : stock_ins) {
        stock_in_lines.push_back(JoinFields({record.id, record.drug_id, to_string(record.quantity), record.supplier, record.created_at, record.operator_id}, '|'));
    }
    records.push_back({"stock_ins.txt", stock_in_lines});

    vector<string> drug_return_lines = {"id|prescription_id|patient_id|reason|returned_at|operator_id"};
    for (const auto& record : drug_returns) {
        drug_return_lines.push_back(JoinFields({record.id, record.prescription_id, record.patient_id, record.reason, record.returned_at, record.operator_id}, '|'));
    }
    records.push_back({"drug_returns.txt", drug_return_lines});

    vector<string> ward_lines = {"id|type|department|daily_rate_cents"};
    for (const auto& ward : wards) {
        ward_lines.push_back(JoinFields({ward.id, WardTypeToText(ward.type), ward.department_code, to_string(ward.daily_rate_cents)}, '|'));
    }
    records.push_back({"wards.txt", ward_lines});

    vector<string> bed_lines = {"id|ward_id|type|status|current_patient_id"};
    for (const auto& bed : beds) {
        bed_lines.push_back(JoinFields({bed.id, bed.ward_id, WardTypeToText(bed.type), BedStatusToText(bed.status), bed.current_patient_id}, '|'));
    }
    records.push_back({"beds.txt", bed_lines});

    vector<string> inpatient_lines = {"id|consultation_id|patient_id|ward_id|bed_id|deposit_cents|settled_amount_cents|status|charges|admitted_at|expected_discharge_date|last_settlement_at|actual_discharge_at|payments|source_inpatient_id|status_note|active"};
    for (const auto& record : inpatients) {
        vector<string> charge_tokens;
        for (const auto& charge : record.charges) {
            charge_tokens.push_back(JoinFields({charge.id, to_string(charge.amount), BoolToToken(charge.settled), charge.created_at}, ':'));
        }
        vector<string> payment_tokens;
        for (const auto& payment : record.payments) {
            payment_tokens.push_back(JoinFields({payment.id,
                                                 to_string(payment.amount),
                                                 payment.paid_at,
                                                 payment.operator_id,
                                                 to_string(payment.balance_after)},
                                                ':'));
        }
        inpatient_lines.push_back(JoinFields({record.id,
                                              record.consultation_id,
                                              record.patient_id,
                                              record.ward_id,
                                              record.bed_id,
                                              to_string(record.deposit_cents),
                                              to_string(record.settled_amount_cents),
                                              InpatientStatusToText(record.status),
                                              JoinFields(charge_tokens, ','),
                                              record.admitted_at,
                                              record.expected_discharge_date,
                                              record.last_settlement_at,
                                              record.actual_discharge_at,
                                              JoinFields(payment_tokens, ','),
                                              record.source_inpatient_id,
                                              record.status_note,
                                              BoolToToken(record.active)},
                                             '|'));
    }
    records.push_back({"inpatients.txt", inpatient_lines});

    return records;
}

core::OperationResult RuntimeState::LoadFromRuntimeRecords(const vector<persistence::FileRecord>& records) {
    static constexpr size_t kMaxRuntimeFileLines = 1000000U;
    unordered_map<string, const persistence::FileRecord*> record_map;
    record_map.reserve(records.size());
    for (const auto& record : records) {
        if (record.lines.size() > kMaxRuntimeFileLines) {
            return {core::ErrorCode::kParseFailure, "runtime file too large: " + record.file_name};
        }
        record_map[record.file_name] = &record;
    }

    vector<domain::Drug> new_drugs;
    vector<domain::Ward> new_wards;
    vector<domain::Bed> new_beds;
    vector<domain::Patient> new_patients;
    vector<domain::Doctor> new_doctors;
    vector<domain::Registration> new_registrations;
    vector<domain::Consultation> new_consultations;
    vector<domain::ExamRecord> new_exams;
    vector<domain::Prescription> new_prescriptions;
    vector<domain::StockInRecord> new_stock_ins;
    vector<domain::DrugReturnRecord> new_drug_returns;
    vector<domain::InpatientRecord> new_inpatients;
    unordered_map<string, int> new_drug_prices;

    auto find_record = [&](const string& file_name) -> const persistence::FileRecord* {
        const auto it = record_map.find(file_name);
        if (it == record_map.end()) {
            return nullptr;
        }
        return it->second;
    };

    // 先解析到临时容器
    // 全部成功后再回填到 RuntimeState
    if (const auto* record = find_record("patients.txt"); record != nullptr) {
        for (size_t i = 1; i < record->lines.size(); ++i) {
            const string& line = record->lines[i];
            if (line.empty()) {
                continue;
            }
            const auto parts = SplitFields(line, '|');
            if (parts.size() != 5) return {core::ErrorCode::kParseFailure, "patients runtime parse failed"};
            const auto active = ParseBoolToken(parts[4]);
            if (!active.has_value()) return {core::ErrorCode::kParseFailure, "patients active parse failed"};
            new_patients.push_back({parts[0], parts[1], parts[2], parts[3], active.value()});
        }
    }

    if (const auto* record = find_record("doctors.txt"); record != nullptr) {
        for (size_t i = 1; i < record->lines.size(); ++i) {
            const string& line = record->lines[i];
            if (line.empty()) {
                continue;
            }
            const auto parts = SplitFields(line, '|');
            if (parts.size() != 5) return {core::ErrorCode::kParseFailure, "doctors runtime parse failed"};
            domain::Doctor doctor;
            doctor.id = parts[0];
            doctor.name = parts[1];
            doctor.department = parts[2];
            doctor.title = parts[3];
            doctor.schedule = parts[4];
            new_doctors.push_back(doctor);
        }
    }

    if (const auto* record = find_record("drugs.txt"); record != nullptr) {
        for (size_t i = 1; i < record->lines.size(); ++i) {
            const string& line = record->lines[i];
            if (line.empty()) {
                continue;
            }
            const auto parts = SplitFields(line, '|');
            if (parts.size() != 12) return {core::ErrorCode::kParseFailure, "drugs runtime parse failed"};
            const auto unit_price = ParseIntToken(parts[7]);
            const auto stock = ParseIntToken(parts[8]);
            const auto threshold = ParseIntToken(parts[9]);
            if (!unit_price.has_value() || !stock.has_value() || !threshold.has_value()) {
                return {core::ErrorCode::kParseFailure, "drugs runtime state parse failed"};
            }
            domain::Drug drug;
            drug.id = parts[0];
            drug.generic_name = parts[1];
            drug.trade_name = parts[2];
            if (!parts[3].empty()) {
                drug.aliases = SplitFields(parts[3], ';');
            }
            drug.pinyin = parts[4];
            drug.departments = ParseDepartmentListToken(parts[10]);
            drug.name = parts[1].empty() ? parts[2] : parts[1];
            drug.stock = stock.value();
            drug.low_stock_threshold = threshold.value();
            new_drugs.push_back(drug);
            new_drug_prices[drug.id] = unit_price.value();
        }
    }

    if (const auto* record = find_record("stock_ins.txt"); record != nullptr) {
        for (size_t i = 1; i < record->lines.size(); ++i) {
            const string& line = record->lines[i];
            if (line.empty()) {
                continue;
            }
            const auto parts = SplitFields(line, '|');
            if (parts.size() != 6) return {core::ErrorCode::kParseFailure, "stock in runtime parse failed"};
            const auto quantity = ParseIntToken(parts[2]);
            if (!quantity.has_value()) return {core::ErrorCode::kParseFailure, "stock in quantity parse failed"};
            domain::StockInRecord record;
            record.id = parts[0];
            record.drug_id = parts[1];
            record.quantity = quantity.value();
            record.supplier = parts[3];
            record.created_at = NormalizeStoredTimestamp(parts[4]);
            record.operator_id = parts[5];
            new_stock_ins.push_back(record);
        }
    }

    if (const auto* record = find_record("wards.txt"); record != nullptr) {
        for (size_t i = 1; i < record->lines.size(); ++i) {
            const string& line = record->lines[i];
            if (line.empty()) {
                continue;
            }
            const auto parts = SplitFields(line, '|');
            if (parts.size() != 4) return {core::ErrorCode::kParseFailure, "wards runtime parse failed"};
            const auto ward_type = ParseWardTypeToken(parts[1]);
            const auto daily_rate = ParseIntToken(parts[3]);
            if (!ward_type.has_value() || !daily_rate.has_value()) {
                return {core::ErrorCode::kParseFailure, "wards runtime state parse failed"};
            }
            domain::Ward ward;
            ward.id = parts[0];
            ward.type = ward_type.value();
            ward.department_code = parts[2];
            ward.daily_rate_cents = daily_rate.value();
            new_wards.push_back(ward);
        }
    }

    if (const auto* record = find_record("beds.txt"); record != nullptr) {
        for (size_t i = 1; i < record->lines.size(); ++i) {
            const string& line = record->lines[i];
            if (line.empty()) {
                continue;
            }
            const auto parts = SplitFields(line, '|');
            if (parts.size() != 5) return {core::ErrorCode::kParseFailure, "beds runtime parse failed"};
            const auto ward_type = ParseWardTypeToken(parts[2]);
            const auto status = ParseBedStatusToken(parts[3]);
            if (!ward_type.has_value() || !status.has_value()) {
                return {core::ErrorCode::kParseFailure, "beds runtime state parse failed"};
            }
            domain::Bed bed;
            bed.id = parts[0];
            bed.ward_id = parts[1];
            bed.type = ward_type.value();
            bed.status = status.value();
            bed.current_patient_id = parts[4];
            new_beds.push_back(bed);
        }
    }

    if (const auto* record = find_record("registrations.txt"); record != nullptr) {
        for (size_t i = 1; i < record->lines.size(); ++i) {
            const string& line = record->lines[i];
            if (line.empty()) {
                continue;
            }
            const auto parts = SplitFields(line, '|');
            if (parts.size() != 12 && parts.size() != 15) return {core::ErrorCode::kParseFailure, "registrations runtime parse failed"};
            const auto slot = ParseTimeSlotToken(parts[4]);
            if (!slot.has_value()) {
                return {core::ErrorCode::kParseFailure, "registrations runtime state parse failed"};
            }
            domain::Registration registration;
            registration.id = parts[0];
            registration.patient_id = parts[1];
            registration.doctor_id = parts[2];
            registration.date = parts[3];
            registration.slot = slot.value();
            if (parts.size() == 12) {
                const auto emergency = ParseBoolToken(parts[5]);
                const auto status = ParseRegistrationStatusToken(parts[6]);
                const auto active = ParseBoolToken(parts[11]);
                if (!emergency.has_value() || !status.has_value() || !active.has_value()) {
                    return {core::ErrorCode::kParseFailure, "registrations runtime state parse failed"};
                }
                registration.slot_start_hour = DeriveLegacySlotStartHour(slot.value());
                registration.slot_end_hour = registration.slot_start_hour + 1;
                registration.emergency = emergency.value();
                registration.status = status.value();
                registration.department = parts[7];
                registration.created_at = NormalizeStoredTimestamp(parts[8]);
                registration.registered_at = registration.created_at;
                registration.source_registration_id = parts[9];
                registration.status_note = parts[10];
                registration.active = active.value();
            } else {
                const auto slot_start_hour = ParseIntToken(parts[5]);
                const auto slot_end_hour = ParseIntToken(parts[6]);
                const auto emergency = ParseBoolToken(parts[7]);
                const auto status = ParseRegistrationStatusToken(parts[8]);
                const auto active = ParseBoolToken(parts[14]);
                if (!slot_start_hour.has_value() || !slot_end_hour.has_value() ||
                    !core::IsValidHourSlot(slot_start_hour.value(), slot_end_hour.value()) ||
                    !emergency.has_value() || !status.has_value() || !active.has_value()) {
                    return {core::ErrorCode::kParseFailure, "registrations runtime state parse failed"};
                }
                registration.slot_start_hour = slot_start_hour.value();
                registration.slot_end_hour = slot_end_hour.value();
                registration.emergency = emergency.value();
                registration.status = status.value();
                registration.department = parts[9];
                registration.created_at = NormalizeStoredTimestamp(parts[10]);
                registration.registered_at = NormalizeStoredTimestamp(parts[11]);
                if (registration.registered_at.empty()) {
                    registration.registered_at = registration.created_at;
                }
                registration.source_registration_id = parts[12];
                registration.status_note = parts[13];
                registration.active = active.value();
            }
            new_registrations.push_back(registration);
        }
    }

    if (const auto* record = find_record("consultations.txt"); record != nullptr) {
        for (size_t i = 1; i < record->lines.size(); ++i) {
            const string& line = record->lines[i];
            if (line.empty()) {
                continue;
            }
            const auto parts = SplitFields(line, '|');
            if (parts.size() != 13) return {core::ErrorCode::kParseFailure, "consultations runtime parse failed"};
            const auto active = ParseBoolToken(parts[12]);
            if (!active.has_value()) return {core::ErrorCode::kParseFailure, "consultations active parse failed"};
            domain::Consultation consultation;
            consultation.id = parts[0];
            consultation.registration_id = parts[1];
            consultation.patient_id = parts[2];
            consultation.doctor_id = parts[3];
            consultation.created_at = NormalizeStoredTimestamp(parts[4]);
            consultation.chief_complaint = parts[5];
            consultation.diagnosis = parts[6];
            consultation.advice = parts[7];
            if (!parts[8].empty()) {
                consultation.exam_items = SplitFields(parts[8], ',');
            }
            consultation.prescription_id = parts[9];
            consultation.source_consultation_id = parts[10];
            consultation.status_note = parts[11];
            consultation.active = active.value();
            new_consultations.push_back(consultation);
        }
    }

    if (const auto* record = find_record("exams.txt"); record != nullptr) {
        for (size_t i = 1; i < record->lines.size(); ++i) {
            const string& line = record->lines[i];
            if (line.empty()) {
                continue;
            }
            const auto parts = SplitFields(line, '|');
            if (parts.size() != 9) return {core::ErrorCode::kParseFailure, "exams runtime parse failed"};
            const auto total_fee = ParseIntToken(parts[6]);
            const auto active = ParseBoolToken(parts[8]);
            if (!total_fee.has_value() || !active.has_value()) {
                return {core::ErrorCode::kParseFailure, "exams runtime state parse failed"};
            }
            domain::ExamRecord exam;
            exam.id = parts[0];
            exam.consultation_id = parts[1];
            exam.patient_id = parts[2];
            exam.doctor_id = parts[3];
            exam.created_at = NormalizeStoredTimestamp(parts[4]);
            if (!parts[5].empty()) {
                for (const string& token : SplitFields(parts[5], ',')) {
                    domain::ExamItem item;
                    if (!detail::ParseExamItemToken(token, &item)) {
                        return {core::ErrorCode::kParseFailure, "exam item parse failed"};
                    }
                    exam.items.push_back(item);
                }
            }
            exam.total_fee_cents = total_fee.value();
            exam.status_note = parts[7];
            exam.active = active.value();
            new_exams.push_back(exam);
        }
    }

    if (const auto* record = find_record("prescriptions.txt"); record != nullptr) {
        for (size_t i = 1; i < record->lines.size(); ++i) {
            const string& line = record->lines[i];
            if (line.empty()) {
                continue;
            }
            const auto parts = SplitFields(line, '|');
            if (parts.size() != 10) return {core::ErrorCode::kParseFailure, "prescriptions runtime parse failed"};
            const auto status = ParsePrescriptionStatusToken(parts[2]);
            const auto total_amount = ParseIntToken(parts[7]);
            const auto active = ParseBoolToken(parts[9]);
            if (!status.has_value() || !total_amount.has_value() || !active.has_value()) {
                return {core::ErrorCode::kParseFailure, "prescriptions runtime state parse failed"};
            }
            domain::Prescription prescription;
            prescription.id = parts[0];
            prescription.consultation_id = parts[1];
            prescription.status = status.value();
            if (!detail::ParsePrescriptionItemsToken(parts[3], &prescription.items)) {
                return {core::ErrorCode::kParseFailure, "prescription item parse failed"};
            }
            prescription.created_at = NormalizeStoredTimestamp(parts[4]);
            prescription.dispensed_at = NormalizeStoredTimestamp(parts[5]);
            prescription.rolled_back_at = NormalizeStoredTimestamp(parts[6]);
            prescription.total_amount_cents = total_amount.value();
            prescription.source_prescription_id = parts[8];
            prescription.active = active.value();
            new_prescriptions.push_back(prescription);
        }

        for (auto& prescription : new_prescriptions) {
            int total_amount = 0;
            for (auto& item : prescription.items) {
                if (item.drug_name_snapshot.empty()) {
                    item.drug_name_snapshot = ResolveDrugStoredName(new_drugs, item.drug_id);
                }
                if (item.unit_price_cents <= 0) {
                    const auto price_it = new_drug_prices.find(item.drug_id);
                    item.unit_price_cents = price_it == new_drug_prices.end() ? 1000 : price_it->second;
                }
                if (item.subtotal_cents <= 0) {
                    item.subtotal_cents = item.quantity * item.unit_price_cents;
                }
                total_amount += item.subtotal_cents;
            }
            if (prescription.total_amount_cents <= 0) {
                prescription.total_amount_cents = total_amount;
            }
        }
    }

    if (const auto* record = find_record("drug_returns.txt"); record != nullptr) {
        for (size_t i = 1; i < record->lines.size(); ++i) {
            const string& line = record->lines[i];
            if (line.empty()) {
                continue;
            }
            const auto parts = SplitFields(line, '|');
            if (parts.size() != 6) return {core::ErrorCode::kParseFailure, "drug return runtime parse failed"};
            domain::DrugReturnRecord record;
            record.id = parts[0];
            record.prescription_id = parts[1];
            record.patient_id = parts[2];
            record.reason = parts[3];
            record.returned_at = NormalizeStoredTimestamp(parts[4]);
            record.operator_id = parts[5];
            new_drug_returns.push_back(record);
        }
    }

    if (const auto* record = find_record("inpatients.txt"); record != nullptr) {
        for (size_t i = 1; i < record->lines.size(); ++i) {
            const string& line = record->lines[i];
            if (line.empty()) {
                continue;
            }
            const auto parts = SplitFields(line, '|');
            if (parts.size() != 17) return {core::ErrorCode::kParseFailure, "inpatients runtime parse failed"};
            const auto deposit = ParseIntToken(parts[5]);
            const auto settled_amount = ParseIntToken(parts[6]);
            const auto status = ParseInpatientStatusToken(parts[7]);
            const auto active = ParseBoolToken(parts[16]);
            if (!deposit.has_value() || !settled_amount.has_value() || !status.has_value() || !active.has_value()) {
                return {core::ErrorCode::kParseFailure, "inpatients runtime state parse failed"};
            }
            domain::InpatientRecord record;
            record.id = parts[0];
            record.consultation_id = parts[1];
            record.patient_id = parts[2];
            record.ward_id = parts[3];
            record.bed_id = parts[4];
            record.deposit_cents = deposit.value();
            record.settled_amount_cents = settled_amount.value();
            record.status = status.value();
            if (!parts[8].empty()) {
                for (const string& token : SplitFields(parts[8], ',')) {
                    domain::InpatientCharge charge;
                    if (!detail::ParseInpatientChargeToken(token, &charge)) {
                        return {core::ErrorCode::kParseFailure, "charge state parse failed"};
                    }
                    record.charges.push_back(charge);
                }
            }
            record.admitted_at = NormalizeStoredTimestamp(parts[9]);
            record.expected_discharge_date = parts[10];
            record.last_settlement_at = NormalizeStoredTimestamp(parts[11]);
            record.actual_discharge_at = NormalizeStoredTimestamp(parts[12]);
            if (!parts[13].empty()) {
                for (const string& token : SplitFields(parts[13], ',')) {
                    string payment_id;
                    int payment_amount = 0;
                    string paid_at;
                    string operator_id;
                    int payment_balance = 0;
                    if (!detail::ParseInpatientPaymentToken(token, &payment_id, &payment_amount, &paid_at, &operator_id, &payment_balance)) {
                        return {core::ErrorCode::kParseFailure, "payment state parse failed"};
                    }
                    record.payments.push_back({payment_id, payment_amount, NormalizeStoredTimestamp(paid_at), operator_id, payment_balance});
                }
            }
            record.source_inpatient_id = parts[14];
            record.status_note = parts[15];
            record.active = active.value();
            new_inpatients.push_back(record);
        }
    }

    for (auto& ward : new_wards) {
        ward.bed_ids.clear();
        for (const auto& bed : new_beds) {
            if (bed.ward_id == ward.id) {
                ward.bed_ids.push_back(bed.id);
            }
        }
    }

    patients.assign(new_patients.begin(), new_patients.end());
    doctors.assign(new_doctors.begin(), new_doctors.end());
    registrations.assign(new_registrations.begin(), new_registrations.end());
    consultations.assign(new_consultations.begin(), new_consultations.end());
    exams.assign(new_exams.begin(), new_exams.end());
    prescriptions.assign(new_prescriptions.begin(), new_prescriptions.end());
    drugs.assign(new_drugs.begin(), new_drugs.end());
    stock_ins.assign(new_stock_ins.begin(), new_stock_ins.end());
    drug_returns.assign(new_drug_returns.begin(), new_drug_returns.end());
    wards.assign(new_wards.begin(), new_wards.end());
    beds.assign(new_beds.begin(), new_beds.end());
    inpatients.assign(new_inpatients.begin(), new_inpatients.end());
    drug_prices = move(new_drug_prices);
    last_load_source = "data/runtime";
    detail::ReseedGeneratorFromCurrentData(this);
    detail::RefreshPatientMedicalRecordIndexes(this);
    return {core::ErrorCode::kOk, "runtime data loaded"};
}

core::OperationResult RuntimeState::SaveRuntimeData() {
    const auto code = file_store.SaveAll(BuildRuntimeRecords(), &last_save_summary);
    if (code != core::ErrorCode::kOk) {
        return {code, "runtime data save failed"};
    }
    return {core::ErrorCode::kOk, "runtime data saved"};
}

core::OperationResult RuntimeState::LoadRuntimeData() {
    const auto records = file_store.LoadAll(RuntimeFileOrder(), &last_load_summary);
    if (records.empty() || last_load_summary.missing_files > 0) {
        last_load_source = "seed";
        return {core::ErrorCode::kNotFound, "runtime data not found"};
    }
    return LoadFromRuntimeRecords(records);
}

core::OperationResult RuntimeState::PersistIfEnabled() {
    if (!persistence_enabled) {
        return {core::ErrorCode::kOk, "persistence skipped"};
    }
    return SaveRuntimeData();
}

}  // namespace hospital::app::runtime
