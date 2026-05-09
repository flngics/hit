#include "app/runtime/audit_logger.h"

#include <cerrno>
#include <deque>
#include <fstream>
#include <utility>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif

#include "core/time_utils.h"
#include "core/types.h"

namespace hospital::app::runtime {

using namespace std;

namespace {

constexpr const char* kAuditLogHeader =
    "timestamp|account_id|account_name|role|action|object_type|object_id|result|message";

string SanitizeAuditField(const string& value) {
    // 审计日志使用分隔文本格式
    // 写入前先清掉会破坏结构的字符
    string sanitized = value;
    for (char& ch : sanitized) {
        if (ch == '|') {
            ch = '/';
        } else if (ch == '\n' || ch == '\r') {
            ch = ' ';
        }
    }
    return sanitized;
}

string BuildAuditLine(const AuditLogEntry& entry) {
    return SanitizeAuditField(entry.timestamp) + "|" +
           SanitizeAuditField(entry.account_id) + "|" +
           SanitizeAuditField(entry.account_name) + "|" +
           SanitizeAuditField(entry.role) + "|" +
           SanitizeAuditField(entry.action) + "|" +
           SanitizeAuditField(entry.object_type) + "|" +
           SanitizeAuditField(entry.object_id) + "|" +
           SanitizeAuditField(entry.result) + "|" +
           SanitizeAuditField(entry.message);
}

bool DirectoryExists(const string& path) {
    if (path.empty()) {
        return true;
    }
    ifstream probe(path);
    if (probe.good()) {
        return false;
    }
#ifdef _WIN32
    return _mkdir(path.c_str()) == 0 || errno == EEXIST;
#else
    return mkdir(path.c_str(), 0755) == 0 || errno == EEXIST;
#endif
}

bool EnsureParentDirectory(const string& file_path) {
    // 这里按路径逐层建目录
    // 不额外引入更重的目录依赖
    const size_t pos = file_path.find_last_of("/\\");
    if (pos == string::npos) {
        return true;
    }

    const string dir = file_path.substr(0, pos);
    if (dir.empty()) {
        return true;
    }

    string current;
    for (size_t i = 0; i < dir.size(); ++i) {
        const char ch = dir[i];
        current.push_back(ch);
        if (ch != '/' && ch != '\\') {
            continue;
        }
        if (current.size() <= 1) {
            continue;
        }
        if (!DirectoryExists(current.substr(0, current.size() - 1))) {
            return false;
        }
    }
    return DirectoryExists(dir);
}

}  // 匿名命名空间

AuditLogger::AuditLogger(string file_path) : file_path_(std::move(file_path)) {}

core::OperationResult AuditLogger::Append(const AuditLogEntry& entry) const {
    try {
        // 审计日志为旁路功能
        // 失败时只返回错误，由上层决定是否提示
        if (!EnsureParentDirectory(file_path_)) {
            return {core::ErrorCode::kPersistenceFailure, "failed to create audit log directory"};
        }

        ifstream existing(file_path_, ios::binary);
        existing.seekg(0, ios::end);
        const bool needs_header = !existing.is_open() || existing.tellg() == 0;
        ofstream output(file_path_, ios::app);
        if (!output.is_open()) {
            return {core::ErrorCode::kPersistenceFailure, "failed to open audit log file"};
        }
        if (needs_header) {
            output << kAuditLogHeader << "\n";
        }
        output << BuildAuditLine(entry) << "\n";
        if (!output) {
            return {core::ErrorCode::kPersistenceFailure, "failed to append audit log"};
        }
        return {};
    } catch (const exception& ex) {
        return {core::ErrorCode::kPersistenceFailure, ex.what()};
    } catch (...) {
        return {core::ErrorCode::kPersistenceFailure, "failed to append audit log"};
    }
}

vector<string> AuditLogger::Tail(size_t max_lines) const {
    if (max_lines == 0) {
        return {};
    }

    ifstream input(file_path_);
    if (!input.is_open()) {
        return {};
    }

    deque<string> lines;
    string line;
    while (getline(input, line)) {
        lines.push_back(line);
        while (lines.size() > max_lines) {
            lines.pop_front();
        }
    }
    return {lines.begin(), lines.end()};
}

const string& AuditLogger::FilePath() const {
    return file_path_;
}

AuditLogEntry BuildAuditLogEntry(const domain::Account* account,
                                 const string& action,
                                 const string& object_type,
                                 const string& object_id,
                                 bool success,
                                 const string& message) {
    AuditLogEntry entry;
    entry.timestamp = core::BuildCurrentSecondTimestamp();
    if (account == nullptr) {
        entry.account_id = "SYSTEM";
        entry.account_name = "SYSTEM";
        entry.role = "UNKNOWN";
    } else {
        entry.account_id = account->id;
        entry.account_name = account->name;
        entry.role = core::ToString(account->role);
    }
    entry.action = action;
    entry.object_type = object_type;
    entry.object_id = object_id;
    entry.result = success ? "SUCCESS" : "FAILED";
    entry.message = message;
    return entry;
}

}  // namespace hospital::app::runtime
