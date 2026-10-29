#include "fz/json.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace fz::json {

Value Value::boolean(bool value) {
  Value out;
  out.data_ = value;
  return out;
}

Value Value::integer(std::int64_t value) {
  Value out;
  out.data_ = value;
  return out;
}

Value Value::number(double value) {
  Value out;
  out.data_ = value;
  return out;
}

Value Value::string(std::string_view value) {
  Value out;
  out.data_ = String(value.data(), value.size());
  return out;
}

Value Value::array(Array items) {
  Value out;
  out.data_ = std::move(items);
  return out;
}

Value Value::array(std::initializer_list<Value> items) {
  Array copy(items);
  return array(std::move(copy));
}

Value Value::object(Object members) {
  Value out;
  out.data_ = std::move(members);
  return out;
}

const Value* Value::find(std::string_view key) const {
  if (!is_object()) return nullptr;
  for (const Member& member : members()) {
    if (member.first == key) return &member.second;
  }
  return nullptr;
}

Value& Value::set(std::string_view key, Value value) {
  members().emplace_back(String(key.data(), key.size()), std::move(value));
  return members().back().second;
}

Value& Value::push(Value value) {
  items().push_back(std::move(value));
  return items().back();
}

bool operator==(const Value& a, const Value& b) {
  if (a.is_number() && b.is_number()) {
    if (a.is_int() && b.is_int()) return a.as_int() == b.as_int();
    return a.as_double() == b.as_double();
  }
  if (a.type() != b.type()) return false;
  switch (a.type()) {
    case Value::Type::Null:
      return true;
    case Value::Type::Bool:
      return a.as_bool() == b.as_bool();
    case Value::Type::String:
      return a.as_string() == b.as_string();
    case Value::Type::Array:
      return a.items() == b.items();
    case Value::Type::Object: {
      // Key order does not matter.
      const auto& x = a.members();
      const auto& y = b.members();
      if (x.size() != y.size()) return false;
      for (const auto& member : x) {
        const Value* other = b.find(member.first);
        if (other == nullptr || !(member.second == *other)) return false;
      }
      return true;
    }
    default:
      return false;
  }
}

namespace {

constexpr int kMaxDepth = 64;

class Parser {
 public:
  explicit Parser(std::string_view text) : text_(text) {}

  ParseResult run() {
    ParseResult result;
    skip_space();
    if (!value(result.value, 0)) {
      return fail(result);
    }
    skip_space();
    if (pos_ != text_.size()) {
      error_ = "trailing text";
      return fail(result);
    }
    result.ok = true;
    return result;
  }

 private:
  ParseResult fail(ParseResult& result) {
    result.ok = false;
    result.value = Value();
    result.error = error_ + " at offset " + std::to_string(pos_);
    return std::move(result);
  }

  bool bad(const char* message) {
    error_ = message;
    return false;
  }

  void skip_space() {
    while (pos_ < text_.size()) {
      char c = text_[pos_];
      if (c != ' ' && c != '\t' && c != '\n' && c != '\r') break;
      ++pos_;
    }
  }

  bool literal(std::string_view word) {
    if (text_.substr(pos_, word.size()) != word) return bad("unexpected character");
    pos_ += word.size();
    return true;
  }

  bool value(Value& out, int depth) {
    if (depth > kMaxDepth) return bad("nesting too deep");
    if (pos_ >= text_.size()) return bad("unexpected end");
    char c = text_[pos_];
    switch (c) {
      case '{':
        return object(out, depth);
      case '[':
        return array(out, depth);
      case '"': {
        String text;
        if (!string(text)) return false;
        out = Value::string(std::move(text));
        return true;
      }
      case 't':
        if (!literal("true")) return false;
        out = Value::boolean(true);
        return true;
      case 'f':
        if (!literal("false")) return false;
        out = Value::boolean(false);
        return true;
      case 'n':
        if (!literal("null")) return false;
        out = Value::null();
        return true;
      default:
        if (c == '-' || (c >= '0' && c <= '9')) return number(out);
        return bad("unexpected character");
    }
  }

  bool object(Value& out, int depth) {
    ++pos_;  // {
    Value::Object members;
    skip_space();
    if (pos_ < text_.size() && text_[pos_] == '}') {
      ++pos_;
      out = Value::object(std::move(members));
      return true;
    }
    for (;;) {
      skip_space();
      if (pos_ >= text_.size() || text_[pos_] != '"') return bad("expected a key");
      String key;
      if (!string(key)) return false;
      for (const auto& member : members) {
        if (member.first == key) return bad("repeated key");
      }
      skip_space();
      if (pos_ >= text_.size() || text_[pos_] != ':') return bad("expected ':'");
      ++pos_;
      skip_space();
      Value item;
      if (!value(item, depth + 1)) return false;
      members.emplace_back(std::move(key), std::move(item));
      skip_space();
      if (pos_ >= text_.size()) return bad("unexpected end");
      if (text_[pos_] == ',') {
        ++pos_;
        continue;
      }
      if (text_[pos_] == '}') {
        ++pos_;
        out = Value::object(std::move(members));
        return true;
      }
      return bad("expected ',' or '}'");
    }
  }

  bool array(Value& out, int depth) {
    ++pos_;  // [
    Value::Array items;
    skip_space();
    if (pos_ < text_.size() && text_[pos_] == ']') {
      ++pos_;
      out = Value::array(std::move(items));
      return true;
    }
    for (;;) {
      skip_space();
      Value item;
      if (!value(item, depth + 1)) return false;
      items.push_back(std::move(item));
      skip_space();
      if (pos_ >= text_.size()) return bad("unexpected end");
      if (text_[pos_] == ',') {
        ++pos_;
        continue;
      }
      if (text_[pos_] == ']') {
        ++pos_;
        out = Value::array(std::move(items));
        return true;
      }
      return bad("expected ',' or ']'");
    }
  }

  static void put_utf8(String& out, unsigned code) {
    if (code < 0x80) {
      out += static_cast<char>(code);
    } else if (code < 0x800) {
      out += static_cast<char>(0xC0 | (code >> 6));
      out += static_cast<char>(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
      out += static_cast<char>(0xE0 | (code >> 12));
      out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (code & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (code >> 18));
      out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (code & 0x3F));
    }
  }

  bool hex4(unsigned& code) {
    if (pos_ + 4 > text_.size()) return bad("bad \\u escape");
    code = 0;
    for (int i = 0; i < 4; ++i) {
      char c = text_[pos_ + static_cast<std::size_t>(i)];
      unsigned digit;
      if (c >= '0' && c <= '9') {
        digit = static_cast<unsigned>(c - '0');
      } else if (c >= 'a' && c <= 'f') {
        digit = static_cast<unsigned>(c - 'a' + 10);
      } else if (c >= 'A' && c <= 'F') {
        digit = static_cast<unsigned>(c - 'A' + 10);
      } else {
        return bad("bad \\u escape");
      }
      code = code * 16 + digit;
    }
    pos_ += 4;
    return true;
  }

  bool string(String& out) {
    ++pos_;  // opening quote
    for (;;) {
      if (pos_ >= text_.size()) return bad("unterminated string");
      unsigned char c = static_cast<unsigned char>(text_[pos_]);
      if (c == '"') {
        ++pos_;
        return true;
      }
      if (c < 0x20) return bad("control character in string");
      if (c != '\\') {
        out += static_cast<char>(c);
        ++pos_;
        continue;
      }
      ++pos_;
      if (pos_ >= text_.size()) return bad("unterminated string");
      char e = text_[pos_++];
      switch (e) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          unsigned code;
          if (!hex4(code)) return false;
          if (code >= 0xD800 && code <= 0xDBFF) {
            if (text_.substr(pos_, 2) != "\\u") return bad("lone surrogate");
            pos_ += 2;
            unsigned low;
            if (!hex4(low)) return false;
            if (low < 0xDC00 || low > 0xDFFF) return bad("lone surrogate");
            code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
          } else if (code >= 0xDC00 && code <= 0xDFFF) {
            return bad("lone surrogate");
          }
          put_utf8(out, code);
          break;
        }
        default:
          return bad("bad escape");
      }
    }
  }

  bool number(Value& out) {
    std::size_t start = pos_;
    if (text_[pos_] == '-') ++pos_;
    if (pos_ >= text_.size()) return bad("bad number");
    if (text_[pos_] == '0') {
      ++pos_;
    } else if (text_[pos_] >= '1' && text_[pos_] <= '9') {
      while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
    } else {
      return bad("bad number");
    }
    bool fractional = false;
    if (pos_ < text_.size() && text_[pos_] == '.') {
      fractional = true;
      ++pos_;
      std::size_t digits = pos_;
      while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
      if (pos_ == digits) return bad("bad number");
    }
    if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
      fractional = true;
      ++pos_;
      if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) ++pos_;
      std::size_t digits = pos_;
      while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
      if (pos_ == digits) return bad("bad number");
    }
    std::string_view token = text_.substr(start, pos_ - start);
    if (!fractional) {
      std::int64_t whole = 0;
      auto result = std::from_chars(token.data(), token.data() + token.size(), whole);
      if (result.ec == std::errc() && result.ptr == token.data() + token.size()) {
        out = Value::integer(whole);
        return true;
      }
      // Too large for 64 bits: keep it as a double.
    }
    std::string copy(token);
    double real = std::strtod(copy.c_str(), nullptr);
    if (!std::isfinite(real)) return bad("number out of range");
    out = Value::number(real);
    return true;
  }

  std::string_view text_;
  std::size_t pos_ = 0;
  std::string error_;
};

void write_string(String& out, std::string_view text) {
  out += '"';
  for (char raw : text) {
    unsigned char c = static_cast<unsigned char>(raw);
    switch (raw) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof buf, "\\u%04x", c);
          out += buf;
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  out += '"';
}

void write_double(String& out, double value) {
  // 17 significant digits always read back equal; try shorter first.
  char buf[40];
  for (int digits = 1; digits <= 17; ++digits) {
    std::snprintf(buf, sizeof buf, "%.*g", digits, value);
    if (std::strtod(buf, nullptr) == value) break;
  }
  out += buf;
}

void write(String& out, const Value& value) {
  switch (value.type()) {
    case Value::Type::Null:
      out += "null";
      break;
    case Value::Type::Bool:
      out += value.as_bool() ? "true" : "false";
      break;
    case Value::Type::Int:
      out += std::to_string(value.as_int());
      break;
    case Value::Type::Double:
      write_double(out, value.as_double());
      break;
    case Value::Type::String:
      write_string(out, value.as_string());
      break;
    case Value::Type::Array: {
      out += '[';
      bool first = true;
      for (const Value& item : value.items()) {
        if (!first) out += ',';
        first = false;
        write(out, item);
      }
      out += ']';
      break;
    }
    case Value::Type::Object: {
      out += '{';
      bool first = true;
      for (const auto& member : value.members()) {
        if (!first) out += ',';
        first = false;
        write_string(out, member.first);
        out += ':';
        write(out, member.second);
      }
      out += '}';
      break;
    }
  }
}

}  // namespace

ParseResult parse(std::string_view text) { return Parser(text).run(); }

fz::String dump_psram(const Value& value) {
  String out;
  write(out, value);
  return out;
}

std::string dump(const Value& value) { return to_std(dump_psram(value)); }

}  // namespace fz::json
