// ODRYSS - Omnibox classification unit tests.
#include "navigation/url_utils.h"

#include "tests/unit/test_main.h"

namespace odr {

ODR_TEST(url_plain_domains) {
  auto c = ClassifyInput("example.com", "https://google.com/search?q=%s");
  ODR_EXPECT(c.kind == InputKind::kUrl);
  ODR_EXPECT(c.url == "http://example.com");
}

ODR_TEST(url_with_scheme) {
  auto c = ClassifyInput("https://example.com/path?q=1",
                         "https://google.com/search?q=%s");
  ODR_EXPECT(c.kind == InputKind::kUrl);
  ODR_EXPECT(c.url == "https://example.com/path?q=1");
}

ODR_TEST(url_with_port_and_path) {
  auto c = ClassifyInput("example.com:8080/admin", "https://g.com/?q=%s");
  ODR_EXPECT(c.kind == InputKind::kUrl);
  ODR_EXPECT(c.url == "http://example.com:8080/admin");
}

ODR_TEST(url_localhost_and_ip) {
  auto c1 = ClassifyInput("localhost", "https://g.com/?q=%s");
  ODR_EXPECT(c1.kind == InputKind::kUrl);
  ODR_EXPECT(c1.url == "http://localhost");

  auto c2 = ClassifyInput("192.168.1.10", "https://g.com/?q=%s");
  ODR_EXPECT(c2.kind == InputKind::kUrl);
  ODR_EXPECT(c2.url == "http://192.168.1.10");
}

ODR_TEST(search_queries) {
  auto c1 = ClassifyInput("best coffee 2026", "https://g.com/?q=%s");
  ODR_EXPECT(c1.kind == InputKind::kSearch);
  ODR_EXPECT(c1.url == "https://g.com/?q=best+coffee+2026");

  auto c2 = ClassifyInput("what is a browser", "https://g.com/?q=%s");
  ODR_EXPECT(c2.kind == InputKind::kSearch);

  auto c3 = ClassifyInput("how to.cook rice", "https://g.com/?q=%s");
  ODR_EXPECT(c3.kind == InputKind::kSearch);  // Space => search.
}

ODR_TEST(internal_pages) {
  auto c1 = ClassifyInput("odrss://settings", "https://g.com/?q=%s");
  ODR_EXPECT(c1.kind == InputKind::kInternal);
  ODR_EXPECT(c1.url == "odrss://settings");

  ODR_EXPECT(IsInternalUrl("odrss://start"));
  ODR_EXPECT(!IsInternalUrl("https://example.com"));
}

ODR_TEST(unknown_tlds_fall_back_to_search) {
  auto c = ClassifyInput("xyzzy-not-a-tld-12345", "https://g.com/?q=%s");
  ODR_EXPECT(c.kind == InputKind::kSearch);
}

ODR_TEST(windows_paths) {
  auto c = ClassifyInput("C:\\Users\\test\\file.txt", "https://g.com/?q=%s");
  ODR_EXPECT(c.kind == InputKind::kFile);
}

ODR_TEST(host_suffix_matching) {
  ODR_EXPECT(HostMatchesSuffix("ads.example.com", "example.com"));
  ODR_EXPECT(HostMatchesSuffix("example.com", "example.com"));
  ODR_EXPECT(!HostMatchesSuffix("notexample.com", "example.com"));
  ODR_EXPECT(!HostMatchesSuffix("example.org", "example.com"));
}

ODR_TEST(url_host_extraction) {
  ODR_EXPECT(UrlHost("https://www.Example.COM/path") == "www.example.com");
  ODR_EXPECT(UrlHost("http://user:pass@host.example.org:8080/x") ==
             "host.example.org");
  ODR_EXPECT(UrlHost("odrss://settings/page") == "settings");
  ODR_EXPECT(UrlHost("not-a-url") == "");
}

ODR_TEST(odryss_to_loopback_mapping) {
  const std::string base = "http://127.0.0.1:52341";
  ODR_EXPECT(OdryssUrlToLoopbackUrl(base, "odrss://settings") ==
             base + "/settings/index.html");
  ODR_EXPECT(OdryssUrlToLoopbackUrl(base, "odrss://start") ==
             base + "/start/index.html");
  ODR_EXPECT(OdryssUrlToLoopbackUrl(base, "odrss://settings#updates") ==
             base + "/settings/index.html#updates");
  ODR_EXPECT(OdryssUrlToLoopbackUrl(base, "odrss://error?code=7&url=x") ==
             base + "/error/index.html?code=7&url=x");
  ODR_EXPECT(OdryssUrlToLoopbackUrl(base, "odrss://favicons/logo.png") ==
             base + "/favicons/logo.png");
  ODR_EXPECT(OdryssUrlToLoopbackUrl(base, "odrss://chrome:0/") ==
             base + "/chrome/index.html");
  ODR_EXPECT(OdryssUrlToLoopbackUrl(base, "odrss://") ==
             base + "/start/index.html");
  // Traversal is rejected by the mapper (the server re-checks too).
  ODR_EXPECT(OdryssUrlToLoopbackUrl(base, "odrss://settings/../../win.ini") ==
             base + "/settings/index.html");
}

ODR_TEST(odryss_to_loopback_passthrough) {
  const std::string base = "http://127.0.0.1:52341";
  // Non-odrss URLs and the no-server case pass through unchanged.
  ODR_EXPECT(OdryssUrlToLoopbackUrl(base, "https://example.com/a?b=c") ==
             "https://example.com/a?b=c");
  ODR_EXPECT(OdryssUrlToLoopbackUrl("", "odrss://settings") == "odrss://settings");
}

ODR_TEST(loopback_to_odryss_mapping) {
  const std::string base = "http://127.0.0.1:52341";
  ODR_EXPECT(LoopbackUrlToOdryssUrl(base, base + "/settings/index.html") ==
             "odrss://settings");
  ODR_EXPECT(LoopbackUrlToOdryssUrl(base, base + "/settings/index.html#updates") ==
             "odrss://settings#updates");
  ODR_EXPECT(LoopbackUrlToOdryssUrl(base, base + "/error/index.html?code=7") ==
             "odrss://error?code=7");
  ODR_EXPECT(LoopbackUrlToOdryssUrl(base, base + "/favicons/logo.png") ==
             "odrss://favicons/logo.png");
  // Different ports/hosts and external URLs are not canonicalized.
  ODR_EXPECT(LoopbackUrlToOdryssUrl(base, "http://127.0.0.1:9999/settings/index.html") ==
             "http://127.0.0.1:9999/settings/index.html");
  ODR_EXPECT(LoopbackUrlToOdryssUrl(base, "https://example.com/") ==
             "https://example.com/");
  ODR_EXPECT(LoopbackUrlToOdryssUrl("", base + "/settings/index.html") ==
             base + "/settings/index.html");
}

ODR_TEST(loopback_round_trip) {
  const std::string base = "http://127.0.0.1:52341";
  const char* pages[] = {"odrss://settings", "odrss://start",
                         "odrss://settings#updates", "odrss://history"};
  for (const char* page : pages) {
    std::string mapped = OdryssUrlToLoopbackUrl(base, page);
    std::string canonical = LoopbackUrlToOdryssUrl(base, mapped);
    ODR_EXPECT(canonical == page);
  }
}

}  // namespace odr
