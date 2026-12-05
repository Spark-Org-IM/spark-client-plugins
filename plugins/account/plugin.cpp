// The account extension: the signed-in user's self-service pages.
//
// Three pages cover everything Android's "个人管理" exposes:
//   · account  — display name, password, visibility (/api/v2/me)
//   · security — TOTP enrolment/disable, recovery codes, login-time 2FA
//   · tokens   — list, create and revoke personal API tokens
//
// Requests are proxied by the host with the user's own token; the extension
// never sees the client's stored credential. A newly minted token (and a TOTP
// secret or recovery codes) is returned in `secret_text`, which each frontend
// shows once and never logs.

#include "plugin/sdk.h"

#include <algorithm>
#include <cctype>
#include <string>

#include <nlohmann/json.hpp>

#include "account/view.h"
#include "common/text.h"

namespace spark::account_ext {
namespace {

using plugin_common::Tr;

std::string SafeLanguage(const std::string& value) {
  const std::string lang = plugin_common::ToLower(plugin_common::Trim(value));
  if (lang.empty() || lang == "system") return "zh-cn";
  for (const char c : lang) {
    if (!((c >= 'a' && c <= 'z') || c == '-' || (c >= '0' && c <= '9'))) {
      return "zh-cn";
    }
  }
  return lang;
}

bool IsError(const nlohmann::json& payload) {
  return payload.is_object() && payload.contains("error") &&
         payload.at("error").is_object();
}

int ErrorStatus(const nlohmann::json& payload) {
  if (!IsError(payload)) return 0;
  const nlohmann::json& error = payload.at("error");
  return error.value("status", 0);
}

std::string ErrorCode(const nlohmann::json& payload) {
  if (!IsError(payload)) return {};
  return payload.at("error").value("code", std::string{});
}

std::string ErrorMessage(const nlohmann::json& payload) {
  if (!IsError(payload)) return {};
  const nlohmann::json& error = payload.at("error");
  const std::string message = error.value("message", std::string{});
  if (!message.empty()) return message;
  return error.value("code", std::string{});
}

struct Reply {
  bool ok = false;
  nlohmann::json body = nlohmann::json::object();
  std::string error;
  int status = 0;
  std::string code;
};

std::string ValueText(const nlohmann::json& values, const char* key) {
  if (!values.is_object() || !values.contains(key)) return {};
  const nlohmann::json& value = values.at(key);
  if (value.is_string()) return plugin_common::Trim(value.get<std::string>());
  if (value.is_boolean()) return value.get<bool>() ? "true" : "false";
  if (value.is_number_integer()) return std::to_string(value.get<long long>());
  return {};
}

nlohmann::json Failure(const std::string& message) {
  return {{"ok", false}, {"message", message}};
}

std::string PlaintextOf(const nlohmann::json& body) {
  if (!body.is_object()) return {};
  if (body.contains("plaintext") && body.at("plaintext").is_string()) {
    return body.at("plaintext").get<std::string>();
  }
  if (body.contains("token") && body.at("token").is_object()) {
    const nlohmann::json& token = body.at("token");
    if (token.contains("plaintext") && token.at("plaintext").is_string()) {
      return token.at("plaintext").get<std::string>();
    }
  }
  return {};
}

}  // namespace

class AccountExtension : public plugin::Plugin {
 public:
  explicit AccountExtension(const spark_host_api* api) : plugin::Plugin(api) {
    const nlohmann::json settings =
        nlohmann::json::parse(host().Settings(), nullptr, false);
    if (settings.is_object()) {
      lang_ = SafeLanguage(settings.value("language", std::string{}));
    }
  }

  std::string Id() const override { return "account"; }
  std::string Name() const override { return "Account"; }
  std::string Version() const override { return SPARK_PLUGIN_VERSION; }

  std::string ActionsJson() const override { return "[]"; }
  std::string RunJson(const std::string& action,
                      const std::string& input) override {
    (void)action;
    (void)input;
    return R"({"ok":false,)"
           R"("message":"the account extension only provides pages"})";
  }

  std::string PagesJson() const override {
    return R"([{"id":"account",)"
           R"("title":{"zh-cn":"账户资料","en-us":"Account profile"},)"
           R"("icon":"account","order":7},)"
           R"({"id":"security",)"
           R"("title":{"zh-cn":"账户安全","en-us":"Account security"},)"
           R"("icon":"security","order":8},)"
           R"({"id":"tokens",)"
           R"("title":{"zh-cn":"个人令牌","en-us":"Personal tokens"},)"
           R"("icon":"token","order":9}])";
  }

  std::string ServerJson() const override {
    return R"({"kind":"host","service":"api"})";
  }

  std::string ViewJson(const std::string& params) const override {
    const nlohmann::json query =
        nlohmann::json::parse(params, nullptr, false);
    if (query.is_discarded() || !query.is_object()) {
      return ErrorView(Tr("页面参数不是合法的 JSON",
                          "Invalid page parameters", lang_))
          .dump();
    }
    const std::string page = query.value("page", std::string{});
    const std::string item = query.value("item", std::string{});

    if (page == "account") {
      const Reply me = Get("/api/v2/me.json");
      if (!me.ok) return AuthError(me).dump();
      return ProfileView(me.body, lang_).dump();
    }
    if (page == "security") {
      const Reply me = Get("/api/v2/me.json");
      if (!me.ok) return AuthError(me).dump();
      if (item.empty()) return SecurityView(me.body, lang_).dump();
      return SecurityDetailView(me.body, item, lang_).dump();
    }
    if (page == "tokens") {
      const Reply tokens = Get("/api/v2/me/tokens.json");
      if (!tokens.ok) return AuthError(tokens).dump();
      if (item.empty()) return TokensView(tokens.body, lang_).dump();
      const nlohmann::json* token = FindToken(tokens.body, item);
      if (token == nullptr) {
        return ErrorView(Tr("找不到这个令牌", "That token was not found", lang_))
            .dump();
      }
      return TokenDetailView(*token, lang_).dump();
    }
    return ErrorView(Tr("未知的账号页面", "Unknown account page", lang_)).dump();
  }

  std::string SubmitJson(const std::string& form) const override {
    const nlohmann::json document =
        nlohmann::json::parse(form, nullptr, false);
    if (document.is_discarded() || !document.is_object()) {
      return Failure(Tr("提交内容不是合法的 JSON", "Invalid form payload", lang_))
          .dump();
    }
    const nlohmann::json values =
        document.contains("values") && document.at("values").is_object()
            ? document.at("values")
            : nlohmann::json::object();
    const std::string action = document.value("action", std::string{});
    const std::string item = document.value("item", std::string{});

    if (action == "profile.save") return SaveProfile(values);
    if (action == "totp.start") return StartTotp(values);
    if (action == "totp.enable") return EnableTotp(values);
    if (action == "totp.disable") return DisableTotp(values);
    if (action == "recovery.regenerate") return RegenerateRecovery(values);
    if (action == "login.set") return SaveLoginRequirement(values);
    if (action == "token.create") return CreateToken(values);
    if (action == "token.revoke") return RevokeToken(item, values);

    return Failure(Tr("未知的表单动作: ", "unknown form action: ", lang_) + action)
        .dump();
  }

 private:
  Reply Get(const std::string& path) const {
    return Send("GET", path, nlohmann::json{});
  }

  Reply Post(const std::string& path, const nlohmann::json& body) const {
    return Send("POST", path, body);
  }

  Reply Send(const std::string& method, const std::string& path,
             const nlohmann::json& body) const {
    const std::string payload =
        body.is_object() && !body.empty() ? body.dump() : std::string{};
    const std::string raw = host().Request("api", method, path, payload);
    Reply reply;
    if (raw.empty()) {
      reply.error = Tr("请求失败", "request failed", lang_);
      return reply;
    }
    nlohmann::json doc = nlohmann::json::parse(raw, nullptr, false);
    if (doc.is_discarded()) {
      reply.error = Tr("服务器返回了无法解析的响应",
                       "the server returned an invalid response", lang_);
      return reply;
    }
    if (IsError(doc)) {
      reply.body = std::move(doc);
      reply.status = ErrorStatus(reply.body);
      reply.code = ErrorCode(reply.body);
      reply.error = ErrorMessage(reply.body);
      if (reply.error.empty()) {
        reply.error = Tr("服务器拒绝了请求", "the server rejected the request",
                         lang_);
      }
      return reply;
    }
    reply.ok = true;
    reply.body = std::move(doc);
    return reply;
  }

  nlohmann::json AuthError(const Reply& reply) const {
    if (reply.code == "unauthenticated") {
      return ErrorView(Tr("请先在「我的」页登录，再打开这个页面。",
                          "Sign in on the Me page before opening this page.",
                          lang_));
    }
    if (reply.code == "forbidden") {
      return ErrorView(
          reply.error.empty()
              ? Tr("当前令牌没有修改账号资料的权限（缺少 profile.write）。",
                   "This token may not modify the account (missing "
                   "profile.write).",
                   lang_)
              : reply.error);
    }
    if (reply.code == "sudo_use_second_factor" ||
        reply.code == "sudo_required") {
      return ErrorView(
          Tr("这次操作需要两步验证：请输入验证器当前显示的 6 位代码，或一个"
             "尚未使用的恢复码。",
             "This action needs two-factor proof: enter the authenticator's "
             "current 6-digit code or an unused recovery code.",
             lang_));
    }
    return ErrorView(reply.error.empty()
                         ? Tr("请求失败", "request failed", lang_)
                         : reply.error);
  }

  nlohmann::json SaveProfile(const nlohmann::json& values) const {
    const std::string display_name = ValueText(values, "display_name");
    const std::string password = ValueText(values, "password");
    const std::string current = ValueText(values, "current_password");
    if (!password.empty() && current.empty()) {
      return Failure(Tr("修改密码必须填写当前密码",
                        "Changing the password needs the current password",
                        lang_));
    }

    // Read the current profile so an unchanged display name is not written
    // back (the server records a history entry for every change).
    const Reply before = Get("/api/v2/me.json");
    if (!before.ok) return AuthError(before);
    const nlohmann::json* user = UnwrapUser(before.body);
    const std::string previous =
        user == nullptr ? std::string{} : ValueText(*user, "display_name");

    nlohmann::json body = nlohmann::json::object();
    if (!display_name.empty() && display_name != previous) {
      body["display_name"] = display_name;
    }
    if (!password.empty()) {
      body["password"] = password;
      body["current_password"] = current;
    }
    nlohmann::json visibility = nlohmann::json::object();
    visibility["searchable"] = FormBool(values, "searchable", true);
    visibility["profile"] = FormBool(values, "profile", true);
    visibility["email"] = FormBool(values, "email_public", true);
    body["visibility"] = std::move(visibility);

    const Reply saved = Post("/api/v2/me", body);
    if (!saved.ok) return Failure(saved.error);

    const Reply after = Get("/api/v2/me.json");
    const std::string message = Tr("资料已保存", "Profile saved", lang_);
    nlohmann::json view = after.ok ? ProfileView(after.body, lang_, message)
                                   : ProfileView(before.body, lang_, message);
    return {{"ok", true}, {"message", message}, {"view", std::move(view)}};
  }

  nlohmann::json StartTotp(const nlohmann::json& values) const {
    nlohmann::json body = nlohmann::json::object();
    const std::string password = ValueText(values, "password");
    if (!password.empty()) body["password"] = password;
    const Reply started = Post("/api/v2/me/totp/start", body);
    if (!started.ok) return Failure(AuthError(started).value("message", started.error));
    return {{"ok", true},
            {"message", Tr("已生成验证器密钥", "Authenticator secret created",
                           lang_)},
            {"view", TotpSetupView(started.body, lang_)}};
  }

  nlohmann::json EnableTotp(const nlohmann::json& values) const {
    const std::string code = ValueText(values, "code");
    if (code.empty()) {
      return Failure(Tr("请输入验证器代码", "Enter the authenticator code", lang_));
    }
    const Reply enabled =
        Post("/api/v2/me/totp/enable", nlohmann::json{{"code", code}});
    if (!enabled.ok) {
      return Failure(enabled.error);
    }
    return {{"ok", true},
            {"message", Tr("两步验证已启用", "Two-factor is enabled", lang_)},
            {"view", CodesView(enabled.body, lang_)}};
  }

  nlohmann::json DisableTotp(const nlohmann::json& values) const {
    const std::string password = ValueText(values, "password");
    if (password.empty()) {
      return Failure(Tr("请输入当前密码", "Enter the current password", lang_));
    }
    const Reply disabled =
        Post("/api/v2/me/totp/disable", nlohmann::json{{"password", password}});
    if (!disabled.ok) return Failure(disabled.error);
    const std::string message =
        Tr("两步验证已关闭", "Two-factor is disabled", lang_);
    const Reply after = Get("/api/v2/me.json");
    if (after.ok) {
      return {{"ok", true},
              {"message", message},
              {"view", SecurityDetailView(after.body, "totp", lang_, message)}};
    }
    return {{"ok", true}, {"message", message}};
  }

  nlohmann::json RegenerateRecovery(const nlohmann::json& values) const {
    const std::string code = ValueText(values, "code");
    if (code.empty()) {
      return Failure(Tr("请输入验证器代码或恢复码",
                        "Enter the authenticator or recovery code", lang_));
    }
    const Reply sudo =
        Post("/api/v2/me/sudo/verify", nlohmann::json{{"code", code}});
    if (!sudo.ok) {
      return Failure(sudo.error.empty()
                         ? Tr("身份确认失败", "Identity check failed", lang_)
                         : sudo.error);
    }
    const Reply generated =
        Post("/api/v2/me/recovery/regenerate", nlohmann::json::object());
    if (!generated.ok) return Failure(generated.error);
    return {{"ok", true},
            {"message", Tr("已重新生成恢复码",
                           "Recovery codes regenerated", lang_)},
            {"view", CodesView(generated.body, lang_)}};
  }

  nlohmann::json SaveLoginRequirement(const nlohmann::json& values) const {
    const std::string code = ValueText(values, "code");
    if (code.empty()) {
      return Failure(Tr("请输入验证器代码或恢复码",
                        "Enter the authenticator or recovery code", lang_));
    }
    const Reply sudo =
        Post("/api/v2/me/sudo/verify", nlohmann::json{{"code", code}});
    if (!sudo.ok) {
      return Failure(sudo.error.empty()
                         ? Tr("身份确认失败", "Identity check failed", lang_)
                         : sudo.error);
    }
    const bool require = FormBool(values, "require", false);
    const Reply saved = Post("/api/v2/me/twofa/login",
                             nlohmann::json{{"require", require}});
    if (!saved.ok) return Failure(saved.error);
    const std::string message =
        require ? Tr("登录时将要求两步验证", "Sign-in now requires two-factor",
                     lang_)
                : Tr("登录时不再要求两步验证",
                     "Sign-in no longer requires two-factor", lang_);
    const Reply after = Get("/api/v2/me.json");
    if (after.ok) {
      return {{"ok", true},
              {"message", message},
              {"view", SecurityDetailView(after.body, "login", lang_, message)}};
    }
    return {{"ok", true}, {"message", message}};
  }

  nlohmann::json CreateToken(const nlohmann::json& values) const {
    const std::string label = ValueText(values, "label");
    if (label.empty()) {
      return Failure(Tr("请填写令牌名称", "Enter a token label", lang_));
    }
    const Reply created =
        Post("/api/v2/me/tokens", nlohmann::json{{"label", label}});
    if (!created.ok) return Failure(created.error);
    const std::string plaintext = PlaintextOf(created.body);
    return {{"ok", true},
            {"message", plaintext.empty()
                            ? Tr("服务器没有返回令牌明文",
                                 "The server returned no plaintext", lang_)
                            : Tr("令牌已创建", "Token created", lang_)},
            {"view", TokenCreatedView(plaintext, lang_)}};
  }

  nlohmann::json RevokeToken(const std::string& item,
                             const nlohmann::json& values) const {
    if (item.empty()) {
      return Failure(Tr("缺少令牌编号", "Missing token id", lang_));
    }
    if (!FormBool(values, "confirm", false)) {
      return Failure(Tr("请先勾选确认撤销", "Tick the confirmation first", lang_));
    }
    const Reply revoked = Post("/api/v2/me/tokens/" + item + "/revoke",
                               nlohmann::json::object());
    if (!revoked.ok) return Failure(revoked.error);
    const std::string message = Tr("令牌已撤销", "Token revoked", lang_);
    const Reply after = Get("/api/v2/me/tokens.json");
    if (after.ok) {
      return {{"ok", true},
              {"message", message},
              {"view", TokensView(after.body, lang_, message)}};
    }
    return {{"ok", true}, {"message", message}};
  }

  std::string lang_;
};

}  // namespace spark::account_ext

SPARK_PLUGIN_EXPORT(spark::account_ext::AccountExtension)
