#pragma once
// Minimal strict JSON reader for validating service responses (RFC 8259 subset: no duplicates check).
#include <string>
#include <utility>
#include <vector>

namespace pebble {

struct Json {
  enum class Type { Null, Bool, Number, String, Array, Object };
  Type type = Type::Null;
  bool b = false;
  double n = 0;
  std::wstring s;
  std::vector<Json> items;
  std::vector<std::pair<std::wstring, Json>> fields;

  const Json* Get(const wchar_t* key) const;  // object member, or null
  const Json* At(size_t i) const;             // array element, or null
  bool IsString() const { return type == Type::String; }
};

bool ParseJson(const std::wstring& text, Json& out);
std::wstring FromUtf8(const std::string& s);

}  // namespace pebble
