#include <iostream>
#include <string>
#include <vector>

#include "app/runtime/console_app.h"

namespace {

bool HasArg(const std::vector<std::string>& args, const std::string& target) {
    for (const auto& arg : args) {
        if (arg == target) {
            return true;
        }
    }
    return false;
}

void PrintUsage() {
    std::cout
        << "医院信息管理系统控制台\n"
        << "用法：hospital_console.exe [--help] [--version]\n"
        << "  --help     显示帮助信息\n"
        << "  --version  显示版本信息\n";
}

}  // 匿名命名空间

int main(int argc, char* argv[]) {
    std::vector<std::string> args;
    args.reserve(argc > 1 ? static_cast<size_t>(argc - 1) : 0U);
    for (int i = 1; i < argc; ++i) {
        args.emplace_back(argv[i]);
    }

    if (HasArg(args, "--help") || HasArg(args, "-h")) {
        PrintUsage();
        return 0;
    }
    if (HasArg(args, "--version") || HasArg(args, "-v")) {
        std::cout << "hospital_console 1.0 医院信息管理系统控制台\n";
        return 0;
    }

    return hospital::app::runtime::RunConsoleApp(std::cin, std::cout);
}
