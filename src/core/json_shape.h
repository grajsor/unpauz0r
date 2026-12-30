#pragma once

#include <cstdint>
#include <limits>
#include <string>

#include <nlohmann/json.hpp>

// For source files that read JSON. Throw json::exception or WrongShape if a value is not there or
// not of the kind that was written. get_ref is used because get would convert between types.
namespace gz {

using nlohmann::json;

// Thrown while reading a file for problems that nlohmann does not report itself.
struct WrongShape {};

inline const std::string& stringAt(const json& object, const char* key) {
    return object.at(key).get_ref<const std::string&>();
}

inline bool boolAt(const json& object, const char* key) {
    return object.at(key).get_ref<const bool&>();
}

// For what older versions did not write.
inline bool boolAt(const json& object, const char* key, bool missing) {
    return object.contains(key) ? boolAt(object, key) : missing;
}

template <typename T>
T unsignedAt(const json& object, const char* key) {
    const uint64_t value = object.at(key).get_ref<const json::number_unsigned_t&>();
    if (value > std::numeric_limits<T>::max()) {
        throw WrongShape{};
    }
    return static_cast<T>(value);
}

// As the files are written. Text that is not valid is replaced, never thrown about.
inline std::string toText(const json& document) {
    return document.dump(2, ' ', false, json::error_handler_t::replace);
}

}  // namespace gz
