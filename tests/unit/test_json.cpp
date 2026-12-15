// ODRYSS - JSON unit tests.
#include "util/json.h"

#include "test_main.h"

namespace odr {
namespace {
using json::Value;
}

ODR_TEST(json_parse_object) {
  auto v = Value::Parse(R"({"a":1,"b":"two","c":[true,null]})");
  ODR_EXPECT(v != nullptr);
  ODR_EXPECT(v->IsObject());
  ODR_EXPECT(v->Get("a")->AsInt() == 1);
  ODR_EXPECT(v->Get("b")->AsString() == "two");
  ODR_EXPECT(v->Get("c")->Size() == 2);
  ODR_EXPECT(v->Get("c")->At(0)->AsBool() == true);
  ODR_EXPECT(v->Get("c")->At(1)->IsNull());
}

ODR_TEST(json_parse_escapes) {
  auto v = Value::Parse(R"({"s":"line\nbreak \"quoted\" \u0041é"})");
  ODR_EXPECT(v != nullptr);
  std::string s = v->Get("s")->AsString();
  ODR_EXPECT(s.find('\n') != std::string::npos);
  ODR_EXPECT(s.find("\"quoted\"") != std::string::npos);
  ODR_EXPECT(s.find("A") != std::string::npos);
  ODR_EXPECT(s.find("\xC3\xA9") != std::string::npos);  // é UTF-8.
}

ODR_TEST(json_parse_rejects_malformed) {
  ODR_EXPECT(Value::Parse("{") == nullptr);
  ODR_EXPECT(Value::Parse("{\"a\":}") == nullptr);
  ODR_EXPECT(Value::Parse("not json") == nullptr);
  ODR_EXPECT(Value::Parse("") == nullptr);
  ODR_EXPECT(Value::Parse("[1,]") == nullptr);
  ODR_EXPECT(Value::Parse("{\"a\":1}trailing") == nullptr);
}

ODR_TEST(json_roundtrip) {
  auto obj = Value::Object();
  obj->Set("id", json::MakeInt(42));
  obj->Set("name", json::MakeString("odryss"));
  obj->Set("flag", json::MakeBool(true));
  auto arr = Value::Array();
  arr->Push(json::MakeDouble(1.5));
  obj->Set("nums", arr);

  std::string text = obj->Serialize();
  auto back = Value::Parse(text);
  ODR_EXPECT(back != nullptr);
  ODR_EXPECT(back->Get("id")->AsInt() == 42);
  ODR_EXPECT(back->Get("name")->AsString() == "odryss");
  ODR_EXPECT(back->Get("nums")->At(0)->AsNumber() == 1.5);
}

ODR_TEST(json_escapes_control_chars) {
  auto v = Value::String("a\"b\\c\nd\te");
  std::string text = v->Serialize();
  ODR_EXPECT(text.find("\\\"") != std::string::npos);
  ODR_EXPECT(text.find("\\\\") != std::string::npos);
  ODR_EXPECT(text.find("\\n") != std::string::npos);
  auto back = Value::Parse(text);
  ODR_EXPECT(back != nullptr);
  ODR_EXPECT(back->AsString() == "a\"b\\c\nd\te");
}

ODR_TEST(json_missing_keys_safe) {
  auto v = Value::Object();
  ODR_EXPECT(v->Get("missing")->IsNull());
  ODR_EXPECT(v->Get("missing")->AsInt(7) == 7);
  ODR_EXPECT(v->Get("missing")->AsString("dflt") == "dflt");
  ODR_EXPECT(!v->Has("missing"));
}

}  // namespace odr
