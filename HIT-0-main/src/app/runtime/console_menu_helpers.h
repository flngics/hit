#pragma once

#include <iosfwd>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/linked_list.h"
#include "core/operation_result.h"
#include "core/types.h"
#include "domain/entities.h"

namespace hospital::app::runtime {

void PrintResult(std::ostream& out, const std::string& action, const core::OperationResult& result);
std::optional<core::TimeSlot> ReadSlot(std::istream& in, std::ostream& out);
std::optional<int> ReadHourSlotStart(std::istream& in,
                                     std::ostream& out,
                                     const std::string& prompt = "请输入小时段起始小时：");
std::string SerializePrescriptionItems(const std::vector<domain::PrescriptionItem>& items);
std::string SerializeExamItems(const std::vector<domain::ExamItem>& items);
std::optional<std::string> SelectDrugIdByKeyword(const core::LinkedList<domain::Drug>& drugs,
                                                 std::istream& in,
                                                 std::ostream& out,
                                                 const std::string& prompt);
std::optional<std::vector<domain::PrescriptionItem>> ReadPrescriptionItems(const core::LinkedList<domain::Drug>& drugs,
                                                                            const std::unordered_map<std::string, int>& drug_prices,
                                                                            std::istream& in,
                                                                            std::ostream& out);
int ReadMoneyCents(std::istream& in,
                   std::ostream& out,
                   const std::string& prompt);
std::optional<std::vector<domain::ExamItem>> ReadExamItems(std::istream& in, std::ostream& out);
std::vector<std::string> SplitCsv(const std::string& text);

}  // namespace hospital::app::runtime
