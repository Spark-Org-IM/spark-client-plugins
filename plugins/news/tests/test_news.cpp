#include <cstdio>
#include <string>

#include <nlohmann/json.hpp>

#include "news/view.h"

namespace {

int Fail(const char* message) {
  std::fprintf(stderr, "news test failed: %s\n", message);
  return 1;
}

const nlohmann::json kPage = nlohmann::json::parse(R"({
  "count": 2, "total": 2, "limit": 20, "offset": 0, "hasMore": false,
  "items": [
    {"slug": "site-launch", "title": "站点上线",
     "date": {"start": "2026-11-29T10:00:00", "accuracy": "day"},
     "url": "/news#news-site-launch", "priority": 1, "active": true},
    {"slug": "old", "title": "旧闻",
     "date": {"start": "2025-01-02 03:04:05", "accuracy": "second"},
     "url": "/news#news-old", "priority": 2, "active": false}
  ]})");

const nlohmann::json kItem = nlohmann::json::parse(R"({
  "slug": "site-launch", "title": "站点上线",
  "date": {"start": "2026-11-29T10:00:00", "accuracy": "day"},
  "desc": "<p>第一段</p><p>第二段 &amp; 更多</p>",
  "url": "/news#news-site-launch", "priority": 1, "active": true,
  "place": {"desc": "线上", "geo": "1,2"},
  "images": [{"url": "https://img.example/a.png", "alt": "a"}]})");

}  // namespace

int main() {
  const nlohmann::json list =
      spark::news_ext::ListView(kPage, "zh-cn", "");
  if (list.value("type", "") != "list") return Fail("list type");
  if (list.value("title", "") != "新闻") return Fail("list title");
  if (list.at("input").value("key", "") != "q") return Fail("input key");
  if (!list.at("input").value("value", "").empty()) {
    return Fail("empty input value");
  }
  if (list.at("items").size() != 2) return Fail("list items");
  if (list.at("items").at(0).value("subtitle", "") != "2026-11-29") {
    return Fail("date accuracy");
  }
  if (list.at("items").at(1).value("badge", "") != "停用") {
    return Fail("inactive badge");
  }
  if (list.contains("next")) return Fail("last page has a cursor");

  if (spark::news_ext::ListView(kPage, "en-us", "launch")
          .at("input")
          .value("value", "") != "launch") {
    return Fail("input value");
  }

  nlohmann::json more = kPage;
  more["hasMore"] = true;
  if (spark::news_ext::ListView(more, "en-us", "").value("next", "") != "20") {
    return Fail("next cursor");
  }

  const nlohmann::json detail =
      spark::news_ext::DetailView(kItem, "zh-cn", 80);
  if (detail.value("type", "") != "detail") return Fail("detail type");
  if (detail.value("title", "") != "站点上线") return Fail("detail title");
  if (detail.value("url", "") != "/news#news-site-launch") {
    return Fail("detail url");
  }
  const auto& body = detail.at("body");
  if (body.empty()) return Fail("detail body");
  const std::string text = body.at(0).value("text", "");
  if (text.find("<p>") != std::string::npos) return Fail("html not stripped");
  if (text.find("&amp;") != std::string::npos) return Fail("entities kept");
  if (text.find("第一段") == std::string::npos ||
      text.find("第二段") == std::string::npos) {
    return Fail("body text lost");
  }

  bool place = false;
  bool images = false;
  for (const auto& entry : detail.at("meta")) {
    if (entry.value("label", "") == "地点") place = true;
    if (entry.value("label", "") == "图片") images = true;
  }
  if (!place || !images) return Fail("detail meta");

  std::printf("news extension tests passed\n");
  return 0;
}
