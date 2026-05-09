#include "persistence/simple_file_store.h"

#ifdef _WIN32
#include <direct.h>
#endif

#include <cstdio>
#include <fstream>

using namespace std;

namespace hospital::persistence {

namespace {

void EnsureDirectory(const string& path) {
    if (path.empty()) {
        return;
    }
#ifdef _WIN32
    string normalized = path;
    for (char& ch : normalized) {
        if (ch == '\\') {
            ch = '/';
        }
    }
    string segment;
    string current;
    for (char ch : normalized) {
        if (ch == '/') {
            if (!segment.empty()) {
                current = current.empty() ? segment : current + "/" + segment;
                _mkdir(current.c_str());
                segment.clear();
            }
        } else {
            segment.push_back(ch);
        }
    }
    if (!segment.empty()) {
        current = current.empty() ? segment : current + "/" + segment;
        _mkdir(current.c_str());
    }
#else
    mkdir(path.c_str(), 0755);
#endif
}

string JoinPath(const string& base, const string& file) {
    if (base.empty()) {
        return file;
    }
    if (base.back() == '/' || base.back() == '\\') {
        return base + file;
    }
    return base + "/" + file;
}

}  // 匿名命名空间

SimpleFileStore::SimpleFileStore(string base_dir) : base_dir_(move(base_dir)) {
    EnsureDirectory(base_dir_);
}

core::ErrorCode SimpleFileStore::Save(const FileRecord& record, FileSummary* summary) const {
    ofstream out(JoinPath(base_dir_, record.file_name), ios::trunc);
    if (!out) {
        return core::ErrorCode::kPersistenceFailure;
    }
    for (const string& line : record.lines) {
        out << line << "\n";
    }
    if (summary != nullptr) {
        summary->file_name = record.file_name;
        summary->line_count = record.lines.size();
    }
    return core::ErrorCode::kOk;
}

optional<FileRecord> SimpleFileStore::Load(const string& file_name, FileSummary* summary) const {
    ifstream in(JoinPath(base_dir_, file_name));
    if (!in) {
        return nullopt;
    }

    FileRecord record;
    record.file_name = file_name;
    string line;
    while (getline(in, line)) {
        record.lines.push_back(line);
    }
    if (summary != nullptr) {
        summary->file_name = file_name;
        summary->line_count = record.lines.size();
    }
    return record;
}

core::ErrorCode SimpleFileStore::Delete(const string& file_name) const {
    const string path = JoinPath(base_dir_, file_name);
    ifstream in(path);
    if (!in.good()) {
        return core::ErrorCode::kOk;
    }
    in.close();
    return remove(path.c_str()) == 0 ? core::ErrorCode::kOk : core::ErrorCode::kPersistenceFailure;
}

core::ErrorCode SimpleFileStore::SaveAll(const vector<FileRecord>& ordered_records, FileIoSummary* summary) const {
    if (summary != nullptr) {
        *summary = {};
    }
    for (const FileRecord& record : ordered_records) {
        FileSummary file_summary;
        const core::ErrorCode code = Save(record, summary == nullptr ? nullptr : &file_summary);
        if (code != core::ErrorCode::kOk) {
            return code;
        }
        if (summary != nullptr) {
            summary->files.push_back(file_summary);
        }
    }
    return core::ErrorCode::kOk;
}

vector<FileRecord> SimpleFileStore::LoadAll(const vector<string>& file_names, FileIoSummary* summary) const {
    vector<FileRecord> records;
    if (summary != nullptr) {
        *summary = {};
    }
    for (const string& file_name : file_names) {
        FileSummary file_summary;
        auto record = Load(file_name, summary == nullptr ? nullptr : &file_summary);
        if (record.has_value()) {
            records.push_back(move(record.value()));
            if (summary != nullptr) {
                summary->files.push_back(file_summary);
            }
        } else if (summary != nullptr) {
            ++summary->missing_files;
        }
    }
    return records;
}

}  // namespace hospital::persistence
