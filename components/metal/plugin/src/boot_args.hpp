#pragma once

#include <string>
#include <string_view>

namespace hakios::metal {
std::string loadBootArgs(std::string_view bootArgs, const char *systemPath, const char *privatePath);
}
