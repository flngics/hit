#pragma once

#include <string>

using namespace std;

namespace hospital::core {

enum class Role {
    kAdmin,
    kDoctor,
    kNurse,
    kPatient
};

enum class TimeSlot {
    kMorning,
    kAfternoon
};

enum class RegistrationStatus {
    kQueued,
    kInConsultation,
    kCompleted,
    kCancelled,
    kStopped,
    kVoided,
    kDeleted
};

enum class PrescriptionStatus {
    kPendingDispense,
    kDispensed,
    kReturned,
    kRolledBack
};

enum class InpatientStatus {
    kAdmitted,
    kPendingDischarge,
    kDischarged,
    kVoided,
    kDeleted
};

enum class WardType {
    kGeneral,
    kSingle,
    kIcu
};

enum class BedStatus {
    kAvailable,
    kOccupied,
    kMaintenance,
    kCleaning
};

inline string ToString(Role role) {
    switch (role) {
        case Role::kAdmin:
            return "ADMIN";
        case Role::kDoctor:
            return "DOCTOR";
        case Role::kNurse:
            return "NURSE";
        case Role::kPatient:
            return "PATIENT";
    }
    return "UNKNOWN";
}

inline string ToString(TimeSlot slot) {
    return slot == TimeSlot::kMorning ? "MORNING" : "AFTERNOON";
}

}  // namespace hospital::core
