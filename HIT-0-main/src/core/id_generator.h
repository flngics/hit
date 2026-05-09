#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>

using namespace std;

namespace hospital::core {

class IdGenerator {
public:
    string Next(const string& prefix);
    void Seed(const string& prefix, uint64_t value);

private:
    unordered_map<string, uint64_t> counters_;
};

}  // namespace hospital::core
