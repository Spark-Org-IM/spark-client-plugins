#include "account/view.h"

#include <cstddef>
#include <string>
#include <vector>

#include "common/text.h"

namespace spark::account_ext {
namespace {

using plugin_common::Tr;

std::string Text(const nlohmann::json& object, const char* key) {
  if (!object.is_object() || !object.contains(key)) return {};
  const nlohmann::json& value = object.at(key);
  if (value.is_string()) return value.get<std::string>();
  if (value.is_number_integer()) return std::to_string(value.get<long long>());
  if (value.is_boolean()) return value.get<bool>() ? "true" : "false";
  return {};
}

bool Flag(const nlohmann::json& object, const char* key, bool fallback) {
  if (!object.is_object() || !object.contains(key)) return fallback;
  const nlohmann::json& value = object.at(key);
  if (value.is_boolean()) return value.get<bool>();
  if (value.is_number_integer()) return value.get<long long>() != 0;
  if (value.is_string()) {
    const std::string text = plugin_common::ToLower(value.get<std::string>());
    return text == "true" || text == "1" || text == "yes";
  }
  return fallback;
}

const nlohmann::json& Visibility(const nlohmann::json& user) {
  static const nlohmann::json kEmpty = nlohmann::json::object();
  if (!user.is_object() || !user.contains("visibility") ||
      !user.at("visibility").is_object()) {
    return kEmpty;
  }
  return user.at("visibility");
}

std::string VisibilityLabel(const nlohmann::json& user,
                            const std::string& lang) {
  const nlohmann::json& visibility = Visibility(user);
  std::vector<std::string> on;
  if (Flag(visibility, "searchable", true)) {
    on.push_back(Tr("可被搜索", "searchable", lang));
  }
  if (Flag(visibility, "profile", true)) {
    on.push_back(Tr("公开资料", "public profile", lang));
  }
  if (Flag(visibility, "email", true)) {
    on.push_back(Tr("公开邮箱", "public email", lang));
  }
  if (on.empty()) return Tr("全部隐藏", "all hidden", lang);
  std::string out;
  for (const std::string& part : on) {
    if (!out.empty()) out += " · ";
    out += part;
  }
  return out;
}

std::string StatusBool(const nlohmann::json& user, const char* key,
                       const std::string& lang) {
  if (!user.is_object() || !user.contains(key)) {
    return Tr("未提供", "not provided", lang);
  }
  return Flag(user, key, false) ? Tr("已启用", "enabled", lang)
                                : Tr("未启用", "disabled", lang);
}

void AddMeta(nlohmann::json& meta, const std::string& label,
             const std::string& value) {
  if (value.empty()) return;
  meta.push_back(nlohmann::json{{"label", label}, {"value", value}});
}

nlohmann::json MetaItem(const std::string& label, const std::string& value) {
  return nlohmann::json{{"label", label}, {"value", value}};
}

nlohmann::json Block(const std::string& text) {
  return nlohmann::json{{"kind", "text"}, {"text", text}};
}

nlohmann::json Field(const std::string& key, const std::string& label,
                     const std::string& type, const std::string& initial,
                     bool required) {
  nlohmann::json field = {
      {"key", key}, {"label", label}, {"type", type}, {"initial", initial}};
  if (required) field["required"] = true;
  return field;
}

nlohmann::json Form(const std::string& action, const std::string& title,
                    nlohmann::json fields, const std::string& item) {
  nlohmann::json form = {
      {"action", action}, {"title", title}, {"fields", std::move(fields)}};
  if (!item.empty()) form["item"] = item;
  return form;
}

nlohmann::json OneBlock(const std::string& text) {
  return nlohmann::json::array({Block(text)});
}

// "sudo mode" (server 0.16+): a self-write needs a 1-hour elevation, and some
// operations ask for two points. /me/sudo.json tells us which factors this
// account can actually use. The forms therefore carry optional factor fields
// and the plugin verifies them before the real call; an un-elevated first
// submit is answered with the same form plus the server's explanation.
bool SudoRequired(const nlohmann::json& sudo) {
  if (!sudo.is_object()) return true;  // status unknown: let the server decide
  return sudo.value("required", false);
}

bool SudoHasMethod(const nlohmann::json& sudo, const char* name) {
  if (!sudo.is_object() || !sudo.contains("methods")) return false;
  const nlohmann::json& methods = sudo.at("methods");
  if (!methods.is_array()) return false;
  for (const auto& method : methods) {
    if (method.is_string() && method.get<std::string>() == name) return true;
  }
  return false;
}

bool SudoHasCodeMethod(const nlohmann::json& sudo) {
  return SudoHasMethod(sudo, "totp") || SudoHasMethod(sudo, "recovery_code");
}

// Form fields for one gated write. The plugin submits whichever factor the
// user filled in through /me/sudo/verify before the real call; the server
// answers 403 until enough points accumulate, so an empty submit just asks
// for a factor. `sudo_email_code` is separate because a mailed code uses
// `method: "email"` while an authenticator code does not.
nlohmann::json SudoFields(const nlohmann::json& sudo,
                          const std::string& lang) {
  nlohmann::json fields = nlohmann::json::array();
  if (!SudoRequired(sudo)) return fields;

  const bool unknown = !sudo.is_object();
  if (unknown || SudoHasMethod(sudo, "password")) {
    fields.push_back(Field("sudo_password",
                           Tr("当前密码（身份确认）",
                              "Current password (confirm identity)", lang),
                           "password", "", false));
  }
  if (unknown || SudoHasCodeMethod(sudo)) {
    fields.push_back(Field("sudo_code",
                           Tr("验证器代码 / 恢复码（身份确认）",
                              "Authenticator / recovery code (confirm identity)",
                              lang),
                           "text", "", false));
  }
  if (SudoHasMethod(sudo, "email")) {
    fields.push_back(Field(
        "sudo_email_code",
        Tr("邮箱验证码（身份确认；留空会自动发送）",
           "Emailed code (confirm identity; sent automatically if blank)", lang),
        "text", "", false));
  }
  return fields;
}

std::string SudoNote(const nlohmann::json& sudo, const std::string& lang) {
  if (!SudoRequired(sudo)) return {};
  if (!sudo.is_object()) {
    return Tr("这个操作需要身份确认：请填写当前密码或验证器代码后再提交。",
              "This action needs identity confirmation: enter the current "
              "password or an authenticator code, then submit again.", lang);
  }
  const bool password = SudoHasMethod(sudo, "password");
  const bool code = SudoHasCodeMethod(sudo);
  const bool email = SudoHasMethod(sudo, "email");
  if (!password && !code && !email) {
    return Tr("这个账号只能用通行密钥 / GPG / 第三方登录确认身份，桌面端暂不"
              "支持；请到网页完成。",
              "This account can only confirm identity with a passkey, GPG or a "
              "linked provider, which the desktop client does not support yet; "
              "finish on the website.", lang);
  }
  const int need = sudo.contains("need") && sudo.at("need").is_number_integer()
                       ? sudo.at("need").get<int>()
                       : 1;
  std::string note =
      Tr("这个操作需要 ", "This action needs ", lang) + std::to_string(need) +
      Tr(" 点身份确认；可用：", " points of identity confirmation; available: ",
         lang);
  std::string methods;
  if (password) methods += Tr("当前密码", "current password", lang);
  if (code) {
    if (!methods.empty()) methods += Tr("、", ", ", lang);
    methods += Tr("验证器代码 / 恢复码", "authenticator / recovery code", lang);
  }
  if (email) {
    if (!methods.empty()) methods += Tr("、", ", ", lang);
    methods += Tr("邮箱验证码", "emailed code", lang);
  }
  note += methods;
  note += Tr("。可以一次填好再提交；只填一项时，不够会提示继续补充。",
             ". You can fill several at once; if one is not enough, submit "
             "again with another factor.",
             lang);
  return note;
}

}  // namespace

nlohmann::json ErrorView(const std::string& message) {
  return {{"type", "error"}, {"message", message}};
}

const nlohmann::json* UnwrapUser(const nlohmann::json& me) {
  if (!me.is_object()) return nullptr;
  if (me.contains("user") && me.at("user").is_object()) return &me.at("user");
  return &me;
}

bool FormBool(const nlohmann::json& values, const char* key, bool fallback) {
  return Flag(values, key, fallback);
}

std::string BoolText(bool value) { return value ? "true" : "false"; }

const nlohmann::json* FindToken(const nlohmann::json& payload,
                                const std::string& id) {
  if (!payload.is_object()) return nullptr;
  const nlohmann::json* list = nullptr;
  if (payload.contains("tokens") && payload.at("tokens").is_array()) {
    list = &payload.at("tokens");
  } else if (payload.contains("items") && payload.at("items").is_array()) {
    list = &payload.at("items");
  }
  if (list == nullptr) return nullptr;
  for (const auto& token : *list) {
    if (!token.is_object()) continue;
    if (Text(token, "id") == id) return &token;
  }
  return nullptr;
}

std::string RecoveryCodes(const nlohmann::json& payload) {
  if (!payload.is_object()) return {};
  for (const char* key : {"recovery_codes", "recoveryCodes", "codes"}) {
    if (!payload.contains(key)) continue;
    const nlohmann::json& value = payload.at(key);
    if (value.is_array()) {
      std::string out;
      for (const auto& entry : value) {
        if (!entry.is_string()) continue;
        const std::string code = plugin_common::Trim(entry.get<std::string>());
        if (code.empty()) continue;
        if (!out.empty()) out += "\n";
        out += code;
      }
      if (!out.empty()) return out;
    } else if (value.is_string()) {
      std::string out;
      const std::string raw = value.get<std::string>();
      std::size_t start = 0;
      while (start <= raw.size()) {
        const std::size_t space = raw.find_first_of(" \t\r\n", start);
        const std::size_t end =
            space == std::string::npos ? raw.size() : space;
        const std::string code = raw.substr(start, end - start);
        if (!code.empty()) {
          if (!out.empty()) out += "\n";
          out += code;
        }
        if (space == std::string::npos) break;
        start = space + 1;
      }
      if (!out.empty()) return out;
    }
  }
  return {};
}

nlohmann::json ProfileView(const nlohmann::json& me, const std::string& lang,
                           const std::string& message) {
  const nlohmann::json* user = UnwrapUser(me);
  if (user == nullptr) {
    return ErrorView(Tr("服务器返回了无法识别的账号资料",
                        "The server returned an unexpected profile", lang));
  }
  const nlohmann::json& visibility = Visibility(*user);

  nlohmann::json meta = nlohmann::json::array();
  AddMeta(meta, Tr("用户名", "Username", lang), Text(*user, "username"));
  AddMeta(meta, Tr("显示名", "Display name", lang),
          Text(*user, "display_name"));
  AddMeta(meta, Tr("角色", "Role", lang), Text(*user, "role"));
  if (user->contains("groups") && user->at("groups").is_array()) {
    std::string groups;
    for (const auto& group : user->at("groups")) {
      if (!group.is_string()) continue;
      if (!groups.empty()) groups += ", ";
      groups += group.get<std::string>();
    }
    AddMeta(meta, Tr("用户组", "Groups", lang), groups);
  }
  std::string email = Text(*user, "email");
  if (!email.empty()) {
    email += Flag(*user, "email_verified", false)
                 ? Tr("（已验证）", " (verified)", lang)
                 : Tr("（未验证）", " (unverified)", lang);
  }
  AddMeta(meta, Tr("邮箱", "Email", lang), email);
  AddMeta(meta, Tr("可见性", "Visibility", lang),
          VisibilityLabel(*user, lang));
  AddMeta(meta, Tr("最近登录", "Last sign-in", lang),
          Text(*user, "last_login_at"));

  nlohmann::json fields = nlohmann::json::array();
  fields.push_back(Field("display_name", Tr("显示名", "Display name", lang),
                         "text", Text(*user, "display_name"), false));
  fields.push_back(Field(
      "password",
      Tr("新密码（留空不改）", "New password (blank keeps the current one)",
         lang),
      "password", "", false));
  fields.push_back(Field(
      "current_password",
      Tr("当前密码（改密时必填）", "Current password (needed to change)", lang),
      "password", "", false));
  fields.push_back(Field("searchable", Tr("允许被搜索", "Searchable", lang),
                         "bool", BoolText(Flag(visibility, "searchable", true)),
                         false));
  fields.push_back(Field("profile", Tr("公开个人资料", "Public profile", lang),
                         "bool", BoolText(Flag(visibility, "profile", true)),
                         false));
  fields.push_back(Field("email_public", Tr("公开邮箱", "Public email", lang),
                         "bool", BoolText(Flag(visibility, "email", true)),
                         false));

  nlohmann::json body = OneBlock(
      Tr("显示名、密码与可见性会写回主站。修改密码必须填写当前密码；邮箱与头像"
         "仍需要网页会话。",
         "The display name, password and visibility are written back to the "
         "site. A password change needs the current password; the email and "
         "avatar still need a browser session.",
         lang));
  if (!message.empty()) body.push_back(Block(message));

  return {{"type", "detail"},
          {"title", Tr("账户资料", "Account profile", lang)},
          {"meta", std::move(meta)},
          {"body", std::move(body)},
          {"form", Form("profile.save", Tr("保存资料", "Save profile", lang),
                        std::move(fields), "")}};
}

nlohmann::json SecurityView(const nlohmann::json& me, const std::string& lang) {
  const nlohmann::json* user = UnwrapUser(me);
  if (user == nullptr) {
    return ErrorView(Tr("服务器返回了无法识别的账号资料",
                        "The server returned an unexpected profile", lang));
  }
  const bool totp = Flag(*user, "totp_enabled", false);
  const bool login2fa = Flag(*user, "twofa_login", false);

  nlohmann::json items = nlohmann::json::array();
  items.push_back({{"id", "totp"},
                   {"title", Tr("两步验证", "Two-factor authentication", lang)},
                   {"subtitle", totp ? Tr("已启用 · 可关闭或更换",
                                           "Enabled · disable or replace", lang)
                                     : Tr("未启用 · 添加验证器",
                                          "Not enabled · add an authenticator",
                                          lang)}});
  items.push_back(
      {{"id", "recovery"},
       {"title", Tr("恢复码", "Recovery codes", lang)},
       {"subtitle", totp ? Tr("重新生成（需要验证器代码）",
                              "Regenerate (code required)", lang)
                         : Tr("需先启用两步验证", "Enable two-factor first",
                              lang)}});
  items.push_back(
      {{"id", "login"},
       {"title", Tr("登录时要求两步验证", "Require two-factor at sign-in", lang)},
       {"subtitle", login2fa ? Tr("要求", "Required", lang)
                             : Tr("不要求", "Not required", lang)}});

  nlohmann::json meta = nlohmann::json::array();
  AddMeta(meta, Tr("两步验证", "Two-factor", lang),
          StatusBool(*user, "totp_enabled", lang));
  AddMeta(meta, Tr("登录要求", "Sign-in requirement", lang),
          StatusBool(*user, "twofa_login", lang));

  return {{"type", "list"},
          {"title", Tr("账户安全", "Account security", lang)},
          {"meta", std::move(meta)},
          {"items", std::move(items)}};
}

nlohmann::json SecurityDetailView(const nlohmann::json& me,
                                  const std::string& item,
                                  const std::string& lang,
                                  const std::string& message,
                                  const nlohmann::json& sudo) {
  const nlohmann::json* user = UnwrapUser(me);
  if (user == nullptr) {
    return ErrorView(Tr("服务器返回了无法识别的账号资料",
                        "The server returned an unexpected profile", lang));
  }
  const bool totp = Flag(*user, "totp_enabled", false);
  const bool login2fa = Flag(*user, "twofa_login", false);

  if (item == "recovery") {
    if (!totp) {
      return {{"type", "text"},
              {"title", Tr("恢复码", "Recovery codes", lang)},
              {"text", Tr("该账号还没有启用两步验证，因此没有恢复码。请先添加验证器。",
                          "Two-factor is not enabled, so there are no recovery "
                          "codes yet. Add an authenticator first.", lang)}};
    }
    nlohmann::json fields = SudoFields(sudo, lang);
    nlohmann::json body = OneBlock(
        Tr("重生成会立即作废旧的恢复码；新代码只显示一次。先用验证器代码或"
           "恢复码确认身份，再重新生成。",
           "Regenerating invalidates the old codes at once; the new codes are "
           "shown only once. Confirm with the authenticator or a recovery "
           "code, then regenerate.",
           lang));
    const std::string note = SudoNote(sudo, lang);
    if (!note.empty()) body.push_back(Block(note));
    if (!message.empty()) body.push_back(Block(message));
    return {{"type", "detail"},
            {"item", item},
            {"title", Tr("恢复码", "Recovery codes", lang)},
            {"body", std::move(body)},
            {"form", Form("recovery.regenerate",
                          Tr("重新生成恢复码", "Regenerate recovery codes", lang),
                          std::move(fields), item)}};
  }

  if (item == "login") {
    if (!totp) {
      return {{"type", "text"},
              {"title", Tr("登录要求", "Sign-in requirement", lang)},
              {"text", Tr("必须先启用两步验证，才能设置登录时是否要求它。",
                          "Two-factor must be enabled before the sign-in "
                          "requirement can be changed.", lang)}};
    }
    nlohmann::json fields = nlohmann::json::array();
    fields.push_back(Field("require", Tr("登录时要求", "Require at sign-in", lang),
                           "bool", BoolText(login2fa), false));
    for (const auto& extra : SudoFields(sudo, lang)) fields.push_back(extra);
    nlohmann::json body = OneBlock(
        Tr("关闭后密码登录不再询问验证码；验证器仍可用于敏感操作和恢复。此"
           "项需要身份确认。",
           "When off, password sign-in stops asking for a code; the "
           "authenticator still protects sensitive actions and recovery. This "
           "needs identity confirmation.", lang));
    const std::string note = SudoNote(sudo, lang);
    if (!note.empty()) body.push_back(Block(note));
    if (!message.empty()) body.push_back(Block(message));
    return {
        {"type", "detail"},
        {"item", item},
        {"title", Tr("登录时要求两步验证", "Require two-factor at sign-in", lang)},
        {"meta", nlohmann::json::array(
                     {MetaItem(Tr("当前状态", "Current", lang),
                               login2fa ? Tr("要求", "Required", lang)
                                        : Tr("不要求", "Not required", lang))})},
        {"body", std::move(body)},
        {"form", Form("login.set",
                      Tr("保存登录要求", "Save sign-in requirement", lang),
                      std::move(fields), item)}};
  }

  // Default: the authenticator itself.
  nlohmann::json fields = nlohmann::json::array();
  nlohmann::json view = {
      {"type", "detail"},
      {"item", "totp"},
      {"title", Tr("两步验证", "Two-factor authentication", lang)},
      {"meta", nlohmann::json::array(
                   {MetaItem(Tr("状态", "Status", lang),
                             totp ? Tr("已启用", "Enabled", lang)
                                  : Tr("未启用", "Not enabled", lang))})},
  };
  if (totp) {
    for (const auto& extra : SudoFields(sudo, lang)) fields.push_back(extra);
    view["body"] = OneBlock(
        Tr("关闭后验证器会被移除，恢复码同时作废。关闭属于安全策略变更，需要"
           "更高的身份确认；一项不够时会提示再补充一种方式。",
           "Disabling removes the authenticator and invalidates the recovery "
           "codes. It is a security-policy change and needs a higher identity "
           "check; if one factor is not enough, add another and submit again.",
           lang));
    const std::string note = SudoNote(sudo, lang);
    if (!note.empty()) view["body"].push_back(Block(note));
    view["form"] = Form("totp.disable",
                        Tr("关闭两步验证", "Disable two-factor", lang),
                        std::move(fields), item);
  } else {
    for (const auto& extra : SudoFields(sudo, lang)) {
      fields.push_back(extra);
    }
    view["body"] = OneBlock(
        Tr("开始后会显示一次密钥和一个 otpauth 链接，把它加到验证器，再输入验证器"
           "生成的 6 位代码确认。首次启用属于安全策略变更，需要先确认身份。",
           "Starting shows a secret and an otpauth link once. Add it to an "
           "authenticator, then confirm with the 6-digit code the "
           "authenticator generates. First-time enrolment is a security "
           "policy change, so identity must be confirmed first.", lang));
    const std::string note = SudoNote(sudo, lang);
    if (!note.empty()) view["body"].push_back(Block(note));
    view["form"] = Form("totp.start",
                        Tr("添加验证器", "Add authenticator", lang),
                        std::move(fields), item);
  }
  if (!message.empty()) view["body"].push_back(Block(message));
  return view;
}

nlohmann::json TotpSetupView(const nlohmann::json& payload,
                             const std::string& lang,
                             const nlohmann::json& sudo) {
  const std::string secret = Text(payload, "secret");
  const std::string uri = Text(payload, "otpauthUrl");
  if (secret.empty()) {
    return ErrorView(Tr("服务器没有返回验证器密钥",
                        "The server returned no authenticator secret", lang));
  }
  std::string hidden = secret;
  if (!uri.empty()) hidden += "\n" + uri;
  nlohmann::json fields = nlohmann::json::array();
  fields.push_back(Field("code", Tr("验证器代码", "Authenticator code", lang),
                         "text", "", true));
  // Usually the elevation from totp.start still covers the confirm step. If
  // it lapsed, these fields let the user elevate again without losing the
  // freshly generated secret.
  for (const auto& extra : SudoFields(sudo, lang)) fields.push_back(extra);
  nlohmann::json body = OneBlock(
      Tr("把下面的密钥或 otpauth 链接加入验证器，然后输入验证器"
         "当前显示的 6 位代码。",
         "Add the secret or the otpauth link below to your "
         "authenticator, then enter the 6-digit code it shows.",
         lang));
  const std::string note = SudoNote(sudo, lang);
  if (!note.empty()) body.push_back(Block(note));
  return {{"type", "detail"},
          {"item", "totp"},
          {"title", Tr("两步验证", "Two-factor authentication", lang)},
          {"body", std::move(body)},
          {"secret_text", hidden},
          {"form", Form("totp.enable",
                        Tr("确认验证器代码", "Confirm authenticator code", lang),
                        std::move(fields), "totp")}};
}

nlohmann::json CodesView(const nlohmann::json& payload,
                         const std::string& lang) {
  const std::string codes = RecoveryCodes(payload);
  nlohmann::json body = OneBlock(
      Tr("这些恢复码只显示这一次。请离线保存；每个代码只能用于一次登录或 sudo。",
         "These recovery codes are shown only once. Keep them offline; each "
         "code works once for sign-in or sudo.", lang));
  nlohmann::json view = {
      {"type", "detail"},
      {"title", Tr("恢复码", "Recovery codes", lang)},
      {"body", std::move(body)},
  };
  if (!codes.empty()) {
    view["secret_text"] = codes;
  } else {
    view["body"].push_back(Block(Tr("服务器没有返回恢复码。",
                                    "The server returned no codes.", lang)));
  }
  return view;
}

nlohmann::json TokensView(const nlohmann::json& payload,
                          const std::string& lang,
                          const std::string& message,
                          const nlohmann::json& sudo) {
  nlohmann::json items = nlohmann::json::array();
  const nlohmann::json* list = nullptr;
  if (payload.is_object() && payload.contains("tokens") &&
      payload.at("tokens").is_array()) {
    list = &payload.at("tokens");
  } else if (payload.is_object() && payload.contains("items") &&
             payload.at("items").is_array()) {
    list = &payload.at("items");
  }
  if (list != nullptr) {
    for (const auto& token : *list) {
      if (!token.is_object()) continue;
      const std::string id = Text(token, "id");
      if (id.empty()) continue;
      std::string label = Text(token, "label");
      if (label.empty()) label = Tr("(无标签)", "(no label)", lang);
      std::string subtitle = Text(token, "kind");
      const std::string created = Text(token, "created_at");
      if (!created.empty()) {
        if (!subtitle.empty()) subtitle += " · ";
        subtitle += Tr("创建 ", "created ", lang) + created;
      }
      const std::string used = Text(token, "last_used_at");
      if (!used.empty()) {
        subtitle += Tr(" · 最近使用 ", " · last used ", lang) + used;
      }
      const std::string expires = Text(token, "expires_at");
      if (!expires.empty()) {
        subtitle += Tr(" · 到期 ", " · expires ", lang) + expires;
      }
      nlohmann::json item = {
          {"id", id}, {"title", label}, {"subtitle", subtitle}};
      if (!Flag(token, "active", true)) {
        item["badge"] = Tr("已撤销", "revoked", lang);
      } else if (Flag(token, "expired", false)) {
        item["badge"] = Tr("已过期", "expired", lang);
      } else if (Text(token, "kind") == "service") {
        item["badge"] = Tr("服务", "service", lang);
      }
      items.push_back(std::move(item));
    }
  }

  nlohmann::json fields = nlohmann::json::array();
  fields.push_back(Field("label", Tr("令牌名称", "Token label", lang), "text",
                         "", true));
  fields.push_back(Field("expiresDays",
                         Tr("有效期（天数，留空 = 永不过期）",
                            "Lifetime in days (blank = never expires)", lang),
                         "text", "", false));
  for (const auto& extra : SudoFields(sudo, lang)) fields.push_back(extra);

  nlohmann::json body = OneBlock(
      Tr("新建令牌的明文只显示一次；列表里永远只有元数据。",
         "A new token's plaintext is shown only once; the list only ever "
         "carries metadata.", lang));
  const std::string note = SudoNote(sudo, lang);
  if (!note.empty()) body.push_back(Block(note));
  if (!message.empty()) body.push_back(Block(message));

  return {{"type", "list"},
          {"title", Tr("个人令牌", "Personal tokens", lang)},
          {"items", std::move(items)},
          {"body", std::move(body)},
          {"form", Form("token.create", Tr("新建令牌", "Create token", lang),
                        std::move(fields), "")}};
}

nlohmann::json TokenDetailView(const nlohmann::json& token,
                               const std::string& lang,
                               const nlohmann::json& sudo) {
  (void)sudo;  // revoke needs no sudo; the parameter keeps the call uniform
  if (!token.is_object()) {
    return ErrorView(Tr("找不到这个令牌", "That token was not found", lang));
  }
  nlohmann::json meta = nlohmann::json::array();
  AddMeta(meta, Tr("标签", "Label", lang), Text(token, "label"));
  AddMeta(meta, Tr("类型", "Kind", lang), Text(token, "kind"));
  AddMeta(meta, Tr("创建时间", "Created", lang), Text(token, "created_at"));
  AddMeta(meta, Tr("最近使用", "Last used", lang), Text(token, "last_used_at"));
  const std::string expires = Text(token, "expires_at");
  AddMeta(meta, Tr("到期时间", "Expires", lang),
          expires.empty() ? Tr("永不过期", "never", lang) : expires);
  const bool usable = Flag(token, "usable", Flag(token, "active", true));
  AddMeta(meta, Tr("状态", "Status", lang),
          usable ? Tr("有效", "usable", lang)
                 : (Flag(token, "active", true)
                        ? Tr("已过期", "expired", lang)
                        : Tr("已撤销", "revoked", lang)));
  if (token.contains("scopes") && token.at("scopes").is_array()) {
    std::string scopes;
    for (const auto& scope : token.at("scopes")) {
      if (!scope.is_string()) continue;
      if (!scopes.empty()) scopes += " ";
      scopes += scope.get<std::string>();
    }
    if (!scopes.empty()) AddMeta(meta, Tr("作用域", "Scopes", lang), scopes);
  }

  const std::string id = Text(token, "id");
  nlohmann::json fields = nlohmann::json::array();
  fields.push_back(Field("confirm", Tr("确认撤销", "Confirm revoke", lang),
                         "bool", "false", true));
  const std::string label = Text(token, "label");
  return {{"type", "detail"},
          {"item", id},
          {"title", label.empty() ? Tr("个人令牌", "Personal token", lang)
                                  : label},
          {"meta", std::move(meta)},
          {"body", OneBlock(
                       Tr("撤销后使用该令牌的客户端会立即失效，无法恢复。",
                          "Revoking takes effect immediately; a client using "
                          "this token stops working and it cannot be undone.",
                          lang))},
          {"form", Form("token.revoke", Tr("撤销令牌", "Revoke token", lang),
                        std::move(fields), id)}};
}

nlohmann::json TokenCreatedView(const std::string& plaintext,
                                const std::string& lang) {
  const bool has_secret = !plaintext.empty();
  nlohmann::json view = {
      {"type", "detail"},
      {"title", Tr("令牌已创建", "Token created", lang)},
      {"body", OneBlock(
                   has_secret
                       ? Tr("明文只显示这一次，请立即保存到需要它的设备或密码"
                            "管理器。",
                            "The plaintext is shown only once. Save it now to "
                            "the device or password manager that needs it.",
                            lang)
                       : Tr("服务器没有返回令牌明文，请重新创建。",
                            "The server returned no plaintext; create the "
                            "token again.", lang))},
  };
  if (has_secret) view["secret_text"] = plaintext;
  return view;
}

}  // namespace spark::account_ext
