#pragma once

#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace ttp {

class JsonParseError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct JsonValue {
    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue>;
    using Variant = std::variant<std::nullptr_t, bool, double, std::string, Array, Object>;

    Variant data{nullptr};

    static JsonValue parse(const std::string& input);

    bool is_null() const { return std::holds_alternative<std::nullptr_t>(data); }
    bool is_bool() const { return std::holds_alternative<bool>(data); }
    bool is_number() const { return std::holds_alternative<double>(data); }
    bool is_string() const { return std::holds_alternative<std::string>(data); }
    bool is_array() const { return std::holds_alternative<Array>(data); }
    bool is_object() const { return std::holds_alternative<Object>(data); }

    bool as_bool(bool fallback = false) const {
        return is_bool() ? std::get<bool>(data) : fallback;
    }

    double as_double(double fallback = 0.0) const {
        return is_number() ? std::get<double>(data) : fallback;
    }

    int64_t as_int64(int64_t fallback = 0) const {
        return is_number() ? static_cast<int64_t>(std::get<double>(data)) : fallback;
    }

    std::string as_string(const std::string& fallback = "") const {
        return is_string() ? std::get<std::string>(data) : fallback;
    }

    const Array& as_array() const {
        static const Array kEmpty;
        return is_array() ? std::get<Array>(data) : kEmpty;
    }

    const Object& as_object() const {
        static const Object kEmpty;
        return is_object() ? std::get<Object>(data) : kEmpty;
    }

    const JsonValue* get(const std::string& key) const {
        if (!is_object()) return nullptr;
        const auto& obj = std::get<Object>(data);
        auto it = obj.find(key);
        return it == obj.end() ? nullptr : &it->second;
    }

    std::string get_string(const std::string& key, const std::string& fallback = "") const {
        const JsonValue* v = get(key);
        return v ? v->as_string(fallback) : fallback;
    }

    bool get_bool(const std::string& key, bool fallback = false) const {
        const JsonValue* v = get(key);
        return v ? v->as_bool(fallback) : fallback;
    }

    int64_t get_int64(const std::string& key, int64_t fallback = 0) const {
        const JsonValue* v = get(key);
        return v ? v->as_int64(fallback) : fallback;
    }

    double get_double(const std::string& key, double fallback = 0.0) const {
        const JsonValue* v = get(key);
        return v ? v->as_double(fallback) : fallback;
    }
};

} // namespace ttp
