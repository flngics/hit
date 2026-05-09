#include "app/runtime/console_io.h"

#include <algorithm>
#include <cctype>
#include <iostream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace hospital::app::runtime {

using namespace std;

void ConfigureConsoleUtf8IfNeeded(istream& in, ostream& out) {
#ifdef _WIN32
    if (&in == &cin) {
        SetConsoleCP(CP_UTF8);
    }
    if (&out == &cout || &out == &cerr) {
        SetConsoleOutputCP(CP_UTF8);
    }
#else
    (void)in;
    (void)out;
#endif
}

string Trim(string text) {
    auto not_space = [](unsigned char ch) { return !isspace(ch); };
    text.erase(text.begin(), find_if(text.begin(), text.end(), not_space));
    text.erase(find_if(text.rbegin(), text.rend(), not_space).base(), text.end());
    return text;
}

optional<int> ParseMenuInt(const string& text) {
    if (text.empty()) {
        return nullopt;
    }
    if (!all_of(text.begin(), text.end(), [](unsigned char ch) { return isdigit(ch); })) {
        return nullopt;
    }
    return stoi(text);
}

optional<int> ParseSignedInt(const string& text) {
    if (text.empty()) {
        return nullopt;
    }
    size_t index = (text[0] == '-' || text[0] == '+') ? 1U : 0U;
    if (index == text.size()) {
        return nullopt;
    }
    for (; index < text.size(); ++index) {
        if (!isdigit(static_cast<unsigned char>(text[index]))) {
            return nullopt;
        }
    }
    try {
        return stoi(text);
    } catch (...) {
        return nullopt;
    }
}

optional<int> ReadMenuChoice(istream& in, ostream& out, const vector<int>& allowed, const string& prompt) {
    while (true) {
        out << prompt;
        string line;
        if (!getline(in, line)) {
            return nullopt;
        }
        const auto parsed = ParseMenuInt(Trim(line));
        if (!parsed.has_value()) {
            out << "Invalid input. Enter a numeric choice.\n";
            continue;
        }
        if (find(allowed.begin(), allowed.end(), parsed.value()) == allowed.end()) {
            out << "Choice out of range. Try again.\n";
            continue;
        }
        return parsed;
    }
}

string ReadRequiredText(istream& in, ostream& out, const string& prompt) {
    while (true) {
        out << prompt;
        string value;
        if (!getline(in, value)) {
            return "";
        }
        value = Trim(value);
        if (!value.empty()) {
            return value;
        }
        out << "Input cannot be empty. Try again.\n";
    }
}

string ReadOptionalText(istream& in, ostream& out, const string& prompt) {
    out << prompt;
    string value;
    if (!getline(in, value)) {
        return "";
    }
    return Trim(value);
}

optional<int> ReadSignedInt(istream& in, ostream& out, const string& prompt) {
    while (true) {
        out << prompt;
        string value;
        if (!getline(in, value)) {
            return nullopt;
        }
        const auto parsed = ParseSignedInt(Trim(value));
        if (!parsed.has_value()) {
            out << "Invalid input. Enter an integer.\n";
            continue;
        }
        return parsed;
    }
}

}  // namespace hospital::app::runtime
