// A small strict JSON reader and writer. No dependencies beyond the standard library, so it builds
// on the host and in ESP-IDF alike. The v1 protocol rejects unknown fields and bans `null` for
// optional fields, so the parser keeps what the protocol layer needs to check that: integers are
// kept apart from fractions, and an object keeps its keys in order and refuses a repeated key.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace fz::json {

class Value {
 public:
  enum class Type { Null, Bool, Int, Double, String, Array, Object };
  using Array = std::vector<Value>;
  using Member = std::pair<std::string, Value>;
  using Object = std::vector<Member>;

  Value() = default;
  static Value null() { return Value(); }
  static Value boolean(bool value);
  static Value integer(std::int64_t value);
  static Value number(double value);
  static Value string(std::string value);
  static Value array(Array items = {});
  static Value object(Object members = {});

  Type type() const { return static_cast<Type>(data_.index()); }
  bool is_null() const { return type() == Type::Null; }
  bool is_bool() const { return type() == Type::Bool; }
  bool is_int() const { return type() == Type::Int; }
  bool is_double() const { return type() == Type::Double; }
  bool is_number() const { return is_int() || is_double(); }
  bool is_string() const { return type() == Type::String; }
  bool is_array() const { return type() == Type::Array; }
  bool is_object() const { return type() == Type::Object; }

  // The accessors below require the matching type; check first.
  bool as_bool() const { return std::get<bool>(data_); }
  std::int64_t as_int() const { return std::get<std::int64_t>(data_); }
  // Any number as a double.
  double as_double() const { return is_int() ? static_cast<double>(as_int()) : std::get<double>(data_); }
  const std::string& as_string() const { return std::get<std::string>(data_); }
  const Array& items() const { return std::get<Array>(data_); }
  Array& items() { return std::get<Array>(data_); }
  const Object& members() const { return std::get<Object>(data_); }
  Object& members() { return std::get<Object>(data_); }

  // The member with this key, or nullptr. Only for objects.
  const Value* find(std::string_view key) const;
  bool has(std::string_view key) const { return find(key) != nullptr; }

  // Append a member (object) or an item (array). No duplicate check; the parser does that.
  Value& set(std::string key, Value value);
  Value& push(Value value);

  // Structural equality. An Int equals a Double with the same value.
  friend bool operator==(const Value& a, const Value& b);
  friend bool operator!=(const Value& a, const Value& b) { return !(a == b); }

 private:
  // The variant index is the Type, in this order.
  std::variant<std::monostate, bool, std::int64_t, double, std::string, Array, Object> data_;
};

struct ParseResult {
  Value value;
  bool ok = false;
  std::string error;  // "message at offset N" when !ok
};

// Parse one JSON document. Rejects trailing text, a repeated object key, control characters in
// strings, numbers JSON does not allow (leading zeros, "+1", "1."), and nesting deeper than 64.
ParseResult parse(std::string_view text);

// Compact output. Doubles print with the shortest text that reads back equal.
std::string dump(const Value& value);

}  // namespace fz::json
