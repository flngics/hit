#pragma once

#include <string>

#include "app/runtime/runtime_state.h"

namespace hospital::app::runtime {

template <class Record>
const Record* FindById(const core::LinkedList<Record>& records, const std::string& id) {
    for (const auto& record : records) {
        if (record.id == id) {
            return &record;
        }
    }
    return nullptr;
}

template <class Record>
Record* FindById(core::LinkedList<Record>* records, const std::string& id) {
    if (records == nullptr) {
        return nullptr;
    }
    for (auto& record : *records) {
        if (record.id == id) {
            return &record;
        }
    }
    return nullptr;
}

}  // namespace hospital::app::runtime
