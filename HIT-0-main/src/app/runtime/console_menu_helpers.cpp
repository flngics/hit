#include "app/runtime/console_menu_helpers.h"

#include <istream>
#include <ostream>
#include <sstream>

#include "app/runtime/console_io.h"
#include "app/runtime/runtime_codec.h"
#include "core/time_utils.h"
#include "modules/consultation/consultation_service.h"

namespace hospital::app::runtime {

using namespace std;

namespace {

string CandidateGenericName(const modules::consultation::DrugSearchResult& candidate) {
    return candidate.generic_name.empty() ? candidate.trade_name : candidate.generic_name;
}

optional<string> SelectDrugCandidateFromKeyword(const string& keyword,
                                                const core::LinkedList<domain::Drug>& drugs,
                                                istream& in,
                                                ostream& out) {
    const auto candidates = modules::consultation::ConsultationService(nullptr).SearchDrugCandidates(keyword, drugs, 10);
    if (candidates.empty()) {
        out << "未找到匹配药品。\n";
        return nullopt;
    }

    out << "候选药品如下：\n";
    vector<int> allowed;
    for (size_t idx = 0; idx < candidates.size(); ++idx) {
        const int menu_no = static_cast<int>(idx + 1);
        allowed.push_back(menu_no);
        out << menu_no << ". " << candidates[idx].drug_id << " " << CandidateGenericName(candidates[idx]);
        if (!candidates[idx].trade_name.empty()) {
            out << " | 商品名=" << candidates[idx].trade_name;
        }
        if (!candidates[idx].pinyin.empty()) {
            out << " | 拼音=" << candidates[idx].pinyin;
        }
        out << " | 库存=" << candidates[idx].stock << "\n";
    }

    const auto select = ReadMenuChoice(in, out, allowed, "请选择药品：");
    if (!select.has_value()) {
        return nullopt;
    }
    return candidates[static_cast<size_t>(select.value() - 1)].drug_id;
}

}  // namespace

void PrintResult(ostream& out, const string& action, const core::OperationResult& result) {
    out << action << (result.Ok() ? "成功：" : "失败：") << result.message << "\n";
}

optional<core::TimeSlot> ReadSlot(istream& in, ostream& out) {
    out << "1. 上午\n2. 下午\n";
    const auto slot = ReadMenuChoice(in, out, {1, 2}, "请选择时段：");
    if (!slot.has_value()) {
        return nullopt;
    }
    return slot.value() == 1 ? core::TimeSlot::kMorning : core::TimeSlot::kAfternoon;
}

optional<int> ReadHourSlotStart(istream& in, ostream& out, const string& prompt) {
    const auto hour = ReadSignedInt(in, out, prompt);
    if (!hour.has_value()) {
        return nullopt;
    }
    if (hour.value() < 0 || hour.value() > 23) {
        out << "无效小时段，请输入 0 到 23 之间的整数。\n";
        return nullopt;
    }
    return hour;
}

int ReadMoneyCents(istream& in, ostream& out, const string& prompt) {
    while (true) {
        const string text = ReadRequiredText(in, out, prompt);
        const auto cents = core::ParseYuanToCents(text);
        if (cents.has_value()) {
            return cents.value();
        }
        out << "金额格式无效，请输入类似 18.50 的数值。\n";
    }
}

string SerializePrescriptionItems(const vector<domain::PrescriptionItem>& items) {
    vector<string> item_tokens;
    item_tokens.reserve(items.size());
    for (const auto& item : items) {
        item_tokens.push_back(JoinFields({item.drug_id,
                                          item.drug_name_snapshot,
                                          to_string(item.quantity),
                                          to_string(item.unit_price_cents),
                                          to_string(item.subtotal_cents)},
                                         '^'));
    }
    return JoinFields(item_tokens, ',');
}

string SerializeExamItems(const vector<domain::ExamItem>& items) {
    vector<string> item_tokens;
    item_tokens.reserve(items.size());
    for (const auto& item : items) {
        item_tokens.push_back(item.name + ":" + to_string(item.fee_cents));
    }
    return JoinFields(item_tokens, ',');
}

optional<string> SelectDrugIdByKeyword(const core::LinkedList<domain::Drug>& drugs,
                                       istream& in,
                                       ostream& out,
                                       const string& prompt) {
    const string keyword = ReadRequiredText(in, out, prompt);
    if (keyword.empty()) {
        return nullopt;
    }
    return SelectDrugCandidateFromKeyword(keyword, drugs, in, out);
}

optional<vector<domain::PrescriptionItem>> ReadPrescriptionItems(const core::LinkedList<domain::Drug>& drugs,
                                                                 const unordered_map<string, int>& drug_prices,
                                                                 istream& in,
                                                                 ostream& out) {
    const auto count = ReadMenuChoice(in, out, {1, 2, 3}, "请输入处方药品项数：");
    if (!count.has_value()) {
        return nullopt;
    }

    vector<domain::PrescriptionItem> items;
    items.reserve(static_cast<size_t>(count.value()));
    for (int i = 0; i < count.value(); ++i) {
        const auto drug_id = SelectDrugIdByKeyword(drugs, in, out, "请输入药品关键字：");
        if (!drug_id.has_value()) {
            return nullopt;
        }
        const auto quantity = ReadSignedInt(in, out, "请输入数量：");
        if (!quantity.has_value()) {
            return nullopt;
        }

        domain::PrescriptionItem item;
        item.drug_id = drug_id.value();
        item.quantity = quantity.value();
        for (const auto& drug : drugs) {
            if (drug.id != item.drug_id) {
                continue;
            }
            item.drug_name_snapshot = drug.generic_name.empty() ? drug.name : drug.generic_name;
            break;
        }
        const auto price_it = drug_prices.find(item.drug_id);
        item.unit_price_cents = price_it == drug_prices.end() ? 1000 : price_it->second;
        item.subtotal_cents = item.quantity * item.unit_price_cents;
        items.push_back(std::move(item));
    }
    return items;
}

optional<vector<domain::ExamItem>> ReadExamItems(istream& in, ostream& out) {
    const auto count = ReadMenuChoice(in, out, {1, 2, 3, 4, 5}, "请输入检查项目数：");
    if (!count.has_value()) {
        return nullopt;
    }
    vector<domain::ExamItem> items;
    items.reserve(static_cast<size_t>(count.value()));
    for (int i = 0; i < count.value(); ++i) {
        const string name = ReadRequiredText(in, out, "请输入检查项目名称：");
        if (name.empty()) {
            return nullopt;
        }
        items.push_back({name, ReadMoneyCents(in, out, "请输入检查费用（元）：")});
    }
    return items;
}

vector<string> SplitCsv(const string& text) {
    vector<string> tokens;
    if (text.empty()) {
        return tokens;
    }
    string token;
    istringstream iss(text);
    while (getline(iss, token, ',')) {
        tokens.push_back(token);
    }
    return tokens;
}

}  // namespace hospital::app::runtime
