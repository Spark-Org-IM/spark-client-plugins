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

  // Policy operations use the policy sudo level (default 20). The view shows
  // the state's effective `need`, falling back to `policyLevel`.
  const nlohmann::json policy_sudo = nlohmann::json::parse(
      R"({"required":true,"need":20,"policyLevel":20,"points":0,
          "methods":["totp","email"]})");
  const nlohmann::json policy_view = spark::account_ext::SecurityDetailView(
      kMe, "totp", "zh-cn", "", policy_sudo);
  if (policy_view.dump().find("20 点") == std::string::npos) {
    return Fail("policy sudo need");
  }
  if (FieldByKey(policy_view, "sudo_code") == nullptr ||
      FieldByKey(policy_view, "sudo_email_code") == nullptr) {
    return Fail("policy sudo fields");
  }

  const nlohmann::json app_sudo = nlohmann::json::parse(
      R"({"required":true,"policyLevel":20,"methods":["app"]})");
  const nlohmann::json app_view = spark::account_ext::SecurityDetailView(
      kMe, "totp", "zh-cn", "", app_sudo);
  const std::string app_text = app_view.dump();
  if (app_text.find("手机批准") == std::string::npos ||
      app_text.find("20 点") == std::string::npos) {
    return Fail("app sudo note");
  }
  if (app_text.find("暂不支持") != std::string::npos) {
    return Fail("app sudo must not be unsupported");
  }

  // Visibility diffs only send keys that actually changed, and missing form
  // fields never overwrite the current state with a default.
  const nlohmann::json empty_visibility = spark::account_ext::VisibilityChanges(
      kMe, nlohmann::json::object());
  if (!empty_visibility.is_object() || !empty_visibility.empty()) {
    return Fail("visibility empty");
  }
  const nlohmann::json one_visibility =
      spark::account_ext::VisibilityChanges(
          kMe, nlohmann::json{{"searchable", "false"},
                              {"profile", "true"},
                              {"email_public", "false"}});
  if (one_visibility.size() != 1 ||
      one_visibility.value("searchable", true) != false ||
      one_visibility.contains("profile") || one_visibility.contains("email")) {
    return Fail("visibility single diff");
  }
  const nlohmann::json two_visibility =
      spark::account_ext::VisibilityChanges(
          kMe, nlohmann::json{{"profile", "false"}, {"email_public", "true"}});
  if (two_visibility.size() != 2 ||
      two_visibility.value("profile", true) != false ||
      two_visibility.value("email", false) != true ||
      two_visibility.contains("searchable")) {
    return Fail("visibility two diff");
  }
  const nlohmann::json thin_me =
      nlohmann::json::parse(R"({"user":{"username":"x"}})");
  const nlohmann::json missing_visibility =
      spark::account_ext::VisibilityChanges(
          thin_me, nlohmann::json{{"email_public", "false"}});
  if (missing_visibility.size() != 1 ||
      missing_visibility.value("email", true) != false) {
    return Fail("visibility missing current");
  }
  if (!spark::account_ext::VisibilityChanges(
           thin_me, nlohmann::json{{"searchable", "true"}})
           .empty()) {
    return Fail("visibility unchanged default");
  }

  // TokenDetail: usable wins; otherwise active && !expired, with expires_at
  // compared against now. Missing data must not claim the token is usable.
  auto token_status = [](const nlohmann::json& token,
                         long long now = 0) -> std::string {
    const nlohmann::json view = spark::account_ext::TokenDetailView(
        token, "zh-cn", nlohmann::json::object(), now);
    if (view.value("type", "") != "detail") return {};
    return MetaValue(view, "状态");
  };
  if (token_status(nlohmann::json{{"id", 1},
                                  {"label", "past"},
                                  {"active", true},
                                  {"expires_at", "2000-01-01 00:00:00"}}) !=
      "已过期") {
    return Fail("token expired by expires_at");
  }
  if (token_status(nlohmann::json{{"id", 1},
                                  {"label", "future"},
                                  {"active", true},
                                  {"expires_at", "2999-01-01 00:00:00"}}) !=
      "有效") {
    return Fail("token usable by future expires_at");
  }
  if (token_status(nlohmann::json{{"id", 1},
                                  {"label", "boundary"},
                                  {"active", true},
                                  {"expires_at", "2000-01-01 00:00:00"}},
                   946684800) != "已过期") {
    return Fail("token expires_at boundary");
  }
  if (token_status(nlohmann::json{{"id", 1},
                                  {"label", "never"},
                                  {"active", true},
                                  {"expires_at", nullptr}}) != "有效") {
    return Fail("token never expires");
  }
  if (token_status(nlohmann::json{{"id", 1}, {"label", "unknown"}}) !=
      "有效需确认") {
    return Fail("token unknown status");
  }
  if (token_status(nlohmann::json{{"id", 1},
                                  {"active", true},
                                  {"usable", false},
                                  {"expired", false}}) != "不可用") {
    return Fail("token explicitly not usable");
  }
  if (token_status(nlohmann::json{{"id", 1},
                                  {"active", false},
                                  {"usable", false}}) != "已撤销") {
    return Fail("token revoked");
  }
  if (token_status(nlohmann::json{{"id", 1},
                                  {"active", true},
                                  {"usable", false},
                                  {"expired", true}}) != "已过期") {
    return Fail("token usable false expired");
  }

  // Phone approvals: empty state, pending list (without consent codes), and
  // detail with approve + deny forms.
  const nlohmann::json empty_approvals = spark::account_ext::ApprovalsView(
      nlohmann::json::parse(R"({"requests":[]})"), "zh-cn");
  if (empty_approvals.value("type", "") != "list") {
    return Fail("approvals empty type");
  }
  if (!empty_approvals.at("items").empty()) {
    return Fail("approvals empty items");
  }
  if (empty_approvals.dump().find("没有待批准") == std::string::npos) {
    return Fail("approvals empty copy");
  }
  const nlohmann::json approvals_payload = nlohmann::json::parse(R"({
    "requests": [
      {"id": 12, "kind": "login", "detail": "登录 jianyin",
       "ip": "203.0.113.5", "userAgent": "Spark/1.0",
       "createdAt": "2026-12-23 10:00:00", "expiresIn": 120,
       "code": "DEAD"},
      {"id": 13, "kind": "sudo", "detail": "sudo 提升",
       "ip": "198.51.100.7", "userAgent": "Browser",
       "createdAt": "2026-12-23 10:01:00", "expiresIn": 60}
    ]})");
  const nlohmann::json approvals =
      spark::account_ext::ApprovalsView(approvals_payload, "zh-cn");
  if (approvals.at("items").size() != 2) return Fail("approvals items");
  if (approvals.at("items").at(0).value("id", "") != "12" ||
      approvals.at("items").at(0).value("title", "") != "登录 jianyin") {
    return Fail("approvals first item");
  }
  const std::string subtitle =
      approvals.at("items").at(0).value("subtitle", "");
  if (subtitle.find("203.0.113.5") == std::string::npos ||
      subtitle.find("Spark/1.0") == std::string::npos ||
      subtitle.find("2026-12-23 10:00:00") == std::string::npos ||
      subtitle.find("120") == std::string::npos) {
    return Fail("approvals subtitle fields");
  }
  if (approvals.dump().find("DEAD") != std::string::npos) {
    return Fail("approvals leaked consent code");
  }
  if (spark::account_ext::FindApproval(approvals_payload, "12") == nullptr ||
      spark::account_ext::FindApproval(approvals_payload, "99") != nullptr) {
    return Fail("find approval");
  }
  const nlohmann::json approval_detail =
      spark::account_ext::ApprovalDetailView(
          *spark::account_ext::FindApproval(approvals_payload, "12"),
          "zh-cn");
  if (approval_detail.value("type", "") != "detail" ||
      approval_detail.value("item", "") != "12") {
    return Fail("approval detail");
  }
  if (approval_detail.at("form").value("action", "") != "approval.approve") {
    return Fail("approval approve form");
  }
  const nlohmann::json* code_field = FieldByKey(approval_detail, "code");
  if (code_field == nullptr || !code_field->value("required", false) ||
      code_field->value("type", "") != "text") {
    return Fail("approval code field");
  }
  if (!approval_detail.contains("deny_form") ||
      approval_detail.at("deny_form").value("action", "") != "approval.deny") {
    return Fail("approval deny form");
  }
  bool deny_confirm = false;
  for (const auto& field :
       approval_detail.at("deny_form").at("fields")) {
    if (field.value("key", "") == "confirm" &&
        field.value("type", "") == "bool") {
      deny_confirm = true;
    }
  }
  if (!deny_confirm) return Fail("approval deny confirm");
  if (!approval_detail.contains("forms") ||
      !approval_detail.at("forms").is_array() ||
      approval_detail.at("forms").size() != 2) {
    return Fail("approval forms array");
  }
  if (MetaValue(approval_detail, "IP") != "203.0.113.5" ||
      MetaValue(approval_detail, "客户端") != "Spark/1.0") {
    return Fail("approval detail meta");
  }
  if (approval_detail.dump().find("DEAD") != std::string::npos) {
    return Fail("approval detail leaked consent code");
  }

  if (!spark::account_ext::IsNumericId("12") ||
      spark::account_ext::IsNumericId("") ||
      spark::account_ext::IsNumericId("1a") ||
      spark::account_ext::IsNumericId("12/3") ||
      spark::account_ext::IsNumericId("-1")) {
    return Fail("numeric id validation");
  }
  if (spark::account_ext::NormalizeApprovalCode("ab") != "AB" ||
      spark::account_ext::NormalizeApprovalCode(" a B ") != "AB" ||
      !spark::account_ext::NormalizeApprovalCode("zz").empty() ||
      !spark::account_ext::NormalizeApprovalCode("A").empty() ||
      !spark::account_ext::NormalizeApprovalCode("ABC").empty()) {
    return Fail("approval code normalization");
  }

  // Webhooks: list (with max), detail forms (outbound test + delete), and the
  // one-time credential view.
  const nlohmann::json hooks_payload = nlohmann::json::parse(R"({
    "max": 5,
    "hooks": [
      {"id": 9, "user_id": 1, "target_user": "jianyin", "name": "phone push",
       "direction": "in", "format": "json", "token_hint": "sparkhook_ab",
       "target_url": "", "has_secret": false, "has_auth": false,
       "enabled": true, "endpoint": "/api/v2/hook/9", "last_status": 200,
       "last_at": "2026-12-23 10:00:00", "created_by": "jianyin",
       "created_at": "2026-12-20 09:00:00"},
      {"id": 8, "user_id": 1, "target_user": "jianyin", "name": "US mirror",
       "direction": "out", "format": "json", "token_hint": "",
       "target_url": "https://example.org/hook", "has_secret": true,
       "has_auth": true, "enabled": false, "endpoint": "",
       "last_status": null, "last_at": null, "created_by": "jianyin",
       "created_at": "2026-12-19 09:00:00"}
    ]})");
  const nlohmann::json hooks =
      spark::account_ext::HooksView(hooks_payload, "zh-cn");
  if (hooks.value("type", "") != "list") return Fail("hooks view type");
  if (hooks.at("items").size() != 2) return Fail("hooks items");
  if (hooks.at("items").at(0).value("title", "") != "phone push" ||
      hooks.at("items").at(0).value("badge", "") != "入站") {
    return Fail("inbound hook item");
  }
  if (hooks.at("items").at(1).value("badge", "") != "已停用" ||
      hooks.at("items").at(1).value("subtitle", "").find(
          "https://example.org/hook") == std::string::npos) {
    return Fail("outbound hook item");
  }
  if (hooks.dump().find("2 / 5") == std::string::npos) {
    return Fail("hooks max count");
  }
  if (hooks.at("form").value("action", "") != "hook.create") {
    return Fail("hooks create form");
  }
  const std::string direction_type =
      [&]() -> std::string {
        for (const auto& field : hooks.at("form").at("fields")) {
          if (field.value("key", "") == "direction") {
            return field.value("type", "");
          }
        }
        return {};
      }();
  if (direction_type != "select") return Fail("hook direction select");
  if (spark::account_ext::FindHook(hooks_payload, "9") == nullptr ||
      spark::account_ext::FindHook(hooks_payload, "99") != nullptr) {
    return Fail("find hook");
  }
  const nlohmann::json out_detail = spark::account_ext::HookDetailView(
      *spark::account_ext::FindHook(hooks_payload, "8"), "zh-cn");
  if (out_detail.value("type", "") != "detail" ||
      out_detail.value("item", "") != "8") {
    return Fail("outbound detail");
  }
  if (MetaValue(out_detail, "目标 URL") != "https://example.org/hook") {
    return Fail("outbound detail meta");
  }
  if (!out_detail.contains("forms") ||
      out_detail.at("forms").size() != 2 ||
      out_detail.at("forms").at(0).value("action", "") != "hook.test" ||
      out_detail.at("forms").at(1).value("action", "") != "hook.delete") {
    return Fail("outbound detail forms");
  }
  const nlohmann::json in_detail = spark::account_ext::HookDetailView(
      *spark::account_ext::FindHook(hooks_payload, "9"), "zh-cn");
  if (!in_detail.contains("forms") ||
      in_detail.at("forms").size() != 1 ||
      in_detail.at("forms").at(0).value("action", "") != "hook.delete") {
    return Fail("inbound detail forms");
  }
  if (MetaValue(in_detail, "端点") != "/api/v2/hook/9") {
    return Fail("inbound endpoint meta");
  }
  const nlohmann::json created_in = spark::account_ext::HookCreatedView(
      nlohmann::json::parse(R"({
        "hook": {"id": 10, "name": "new", "direction": "in",
                 "enabled": true, "endpoint": "/api/v2/hook/10"},
        "token": "sparkhook_secret", "endpoint": "/api/v2/hook/10"})"),
      "zh-cn");
  if (created_in.value("type", "") != "detail" ||
      created_in.at("secret_text").get<std::string>().find(
          "sparkhook_secret") == std::string::npos ||
      created_in.at("secret_text").get<std::string>().find(
          "/api/v2/hook/10") == std::string::npos) {
    return Fail("inbound created secret");
  }
  const nlohmann::json created_out = spark::account_ext::HookCreatedView(
      nlohmann::json::parse(R"({
        "hook": {"id": 11, "name": "new out", "direction": "out",
                 "enabled": true},
        "secret": "outsecret"})"),
      "en-us");
  if (created_out.at("secret_text").get<std::string>().find("outsecret") ==
      std::string::npos) {
    return Fail("outbound created secret");
  }

  std::printf("account extension tests passed\n");
  return 0;
}
