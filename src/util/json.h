// ODRYSS - Minimal JSON value, parser and serializer.
//
// Purpose-built for the browser-process <-> UI bridge. Controlled payloads,
// no external dependencies, safe against malformed input (bounded depth,
// bounded size). Not a general-purpose JSON library.
#ifndef ODRYSS_UTIL_JSON_H_
#define ODRYSS_UTIL_JSON_H_

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace odr {
namespace json {

class Value;
using ValuePtr = std::shared_ptr<Value>;

enum class Type { kNull, kBool, kNumber, kString, kArray, kObject };

/// Ordered object member (keeps stable serialization order).
using Member = std::pair<std::string, ValuePtr>;

class Value {
 public:
  Value() = default;

  static ValuePtr Null() { return std::make_shared<Value>(); }
  static ValuePtr Bool(bool v);
  static ValuePtr Number(double v);
  static ValuePtr Int(int64_t v);
  static ValuePtr String(const std::string& v);
  static ValuePtr Array();
  static ValuePtr Object();

  Type type() const { return type_; }

  bool IsNull() const { return type_ == Type::kNull; }
  bool IsBool() const { return type_ == Type::kBool; }
  bool IsNumber() const { return type_ == Type::kNumber; }
  bool IsString() const { return type_ == Type::kString; }
  bool IsArray() const { return type_ == Type::kArray; }
  bool IsObject() const { return type_ == Type::kObject; }

  bool AsBool(bool fallback = false) const;
  double AsNumber(double fallback = 0.0) const;
  int64_t AsInt(int64_t fallback = 0) const;
  std::string AsString(const std::string& fallback = "") const;

  // Array access.
  size_t Size() const;
  ValuePtr At(size_t index) const;  // Null() when out of range.
  void Push(ValuePtr v);

  // Object access.
  bool Has(const std::string& key) const;
  ValuePtr Get(const std::string& key) const;  // Null() when missing.
  void Set(const std::string& key, ValuePtr v);
  const std::vector<Member>& members() const { return object_; }

  /// Parses |text|. Returns nullptr on malformed input.
  static ValuePtr Parse(const std::string& text);

  /// Serializes compactly (no whitespace).
  std::string Serialize() const;
  /// Serializes with 2-space indentation.
  std::string SerializePretty() const;

 private:
  void SerializeTo(std::string* out, int indent, int depth) const;
  void EscapeString(const std::string& s, std::string* out) const;

  Type type_ = Type::kNull;
  bool bool_ = false;
  double number_ = 0.0;
  std::string string_;
  std::vector<ValuePtr> array_;
  std::vector<Member> object_;
};

/// Convenience helpers for bridge payloads.
ValuePtr MakeString(const std::string& v);
ValuePtr MakeInt(int64_t v);
ValuePtr MakeBool(bool v);
ValuePtr MakeDouble(double v);

}  // namespace json
}  // namespace odr

#endif  // ODRYSS_UTIL_JSON_H_
