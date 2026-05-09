#pragma once

#include <string>

using namespace std;

namespace hospital::modules::auth {

string Md5Hex(const string& input);
bool IsMd5Hex(const string& text);

}  // namespace hospital::modules::auth
