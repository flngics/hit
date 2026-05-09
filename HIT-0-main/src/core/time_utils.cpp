#include "core/time_utils.h"

#include <climits>
#include <chrono>
#include <cctype>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <vector>

using namespace std;

namespace hospital::core {

namespace {

// 以下为时间解析辅助函数
// 统一时间字符串格式，方便后续比较和持久化
bool IsFixedDigits(const string& text, size_t begin, size_t len) {
    if (begin + len > text.size()) {
        return false;
    }
    for (size_t i = begin; i < begin + len; ++i) {
        if (!isdigit(static_cast<unsigned char>(text[i]))) {
            return false;
        }
    }
    return true;
}

bool IsLeapYear(int year) {
    if (year % 400 == 0) return true;
    if (year % 100 == 0) return false;
    return year % 4 == 0;
}

vector<string> SplitBySpace(const string& text) {
    vector<string> parts;
    istringstream iss(text);
    string token;
    while (iss >> token) {
        parts.push_back(token);
    }
    return parts;
}

bool IsValidHourMinuteSecond(int hour, int minute, int second) {
    return hour >= 0 && hour <= 23 && minute >= 0 && minute <= 59 && second >= 0 && second <= 59;
}

string TrimText(const string& raw) {
    size_t begin = 0;
    while (begin < raw.size() && isspace(static_cast<unsigned char>(raw[begin])) != 0) {
        ++begin;
    }
    size_t end = raw.size();
    while (end > begin && isspace(static_cast<unsigned char>(raw[end - 1])) != 0) {
        --end;
    }
    return raw.substr(begin, end - begin);
}

bool IsAllDigits(const string& text) {
    if (text.empty()) {
        return false;
    }
    for (char ch : text) {
        if (!isdigit(static_cast<unsigned char>(ch))) {
            return false;
        }
    }
    return true;
}

bool ParseDateToTm(const string& date, tm* out_tm) {
    if (out_tm == nullptr || !IsValidDate(date)) {
        return false;
    }

    tm parsed{};
    parsed.tm_year = stoi(date.substr(0, 4)) - 1900;
    parsed.tm_mon = stoi(date.substr(5, 2)) - 1;
    parsed.tm_mday = stoi(date.substr(8, 2));
    parsed.tm_hour = 0;
    parsed.tm_min = 0;
    parsed.tm_sec = 0;
    parsed.tm_isdst = -1;
    *out_tm = parsed;
    return true;
}

string BuildFormattedSecondTimestamp(const string& date, int hour, int minute, int second) {
    ostringstream oss;
    oss << date << " "
        << setw(2) << setfill('0') << hour
        << ":"
        << setw(2) << setfill('0') << minute
        << ":"
        << setw(2) << setfill('0') << second;
    return oss.str();
}

optional<string> NormalizeLegacySlotTimestamp(const string& raw) {
    // 兼容旧挂号时间格式
    // 避免旧数据在新时间模型下失效
    const auto parts = SplitBySpace(raw);
    if (parts.size() < 2 || parts[0].size() != 10 || !IsValidDate(parts[0])) {
        return nullopt;
    }
    if (parts[1] != "MORNING" && parts[1] != "AFTERNOON") {
        return nullopt;
    }

    const int hour = parts[1] == "MORNING" ? 8 : 14;
    int minute = 0;
    if (parts.size() >= 3 && !parts[2].empty() && parts[2][0] == '#') {
        try {
            const int serial = stoi(parts[2].substr(1));
            minute = serial > 0 ? (serial - 1) % 60 : 0;
        } catch (...) {
            minute = 0;
        }
    }
    return BuildFormattedSecondTimestamp(parts[0], hour, minute, 0);
}

bool ParseSecondTimestampToTm(const string& text, tm* out_tm) {
    if (out_tm == nullptr || !IsSecondTimestamp(text)) {
        return false;
    }

    tm parsed{};
    parsed.tm_year = stoi(text.substr(0, 4)) - 1900;
    parsed.tm_mon = stoi(text.substr(5, 2)) - 1;
    parsed.tm_mday = stoi(text.substr(8, 2));
    parsed.tm_hour = stoi(text.substr(11, 2));
    parsed.tm_min = stoi(text.substr(14, 2));
    parsed.tm_sec = stoi(text.substr(17, 2));
    parsed.tm_isdst = -1;
    *out_tm = parsed;
    return true;
}

string FormatTmAsSecondTimestamp(const tm& value) {
    ostringstream oss;
    oss << setw(4) << setfill('0') << value.tm_year + 1900
        << "-"
        << setw(2) << setfill('0') << value.tm_mon + 1
        << "-"
        << setw(2) << setfill('0') << value.tm_mday
        << " "
        << setw(2) << setfill('0') << value.tm_hour
        << ":"
        << setw(2) << setfill('0') << value.tm_min
        << ":"
        << setw(2) << setfill('0') << value.tm_sec;
    return oss.str();
}

}  // 匿名命名空间

bool IsValidDate(const string& date) {
    if (date.size() != 10 || date[4] != '-' || date[7] != '-') {
        return false;
    }
    if (!IsFixedDigits(date, 0, 4) || !IsFixedDigits(date, 5, 2) || !IsFixedDigits(date, 8, 2)) {
        return false;
    }

    const int year = stoi(date.substr(0, 4));
    const int month = stoi(date.substr(5, 2));
    const int day = stoi(date.substr(8, 2));
    if (year < 1900 || month < 1 || month > 12 || day < 1) {
        return false;
    }

    int month_days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month == 2 && IsLeapYear(year)) {
        month_days[1] = 29;
    }
    return day <= month_days[month - 1];
}

bool IsMinuteTimestamp(const string& text) {
    if (text.size() != 16 || text[4] != '-' || text[7] != '-' || text[10] != ' ' || text[13] != ':') {
        return false;
    }
    if (!IsFixedDigits(text, 0, 4) || !IsFixedDigits(text, 5, 2) || !IsFixedDigits(text, 8, 2) ||
        !IsFixedDigits(text, 11, 2) || !IsFixedDigits(text, 14, 2)) {
        return false;
    }
    if (!IsValidDate(text.substr(0, 10))) {
        return false;
    }
    const int hour = stoi(text.substr(11, 2));
    const int minute = stoi(text.substr(14, 2));
    return hour >= 0 && hour <= 23 && minute >= 0 && minute <= 59;
}

bool IsSecondTimestamp(const string& text) {
    if (text.size() != 19 || text[4] != '-' || text[7] != '-' || text[10] != ' ' || text[13] != ':' || text[16] != ':') {
        return false;
    }
    if (!IsFixedDigits(text, 0, 4) || !IsFixedDigits(text, 5, 2) || !IsFixedDigits(text, 8, 2) ||
        !IsFixedDigits(text, 11, 2) || !IsFixedDigits(text, 14, 2) || !IsFixedDigits(text, 17, 2)) {
        return false;
    }
    if (!IsValidDate(text.substr(0, 10))) {
        return false;
    }
    const int hour = stoi(text.substr(11, 2));
    const int minute = stoi(text.substr(14, 2));
    const int second = stoi(text.substr(17, 2));
    return IsValidHourMinuteSecond(hour, minute, second);
}

optional<string> NormalizeToMinuteTimestamp(const string& raw) {
    if (raw.empty()) {
        return nullopt;
    }
    if (IsMinuteTimestamp(raw)) {
        return raw;
    }
    if (IsSecondTimestamp(raw)) {
        return raw.substr(0, 16);
    }
    if (raw.size() == 10 && IsValidDate(raw)) {
        return raw + " 00:00";
    }
    if (const auto normalized = NormalizeLegacySlotTimestamp(raw); normalized.has_value()) {
        return normalized.value().substr(0, 16);
    }
    return nullopt;
}

optional<string> NormalizeToSecondTimestamp(const string& raw) {
    if (raw.empty()) {
        return nullopt;
    }
    if (IsSecondTimestamp(raw)) {
        return raw;
    }
    if (IsMinuteTimestamp(raw)) {
        return raw + ":00";
    }
    if (raw.size() == 10 && IsValidDate(raw)) {
        return raw + " 00:00:00";
    }
    return NormalizeLegacySlotTimestamp(raw);
}

optional<string> NormalizeEventTimestamp(const string& raw, const string& current_timestamp) {
    if (raw.empty()) {
        return nullopt;
    }
    if (IsSecondTimestamp(raw)) {
        return raw;
    }
    if (IsMinuteTimestamp(raw)) {
        return raw + ":00";
    }
    if (!IsValidDate(raw)) {
        return nullopt;
    }

    const auto normalized_current = NormalizeToSecondTimestamp(current_timestamp);
    if (!normalized_current.has_value()) {
        return nullopt;
    }
    // 如果只给日期
    // 则沿用当前系统的时分秒
    return raw + normalized_current->substr(10);
}

optional<string> NormalizeOptionalEventTimestamp(const string& raw, const string& current_timestamp) {
    if (raw.empty()) {
        return NormalizeToSecondTimestamp(current_timestamp);
    }
    return NormalizeEventTimestamp(raw, current_timestamp);
}

optional<string> NormalizeRangeStartTimestamp(const string& raw) {
    if (raw.empty()) {
        return nullopt;
    }
    if (IsSecondTimestamp(raw)) {
        return raw;
    }
    if (IsMinuteTimestamp(raw)) {
        return raw + ":00";
    }
    if (raw.size() == 10 && IsValidDate(raw)) {
        return raw + " 00:00:00";
    }
    return NormalizeLegacySlotTimestamp(raw);
}

optional<string> NormalizeRangeEndTimestamp(const string& raw) {
    if (raw.empty()) {
        return nullopt;
    }
    if (IsSecondTimestamp(raw)) {
        return raw;
    }
    if (IsMinuteTimestamp(raw)) {
        return raw + ":59";
    }
    if (raw.size() == 10 && IsValidDate(raw)) {
        return raw + " 23:59:59";
    }
    return NormalizeLegacySlotTimestamp(raw);
}

bool IsTimestampInRange(const string& raw_timestamp, const string& start, const string& end) {
    const auto normalized = NormalizeToSecondTimestamp(raw_timestamp);
    if (!normalized.has_value()) {
        return false;
    }
    if (!start.empty()) {
        const auto normalized_start = NormalizeRangeStartTimestamp(start);
        if (!normalized_start.has_value() || normalized.value() < normalized_start.value()) {
            return false;
        }
    }
    if (!end.empty()) {
        const auto normalized_end = NormalizeRangeEndTimestamp(end);
        if (!normalized_end.has_value() || normalized.value() > normalized_end.value()) {
            return false;
        }
    }
    return true;
}

int CompareTimestamp(const string& lhs_raw, const string& rhs_raw) {
    // 优先比较规范化后的秒级时间
    // 如果无法解析，再回退到原字符串比较
    const auto lhs = NormalizeToSecondTimestamp(lhs_raw);
    const auto rhs = NormalizeToSecondTimestamp(rhs_raw);
    if (lhs.has_value() && rhs.has_value()) {
        if (lhs.value() < rhs.value()) return -1;
        if (lhs.value() > rhs.value()) return 1;
        return 0;
    }
    if (lhs.has_value() && !rhs.has_value()) {
        return -1;
    }
    if (!lhs.has_value() && rhs.has_value()) {
        return 1;
    }
    if (lhs_raw < rhs_raw) return -1;
    if (lhs_raw > rhs_raw) return 1;
    return 0;
}

string BuildMinuteTimestampBySequence(const string& date, TimeSlot slot, int sequence) {
    const string normalized_date = IsValidDate(date) ? date : "1970-01-01";
    const int base_hour = slot == TimeSlot::kMorning ? 8 : 14;
    const int index = sequence > 0 ? sequence - 1 : 0;
    const int hour = (base_hour + (index / 60)) % 24;
    const int minute = index % 60;
    ostringstream oss;
    oss << normalized_date << " "
        << setw(2) << setfill('0') << hour
        << ":"
        << setw(2) << setfill('0') << minute;
    return oss.str();
}

optional<string> BuildHourSlotAppointmentTimestamp(const string& date, int start_hour) {
    if (!IsValidDate(date) || start_hour < 0 || start_hour > 23) {
        return nullopt;
    }
    return BuildFormattedSecondTimestamp(date, start_hour, 0, 0);
}

bool IsValidHourSlot(int start_hour, int end_hour) {
    return start_hour >= 0 && end_hour <= 24 && end_hour == start_hour + 1;
}

string BuildDayStartTimestamp(const string& date) {
    return BuildFormattedSecondTimestamp(IsValidDate(date) ? date : "1970-01-01", 8, 0, 0);
}

string BuildDayEndTimestamp(const string& date) {
    return BuildFormattedSecondTimestamp(IsValidDate(date) ? date : "1970-01-01", 18, 0, 0);
}

optional<int> DaysBetweenDates(const string& start_date, const string& end_date) {
    tm start_tm{};
    tm end_tm{};
    if (!ParseDateToTm(start_date, &start_tm) || !ParseDateToTm(end_date, &end_tm)) {
        return nullopt;
    }

    const time_t start_time = mktime(&start_tm);
    const time_t end_time = mktime(&end_tm);
    if (start_time == static_cast<time_t>(-1) || end_time == static_cast<time_t>(-1)) {
        return nullopt;
    }

    return static_cast<int>((end_time - start_time) / 86400);
}

int CountStayDaysByDateRange(const string& admitted_at, const string& end_time_or_date) {
    const auto normalized_start = NormalizeToSecondTimestamp(admitted_at);
    const auto normalized_end = NormalizeToSecondTimestamp(end_time_or_date);
    if (!normalized_start.has_value() || !normalized_end.has_value()) {
        return 1;
    }

    const auto diff = DaysBetweenDates(normalized_start->substr(0, 10), normalized_end->substr(0, 10));
    if (!diff.has_value()) {
        return 1;
    }
    return diff.value() <= 0 ? 1 : diff.value();
}

optional<int> ParseYuanToCents(const string& raw_text) {
    const string text = TrimText(raw_text);
    if (text.empty()) {
        return nullopt;
    }
    if (text[0] == '-') {
        return nullopt;
    }

    const size_t first_dot = text.find('.');
    const bool has_dot = first_dot != string::npos;
    if (has_dot && text.find('.', first_dot + 1) != string::npos) {
        return nullopt;
    }

    string yuan_part = text;
    string decimal_part;
    if (has_dot) {
        if (first_dot == 0 || first_dot + 1 >= text.size()) {
            return nullopt;
        }
        yuan_part = text.substr(0, first_dot);
        decimal_part = text.substr(first_dot + 1);
    }

    if (!IsAllDigits(yuan_part)) {
        return nullopt;
    }
    if (!decimal_part.empty() && (decimal_part.size() > 2 || !IsAllDigits(decimal_part))) {
        return nullopt;
    }

    long long yuan = 0;
    try {
        yuan = stoll(yuan_part);
    } catch (...) {
        return nullopt;
    }

    long long fractional = 0;
    if (decimal_part.size() == 1) {
        fractional = static_cast<long long>(decimal_part[0] - '0') * 10;
    } else if (decimal_part.size() == 2) {
        fractional = static_cast<long long>(decimal_part[0] - '0') * 10 +
                     static_cast<long long>(decimal_part[1] - '0');
    }

    const long long cents = yuan * 100 + fractional;
    if (cents < 0 || cents > INT_MAX) {
        return nullopt;
    }
    return static_cast<int>(cents);
}

string FormatCentsAsYuan(int cents) {
    const long long cents_ll = static_cast<long long>(cents);
    const bool negative = cents_ll < 0;
    const long long abs_value = negative ? -cents_ll : cents_ll;
    const long long yuan = abs_value / 100;
    const long long fen = abs_value % 100;

    ostringstream oss;
    if (negative) {
        oss << '-';
    }
    oss << yuan << '.' << setw(2) << setfill('0') << fen << "元";
    return oss.str();
}

bool IsValidMoneyYuanText(const string& text) {
    return ParseYuanToCents(text).has_value();
}

string BuildCurrentSecondTimestamp() {
    // 返回本机系统当前秒级时间，供业务操作时间和审计日志使用。
    const auto now = chrono::system_clock::now();
    const time_t current_time = chrono::system_clock::to_time_t(now);
    tm local_tm{};
#ifdef _WIN32
    localtime_s(&local_tm, &current_time);
#else
    localtime_r(&current_time, &local_tm);
#endif
    return FormatTmAsSecondTimestamp(local_tm);
}

}  // namespace hospital::core
