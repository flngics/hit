#include "core/id_generator.h"

#include <iomanip>
#include <sstream>

using namespace std;

namespace hospital::core {

namespace {

string BuildFixedWidthId(const string& prefix, uint64_t value, int width) {
    ostringstream oss;
    oss << prefix << setw(width) << setfill('0') << value;
    return oss.str();
}

}  // 匿名命名空间

string IdGenerator::Next(const string& prefix) {
    const uint64_t value = ++counters_[prefix];
    if (prefix == "RX") {
        return BuildFixedWidthId(prefix, value, 8);
    }
    if (prefix == "IP") {
        return BuildFixedWidthId(prefix, value, 6);
    }
    if (prefix == "P") {
        return BuildFixedWidthId(prefix, value, 6);
    }
    ostringstream oss;
    oss << prefix << "-" << value;
    return oss.str();
}

void IdGenerator::Seed(const string& prefix, uint64_t value) {
    counters_[prefix] = value;
}

}  // namespace hospital::core
