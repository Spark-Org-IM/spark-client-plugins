#include <cstdio>
#include <string>

#include <nlohmann/json.hpp>

#include "search/view.h"

namespace {

int Fail(const char* message) {
  std::fprintf(stderr, "search test failed: %s\n", message);
  return 1;
}

const nlohmann::json kPage = nlohmann::json::parse(R"({
  "query": "spark", "total": 3, "count": 3, "limit": 20, "offset": 0,
  "hasMore": false, "kinds": ["news", "contact", "platform"],
  "groups": {
    "news": {"kind": "news", "count": 1, "items": [
      {"slug": "launch", "title": "上线",
       "date": {"start": "2026-11-29", "accuracy": "day"}}]},
    "contact": {"kind": "contact", "count": 1, "items": [
      {"slug": "jianyin", "name": "Jianyin Li", "title": "Maintainer",
       "snippet": "维护者\n  Spark ORG"}]},
    "platform": {"kind": "platform", "count": 1, "items": [
      {"slug": "im", "name": "Spark IM", "desc": "即时通讯",
       "snippet": "即时通讯平台"}]}
  }})");

const nlohmann::json kPlatform = nlohmann::json::parse(R"({
  "slug": "im", "name": "Spark IM", "desc": "即时通讯",
  "button": "打开", "url": "https://im.example", "priority": 1,
  "pageUrl": "/platform#platform-im"})");

}  // namespace

int main() {
  const nlohmann::json list =
      spark::search_ext::ListView(kPage, "zh-cn", "spark");
  if (list.value("type", "") != "list") return Fail("list type");
  if (!list.contains("input")) return Fail("input node");
  if (list.at("input").value("key", "") != "q") return Fail("input key");
  if (list.at("input").value("value", "") != "spark") {
    return Fail("input value");
  }
  if (list.value("title", "").find("3 条结果") == std::string::npos) {
    return Fail("result count");
  }
  const auto& items = list.at("items");
  if (items.size() != 3) return Fail("flattened items");
  if (items.at(0).value("id", "") != "news:launch") return Fail("news id");
  if (items.at(1).value("id", "") != "contact:jianyin") {
    return Fail("contact id");
  }
  if (items.at(2).value("id", "") != "platform:im") return Fail("platform id");
  // The kind is the badge and the server snippet is the subtitle.
  if (items.at(2).value("badge", "") != "平台") return Fail("kind badge");
  if (items.at(2).value("subtitle", "") != "即时通讯平台") {
    return Fail("snippet subtitle");
  }
  if (items.at(1).value("subtitle", "") != "维护者 Spark ORG") {
    return Fail("flattened snippet");
  }
  // Without a snippet the per-kind metadata is still the fallback.
  if (items.at(0).value("subtitle", "").find("2026-11-29") ==
      std::string::npos) {
    return Fail("date fallback");
  }
  if (list.contains("next")) return Fail("last page has a cursor");

  nlohmann::json more = kPage;
  more["hasMore"] = true;
  if (spark::search_ext::ListView(more, "en-us", "spark").value("next", "") !=
      "20") {
    return Fail("next cursor");
  }

  // A `kind` filter narrows the search; the server echoes it in kinds.
  nlohmann::json scoped = kPage;
  scoped["kinds"] = nlohmann::json::array({"contact"});
  scoped["total"] = 1;
  const nlohmann::json scoped_list =
      spark::search_ext::ListView(scoped, "en-us", "jianyin");
  if (scoped_list.value("title", "") != "Search · Contact · 1 result") {
    return Fail("scoped title");
  }

  const nlohmann::json detail =
      spark::search_ext::DetailView("platform", kPlatform, "zh-cn", 80);
  if (detail.value("type", "") != "detail") return Fail("detail type");
  if (detail.value("item", "") != "platform:im") return Fail("detail id");
  if (detail.value("url", "") != "https://im.example") {
    return Fail("detail url");
  }

  const nlohmann::json empty =
      spark::search_ext::ListView(nlohmann::json::object(), "zh-cn", "");
  if (!empty.at("items").empty()) return Fail("empty result");
  if (empty.value("title", "") != "搜索") return Fail("empty title");

  std::printf("search extension tests passed\n");
  return 0;
}
