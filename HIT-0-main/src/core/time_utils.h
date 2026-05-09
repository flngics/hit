#pragma once

#include <optional>
#include <string>

#include "core/types.h"

namespace hospital::core {

bool IsValidDate(const std::string& date);
bool IsMinuteTimestamp(const std::string& text);
bool IsSecondTimestamp(const std::string& text);
std::optional<std::string> NormalizeToMinuteTimestamp(const std::string& raw);
std::optional<std::string> NormalizeToSecondTimestamp(const std::string& raw);
std::optional<std::string> NormalizeEventTimestamp(const std::string& raw,
                                                   const std::string& current_timestamp);
std::optional<std::string> NormalizeOptionalEventTimestamp(const std::string& raw,
                                                           const std::string& current_timestamp);
std::optional<std::string> NormalizeRangeStartTimestamp(const std::string& raw);
std::optional<std::string> NormalizeRangeEndTimestamp(const std::string& raw);
bool IsTimestampInRange(const std::string& raw_timestamp, const std::string& start, const std::string& end);
int CompareTimestamp(const std::string& lhs_raw, const std::string& rhs_raw);
std::string BuildMinuteTimestampBySequence(const std::string& date, TimeSlot slot, int sequence);
std::optional<std::string> BuildHourSlotAppointmentTimestamp(const std::string& date, int start_hour);
bool IsValidHourSlot(int start_hour, int end_hour);
std::string BuildDayStartTimestamp(const std::string& date);
std::string BuildDayEndTimestamp(const std::string& date);
std::optional<int> DaysBetweenDates(const std::string& start_date, const std::string& end_date);
int CountStayDaysByDateRange(const std::string& admitted_at, const std::string& end_time_or_date);
std::optional<int> ParseYuanToCents(const std::string& text);
std::string FormatCentsAsYuan(int cents);
bool IsValidMoneyYuanText(const std::string& text);
std::string BuildCurrentSecondTimestamp();

}  // namespace hospital::core
