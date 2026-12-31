// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace btvos::core {

// Read-only JSON. Looking up something that is missing or of another type gives a null value, "" or 0,
// so reading a server's reply never throws.
class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    static std::optional<Json> Parse(std::string_view text);

    Type Kind() const { return type_; }
    bool IsArray() const { return type_ == Type::Array; }
    bool IsObject() const { return type_ == Type::Object; }
    const Json& operator[](const std::string& key) const;
    const std::vector<Json>& Items() const { return items_; }
    const std::string& Str() const { return string_; }
    double Num(double fallback = 0.0) const { return type_ == Type::Number ? number_ : fallback; }
    bool Bool() const { return type_ == Type::Bool && number_ != 0.0; }

private:
    friend class JsonParser;
    Type type_{Type::Null};
    double number_{0.0};
    std::string string_;
    std::vector<Json> items_;
    std::map<std::string, Json> members_;
};

} // namespace btvos::core
