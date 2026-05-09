#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/linked_list.h"
#include "core/types.h"
#include "domain/entities.h"

namespace hospital::app::runtime {

std::string JoinFields(const std::vector<std::string>& fields, char delimiter = '\t');
std::vector<std::string> SplitFields(const std::string& text, char delimiter = '\t');
std::string JoinExamItems(const hospital::core::LinkedList<hospital::domain::ExamItem>& items, char delimiter = ',');

std::optional<core::TimeSlot> ParseTimeSlotToken(const std::string& token);
std::optional<int> ParseIntToken(const std::string& token);
std::optional<bool> ParseBoolToken(const std::string& token);
std::string BoolToToken(bool value);
std::string RecordTypeToText(domain::RecordType type);
std::optional<domain::RecordType> ParseRecordTypeToken(const std::string& token);

std::string RegistrationStatusToText(core::RegistrationStatus status);
std::optional<core::RegistrationStatus> ParseRegistrationStatusToken(const std::string& token);
std::string PrescriptionStatusToText(core::PrescriptionStatus status);
std::optional<core::PrescriptionStatus> ParsePrescriptionStatusToken(const std::string& token);
std::string InpatientStatusToText(core::InpatientStatus status);
std::optional<core::InpatientStatus> ParseInpatientStatusToken(const std::string& token);
std::string WardTypeToText(core::WardType type);
std::optional<core::WardType> ParseWardTypeToken(const std::string& token);
std::string BedStatusToText(core::BedStatus status);
std::optional<core::BedStatus> ParseBedStatusToken(const std::string& token);

}  // namespace hospital::app::runtime

