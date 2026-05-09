#include "persistence/seed_data_loader.h"

#include <cctype>
#include <fstream>
#include <sstream>
#include <unordered_set>

#include "core/time_utils.h"
#include "core/types.h"

namespace hospital::persistence {

using namespace std;

namespace {

struct ParsedLine {
    int line_number = 0;
    string text;
};

string Trim(string text) {
    while (!text.empty() && (text.back() == '\r' || isspace(static_cast<unsigned char>(text.back())) != 0)) {
        text.pop_back();
    }
    size_t begin = 0;
    while (begin < text.size() && isspace(static_cast<unsigned char>(text[begin])) != 0) {
        ++begin;
    }
    return text.substr(begin);
}

string StripUtf8Bom(string text) {
    if (text.size() >= 3 &&
        static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
        return text.substr(3);
    }
    return text;
}

vector<string> Split(const string& text, char delimiter) {
    vector<string> parts;
    string part;
    istringstream input(text);
    while (getline(input, part, delimiter)) {
        parts.push_back(part);
    }
    if (text.empty()) {
        parts.push_back("");
    } else if (!text.empty() && text.back() == delimiter) {
        parts.push_back("");
    }
    return parts;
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
    for (const string& part : Split(token, ';')) {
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

void AddWarning(SeedLoadSummary* summary, const string& warning) {
    if (summary == nullptr) {
        return;
    }
    summary->warnings.push_back(warning);
}

vector<ParsedLine> ReadDataLines(const string& path, SeedLoadSummary* summary, core::OperationResult* status) {
    if (status == nullptr) {
        return {};
    }
    ifstream input(path);
    if (!input.is_open()) {
        *status = {core::ErrorCode::kPersistenceFailure, "seed 文件缺失：" + path};
        return {};
    }

    vector<ParsedLine> lines;
    string raw;
    int line_number = 0;
    bool skipped_header = false;
    while (getline(input, raw)) {
        ++line_number;
        string trimmed = Trim(StripUtf8Bom(raw));
        if (trimmed.empty()) {
            continue;
        }
        if (!skipped_header) {
            skipped_header = true;
            continue;
        }
        lines.push_back({line_number, trimmed});
    }
    if (!input.eof() && input.fail()) {
        *status = {core::ErrorCode::kPersistenceFailure, "seed 文件读取失败：" + path};
        return {};
    }
    status->code = core::ErrorCode::kOk;
    status->message = path;
    if (!skipped_header) {
        AddWarning(summary, "seed 文件表头缺失或为空：" + path);
    }
    return lines;
}

optional<int> ParseInt(const string& token) {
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

optional<core::BedStatus> ParseBedStatus(const string& token) {
    if (token == "AVAILABLE") return core::BedStatus::kAvailable;
    if (token == "OCCUPIED") return core::BedStatus::kOccupied;
    if (token == "MAINTENANCE") return core::BedStatus::kMaintenance;
    if (token == "CLEANING") return core::BedStatus::kCleaning;
    return nullopt;
}

optional<core::WardType> ParseWardType(const string& token) {
    if (token == "GENERAL") return core::WardType::kGeneral;
    if (token == "SINGLE") return core::WardType::kSingle;
    if (token == "ICU") return core::WardType::kIcu;
    return nullopt;
}

optional<bool> ParseBoolLikeToken(const string& token) {
    if (token == "1" || token == "true" || token == "TRUE") return true;
    if (token == "0" || token == "false" || token == "FALSE") return false;
    return nullopt;
}

bool ParseDepartmentsFile(const string& path, SeedDataSet* data, core::OperationResult* status) {
    if (data == nullptr || status == nullptr) {
        return false;
    }
    vector<ParsedLine> lines = ReadDataLines(path, &data->summary, status);
    if (!status->Ok()) {
        return false;
    }

    // seed 解析策略较宽松
    // 坏行只记 warning，不影响其余数据加载
    unordered_set<string> seen_codes;
    for (const ParsedLine& line : lines) {
        const vector<string> parts = Split(line.text, '|');
        if (parts.size() < 2) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " 已跳过：字段数量不匹配，应为 2 个字段");
            continue;
        }
        const string code = Trim(parts[0]);
        const string name = Trim(parts[1]);
        if (code.empty() || name.empty()) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " 已跳过：科室字段为空");
            continue;
        }
        if (seen_codes.insert(code).second) {
            data->departments.push_back({code, name});
        }
    }
    data->summary.loaded_departments = data->departments.size();
    return true;
}

bool ParseDoctorsFile(const string& path, SeedDataSet* data, core::OperationResult* status) {
    if (data == nullptr || status == nullptr) {
        return false;
    }
    vector<ParsedLine> lines = ReadDataLines(path, &data->summary, status);
    if (!status->Ok()) {
        return false;
    }

    unordered_set<string> seen_ids;
    for (const ParsedLine& line : lines) {
        const vector<string> parts = Split(line.text, '|');
        if (parts.size() < 4) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " 已跳过：字段数量不匹配，应为 4 个字段");
            continue;
        }
        domain::Doctor doctor;
        doctor.id = Trim(parts[0]);
        doctor.name = Trim(parts[1]);
        doctor.department = Trim(parts[2]);
        doctor.title = Trim(parts[3]);
        doctor.schedule.clear();
        if (doctor.id.empty() || doctor.name.empty() || doctor.department.empty()) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " 已跳过：医生字段为空");
            continue;
        }
        if (seen_ids.insert(doctor.id).second) {
            data->doctors.push_back(doctor);
        }
    }
    data->summary.loaded_doctors = data->doctors.size();
    return true;
}

bool ParsePatientsFile(const string& path, SeedDataSet* data, core::OperationResult* status) {
    if (data == nullptr || status == nullptr) {
        return false;
    }
    vector<ParsedLine> lines = ReadDataLines(path, &data->summary, status);
    if (!status->Ok()) {
        return false;
    }

    // 患者编号和身份证都必须唯一
    // 否则会出现身份歧义
    unordered_set<string> seen_ids;
    unordered_set<string> seen_id_cards;
    for (const ParsedLine& line : lines) {
        const vector<string> parts = Split(line.text, '|');
        if (parts.size() < 7) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " 已跳过：字段数量不匹配，应为 7 个字段");
            continue;
        }
        domain::Patient patient;
        patient.id = Trim(parts[0]);
        patient.name = Trim(parts[1]);
        patient.id_card = Trim(parts[4]);
        patient.phone = Trim(parts[5]);
        const string active_token = Trim(parts[6]);
        patient.active = active_token == "1" || active_token == "true" || active_token == "TRUE";
        if (patient.id.empty() || patient.name.empty() || patient.id_card.empty() || patient.phone.empty()) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " skipped: empty patient field");
            continue;
        }
        if (!seen_ids.insert(patient.id).second) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " skipped: duplicate patient id");
            continue;
        }
        if (!seen_id_cards.insert(patient.id_card).second) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " skipped: duplicate patient id_card");
            continue;
        }
        data->patients.push_back(patient);
    }
    data->summary.loaded_patients = data->patients.size();
    return true;
}

bool ParseDrugsFile(const string& path, SeedDataSet* data, core::OperationResult* status) {
    if (data == nullptr || status == nullptr) {
        return false;
    }
    vector<ParsedLine> lines = ReadDataLines(path, &data->summary, status);
    if (!status->Ok()) {
        return false;
    }

    unordered_set<string> seen_ids;
    for (const ParsedLine& line : lines) {
        const vector<string> parts = Split(line.text, '|');
        if (parts.size() < 12) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " 已跳过：字段数量不匹配，应为 12 个字段");
            continue;
        }
        const optional<int> unit_price_cents = ParseInt(Trim(parts[7]));
        const optional<int> stock = ParseInt(Trim(parts[8]));
        const optional<int> low_stock_threshold = ParseInt(Trim(parts[9]));
        if (!unit_price_cents.has_value() || !stock.has_value() || !low_stock_threshold.has_value()) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " skipped: invalid drug number field");
            continue;
        }
        const string active_token = Trim(parts[11]);
        if (!(active_token == "1" || active_token == "true" || active_token == "TRUE")) {
            continue;
        }

        domain::Drug drug;
        drug.id = Trim(parts[0]);
        drug.generic_name = Trim(parts[1]);
        drug.trade_name = Trim(parts[2]);
        drug.name = !drug.trade_name.empty() ? drug.trade_name : drug.generic_name;
        drug.aliases.clear();
        for (const string& alias : Split(Trim(parts[3]), ';')) {
            const string trimmed_alias = Trim(alias);
            if (!trimmed_alias.empty()) {
                drug.aliases.push_back(trimmed_alias);
            }
        }
        drug.pinyin = Trim(parts[4]);
        drug.departments = ParseDepartmentListToken(Trim(parts[10]));
        drug.stock = stock.value();
        drug.low_stock_threshold = low_stock_threshold.value();
        if (drug.id.empty() || drug.name.empty()) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " skipped: empty drug field");
            continue;
        }
        if (!seen_ids.insert(drug.id).second) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " skipped: duplicate drug id");
            continue;
        }
        data->drugs.push_back(drug);
        data->drug_prices[drug.id] = unit_price_cents.value();
    }
    data->summary.loaded_drugs = data->drugs.size();
    return true;
}

bool ParseWardsFile(const string& path, SeedDataSet* data, core::OperationResult* status) {
    if (data == nullptr || status == nullptr) {
        return false;
    }
    vector<ParsedLine> lines = ReadDataLines(path, &data->summary, status);
    if (!status->Ok()) {
        return false;
    }

    unordered_set<string> seen_ids;
    for (const ParsedLine& line : lines) {
        const vector<string> parts = Split(line.text, '|');
        if (parts.size() < 4) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " 已跳过：字段数量不匹配，应为 4 个字段");
            continue;
        }
        const optional<int> daily_rate_cents = ParseInt(Trim(parts[3]));
        if (!daily_rate_cents.has_value()) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " skipped: invalid ward price");
            continue;
        }
        const optional<core::WardType> ward_type = ParseWardType(Trim(parts[1]));
        if (!ward_type.has_value()) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " skipped: invalid ward type");
            continue;
        }
        domain::Ward ward;
        ward.id = Trim(parts[0]);
        ward.type = ward_type.value();
        ward.department_code = Trim(parts[2]);
        ward.daily_rate_cents = daily_rate_cents.value();
        if (ward.id.empty() || ward.department_code.empty()) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " skipped: empty ward field");
            continue;
        }
        if (seen_ids.insert(ward.id).second) {
            data->wards.push_back(ward);
        }
    }
    data->summary.loaded_wards = data->wards.size();
    return true;
}

bool ParseBedsFile(const string& path, SeedDataSet* data, core::OperationResult* status) {
    if (data == nullptr || status == nullptr) {
        return false;
    }
    vector<ParsedLine> lines = ReadDataLines(path, &data->summary, status);
    if (!status->Ok()) {
        return false;
    }

    unordered_set<string> known_ward_ids;
    for (const auto& ward : data->wards) {
        known_ward_ids.insert(ward.id);
    }

    unordered_set<string> seen_ids;
    for (const ParsedLine& line : lines) {
        const vector<string> parts = Split(line.text, '|');
        if (parts.size() < 5) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " 已跳过：字段数量不匹配，应为 5 个字段");
            continue;
        }
        const string ward_id = Trim(parts[1]);
        const optional<core::BedStatus> status_value = ParseBedStatus(Trim(parts[3]));
        if (!status_value.has_value()) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " skipped: invalid bed status");
            continue;
        }
        if (!ward_id.empty() && known_ward_ids.count(ward_id) == 0) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " skipped: unknown ward id");
            continue;
        }
        domain::Bed bed;
        bed.id = Trim(parts[0]);
        bed.ward_id = ward_id;
        const optional<core::WardType> bed_type = ParseWardType(Trim(parts[2]));
        if (!bed_type.has_value()) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " skipped: invalid bed ward type");
            continue;
        }
        bed.type = bed_type.value();
        bed.status = status_value.value();
        bed.current_patient_id = Trim(parts[4]);
        if (bed.id.empty() || bed.ward_id.empty()) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " skipped: empty bed field");
            continue;
        }
        if (seen_ids.insert(bed.id).second) {
            data->beds.push_back(bed);
        }
    }
    for (auto& ward : data->wards) {
        ward.bed_ids.clear();
        for (const auto& bed : data->beds) {
            if (bed.ward_id == ward.id) {
                ward.bed_ids.push_back(bed.id);
            }
        }
    }
    data->summary.loaded_beds = data->beds.size();
    return true;
}

bool ParseDoctorScheduleSlotsFile(const string& path, SeedDataSet* data, core::OperationResult* status) {
    if (data == nullptr || status == nullptr) {
        return false;
    }

    ifstream input(path);
    if (!input.is_open()) {
        status->code = core::ErrorCode::kOk;
        status->message = path + " missing; skipped";
        return true;
    }

    // 种子文件统一跳过首行表头
    // 同时保留原始行号，方便 warning 定位
    vector<ParsedLine> lines;
    string raw;
    int line_number = 0;
    bool skipped_header = false;
    while (getline(input, raw)) {
        ++line_number;
        string trimmed = Trim(StripUtf8Bom(raw));
        if (trimmed.empty()) {
            continue;
        }
        if (!skipped_header) {
            skipped_header = true;
            continue;
        }
        lines.push_back({line_number, trimmed});
    }
    if (!input.eof() && input.fail()) {
        *status = {core::ErrorCode::kPersistenceFailure, "seed 文件读取失败：" + path};
        return false;
    }

    for (const ParsedLine& line : lines) {
        const vector<string> parts = Split(line.text, '|');
        if (parts.size() < 7) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " 已跳过：字段数量不匹配，应为 7 个字段");
            continue;
        }

        const auto start_hour = ParseInt(Trim(parts[3]));
        const auto end_hour = ParseInt(Trim(parts[4]));
        const auto capacity = ParseInt(Trim(parts[5]));
        const auto active = ParseBoolLikeToken(Trim(parts[6]));
        if (Trim(parts[0]).empty() || Trim(parts[1]).empty() || !core::IsValidDate(Trim(parts[2])) ||
            !start_hour.has_value() || !end_hour.has_value() || !capacity.has_value() || !active.has_value()) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " 已跳过：排班字段无效");
            continue;
        }
        if (!core::IsValidHourSlot(start_hour.value(), end_hour.value()) || capacity.value() <= 0) {
            AddWarning(&data->summary, path + ":" + to_string(line.line_number) + " 已跳过：小时号源或容量无效");
            continue;
        }

        domain::DoctorHourScheduleSlot slot;
        slot.doctor_id = Trim(parts[0]);
        slot.department_code = Trim(parts[1]);
        slot.date = Trim(parts[2]);
        slot.start_hour = start_hour.value();
        slot.end_hour = end_hour.value();
        slot.capacity = capacity.value();
        slot.active = active.value();
        data->doctor_schedule_slots.push_back(slot);
    }
    data->summary.loaded_doctor_schedule_slots = data->doctor_schedule_slots.size();
    status->code = core::ErrorCode::kOk;
    status->message = path;
    return true;
}

}  // 匿名命名空间

SeedLoadResult LoadSeedData(const string& seed_dir) {
    SeedLoadResult result;
    result.status = {core::ErrorCode::kOk, seed_dir};

    const string departments_path = seed_dir + "/departments.txt";
    const string doctors_path = seed_dir + "/doctors.txt";
    const string patients_path = seed_dir + "/patients.txt";
    const string drugs_path = seed_dir + "/drugs.txt";
    const string wards_path = seed_dir + "/wards.txt";
    const string beds_path = seed_dir + "/beds.txt";
    const string doctor_schedule_slots_path = seed_dir + "/doctor_schedule_slots.txt";

    if (!ParseDepartmentsFile(departments_path, &result.data, &result.status)) {
        return result;
    }
    if (!ParseDoctorsFile(doctors_path, &result.data, &result.status)) {
        return result;
    }
    if (!ParsePatientsFile(patients_path, &result.data, &result.status)) {
        return result;
    }
    if (!ParseDrugsFile(drugs_path, &result.data, &result.status)) {
        return result;
    }
    if (!ParseWardsFile(wards_path, &result.data, &result.status)) {
        return result;
    }
    if (!ParseBedsFile(beds_path, &result.data, &result.status)) {
        return result;
    }
    if (!ParseDoctorScheduleSlotsFile(doctor_schedule_slots_path, &result.data, &result.status)) {
        return result;
    }

    result.status = {core::ErrorCode::kOk, "seed 数据加载完成"};
    return result;
}

}  // namespace hospital::persistence
