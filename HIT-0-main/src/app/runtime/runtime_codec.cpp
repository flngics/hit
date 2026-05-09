#include "app/runtime/runtime_codec.h"

#include <sstream>

using namespace std;

namespace hospital::app::runtime {

string JoinFields(const vector<string>& fields, char delimiter) {
    ostringstream oss;
    for (size_t i = 0; i < fields.size(); ++i) {
        if (i > 0) {
            oss << delimiter;
        }
        oss << fields[i];
    }
    return oss.str();
}

string JoinExamItems(const core::LinkedList<domain::ExamItem>& items, char delimiter) {
    vector<string> tokens;
    for (const auto& item : items) {
        tokens.push_back(item.name + ":" + to_string(item.fee_cents));
    }
    return JoinFields(tokens, delimiter);
}

vector<string> SplitFields(const string& text, char delimiter) {
    vector<string> parts;
    string part;
    istringstream iss(text);
    while (getline(iss, part, delimiter)) {
        parts.push_back(part);
    }
    // 保留空文本和末尾空字段
    // 避免文件解析出现歧义
    if (text.empty()) {
        parts.push_back("");
    } else if (text.back() == delimiter) {
        parts.push_back("");
    }
    return parts;
}

optional<core::TimeSlot> ParseTimeSlotToken(const string& token) {
    if (token == "MORNING") return core::TimeSlot::kMorning;
    if (token == "AFTERNOON") return core::TimeSlot::kAfternoon;
    return nullopt;
}

optional<int> ParseIntToken(const string& token) {
    try {
        size_t consumed = 0;
        const int value = stoi(token, &consumed);
        if (consumed != token.size()) {
            return nullopt;
        }
        return value;
    } catch (...) {
        return nullopt;
    }
}

optional<bool> ParseBoolToken(const string& token) {
    if (token == "1" || token == "true" || token == "TRUE") return true;
    if (token == "0" || token == "false" || token == "FALSE") return false;
    return nullopt;
}

string BoolToToken(bool value) {
    return value ? "1" : "0";
}

string RecordTypeToText(domain::RecordType type) {
    switch (type) {
        case domain::RecordType::kRegistration: return "REGISTRATION";
        case domain::RecordType::kConsultation: return "CONSULTATION";
        case domain::RecordType::kExam: return "EXAM";
        case domain::RecordType::kPrescription: return "PRESCRIPTION";
        case domain::RecordType::kInpatient: return "INPATIENT";
    }
    return "UNKNOWN";
}

optional<domain::RecordType> ParseRecordTypeToken(const string& token) {
    if (token == "REGISTRATION") return domain::RecordType::kRegistration;
    if (token == "CONSULTATION") return domain::RecordType::kConsultation;
    if (token == "EXAM") return domain::RecordType::kExam;
    if (token == "PRESCRIPTION") return domain::RecordType::kPrescription;
    if (token == "INPATIENT") return domain::RecordType::kInpatient;
    return nullopt;
}

string RegistrationStatusToText(core::RegistrationStatus status) {
    switch (status) {
        case core::RegistrationStatus::kQueued: return "QUEUED";
        case core::RegistrationStatus::kInConsultation: return "IN_CONSULTATION";
        case core::RegistrationStatus::kCompleted: return "COMPLETED";
        case core::RegistrationStatus::kCancelled: return "CANCELLED";
        case core::RegistrationStatus::kStopped: return "STOPPED";
        case core::RegistrationStatus::kVoided: return "VOIDED";
        case core::RegistrationStatus::kDeleted: return "DELETED";
    }
    return "UNKNOWN";
}

optional<core::RegistrationStatus> ParseRegistrationStatusToken(const string& token) {
    if (token == "QUEUED") return core::RegistrationStatus::kQueued;
    if (token == "IN_CONSULTATION") return core::RegistrationStatus::kInConsultation;
    if (token == "COMPLETED") return core::RegistrationStatus::kCompleted;
    if (token == "CANCELLED") return core::RegistrationStatus::kCancelled;
    if (token == "STOPPED") return core::RegistrationStatus::kStopped;
    if (token == "VOIDED") return core::RegistrationStatus::kVoided;
    if (token == "DELETED") return core::RegistrationStatus::kDeleted;
    return nullopt;
}

string PrescriptionStatusToText(core::PrescriptionStatus status) {
    switch (status) {
        case core::PrescriptionStatus::kPendingDispense: return "PENDING";
        case core::PrescriptionStatus::kDispensed: return "DISPENSED";
        case core::PrescriptionStatus::kReturned: return "RETURNED";
        case core::PrescriptionStatus::kRolledBack: return "ROLLED_BACK";
    }
    return "UNKNOWN";
}

optional<core::PrescriptionStatus> ParsePrescriptionStatusToken(const string& token) {
    if (token == "PENDING" || token == "PENDING_DISPENSE") return core::PrescriptionStatus::kPendingDispense;
    if (token == "DISPENSED") return core::PrescriptionStatus::kDispensed;
    if (token == "RETURNED") return core::PrescriptionStatus::kReturned;
    if (token == "ROLLED_BACK") return core::PrescriptionStatus::kRolledBack;
    return nullopt;
}

string InpatientStatusToText(core::InpatientStatus status) {
    switch (status) {
        case core::InpatientStatus::kAdmitted: return "ADMITTED";
        case core::InpatientStatus::kPendingDischarge: return "PENDING_DISCHARGE";
        case core::InpatientStatus::kDischarged: return "DISCHARGED";
        case core::InpatientStatus::kVoided: return "VOIDED";
        case core::InpatientStatus::kDeleted: return "DELETED";
    }
    return "UNKNOWN";
}

optional<core::InpatientStatus> ParseInpatientStatusToken(const string& token) {
    if (token == "ADMITTED") return core::InpatientStatus::kAdmitted;
    if (token == "PENDING_DISCHARGE") return core::InpatientStatus::kPendingDischarge;
    if (token == "DISCHARGED") return core::InpatientStatus::kDischarged;
    if (token == "VOIDED") return core::InpatientStatus::kVoided;
    if (token == "DELETED") return core::InpatientStatus::kDeleted;
    return nullopt;
}

string WardTypeToText(core::WardType type) {
    switch (type) {
        case core::WardType::kGeneral: return "GENERAL";
        case core::WardType::kSingle: return "SINGLE";
        case core::WardType::kIcu: return "ICU";
    }
    return "UNKNOWN";
}

optional<core::WardType> ParseWardTypeToken(const string& token) {
    if (token == "GENERAL") return core::WardType::kGeneral;
    if (token == "SINGLE") return core::WardType::kSingle;
    if (token == "ICU") return core::WardType::kIcu;
    return nullopt;
}

string BedStatusToText(core::BedStatus status) {
    switch (status) {
        case core::BedStatus::kAvailable: return "AVAILABLE";
        case core::BedStatus::kOccupied: return "OCCUPIED";
        case core::BedStatus::kMaintenance: return "MAINTENANCE";
        case core::BedStatus::kCleaning: return "CLEANING";
    }
    return "UNKNOWN";
}

optional<core::BedStatus> ParseBedStatusToken(const string& token) {
    if (token == "AVAILABLE") return core::BedStatus::kAvailable;
    if (token == "OCCUPIED") return core::BedStatus::kOccupied;
    if (token == "MAINTENANCE") return core::BedStatus::kMaintenance;
    if (token == "CLEANING") return core::BedStatus::kCleaning;
    return nullopt;
}

}  // namespace hospital::app::runtime

