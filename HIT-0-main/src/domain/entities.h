#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/linked_list.h"
#include "core/types.h"

using namespace std;

namespace hospital::domain {

enum class RecordType {
    kRegistration,
    kConsultation,
    kExam,
    kPrescription,
    kInpatient
};

struct MedicalRecordRef {
    RecordType type = RecordType::kRegistration;
    string record_id;
    string created_at;
    string summary;
};

struct Account {
    string id;
    string name;
    core::Role role = core::Role::kPatient;
    string department;
    string password_md5;
};

struct Patient {
    string id;
    string name;
    string id_card;
    string phone;
    bool active = true;
    core::LinkedList<MedicalRecordRef> medical_records;
};

struct Doctor {
    string id;
    string name;
    string department;
    string title;
    string schedule;
};

struct Drug {
    string id;
    string name;
    int stock = 0;
    int low_stock_threshold = 0;
    string generic_name;
    string trade_name;
    vector<string> aliases;
    string pinyin;
    vector<string> departments;
};

struct Ward {
    string id;
    core::WardType type = core::WardType::kGeneral;
    string department_code;
    int daily_rate_cents = 0;
    core::LinkedList<string> bed_ids;
};

struct Bed {
    string id;
    string ward_id;
    core::WardType type = core::WardType::kGeneral;
    core::BedStatus status = core::BedStatus::kAvailable;
    string current_patient_id;
};

struct DoctorHourScheduleSlot {
    string doctor_id;
    string department_code;
    string date;
    int start_hour = 8;
    int end_hour = 9;
    int capacity = 10;
    int booked_count = 0;
    bool active = true;
};

struct Registration {
    string id;
    string patient_id;
    string doctor_id;
    string date;
    core::TimeSlot slot = core::TimeSlot::kMorning;
    int slot_start_hour = 8;
    int slot_end_hour = 9;
    bool emergency = false;
    core::RegistrationStatus status = core::RegistrationStatus::kQueued;
    string department;
    string created_at;
    string registered_at;
    string source_registration_id;
    string status_note;
    bool active = true;
};

struct Consultation {
    string id;
    string registration_id;
    string patient_id;
    string doctor_id;
    string created_at;
    string chief_complaint;
    string diagnosis;
    string advice;
    vector<string> exam_items;
    string prescription_id;
    string source_consultation_id;
    string status_note;
    bool active = true;
};

struct ExamItem {
    string name;
    int fee_cents = 0;
};

struct ExamRecord {
    string id;
    string consultation_id;
    string patient_id;
    string doctor_id;
    string created_at;
    core::LinkedList<ExamItem> items;
    int total_fee_cents = 0;
    string status_note;
    bool active = true;
};

struct PrescriptionItem {
    string drug_id;
    string drug_name_snapshot;
    int quantity = 0;
    int unit_price_cents = 0;
    int subtotal_cents = 0;
};

struct Prescription {
    string id;
    string consultation_id;
    vector<PrescriptionItem> items;
    int total_amount_cents = 0;
    core::PrescriptionStatus status = core::PrescriptionStatus::kPendingDispense;
    string created_at;
    string dispensed_at;
    string rolled_back_at;
    string source_prescription_id;
    bool active = true;
};

struct StockInRecord {
    string id;
    string drug_id;
    int quantity = 0;
    string supplier;
    string created_at;
    string operator_id;
};

struct DrugReturnRecord {
    string id;
    string prescription_id;
    string patient_id;
    string reason;
    string returned_at;
    string operator_id;
};

struct InpatientCharge {
    string id;
    int amount = 0;
    bool settled = false;
    string created_at;
};

struct DepositPayment {
    string id;
    int amount = 0;
    string paid_at;
    string operator_id;
    int balance_after = 0;
};

struct InpatientRecord {
    string id;
    string consultation_id;
    string patient_id;
    string ward_id;
    string bed_id;
    int deposit_cents = 0;
    int settled_amount_cents = 0;
    vector<InpatientCharge> charges;
    core::InpatientStatus status = core::InpatientStatus::kAdmitted;
    string admitted_at;
    string expected_discharge_date;
    string last_settlement_at;
    string actual_discharge_at;
    vector<DepositPayment> payments;
    string source_inpatient_id;
    string status_note;
    bool active = true;
};

}  // namespace hospital::domain
