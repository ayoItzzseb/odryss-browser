// ODRYSS - Search engine registry tests.
#include "navigation/search_engines.h"

#include "tests/unit/test_main.h"

namespace odr {

ODR_TEST(search_engines_registry) {
  const auto& engines = BuiltInSearchEngines();
  ODR_EXPECT(engines.size() >= 5);
  ODR_EXPECT(FindSearchEngine("google") != nullptr);
  ODR_EXPECT(FindSearchEngine("duckduckgo") != nullptr);
  ODR_EXPECT(FindSearchEngine("nonexistent-engine") == nullptr);
  ODR_EXPECT(DefaultSearchEngineId() == "google");
}

ODR_TEST(search_engines_have_placeholders) {
  for (const auto& e : BuiltInSearchEngines()) {
    ODR_EXPECT(e.search.find("%s") != std::string::npos);
    ODR_EXPECT(!e.id.empty());
    ODR_EXPECT(!e.name.empty());
  }
}

}  // namespace odr
