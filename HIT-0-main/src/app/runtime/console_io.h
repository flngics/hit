#pragma once

#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

namespace hospital::app::runtime {

void ConfigureConsoleUtf8IfNeeded(std::istream& in, std::ostream& out);
std::string Trim(std::string text);
std::optional<int> ParseMenuInt(const std::string& text);
std::optional<int> ParseSignedInt(const std::string& text);
std::optional<int> ReadMenuChoice(std::istream& in,
                                  std::ostream& out,
                                  const std::vector<int>& allowed,
                                  const std::string& prompt = "Select option: ");
std::string ReadRequiredText(std::istream& in, std::ostream& out, const std::string& prompt);
std::string ReadOptionalText(std::istream& in, std::ostream& out, const std::string& prompt);
std::optional<int> ReadSignedInt(std::istream& in, std::ostream& out, const std::string& prompt);

}  // namespace hospital::app::runtime
