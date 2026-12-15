// ODRYSS - Search engine registry implementation.
#include "navigation/search_engines.h"

#include "util/strings.h"

namespace odr {

const std::vector<SearchEngine>& BuiltInSearchEngines() {
  static const std::vector<SearchEngine> engines = {
      {"google", "Google",
       "https://www.google.com/search?q=%s",
       "https://suggestqueries.google.com/complete/search?client=firefox&q=%s"},
      {"duckduckgo", "DuckDuckGo",
       "https://duckduckgo.com/?q=%s",
       "https://duckduckgo.com/ac/?q=%s&type=list"},
      {"bing", "Bing",
       "https://www.bing.com/search?q=%s",
       "https://api.bing.com/osjson.aspx?query=%s"},
      {"startpage", "Startpage",
       "https://www.startpage.com/sp/search?query=%s",
       ""},
      {"ecosia", "Ecosia",
       "https://www.ecosia.org/search?q=%s",
       ""},
      {"brave", "Brave Search",
       "https://search.brave.com/search?q=%s",
       ""},
  };
  return engines;
}

const SearchEngine* FindSearchEngine(const std::string& id) {
  for (const auto& e : BuiltInSearchEngines()) {
    if (e.id == id) return &e;
  }
  return nullptr;
}

std::string DefaultSearchEngineId() {
  return "google";
}

}  // namespace odr
