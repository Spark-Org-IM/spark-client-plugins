#include <cstdio>
#include <string>

#include <nlohmann/json.hpp>

#include "home/view.h"

namespace {

int Fail(const char* message) {
  std::fprintf(stderr, "home test failed: %s\n", message);
  return 1;
}

const nlohmann::json kSite = {{"name", "Spark ORG"}};
const nlohmann::json kPicks = nlohmann::json::parse(R"({
  "max": 5, "picks": ["launch"],
  "items": [{"slug": "launch", "title": "站点上线"}]})");
const nlohmann::json kLatest = nlohmann::json::parse(R"({
  "items": [
    {"slug": "launch", "title": "站点上线",
     "date": {"start": "2026-11-29", "accuracy": "day"}},
    {"slug": "meetup", "title": "线下活动",
     "url": "/news#server-meetup",
     "date": {"start": "2026-11-01", "accuracy": "month"}}
  ]})");

}  // namespace

int main() {
  const nlohmann::json home =
      spark::home_ext::HomeView(kSite, kPicks, kLatest, "zh-cn");
  if (home.value("type", "") != "list") return Fail("home type");
  if (home.value("title", "") != "Spark ORG") return Fail("site name");
  const auto& items = home.at("items");
  if (items.size() != 2) return Fail("picks deduped with latest");
  if (items.at(0).value("id", "") != "news:launch") return Fail("pick id");
  if (items.at(0).value("badge", "") != "置顶") return Fail("pinned badge");
  if (items.at(1).value("id", "") != "news:meetup") return Fail("latest id");
  if (items.at(1).value("subtitle", "") != "2026-11") {
    return Fail("latest date accuracy");
  }
  if (items.at(0).value("url", "") != "/news#news-launch") {
    return Fail("pick url fallback");
  }
  if (items.at(1).value("url", "") != "/news#server-meetup") {
    return Fail("latest url from index");
  }

  const nlohmann::json detail = spark::home_ext::DetailView(
      "launch",
      {{"slug", "launch"},
       {"title", "站点上线"},
       {"desc", "<p>正文</p>"},
       {"url", "/news#news-launch"},
       {"date", {{"start", "2026-11-29"}, {"accuracy", "day"}}},
       {"images", nlohmann::json::array()},
       {"active", true}},
      "zh-cn", 80);
  if (detail.value("item", "") != "news:launch") return Fail("detail id");
  if (detail.value("type", "") != "detail") return Fail("detail type");

  std::printf("home extension tests passed\n");
  return 0;
}
