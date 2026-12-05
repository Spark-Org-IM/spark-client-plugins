#include <cstdio>
#include <string>

#include <nlohmann/json.hpp>

#include "contact/view.h"

namespace {

int Fail(const char* message) {
  std::fprintf(stderr, "contact test failed: %s\n", message);
  return 1;
}

const nlohmann::json kPage = nlohmann::json::parse(R"({
  "count": 1, "total": 1, "limit": 20, "offset": 0, "hasMore": false,
  "items": [
    {"slug": "jianyin", "name": "Jianyin Li", "title": "Maintainer",
     "url": "/contact#contact-jianyin", "priority": 1}
  ]})");

const nlohmann::json kSearch = nlohmann::json::parse(R"({
  "endpoint": "/api/v2/{lang}/search.json", "query": "jian",
  "kinds": ["contact"], "total": 1, "count": 1, "limit": 20, "offset": 0,
  "hasMore": false,
  "groups": {
    "contact": {
      "kind": "contact", "count": 1,
      "items": [
        {"slug": "jianyin", "name": "Jianyin Li", "title": "Maintainer",
         "url": "/contact#contact-jianyin", "priority": 2}
      ]
    }
  }})");

const nlohmann::json kItem = nlohmann::json::parse(R"({
  "slug": "jianyin", "name": "Jianyin Li", "title": "Maintainer",
  "url": "/contact#contact-jianyin", "priority": 1,
  "tel": ["+86 000"], "email": ["me@example.org"],
  "homepage": [{"name": "Blog", "url": "https://example.org"}],
  "telExtra": [], "emailExtra": ["alt@example.org"],
  "social": [{"name": "GitHub", "url": "https://github.com/example"}],
  "homepageExtra": [], "pgpFingerprint": "AAAA BBBB",
  "user": {"name": "Jianyin Li", "handle": "jianyin",
           "avatar": "assets/uploads/avatars/admin.jpg"},
  "pgpKey": "-----BEGIN PGP PUBLIC KEY BLOCK-----\n...\n-----END PGP PUBLIC KEY BLOCK-----"})");

}  // namespace

int main() {
  const nlohmann::json list =
      spark::contact_ext::ListView(kPage, "zh-cn");
  if (list.value("type", "") != "list") return Fail("list type");
  if (list.value("title", "") != "联系") return Fail("list title");
  if (list.at("items").size() != 1) return Fail("list items");
  if (list.at("items").at(0).value("title", "") != "Jianyin Li") {
    return Fail("item title");
  }
  if (list.at("items").at(0).value("subtitle", "") != "Maintainer") {
    return Fail("item subtitle");
  }
  if (list.at("items").at(0).value("url", "") != "/contact#contact-jianyin") {
    return Fail("item url");
  }
  if (list.at("input").value("key", "") != "q") return Fail("input key");
  if (!list.at("input").value("value", "").empty()) {
    return Fail("initial input value");
  }
  if (list.contains("next")) return Fail("last page has a cursor");

  nlohmann::json more = kPage;
  more["hasMore"] = true;
  if (spark::contact_ext::ListView(more, "en-us").value("next", "") != "20") {
    return Fail("next cursor");
  }

  // The cross-kind search response is unwrapped into the contact page shape,
  // and the typed query travels back in the input field.
  const nlohmann::json search = spark::contact_ext::ListView(
      spark::contact_ext::SearchPage(kSearch), "zh-cn", "jian");
  if (search.at("items").size() != 1) return Fail("search items");
  if (search.at("items").at(0).value("title", "") != "Jianyin Li") {
    return Fail("search item title");
  }
  if (search.at("input").value("value", "") != "jian") {
    return Fail("search input value");
  }
  nlohmann::json search_more = kSearch;
  search_more["hasMore"] = true;
  if (spark::contact_ext::ListView(spark::contact_ext::SearchPage(search_more),
                                   "en-us", "jian")
          .value("next", "") != "20") {
    return Fail("search next cursor");
  }

  const nlohmann::json detail =
      spark::contact_ext::DetailView(kItem, "zh-cn", 80,
                                     "https://spark.example.org/");
  if (detail.value("type", "") != "detail") return Fail("detail type");
  if (detail.value("item", "") != "jianyin") return Fail("detail item");
  if (detail.value("title", "") != "Jianyin Li") return Fail("detail title");
  if (detail.value("url", "") != "/contact#contact-jianyin") {
    return Fail("detail url");
  }
  if (!detail.contains("pgp_key") || detail.at("pgp_key").get<std::string>().empty()) {
    return Fail("detail pgp_key");
  }
  const auto& meta = detail.at("meta");
  bool phone = false;
  bool email = false;
  bool fingerprint = false;
  bool account = false;
  bool avatar = false;
  for (const auto& entry : meta) {
    const std::string label = entry.value("label", "");
    const std::string value = entry.value("value", "");
    if (label == "电话" && value.find("+86 000") != std::string::npos) phone = true;
    if (label == "邮箱" && value.find("alt@example.org") != std::string::npos) {
      email = true;
    }
    if (label == "PGP" && value == "AAAA BBBB") fingerprint = true;
    if (label == "账号" && value == "Jianyin Li (@jianyin)") account = true;
    if (label == "头像" &&
        value == "https://spark.example.org/assets/uploads/avatars/admin.jpg") {
      avatar = true;
    }
  }
  if (!phone || !email || !fingerprint || !account || !avatar) {
    return Fail("detail meta");
  }

  // Without a host address the avatar stays the site-relative path.
  const nlohmann::json relative =
      spark::contact_ext::DetailView(kItem, "en-us", 80);
  bool relative_avatar = false;
  for (const auto& entry : relative.at("meta")) {
    if (entry.value("label", "") == "Avatar" &&
        entry.value("value", "") == "assets/uploads/avatars/admin.jpg") {
      relative_avatar = true;
    }
  }
  if (!relative_avatar) return Fail("relative avatar");

  if (spark::contact_ext::ErrorView("boom").value("type", "") != "error") {
    return Fail("error view");
  }

  std::printf("contact extension tests passed\n");
  return 0;
}
