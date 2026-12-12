#include <cstdio>
#include <string>

#include <nlohmann/json.hpp>

#include "account/view.h"

namespace {

int Fail(const char* message) {
  std::fprintf(stderr, "account test failed: %s\n", message);
  return 1;
}

const nlohmann::json kMe = nlohmann::json::parse(R"({
  "user": {
    "username": "jianyin", "display_name": "Jianyin Li", "role": "admin",
    "email": "me@example.org", "email_verified": true,
    "last_login_at": "2026-12-01 09:00:00",
    "visibility": {"searchable": true, "profile": true, "email": false},
    "totp_enabled": true, "twofa_login": false,
    "groups": ["admins"]
  }})");

const nlohmann::json kTokens = nlohmann::json::parse(R"({
  "count": 2,
  "tokens": [
    {"id": 7, "label": "laptop", "kind": "personal",
     "scopes": ["profile.write"],
     "created_at": "2026-12-01 09:00:00", "last_used_at": "2026-12-03 10:00:00",
     "revoked_at": null, "active": true},
    {"id": 3, "label": "ops", "kind": "service", "scopes": [],
     "created_at": "2026-11-01 09:00:00", "last_used_at": null,
     "revoked_at": "2026-11-02 09:00:00", "active": false}
  ]})");

std::string MetaValue(const nlohmann::json& view, const std::string& label) {
  for (const auto& entry : view.at("meta")) {
    if (entry.value("label", "") == label) {
      return entry.value("value", "");
    }
  }
  return {};
}

const nlohmann::json* FieldByKey(const nlohmann::json& view,
                                 const std::string& key) {
  for (const auto& field : view.at("form").at("fields")) {
    if (field.value("key", "") == key) return &field;
  }
  return nullptr;
}

}  // namespace

int main() {
  // /me.json wraps the user; the bare form must behave the same.
  if (spark::account_ext::UnwrapUser(kMe) == nullptr) return Fail("unwrap");
  if (spark::account_ext::UnwrapUser(kMe.at("user")) == nullptr) {
    return Fail("unwrap bare");
  }

  const nlohmann::json profile =
      spark::account_ext::ProfileView(kMe, "zh-cn");
  if (profile.value("type", "") != "detail") return Fail("profile type");
  if (MetaValue(profile, "用户名") != "jianyin") return Fail("profile username");
  if (MetaValue(profile, "邮箱") != "me@example.org（已验证）") {
    return Fail("profile email");
  }
  if (MetaValue(profile, "可见性") != "可被搜索 · 公开资料") {
    return Fail("profile visibility");
  }
  const nlohmann::json* searchable = FieldByKey(profile, "searchable");
  if (searchable == nullptr) return Fail("searchable field");
  if (searchable->value("initial", "") != "true") return Fail("searchable initial");
  const nlohmann::json* email_public = FieldByKey(profile, "email_public");
  if (email_public == nullptr) return Fail("email field");
  if (email_public->value("initial", "") != "false") return Fail("email initial");
  if (FieldByKey(profile, "display_name") == nullptr) return Fail("display field");

  const nlohmann::json security =
      spark::account_ext::SecurityView(kMe, "zh-cn");
  if (security.value("type", "") != "list") return Fail("security type");
  if (security.at("items").size() != 3) return Fail("security items");
  if (MetaValue(security, "两步验证") != "已启用") return Fail("totp meta");

  const nlohmann::json sudo_state = nlohmann::json::parse(
      R"({"required":true,"need":2,"methods":["totp","email"],"points":0})");
  const nlohmann::json recovery = spark::account_ext::SecurityDetailView(
      kMe, "recovery", "zh-cn", "", sudo_state);
  if (FieldByKey(recovery, "sudo_code") == nullptr) {
    return Fail("recovery code field");
  }
  if (FieldByKey(recovery, "sudo_email_code") == nullptr) {
    return Fail("recovery email field");
  }
  if (FieldByKey(recovery, "sudo_password") != nullptr) {
    return Fail("recovery must not ask for a password");
  }
  if (recovery.at("form").value("action", "") != "recovery.regenerate") {
    return Fail("recovery action");
  }

  const nlohmann::json login = spark::account_ext::SecurityDetailView(
      kMe, "login", "zh-cn", "", sudo_state);
  if (login.at("form").value("action", "") != "login.set") return Fail("login action");
  if (FieldByKey(login, "sudo_code") == nullptr) return Fail("login code field");
  const nlohmann::json* require = FieldByKey(login, "require");
  if (require == nullptr || require->value("initial", "") != "false") {
    return Fail("login initial");
  }

  // Not enrolled → the recovery/login pages explain instead of offering a form.
  nlohmann::json no_totp = kMe;
  no_totp["user"]["totp_enabled"] = false;
  const nlohmann::json blocked =
      spark::account_ext::SecurityDetailView(no_totp, "recovery", "zh-cn");
  if (blocked.value("type", "") != "text") return Fail("recovery blocked");

  const nlohmann::json setup = spark::account_ext::TotpSetupView(
      nlohmann::json::parse(R"({"secret":"JBSWY3DPEHPK3PXP",
        "otpauthUrl":"otpauth://totp/x?secret=JBSWY3DPEHPK3PXP","expiresIn":600})"),
      "zh-cn");
  if (!setup.contains("secret_text")) return Fail("setup secret_text");
  if (setup.at("secret_text").get<std::string>().find("JBSWY3DPEHPK3PXP") ==
      std::string::npos) {
    return Fail("setup secret content");
  }
  if (FieldByKey(setup, "code") == nullptr) return Fail("setup code field");

  const nlohmann::json codes = spark::account_ext::CodesView(
      nlohmann::json::parse(R"({"recovery_codes":["aaaa-1111","bbbb-2222"]})"),
      "en-us");
  if (!codes.contains("secret_text")) return Fail("codes secret");
  if (codes.at("secret_text").get<std::string>() != "aaaa-1111\nbbbb-2222") {
    return Fail("codes join");
  }
  if (spark::account_ext::RecoveryCodes(
          nlohmann::json::parse(R"({"codes":"x1 y2  z3"})")) != "x1\ny2\nz3") {
    return Fail("codes whitespace");
  }

  const nlohmann::json tokens =
      spark::account_ext::TokensView(kTokens, "zh-cn");
  if (tokens.value("type", "") != "list") return Fail("tokens type");
  if (tokens.at("items").size() != 2) return Fail("tokens items");
  if (tokens.at("items").at(0).value("title", "") != "laptop") {
    return Fail("token title");
  }
  if (tokens.at("items").at(1).value("badge", "") != "已撤销") {
    return Fail("token badge");
  }
  if (spark::account_ext::FindToken(kTokens, "7") == nullptr) {
    return Fail("find token");
  }
  if (spark::account_ext::FindToken(kTokens, "99") != nullptr) {
    return Fail("find missing token");
  }

  const nlohmann::json detail =
      spark::account_ext::TokenDetailView(*spark::account_ext::FindToken(kTokens, "7"),
                                          "zh-cn");
  if (detail.value("item", "") != "7") return Fail("token detail item");
  if (MetaValue(detail, "作用域") != "profile.write") {
    return Fail("token scopes");
  }
  if (FieldByKey(detail, "confirm") == nullptr) return Fail("token confirm");

  const nlohmann::json created =
      spark::account_ext::TokenCreatedView("spark_abc123", "zh-cn");
  if (created.at("secret_text").get<std::string>() != "spark_abc123") {
    return Fail("token secret");
  }
  if (spark::account_ext::TokenCreatedView("", "zh-cn").contains("secret_text")) {
    return Fail("empty token secret");
  }

  const nlohmann::json values =
      nlohmann::json::parse(R"({"a":"true","b":"false","c":"1"})");
  if (!spark::account_ext::FormBool(values, "a", false)) return Fail("bool true");
  if (spark::account_ext::FormBool(values, "b", true)) return Fail("bool false");
  if (!spark::account_ext::FormBool(values, "c", false)) return Fail("bool one");
  if (!spark::account_ext::FormBool(values, "missing", true)) {
    return Fail("bool fallback");
  }

  if (spark::account_ext::ErrorView("boom").value("type", "") != "error") {
    return Fail("error view");
  }

  std::printf("account extension tests passed\n");
  return 0;
}
