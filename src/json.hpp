// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace comfy3d {

class JsonValue {
public:
    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue>;

    enum class Type { Null, Bool, Int, Double, String, Array, Object };

    JsonValue() : data_(std::monostate{}) {}
    JsonValue(std::nullptr_t) : data_(std::monostate{}) {}
    JsonValue(bool b) : data_(b) {}
    JsonValue(int64_t v) : data_(v) {}
    JsonValue(int v) : data_(static_cast<int64_t>(v)) {}
    JsonValue(double v) : data_(v) {}
    JsonValue(std::string s) : data_(std::move(s)) {}
    JsonValue(const char* s) : data_(std::string(s)) {}
    JsonValue(Array a) : data_(std::move(a)) {}
    JsonValue(Object o) : data_(std::move(o)) {}

    Type type() const;
    bool is_null() const { return type() == Type::Null; }
    bool is_bool() const { return type() == Type::Bool; }
    bool is_int() const { return type() == Type::Int; }
    bool is_number() const { return type() == Type::Int || type() == Type::Double; }
    bool is_string() const { return type() == Type::String; }
    bool is_array() const { return type() == Type::Array; }
    bool is_object() const { return type() == Type::Object; }

    bool as_bool() const;
    int64_t as_int() const;
    double as_double() const;
    const std::string& as_string() const;
    const Array& as_array() const;
    Array& as_array();
    const Object& as_object() const;
    Object& as_object();

    bool contains(const std::string& key) const;
    const JsonValue& at(const std::string& key) const;
    JsonValue& operator[](const std::string& key);

    static JsonValue parse(std::string_view input);
    std::string dump(int indent = -1) const;

private:
    void dump_impl(std::string& out, int indent, int level) const;

    std::variant<std::monostate, bool, int64_t, double, std::string, Array, Object> data_;
};

} // namespace comfy3d
