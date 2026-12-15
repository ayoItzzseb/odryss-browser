// ODRYSS - Built-in search engine registry.
#ifndef ODRYSS_NAVIGATION_SEARCH_ENGINES_H_
#define ODRYSS_NAVIGATION_SEARCH_ENGINES_H_

#include <string>
#include <vector>

namespace odr {

struct SearchEngine {
  std::string id;      // Stable key stored in settings ("google", ...).
  std::string name;    // Display name.
  std::string search;  // URL template with %s placeholder.
  std::string suggest; // Optional suggestion endpoint with %s (JSON output).
};

/// Built-in engines (Google default per product decision).
const std::vector<SearchEngine>& BuiltInSearchEngines();

const SearchEngine* FindSearchEngine(const std::string& id);

/// Engine used when the configured id is unknown.
std::string DefaultSearchEngineId();

}  // namespace odr

#endif  // ODRYSS_NAVIGATION_SEARCH_ENGINES_H_
