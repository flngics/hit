#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/error_codes.h"

using namespace std;

namespace hospital::persistence {

struct FileRecord {
    string file_name;
    vector<string> lines;
};

struct FileSummary {
    string file_name;
    size_t line_count = 0;
};

struct FileIoSummary {
    vector<FileSummary> files;
    size_t missing_files = 0;
};

class SimpleFileStore {
public:
    explicit SimpleFileStore(string base_dir);

    core::ErrorCode Save(const FileRecord& record, FileSummary* summary = nullptr) const;
    optional<FileRecord> Load(const string& file_name, FileSummary* summary = nullptr) const;
    core::ErrorCode Delete(const string& file_name) const;
    core::ErrorCode SaveAll(const vector<FileRecord>& ordered_records, FileIoSummary* summary = nullptr) const;
    vector<FileRecord> LoadAll(const vector<string>& file_names, FileIoSummary* summary = nullptr) const;

private:
    string base_dir_;
};

}  // namespace hospital::persistence
