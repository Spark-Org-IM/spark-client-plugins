#include <cstdio>
#include <string>

#include <nlohmann/json.hpp>

#include "contact/members_view.h"

namespace {

int Fail(const char* message) {
  std::fprintf(stderr, "members test failed: %s\n", message);
  return 1;
}

const nlohmann::json kSearch = nlohmann::json::parse(R"({
  "query": "jia", "total": 2, "count": 2, "limit": 1, "offset": 0,
  "hasMore": true,
  "users": [
    {"username": "jianyin", "fullName": "Jianyin Li", "avatar": null,
     "role": "admin", "emails": ["me@example.org"]},
    {"username": "jiayi", "fullName": "", "avatar": null,
     "role": "user", "emails": []}
  ]})");

const nlohmann::json kProfile = nlohmann::json::parse(R"({
  "self": false,
  "user": {
    "username": "jianyin", "fullName": "Jianyin Li", "avatar": null,
    "role": "admin", "lastSeenAt": "2026-12-01 10:00:00",
    "emails": ["me@example.org"], "displayEmail": "me@example.org",
    "pgpPublicKey": "-----BEGIN PGP PUBLIC KEY BLOCK-----\n...\n",
    "pgpFingerprint": "AAAA BBBB", "pgpAlgorithm": "RSA 4096",
    "pgpCreatedAt": "2026-10-07 12:00:00",
    "pgpSelfSignatures": 1, "pgpThirdPartySignatures": 0,
    "pgpRevoked": false
  }})");

}  // namespace

int main() {
  const nlohmann::json list =
      spark::contact_ext::MembersListView(kSearch, "jia", "zh-cn");
  if (list.value("type", "") != "list") return Fail("list type");
  if (list.value("title", "") != "成员") return Fail("list title");
  if (list.at("items").size() != 2) return Fail("list items");
  if (list.at("input").value("key", "") != "q") return Fail("input key");
  if (list.at("input").value("value", "") != "jia") return Fail("input value");
  if (list.value("next", "") != "1") return Fail("next cursor");

  const auto& admin = list.at("items").at(0);
  if (admin.value("title", "") != "Jianyin Li") return Fail("item title");
  if (admin.value("badge", "") != "管理员") return Fail("admin badge");
  if (admin.value("subtitle", "").find("me@example.org") ==
      std::string::npos) {
    return Fail("item subtitle email");
  }
  // A user with no full name falls back to the username.
  if (list.at("items").at(1).value("title", "") != "jiayi") {
    return Fail("fallback title");
  }
  if (list.at("items").at(1).contains("badge")) {
    return Fail("plain member must not have a badge");
  }

  const nlohmann::json detail =
      spark::contact_ext::MemberDetailView(kProfile, "zh-cn");
  if (detail.value("type", "") != "detail") return Fail("detail type");
  if (detail.value("item", "") != "jianyin") return Fail("detail item");
  if (detail.value("title", "") != "Jianyin Li") return Fail("detail title");
  if (!detail.contains("pgp_key")) return Fail("detail pgp_key");
  bool fingerprint = false;
  bool self_sig = false;
  bool created = false;
  for (const auto& entry : detail.at("meta")) {
    const std::string label = entry.value("label", "");
    const std::string value = entry.value("value", "");
    if (label == "PGP" && value.find("AAAA BBBB") != std::string::npos) {
      fingerprint = true;
      if (value.find("自签名 1") != std::string::npos) self_sig = true;
      if (value.find("创建于 2026-10-07 12:00:00") != std::string::npos) {
        created = true;
      }
    }
  }
  if (!fingerprint || !self_sig || !created) return Fail("detail pgp meta");

  if (spark::contact_ext::LoginRequiredView("zh-cn").value("type", "") !=
      "error") {
    return Fail("login required view");
  }
  if (spark::contact_ext::MemberDetailView(nlohmann::json::object(), "zh-cn")
          .value("type", "") != "error") {
    return Fail("bad profile");
  }

  std::printf("members view tests passed\n");
  return 0;
}
