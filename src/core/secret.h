#pragma once

#include <optional>
#include <string>

namespace gz {

// Encrypted by Windows for this account, as hexadecimal digits. Empty if Windows does not do it.
std::string protect(const std::string& secret);
// Empty if it is damaged, or of another account or PC.
std::optional<std::string> unprotect(const std::string& digits);

}  // namespace gz
