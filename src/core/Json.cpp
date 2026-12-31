// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/core/Json.hpp"
#include <cstdint>
#include <cstdlib>

namespace btvos::core {

class JsonParser {
public:
    explicit JsonParser(std::string_view text) : p_(text.data()), end_(p_ + text.size()) {}

    bool Document(Json& out) {
        if (!Value(out, 0)) return false;
        Space();
        return p_ == end_;
    }

private:
    static constexpr int kMaxDepth = 64;

    void Space() {
        while (p_ < end_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\n' || *p_ == '\r')) ++p_;
    }
    bool Eat(char c) {
        Space();
        if (p_ == end_ || *p_ != c) return false;
        ++p_;
        return true;
    }
    bool Word(std::string_view w) {
        if (static_cast<size_t>(end_ - p_) < w.size() || std::string_view(p_, w.size()) != w) return false;
        p_ += w.size();
        return true;
    }
    bool Hex4(uint32_t& out) {
        if (end_ - p_ < 4) return false;
        out = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = *p_++;
            out <<= 4;
            if (c >= '0' && c <= '9') out |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') out |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') out |= static_cast<uint32_t>(c - 'A' + 10);
            else return false;
        }
        return true;
    }
    static void Utf8(uint32_t cp, std::string& out) {
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    bool String(std::string& out) {
        if (!Eat('"')) return false;
        while (p_ < end_) {
            const char c = *p_++;
            if (c == '"') return true;
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (p_ == end_) return false;
            switch (*p_++) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0, low = 0;
                    if (!Hex4(cp)) return false;
                    if (cp >= 0xD800 && cp < 0xDC00) {
                        if (!Word("\\u") || !Hex4(low) || low < 0xDC00 || low > 0xDFFF) return false;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    } else if (cp >= 0xDC00 && cp < 0xE000) {
                        return false;
                    }
                    Utf8(cp, out);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }
    bool Value(Json& out, int depth) {
        if (depth > kMaxDepth) return false;
        Space();
        if (p_ == end_) return false;
        switch (*p_) {
            case '{':
                ++p_;
                out.type_ = Json::Type::Object;
                if (Eat('}')) return true;
                do {
                    std::string key;
                    Json value;
                    if (!String(key) || !Eat(':') || !Value(value, depth + 1)) return false;
                    out.members_[std::move(key)] = std::move(value);
                } while (Eat(','));
                return Eat('}');
            case '[':
                ++p_;
                out.type_ = Json::Type::Array;
                if (Eat(']')) return true;
                do {
                    out.items_.emplace_back();
                    if (!Value(out.items_.back(), depth + 1)) return false;
                } while (Eat(','));
                return Eat(']');
            case '"':
                out.type_ = Json::Type::String;
                return String(out.string_);
            case 't': out.type_ = Json::Type::Bool; out.number_ = 1.0; return Word("true");
            case 'f': out.type_ = Json::Type::Bool; return Word("false");
            case 'n': return Word("null");
            default: {
                const char* start = p_;
                while (p_ < end_ && ((*p_ >= '0' && *p_ <= '9') || *p_ == '-' || *p_ == '+' || *p_ == '.' || *p_ == 'e' || *p_ == 'E')) ++p_;
                const std::string digits(start, p_);
                char* stop = nullptr;
                out.type_ = Json::Type::Number;
                out.number_ = std::strtod(digits.c_str(), &stop);
                return !digits.empty() && *stop == '\0';
            }
        }
    }

    const char* p_;
    const char* end_;
};

std::optional<Json> Json::Parse(std::string_view text) {
    Json out;
    if (!JsonParser(text).Document(out)) return std::nullopt;
    return out;
}

const Json& Json::operator[](const std::string& key) const {
    static const Json kNull;
    const auto it = members_.find(key);
    return it == members_.end() ? kNull : it->second;
}

} // namespace btvos::core
