#include <cstdio>
#include <string>

#include <nlohmann/json.hpp>

#include "common/text.h"
#include "platform/view.h"

namespace {

int Fail(const char* message) {
  std::fprintf(stderr, "platform test failed: %s\n", message);
  return 1;
}

const nlohmann::json kPage = nlohmann::json::parse(R"({
  "count": 2, "total": 2, "limit": 20, "offset": 0, "hasMore": false,
  "items": [
    {"slug": "im", "name": "Spark IM", "desc": "即时通讯",
     "button": "打开", "url": "https://im.example", "priority": 1,
     "pageUrl": "/platform#platform-im"},
    {"slug": "org", "name": "Spark ORG", "desc": "组织主页",
     "button": "访问", "url": "https://org.example", "priority": 2,
     "pageUrl": "/platform#platform-org"}
  ]})");

}  // namespace

int main() {
  const nlohmann::json list =
      spark::platform_ext::ListView(kPage, "zh-cn", "");
  if (list.value("type", "") != "list") return Fail("list type");
  if (list.value("title", "") != "平台") return Fail("list title");
  if (!list.contains("input")) return Fail("input node");
  if (list.at("input").value("key", "") != "q") return Fail("input key");
  if (!list.at("input").at("label").is_object()) return Fail("input label");
  if (list.at("input").value("value", "unset") != "") {
    return Fail("empty query value");
  }
  if (!list.contains("items") || list.at("items").size() != 2) {
    return Fail("list items");
  }
  const auto& first = list.at("items").at(0);
  if (first.value("id", "") != "im") return Fail("item id");
  if (first.value("title", "") != "Spark IM") return Fail("item title");
  if (first.value("subtitle", "") != "即时通讯") return Fail("item subtitle");
  if (first.value("url", "") != "https://im.example") return Fail("item url");
  if (list.contains("next")) return Fail("last page has a cursor");

  // A search term is echoed back so the frontend keeps the typed text.
  const nlohmann::json searched =
      spark::platform_ext::ListView(kPage, "zh-cn", "git");
  if (searched.at("input").value("value", "") != "git") {
    return Fail("search value");
  }

  // No match is still a list with the input, not an error page.
  nlohmann::json empty_page = kPage;
  empty_page["items"] = nlohmann::json::array();
  const nlohmann::json empty =
      spark::platform_ext::ListView(empty_page, "en-us", "zzz");
  if (empty.value("type", "") != "list") return Fail("empty list type");
  if (!empty.at("items").empty()) return Fail("empty list items");
  if (empty.at("input").value("value", "") != "zzz") {
    return Fail("empty search value");
  }

  nlohmann::json more = kPage;
  more["hasMore"] = true;
  const nlohmann::json next =
      spark::platform_ext::ListView(more, "en-us", "");
  if (next.value("next", "") != "20") return Fail("next cursor");
  if (next.value("title", "") != "Platforms") return Fail("english title");

  const nlohmann::json item = kPage.at("items").at(0);
  const nlohmann::json detail =
      spark::platform_ext::DetailView(item, "zh-cn", 80);
  if (detail.value("type", "") != "detail") return Fail("detail type");
  if (detail.value("item", "") != "im") return Fail("detail item");
  if (detail.value("title", "") != "Spark IM") return Fail("detail title");
  if (detail.value("url", "") != "https://im.example") {
    return Fail("detail url");
  }
  if (!detail.contains("meta") || detail.at("meta").empty()) {
    return Fail("detail meta");
  }
  const auto& body = detail.at("body");
  if (body.empty() || body.at(0).value("kind", "") != "text") {
    return Fail("detail body");
  }

  // Long text is wrapped to the requested width; no line is wider.
  std::string long_text;
  for (int i = 0; i < 40; ++i) long_text += "平台简介 ";
  const auto lines = spark::plugin_common::WrapText(long_text, 20);
  if (lines.size() < 2) return Fail("text was not wrapped");
  for (const std::string& line : lines) {
    if (spark::plugin_common::DisplayWidth(line) > 20) {
      return Fail("wrapped line too wide");
    }
  }

  const nlohmann::json error = spark::platform_ext::ErrorView("boom");
  if (error.value("type", "") != "error" ||
      error.value("message", "") != "boom") {
    return Fail("error view");
  }

  std::printf("platform extension tests passed\n");
  return 0;
}
