// A small JSON reader, enough to load a previous gpu-checkup report for
// --compare. No dependencies; input is untrusted, so nesting depth is limited.
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace gc {

struct JsonValue {
  enum class Type { Null, Bool, Number, String, Array, Object };
  Type type = Type::Null;
  bool b = false;
  double n = 0;
  std::string s;
  std::vector<JsonValue> arr;
  std::vector<std::pair<std::string, JsonValue>> obj;

  bool is_object() const { return type == Type::Object; }
  bool is_array() const { return type == Type::Array; }
  bool is_number() const { return type == Type::Number; }
  bool is_string() const { return type == Type::String; }

  const JsonValue* get(const std::string& key) const;  // nullptr if absent or not an object
  std::string get_str(const std::string& key, const std::string& def = "") const;
  double get_num(const std::string& key, double def) const;
  bool get_bool(const std::string& key, bool def) const;
};

// Parses a whole document. Returns false and sets err (with a byte offset) on bad input.
bool json_parse(const std::string& text, JsonValue& out, std::string& err);

}  // namespace gc
