#include "Json.h"

#include <cwchar>

#include <windows.h>

namespace pebble {

const Json* Json::Get(const wchar_t* key) const {
  if (type != Type::Object) return nullptr;
  for (auto& [k, v] : fields)
    if (k == key) return &v;
  return nullptr;
}

const Json* Json::At(size_t i) const { return type == Type::Array && i < items.size() ? &items[i] : nullptr; }

std::wstring FromUtf8(const std::string& s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
  return w;
}

namespace {

class Parser {
 public:
  explicit Parser(const std::wstring& t) : t_(t) {}

  bool Document(Json& out) {
    if (!Value(out, 0)) return false;
    Ws();
    return i_ == t_.size();
  }

 private:
  static constexpr int kMaxDepth = 64;

  void Ws() {
    while (i_ < t_.size() && (t_[i_] == L' ' || t_[i_] == L'\t' || t_[i_] == L'\n' || t_[i_] == L'\r')) ++i_;
  }
  bool Lit(const wchar_t* w) {
    const size_t n = wcslen(w);
    if (t_.compare(i_, n, w) != 0) return false;
    i_ += n;
    return true;
  }

  bool Value(Json& v, int depth) {
    if (depth > kMaxDepth) return false;
    Ws();
    if (i_ >= t_.size()) return false;
    const wchar_t c = t_[i_];
    if (c == L'{') return Object(v, depth);
    if (c == L'[') return Array(v, depth);
    if (c == L'"') {
      v.type = Json::Type::String;
      return String(v.s);
    }
    if (Lit(L"true")) return v.type = Json::Type::Bool, v.b = true, true;
    if (Lit(L"false")) return v.type = Json::Type::Bool, v.b = false, true;
    if (Lit(L"null")) return v.type = Json::Type::Null, true;
    return Number(v);
  }

  bool Object(Json& v, int depth) {
    v.type = Json::Type::Object;
    ++i_;
    Ws();
    if (i_ < t_.size() && t_[i_] == L'}') return ++i_, true;
    for (;;) {
      Ws();
      std::wstring key;
      if (i_ >= t_.size() || t_[i_] != L'"' || !String(key)) return false;
      Ws();
      if (i_ >= t_.size() || t_[i_++] != L':') return false;
      Json member;
      if (!Value(member, depth + 1)) return false;
      v.fields.emplace_back(std::move(key), std::move(member));
      Ws();
      if (i_ >= t_.size()) return false;
      if (t_[i_] == L',') {
        ++i_;
        continue;
      }
      return t_[i_++] == L'}';
    }
  }

  bool Array(Json& v, int depth) {
    v.type = Json::Type::Array;
    ++i_;
    Ws();
    if (i_ < t_.size() && t_[i_] == L']') return ++i_, true;
    for (;;) {
      Json item;
      if (!Value(item, depth + 1)) return false;
      v.items.push_back(std::move(item));
      Ws();
      if (i_ >= t_.size()) return false;
      if (t_[i_] == L',') {
        ++i_;
        continue;
      }
      return t_[i_++] == L']';
    }
  }

  bool Hex4(unsigned& out) {
    if (i_ + 4 > t_.size()) return false;
    out = 0;
    for (int k = 0; k < 4; ++k) {
      const wchar_t h = t_[i_++];
      out <<= 4;
      if (h >= L'0' && h <= L'9') out |= h - L'0';
      else if (h >= L'a' && h <= L'f') out |= h - L'a' + 10;
      else if (h >= L'A' && h <= L'F') out |= h - L'A' + 10;
      else return false;
    }
    return true;
  }

  bool String(std::wstring& out) {
    ++i_;  // opening quote
    while (i_ < t_.size()) {
      const wchar_t c = t_[i_++];
      if (c == L'"') return true;
      if (c < 0x20) return false;
      if (c != L'\\') {
        out += c;
        continue;
      }
      if (i_ >= t_.size()) return false;
      const wchar_t e = t_[i_++];
      switch (e) {
        case L'"': out += L'"'; break;
        case L'\\': out += L'\\'; break;
        case L'/': out += L'/'; break;
        case L'b': out += L'\b'; break;
        case L'f': out += L'\f'; break;
        case L'n': out += L'\n'; break;
        case L'r': out += L'\r'; break;
        case L't': out += L'\t'; break;
        case L'u': {
          unsigned u;
          if (!Hex4(u)) return false;
          out += static_cast<wchar_t>(u);  // UTF-16 code units pass through, surrogate pairs included
          break;
        }
        default: return false;
      }
    }
    return false;
  }

  bool Number(Json& v) {
    const size_t start = i_;
    if (i_ < t_.size() && t_[i_] == L'-') ++i_;
    if (i_ >= t_.size() || !iswdigit(t_[i_])) return false;
    while (i_ < t_.size() && (iswdigit(t_[i_]) || t_[i_] == L'.' || t_[i_] == L'e' || t_[i_] == L'E' ||
                              t_[i_] == L'+' || t_[i_] == L'-'))
      ++i_;
    const std::wstring num = t_.substr(start, i_ - start);
    wchar_t* end = nullptr;
    v.n = wcstod(num.c_str(), &end);
    v.type = Json::Type::Number;
    return end && *end == L'\0';
  }

  const std::wstring& t_;
  size_t i_ = 0;
};

}  // namespace

bool ParseJson(const std::wstring& text, Json& out) {
  out = Json();
  Parser p(text);
  return p.Document(out);
}

}  // namespace pebble
