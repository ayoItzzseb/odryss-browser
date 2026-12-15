// ODRYSS - JSON implementation. See json.h.
#include "util/json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace odr {
namespace json {

namespace {
constexpr int kMaxDepth = 64;
constexpr size_t kMaxInput = 4u * 1024 * 1024;  // Bridge payloads stay small.

class Parser {
 public:
  explicit Parser(const std::string& text) : text_(text) {}

  ValuePtr Run() {
    SkipWhitespace();
    auto value = ParseValue(0);
    if (!value) return nullptr;
    SkipWhitespace();
    if (pos_ != text_.size()) return nullptr;
    return value;
  }

 private:
  void SkipWhitespace() {
    while (pos_ < text_.size()) {
      char c = text_[pos_];
      if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
        ++pos_;
      } else {
        break;
      }
    }
  }

  bool Consume(char c) {
    if (pos_ < text_.size() && text_[pos_] == c) {
      ++pos_;
      return true;
    }
    return false;
  }

  bool Peek(char c) { return pos_ < text_.size() && text_[pos_] == c; }

  ValuePtr ParseValue(int depth) {
    if (depth > kMaxDepth) return nullptr;
    SkipWhitespace();
    if (pos_ >= text_.size()) return nullptr;
    char c = text_[pos_];
    switch (c) {
      case '{': return ParseObject(depth);
      case '[': return ParseArray(depth);
      case '"': {
        std::string s;
        if (!ParseString(&s)) return nullptr;
        return Value::String(s);
      }
      case 't':
        if (text_.compare(pos_, 4, "true") == 0) { pos_ += 4; return Value::Bool(true); }
        return nullptr;
      case 'f':
        if (text_.compare(pos_, 5, "false") == 0) { pos_ += 5; return Value::Bool(false); }
        return nullptr;
      case 'n':
        if (text_.compare(pos_, 4, "null") == 0) { pos_ += 4; return Value::Null(); }
        return nullptr;
      default:
        return ParseNumber();
    }
  }

  ValuePtr ParseObject(int depth) {
    if (!Consume('{')) return nullptr;
    auto obj = Value::Object();
    SkipWhitespace();
    if (Consume('}')) return obj;
    while (pos_ < text_.size()) {
      SkipWhitespace();
      if (!Peek('"')) return nullptr;
      std::string key;
      if (!ParseString(&key)) return nullptr;
      SkipWhitespace();
      if (!Consume(':')) return nullptr;
      auto value = ParseValue(depth + 1);
      if (!value) return nullptr;
      obj->Set(key, value);
      SkipWhitespace();
      if (Consume(',')) continue;
      if (Consume('}')) return obj;
      return nullptr;
    }
    return nullptr;
  }

  ValuePtr ParseArray(int depth) {
    if (!Consume('[')) return nullptr;
    auto arr = Value::Array();
    SkipWhitespace();
    if (Consume(']')) return arr;
    while (pos_ < text_.size()) {
      auto value = ParseValue(depth + 1);
      if (!value) return nullptr;
      arr->Push(value);
      SkipWhitespace();
      if (Consume(',')) continue;
      if (Consume(']')) return arr;
      return nullptr;
    }
    return nullptr;
  }

  bool ParseString(std::string* out) {
    if (!Consume('"')) return false;
    out->clear();
    while (pos_ < text_.size()) {
      char c = text_[pos_++];
      if (c == '"') return true;
      if (c == '\\') {
        if (pos_ >= text_.size()) return false;
        char esc = text_[pos_++];
        switch (esc) {
          case '"': out->push_back('"'); break;
          case '\\': out->push_back('\\'); break;
          case '/': out->push_back('/'); break;
          case 'b': out->push_back('\b'); break;
          case 'f': out->push_back('\f'); break;
          case 'n': out->push_back('\n'); break;
          case 'r': out->push_back('\r'); break;
          case 't': out->push_back('\t'); break;
          case 'u': {
            // Decode a single \uXXXX unit; surrogate pairs become UTF-8.
            std::string hex;
            hex.reserve(4);
            for (int i = 0; i < 4; ++i) {
              if (pos_ >= text_.size()) return false;
              char h = text_[pos_++];
              if (!((h >= '0' && h <= '9') || (h >= 'a' && h <= 'f') || (h >= 'A' && h <= 'F')))
                return false;
              hex.push_back(h);
            }
            uint32_t cp = static_cast<uint32_t>(std::strtoul(hex.c_str(), nullptr, 16));
            if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 1 < text_.size() &&
                text_[pos_] == '\\' && text_[pos_ + 1] == 'u') {
              pos_ += 2;
              std::string hex2;
              hex2.reserve(4);
              for (int i = 0; i < 4; ++i) {
                if (pos_ >= text_.size()) return false;
                char h = text_[pos_++];
                if (!((h >= '0' && h <= '9') || (h >= 'a' && h <= 'f') || (h >= 'A' && h <= 'F')))
                  return false;
                hex2.push_back(h);
              }
              uint32_t lo = static_cast<uint32_t>(std::strtoul(hex2.c_str(), nullptr, 16));
              if (lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
              } else {
                AppendUtf8(0xFFFD, out);
                cp = lo;
              }
            } else if (cp >= 0xD800 && cp <= 0xDFFF) {
              cp = 0xFFFD;  // Lone surrogate.
            }
            AppendUtf8(cp, out);
            break;
          }
          default:
            return false;
        }
      } else {
        out->push_back(c);
      }
      if (out->size() > 1024u * 1024u) return false;  // Sanity cap.
    }
    return false;  // Unterminated.
  }

  static void AppendUtf8(uint32_t cp, std::string* out) {
    if (cp <= 0x7F) {
      out->push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
      out->push_back(static_cast<char>(0xC0 | (cp >> 6)));
      out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
      out->push_back(static_cast<char>(0xE0 | (cp >> 12)));
      out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
      out->push_back(static_cast<char>(0xF0 | (cp >> 18)));
      out->push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
      out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
      out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
  }

  ValuePtr ParseNumber() {
    size_t start = pos_;
    if (Peek('-')) ++pos_;
    bool digits = false;
    while (pos_ < text_.size()) {
      char c = text_[pos_];
      if (c >= '0' && c <= '9') { digits = true; ++pos_; }
      else if (c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') ++pos_;
      else break;
    }
    if (!digits) return nullptr;
    std::string token = text_.substr(start, pos_ - start);
    char* end = nullptr;
    double v = std::strtod(token.c_str(), &end);
    if (end != token.c_str() + token.size()) return nullptr;
    if (std::isnan(v) || std::isinf(v)) return nullptr;
    return Value::Number(v);
  }

  const std::string& text_;
  size_t pos_ = 0;
};

}  // namespace

ValuePtr Value::Bool(bool v) {
  auto p = std::make_shared<Value>();
  p->type_ = Type::kBool;
  p->bool_ = v;
  return p;
}

ValuePtr Value::Number(double v) {
  auto p = std::make_shared<Value>();
  p->type_ = Type::kNumber;
  p->number_ = v;
  return p;
}

ValuePtr Value::Int(int64_t v) {
  auto p = std::make_shared<Value>();
  p->type_ = Type::kNumber;
  p->number_ = static_cast<double>(v);
  return p;
}

ValuePtr Value::String(const std::string& v) {
  auto p = std::make_shared<Value>();
  p->type_ = Type::kString;
  p->string_ = v;
  return p;
}

ValuePtr Value::Array() {
  auto p = std::make_shared<Value>();
  p->type_ = Type::kArray;
  return p;
}

ValuePtr Value::Object() {
  auto p = std::make_shared<Value>();
  p->type_ = Type::kObject;
  return p;
}

bool Value::AsBool(bool fallback) const {
  return type_ == Type::kBool ? bool_ : fallback;
}

double Value::AsNumber(double fallback) const {
  return type_ == Type::kNumber ? number_ : fallback;
}

int64_t Value::AsInt(int64_t fallback) const {
  if (type_ != Type::kNumber) return fallback;
  if (std::isnan(number_) || std::isinf(number_)) return fallback;
  return static_cast<int64_t>(number_);
}

std::string Value::AsString(const std::string& fallback) const {
  return type_ == Type::kString ? string_ : fallback;
}

size_t Value::Size() const {
  return type_ == Type::kArray ? array_.size() : 0;
}

ValuePtr Value::At(size_t index) const {
  if (type_ != Type::kArray || index >= array_.size()) return Null();
  return array_[index];
}

void Value::Push(ValuePtr v) {
  if (type_ == Type::kArray && v) array_.push_back(v);
}

bool Value::Has(const std::string& key) const {
  if (type_ != Type::kObject) return false;
  for (const auto& m : object_) {
    if (m.first == key) return true;
  }
  return false;
}

ValuePtr Value::Get(const std::string& key) const {
  if (type_ != Type::kObject) return Null();
  for (const auto& m : object_) {
    if (m.first == key) return m.second ? m.second : Null();
  }
  return Null();
}

void Value::Set(const std::string& key, ValuePtr v) {
  if (type_ != Type::kObject || !v) return;
  for (auto& m : object_) {
    if (m.first == key) {
      m.second = v;
      return;
    }
  }
  object_.emplace_back(key, v);
}

ValuePtr Value::Parse(const std::string& text) {
  if (text.empty() || text.size() > kMaxInput) return nullptr;
  Parser parser(text);
  return parser.Run();
}

void Value::EscapeString(const std::string& s, std::string* out) const {
  out->push_back('"');
  for (char c : s) {
    unsigned char u = static_cast<unsigned char>(c);
    switch (c) {
      case '"': *out += "\\\""; break;
      case '\\': *out += "\\\\"; break;
      case '\b': *out += "\\b"; break;
      case '\f': *out += "\\f"; break;
      case '\n': *out += "\\n"; break;
      case '\r': *out += "\\r"; break;
      case '\t': *out += "\\t"; break;
      default:
        if (u < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", u);
          *out += buf;
        } else {
          out->push_back(c);
        }
    }
  }
  out->push_back('"');
}

void Value::SerializeTo(std::string* out, int indent, int depth) const {
  if (depth > kMaxDepth) {
    *out += "null";
    return;
  }
  switch (type_) {
    case Type::kNull: *out += "null"; break;
    case Type::kBool: *out += bool_ ? "true" : "false"; break;
    case Type::kNumber: {
      double v = number_;
      if (std::isnan(v) || std::isinf(v)) {
        *out += "null";
        break;
      }
      if (v == static_cast<double>(static_cast<int64_t>(v)) && std::fabs(v) < 1e15) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%lld",
                      static_cast<long long>(static_cast<int64_t>(v)));
        *out += buf;
      } else {
        char buf[40];
        std::snprintf(buf, sizeof(buf), "%.9g", v);
        *out += buf;
      }
      break;
    }
    case Type::kString:
      EscapeString(string_, out);
      break;
    case Type::kArray: {
      *out += '[';
      bool first = true;
      for (const auto& v : array_) {
        if (!first) *out += ',';
        first = false;
        if (indent > 0) {
          *out += '\n';
          *out += std::string(static_cast<size_t>(indent) * (depth + 1), ' ');
        }
        if (v) v->SerializeTo(out, indent, depth + 1);
        else *out += "null";
      }
      if (!first && indent > 0) {
        *out += '\n';
        *out += std::string(static_cast<size_t>(indent) * depth, ' ');
      }
      *out += ']';
      break;
    }
    case Type::kObject: {
      *out += '{';
      bool first = true;
      for (const auto& m : object_) {
        if (!first) *out += ',';
        first = false;
        if (indent > 0) {
          *out += '\n';
          *out += std::string(static_cast<size_t>(indent) * (depth + 1), ' ');
        }
        EscapeString(m.first, out);
        *out += ':';
        if (indent > 0) *out += ' ';
        if (m.second) m.second->SerializeTo(out, indent, depth + 1);
        else *out += "null";
      }
      if (!first && indent > 0) {
        *out += '\n';
        *out += std::string(static_cast<size_t>(indent) * depth, ' ');
      }
      *out += '}';
      break;
    }
  }
}

std::string Value::Serialize() const {
  std::string out;
  SerializeTo(&out, 0, 0);
  return out;
}

std::string Value::SerializePretty() const {
  std::string out;
  SerializeTo(&out, 2, 0);
  return out;
}

ValuePtr MakeString(const std::string& v) { return Value::String(v); }
ValuePtr MakeInt(int64_t v) { return Value::Int(v); }
ValuePtr MakeBool(bool v) { return Value::Bool(v); }
ValuePtr MakeDouble(double v) { return Value::Number(v); }

}  // namespace json
}  // namespace odr
