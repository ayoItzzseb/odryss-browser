// ODRYSS - Filter rule parser tests (Adblock subset).
#include "privacy/filter_rules.h"

#include "tests/unit/test_main.h"

namespace odr {

ODR_TEST(filter_simple_host_rule) {
  FilterRuleSet set;
  ODR_EXPECT(set.AddLine("||ads.example.com^"));
  auto m = set.Match("https://ads.example.com/banner.js", "https://site.org",
                     true, FilterResourceType::kScript);
  ODR_EXPECT(m.blocked);
  ODR_EXPECT(m.matched_filter == "||ads.example.com^");
}

ODR_TEST(filter_subdomain_coverage) {
  FilterRuleSet set;
  set.AddLine("||example.net^");
  auto m = set.Match("https://cdn.example.net/adx/image.png", "https://site.org",
                     true, FilterResourceType::kImage);
  ODR_EXPECT(m.blocked);
}

ODR_TEST(filter_exceptions_beat_blocks) {
  FilterRuleSet set;
  set.AddLine("||example.com^");
  set.AddLine("@@||good.example.com^");
  auto blocked = set.Match("https://www.example.com/x.js", "https://a.org",
                           true, FilterResourceType::kScript);
  ODR_EXPECT(blocked.blocked);

  auto excepted = set.Match("https://good.example.com/x.js", "https://a.org",
                            true, FilterResourceType::kScript);
  ODR_EXPECT(!excepted.blocked);
  ODR_EXPECT(excepted.has_match);
}

ODR_TEST(filter_important_overrides_exception) {
  FilterRuleSet set;
  set.AddLine("@@||example.com^");
  set.AddLine("||example.com^$important");
  auto m = set.Match("https://www.example.com/x.js", "https://a.org", true,
                     FilterResourceType::kScript);
  ODR_EXPECT(m.blocked);
  ODR_EXPECT(m.important);
}

ODR_TEST(filter_type_options) {
  FilterRuleSet set;
  set.AddLine("||example.org^$image");
  auto image_hit = set.Match("https://example.org/pixel.png", "https://a.org",
                             true, FilterResourceType::kImage);
  ODR_EXPECT(image_hit.blocked);

  auto script_miss = set.Match("https://example.org/app.js", "https://a.org",
                               true, FilterResourceType::kScript);
  ODR_EXPECT(!script_miss.blocked);
}

ODR_TEST(filter_party_options) {
  FilterRuleSet set;
  set.AddLine("||tracker.io^$third-party");
  auto third = set.Match("https://tracker.io/t.gif", "https://mysite.org",
                         true, FilterResourceType::kImage);
  ODR_EXPECT(third.blocked);

  auto first = set.Match("https://tracker.io/t.gif", "https://mysite.org",
                         false, FilterResourceType::kImage);
  ODR_EXPECT(!first.blocked);
}

ODR_TEST(filter_generic_pattern) {
  FilterRuleSet set;
  set.AddLine("/ad-banner-*");
  auto m = set.Match("https://cdn.host.com/ad-banner-728x90.png",
                     "https://host.com", true, FilterResourceType::kImage);
  ODR_EXPECT(m.blocked);
}

ODR_TEST(filter_domain_option) {
  FilterRuleSet set;
  set.AddLine("||cdn.io^$domain=example.com|other.org");
  auto on_site = set.Match("https://cdn.io/x.js", "example.com",
                           true, FilterResourceType::kScript);
  ODR_EXPECT(on_site.blocked);

  auto off_site = set.Match("https://cdn.io/x.js", "elsewhere.io",
                            true, FilterResourceType::kScript);
  ODR_EXPECT(!off_site.blocked);
}

ODR_TEST(filter_cosmetic_counted_not_applied) {
  FilterRuleSet set;
  ODR_EXPECT(set.AddLine("example.com##.ad-class"));
  ODR_EXPECT(set.stats().cosmetic_rules == 1);
  ODR_EXPECT(set.Size() == 0);
}

ODR_TEST(filter_unsupported_rejected) {
  FilterRuleSet set;
  ODR_EXPECT(!set.AddLine("/^https?:\\/\\/regex.*$/"));
  ODR_EXPECT(!set.AddLine("example.com^$redirect=noop.js"));
  ODR_EXPECT(!set.AddLine("example.com^$csp=script-src 'none'"));
  ODR_EXPECT(set.stats().unsupported >= 3);
}

ODR_TEST(filter_comments_and_metadata_ignored) {
  FilterRuleSet set;
  ODR_EXPECT(!set.AddLine("! EasyList title"));
  ODR_EXPECT(!set.AddLine("[Adblock Plus 2.0]"));
  ODR_EXPECT(!set.AddLine(""));
  ODR_EXPECT(set.Size() == 0);
}

ODR_TEST(filter_host_extraction) {
  ODR_EXPECT(ExtractHostFromUrl("https://ads.x.com/a/b?c=d") == "ads.x.com");
  ODR_EXPECT(ExtractHostFromUrl("http://user@host.io:8080/p") == "host.io");
  ODR_EXPECT(IsSubdomainOf("a.b.c.com", "c.com"));
  ODR_EXPECT(!IsSubdomainOf("xc.com", "c.com"));
}

}  // namespace odr
