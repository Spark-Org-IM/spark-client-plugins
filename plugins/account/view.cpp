#include "account/view.h"

#include <cctype>
#include <cstddef>
#include <ctime>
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

nlohmann::json SelectField(const std::string& key, const std::string& label,
                           const std::string& initial, bool required,
                           nlohmann::json options) {
  nlohmann::json field = Field(key, label, "select", initial, required);
  field["options"] = std::move(options);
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
int SudoNeed(const nlohmann::json& sudo);

bool SudoRequired(const nlohmann::json& sudo) {
  if (!sudo.is_object()) return true;  // status unknown: let the server decide
  if (sudo.contains("required")) return sudo.value("required", false);
  // Partial state documents may only carry need/policyLevel and points.
  if (!sudo.contains("need") && !sudo.contains("policyLevel")) return false;
  long long points = 0;
  if (sudo.contains("points") && sudo.at("points").is_number_integer()) {
    points = sudo.at("points").get<long long>();
  }
  return points < SudoNeed(sudo);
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

// The effective requirement is `need` (already capped by the server to what
// the account can verify); `policyLevel` is the uncapped configured policy
// level and is only a fallback for older/partial state documents.
int SudoNeed(const nlohmann::json& sudo) {
  if (!sudo.is_object()) return 1;
  if (sudo.contains("need") && sudo.at("need").is_number_integer()) {
    const int need = sudo.at("need").get<int>();
    if (need > 0) return need;
  }
  if (sudo.contains("policyLevel") &&
      sudo.at("policyLevel").is_number_integer()) {
    const int policy = sudo.at("policyLevel").get<int>();
    if (policy > 0) return policy;
  }
  return 1;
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
  const bool app = SudoHasMethod(sudo, "app");
  if (!password && !code && !email) {
    if (app) {
      return Tr("这个操作需要 ", "This action needs ", lang) +
             std::to_string(SudoNeed(sudo)) +
             Tr(" 点身份确认；可用方式：手机批准（请在「手机批准」页批准浏览"
                "器发起的请求）。",
                " points of identity confirmation; available: phone approval "
                "(approve the browser's request on the Phone approvals page).",
                lang);
    }
    return Tr("这个账号只能用通行密钥 / GPG / 第三方登录确认身份，桌面端暂不"
              "支持；请到网页完成。",
              "This account can only confirm identity with a passkey, GPG or a "
              "linked provider, which the desktop client does not support yet; "
              "finish on the website.", lang);
  }
  const int need = SudoNeed(sudo);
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
  if (app) {
    if (!methods.empty()) methods += Tr("、", ", ", lang);
    methods += Tr("手机批准", "phone approval", lang);
  }
  note += methods;
  note += Tr("。可以一次填好再提交；只填一项时，不够会提示继续补充。",
             ". You can fill several at once; if one is not enough, submit "
             "again with another factor.",
             lang);
  return note;
}

// Reads a boolean-like JSON field. Returns false when the key is absent or
// holds an unrecognized value, so callers can distinguish "false" from
// "missing" instead of silently falling back to true.
bool ReadFlag(const nlohmann::json& object, const char* key, bool& value) {
  if (!object.is_object() || !object.contains(key)) return false;
  const nlohmann::json& raw = object.at(key);
  if (raw.is_boolean()) {
    value = raw.get<bool>();
    return true;
  }
  if (raw.is_number_integer()) {
    value = raw.get<long long>() != 0;
    return true;
  }
  if (raw.is_string()) {
    const std::string text = plugin_common::ToLower(
        plugin_common::Trim(raw.get<std::string>()));
    if (text == "true" || text == "1" || text == "yes") {
      value = true;
      return true;
    }
    if (text == "false" || text == "0" || text == "no") {
      value = false;
      return true;
    }
  }
  return false;
}

// Gregorian calendar date → days since 1970-01-01 (Howard Hinnant's formula).
long long DaysFromCivil(int year, unsigned month, unsigned day) {
  year -= month <= 2 ? 1 : 0;
  const int era = (year >= 0 ? year : year - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(year - era * 400);
  const unsigned mp = month > 2 ? month - 3 : month + 9;
  const unsigned doy = (153 * mp + 2) / 5 + day - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return static_cast<long long>(era) * 146097 +
         static_cast<long long>(doe) - 719468;
}

bool ParseDigits(const std::string& text, std::size_t start, std::size_t count,
                 int& out) {
  if (start + count > text.size()) return false;
  int value = 0;
  for (std::size_t i = start; i < start + count; ++i) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c < '0' || c > '9') return false;
    value = value * 10 + static_cast<int>(c - '0');
  }
  out = value;
  return true;
}

// Parses the server's `YYYY-MM-DD HH:MM:SS` (also accepts `T`, fractional
// seconds, `Z` and a numeric UTC offset). Returns false when unparseable.
bool ParseUtcTimestamp(const std::string& raw, long long& epoch_seconds) {
  const std::string text = plugin_common::Trim(raw);
  if (text.size() < 19) return false;
  if (text[4] != '-' || text[7] != '-' ||
      (text[10] != ' ' && text[10] != 'T') || text[13] != ':' ||
      text[16] != ':') {
    return false;
  }
  int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
  if (!ParseDigits(text, 0, 4, year) || !ParseDigits(text, 5, 2, month) ||
      !ParseDigits(text, 8, 2, day) || !ParseDigits(text, 11, 2, hour) ||
      !ParseDigits(text, 14, 2, minute) ||
      !ParseDigits(text, 17, 2, second)) {
    return false;
  }
  if (month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 ||
      minute > 59 || second > 60) {
    return false;
  }
  std::size_t pos = 19;
  if (pos < text.size() && text[pos] == '.') {
    ++pos;
    const std::size_t digits = pos;
    while (pos < text.size() &&
           std::isdigit(static_cast<unsigned char>(text[pos]))) {
      ++pos;
    }
    if (pos == digits) return false;
  }
  int offset_seconds = 0;
  if (pos < text.size()) {
    const char marker = text[pos];
    if (marker == 'Z' || marker == 'z') {
      ++pos;
    } else if (marker == '+' || marker == '-') {
      ++pos;
      int off_hour = 0, off_minute = 0;
      if (!ParseDigits(text, pos, 2, off_hour)) return false;
      pos += 2;
      if (pos < text.size() && text[pos] == ':') ++pos;
      if (pos + 1 < text.size()) {
        if (!ParseDigits(text, pos, 2, off_minute)) return false;
        pos += 2;
      }
      if (off_hour > 23 || off_minute > 59) return false;
      offset_seconds = off_hour * 3600 + off_minute * 60;
      if (marker == '-') offset_seconds = -offset_seconds;
    } else {
      return false;
    }
  }
  if (!plugin_common::Trim(text.substr(pos)).empty()) return false;
  const long long days =
      DaysFromCivil(year, static_cast<unsigned>(month),
                    static_cast<unsigned>(day));
  epoch_seconds = days * 86400 + hour * 3600 + minute * 60 + second -
                  offset_seconds;
  return true;
}

enum class TokenState { Usable, Expired, Revoked, NotUsable, Unknown };

TokenState TokenStateOf(const nlohmann::json& token, long long now) {
  bool usable = false;
  const bool has_usable = ReadFlag(token, "usable", usable);
  bool active = false;
  const bool has_active = ReadFlag(token, "active", active);

  bool revoked_known = false;
  bool revoked = false;
  if (has_active) {
    revoked_known = true;
    revoked = !active;
  } else if (token.is_object() && token.contains("revoked_at")) {
    const nlohmann::json& value = token.at("revoked_at");
    if (value.is_null()) {
      revoked_known = true;
      revoked = false;
    } else if (value.is_string()) {
      revoked_known = true;
      revoked = !plugin_common::Trim(value.get<std::string>()).empty();
    }
  }

  bool expired_known = false;
  bool expired = false;
  bool expired_flag = false;
  const bool has_expired_flag = ReadFlag(token, "expired", expired_flag);
  bool expires_known = false;
  bool expires_past = false;
  if (token.is_object() && token.contains("expires_at")) {
    const nlohmann::json& value = token.at("expires_at");
    if (value.is_null()) {
      expires_known = true;
      expires_past = false;
    } else if (value.is_string()) {
      const std::string text = plugin_common::Trim(value.get<std::string>());
      if (text.empty()) {
        expires_known = true;
        expires_past = false;
      } else {
        long long timestamp = 0;
        if (ParseUtcTimestamp(text, timestamp)) {
          expires_known = true;
          expires_past = timestamp <= now;
        }
      }
    }
  }
  if (has_expired_flag) {
    expired_known = true;
    expired = expired_flag;
    // Be conservative: a past expires_at makes the token expired even if the
    // server's derived `expired` flag was omitted or stale.
    if (expires_known && expires_past) expired = true;
  } else if (expires_known) {
    expired_known = true;
    expired = expires_past;
  }

  if (has_usable) {
    if (usable) return TokenState::Usable;
    if (revoked_known && revoked) return TokenState::Revoked;
    if (expired_known && expired) return TokenState::Expired;
    return TokenState::NotUsable;
  }
  if (revoked_known && revoked) return TokenState::Revoked;
  if (expired_known && expired) return TokenState::Expired;
  if (revoked_known && !revoked && expired_known && !expired) {
    return TokenState::Usable;
  }
  return TokenState::Unknown;
}

std::string TokenStateLabel(TokenState state, const std::string& lang) {
  switch (state) {
    case TokenState::Usable:
      return Tr("有效", "usable", lang);
    case TokenState::Expired:
      return Tr("已过期", "expired", lang);
    case TokenState::Revoked:
      return Tr("已撤销", "revoked", lang);
    case TokenState::NotUsable:
      return Tr("不可用", "not usable", lang);
    case TokenState::Unknown:
    default:
      return Tr("有效需确认", "status unconfirmed", lang);
  }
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

bool IsNumericId(const std::string& id) {
  if (id.empty()) return false;
  for (const char c : id) {
    if (c < '0' || c > '9') return false;
  }
  return true;
}

std::string NormalizeApprovalCode(const std::string& code) {
  std::string out;
  for (const unsigned char c : code) {
    if (std::isspace(c)) continue;
    char ch = static_cast<char>(c);
    if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    out.push_back(ch);
  }
  if (out.size() != 2) return {};
  for (const char c : out) {
    const bool digit = c >= '0' && c <= '9';
    const bool hex = c >= 'A' && c <= 'F';
    if (!digit && !hex) return {};
  }
  return out;
}

nlohmann::json VisibilityChanges(const nlohmann::json& me,
                                 const nlohmann::json& values) {
  nlohmann::json changes = nlohmann::json::object();
  if (!values.is_object()) return changes;
  const nlohmann::json* user = UnwrapUser(me);
  static const nlohmann::json kEmpty = nlohmann::json::object();
  const nlohmann::json& visibility =
      user == nullptr ? kEmpty : Visibility(*user);
  struct Field {
    const char* form_key;
    const char* visibility_key;
  };
  static const Field kFields[] = {
      {"searchable", "searchable"},
      {"profile", "profile"},
      {"email_public", "email"},
  };
  for (const Field& field : kFields) {
    if (!values.contains(field.form_key)) continue;
    const bool before = Flag(visibility, field.visibility_key, true);
    const bool after = Flag(values, field.form_key, before);
    if (after != before) changes[field.visibility_key] = after;
  }
  return changes;
}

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

const nlohmann::json* FindApproval(const nlohmann::json& payload,
                                   const std::string& id) {
  if (!payload.is_object() || id.empty()) return nullptr;
  const nlohmann::json* list = nullptr;
  if (payload.contains("requests") && payload.at("requests").is_array()) {
    list = &payload.at("requests");
  } else if (payload.contains("items") && payload.at("items").is_array()) {
    list = &payload.at("items");
  }
  if (list == nullptr) return nullptr;
  for (const auto& approval : *list) {
    if (!approval.is_object()) continue;
    if (Text(approval, "id") == id) return &approval;
  }
  return nullptr;
}

const nlohmann::json* FindHook(const nlohmann::json& payload,
                               const std::string& id) {
  if (!payload.is_object() || id.empty()) return nullptr;
  const nlohmann::json* list = nullptr;
  if (payload.contains("hooks") && payload.at("hooks").is_array()) {
    list = &payload.at("hooks");
  } else if (payload.contains("items") && payload.at("items").is_array()) {
    list = &payload.at("items");
  }
  if (list == nullptr) return nullptr;
  for (const auto& hook : *list) {
    if (!hook.is_object()) continue;
    if (Text(hook, "id") == id) return &hook;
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
                               const nlohmann::json& sudo, long long now) {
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
  const long long moment =
      now > 0 ? now : static_cast<long long>(std::time(nullptr));
  AddMeta(meta, Tr("状态", "Status", lang),
          TokenStateLabel(TokenStateOf(token, moment), lang));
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

namespace {

std::string ApprovalKindText(const std::string& kind, const std::string& lang) {
  if (kind == "login") return Tr("登录批准", "Sign-in approval", lang);
  if (kind == "sudo") return Tr("身份确认批准", "Sudo approval", lang);
  return kind.empty() ? Tr("批准请求", "Approval request", lang) : kind;
}

std::string ApprovalExpiryText(const nlohmann::json& approval,
                               const std::string& lang) {
  if (!approval.contains("expiresIn")) return {};
  const nlohmann::json& raw = approval.at("expiresIn");
  long long seconds = -1;
  auto parse_seconds = [](const std::string& text) -> long long {
    if (text.empty()) return -1;
    long long value = 0;
    for (const char c : text) {
      if (c < '0' || c > '9') return -1;
      if (value > 1000000000000LL) return -1;
      value = value * 10 + (c - '0');
    }
    return value;
  };
  if (raw.is_number_integer()) {
    seconds = raw.get<long long>();
  } else if (raw.is_string()) {
    seconds =
        parse_seconds(plugin_common::Trim(raw.get<std::string>()));
  }
  if (seconds < 0) return {};
  return std::to_string(seconds) + Tr(" 秒", "s", lang);
}

}  // namespace

nlohmann::json ApprovalsView(const nlohmann::json& payload,
                             const std::string& lang,
                             const std::string& message) {
  nlohmann::json items = nlohmann::json::array();
  const nlohmann::json* list = nullptr;
  if (payload.is_object() && payload.contains("requests") &&
      payload.at("requests").is_array()) {
    list = &payload.at("requests");
  } else if (payload.is_object() && payload.contains("items") &&
             payload.at("items").is_array()) {
    list = &payload.at("items");
  }
  if (list != nullptr) {
    for (const auto& approval : *list) {
      if (!approval.is_object()) continue;
      const std::string id = Text(approval, "id");
      if (id.empty()) continue;
      const std::string kind = Text(approval, "kind");
      const std::string detail = Text(approval, "detail");
      const std::string ip = Text(approval, "ip");
      const std::string ua = Text(approval, "userAgent");
      const std::string created = Text(approval, "createdAt");
      const std::string expires = ApprovalExpiryText(approval, lang);
      const std::string kind_label = ApprovalKindText(kind, lang);

      nlohmann::json item = {
          {"id", id},
          {"title", detail.empty() ? kind_label : detail},
          {"badge", kind_label},
      };
      std::string subtitle = kind_label;
      if (!ip.empty()) subtitle += Tr(" · IP ", " · IP ", lang) + ip;
      if (!ua.empty()) subtitle += Tr(" · 客户端 ", " · client ", lang) + ua;
      if (!created.empty()) {
        subtitle += Tr(" · 创建 ", " · created ", lang) + created;
      }
      if (!expires.empty()) {
        subtitle += Tr(" · 剩余 ", " · expires in ", lang) + expires;
      }
      item["subtitle"] = subtitle;
      // Keep the raw pending fields available to clients that want to render
      // them directly. The consent code and browser token are never present
      // in this endpoint's response, and we never copy unknown keys.
      item["kind"] = kind;
      if (!detail.empty()) item["detail"] = detail;
      if (!ip.empty()) item["ip"] = ip;
      if (!ua.empty()) item["userAgent"] = ua;
      if (!created.empty()) item["createdAt"] = created;
      if (approval.contains("expiresIn")) {
        item["expiresIn"] = approval.at("expiresIn");
      }
      items.push_back(std::move(item));
    }
  }

  nlohmann::json body = nlohmann::json::array();
  if (items.empty()) {
    body.push_back(Block(Tr(
        "当前没有待批准的请求。在浏览器发起登录或敏感操作后，新的请求会出现在这里。",
        "There are no pending approval requests. Requests started in the "
        "browser appear here.",
        lang)));
  } else {
    body.push_back(Block(Tr(
        "选择一条待批准的请求，核对详情后输入浏览器上显示的 2 位同意码批准，或直接拒绝。",
        "Select a pending request, check the details, then approve with the "
        "2-hex consent code shown in the browser or deny it.",
        lang)));
  }
  if (!message.empty()) body.push_back(Block(message));

  return {{"type", "list"},
          {"title", Tr("手机批准", "Phone approvals", lang)},
          {"items", std::move(items)},
          {"body", std::move(body)}};
}

nlohmann::json ApprovalDetailView(const nlohmann::json& approval,
                                  const std::string& lang,
                                  const std::string& message) {
  if (!approval.is_object()) {
    return ErrorView(
        Tr("找不到这个批准请求", "That approval request was not found", lang));
  }
  const std::string id = Text(approval, "id");
  if (id.empty()) {
    return ErrorView(
        Tr("找不到这个批准请求", "That approval request was not found", lang));
  }
  const std::string kind = Text(approval, "kind");
  const std::string detail = Text(approval, "detail");
  const std::string ip = Text(approval, "ip");
  const std::string ua = Text(approval, "userAgent");
  const std::string created = Text(approval, "createdAt");
  const std::string expires = ApprovalExpiryText(approval, lang);

  nlohmann::json meta = nlohmann::json::array();
  AddMeta(meta, Tr("编号", "ID", lang), id);
  AddMeta(meta, Tr("类型", "Kind", lang), ApprovalKindText(kind, lang));
  AddMeta(meta, Tr("详情", "Detail", lang), detail);
  AddMeta(meta, Tr("IP", "IP", lang), ip);
  AddMeta(meta, Tr("客户端", "User agent", lang), ua);
  AddMeta(meta, Tr("创建时间", "Created", lang), created);
  AddMeta(meta, Tr("剩余时间", "Expires in", lang), expires);

  nlohmann::json body = nlohmann::json::array(
      {Block(Tr("请核对上方请求详情与浏览器上显示的 2 位同意码。批准后，浏览器"
                "上的登录或身份确认即可继续；如不是你本人的操作，请拒绝。",
                "Check the request details above against the 2-hex consent "
                "code shown in the browser. Approving lets the browser finish "
                "its sign-in or identity check; deny it if you did not start "
                "this request.",
                lang))});
  if (!message.empty()) body.push_back(Block(message));

  nlohmann::json approve_fields = nlohmann::json::array();
  approve_fields.push_back(Field(
      "code",
      Tr("同意码（浏览器上显示的 2 位十六进制）",
         "Consent code (2 hex digits shown in the browser)", lang),
      "text", "", true));
  nlohmann::json approve_form = Form(
      "approval.approve", Tr("批准请求", "Approve request", lang),
      std::move(approve_fields), id);

  nlohmann::json deny_fields = nlohmann::json::array();
  deny_fields.push_back(Field("confirm",
                              Tr("确认拒绝该请求", "Confirm denial", lang),
                              "bool", "false", true));
  nlohmann::json deny_form =
      Form("approval.deny", Tr("拒绝请求", "Deny request", lang),
           std::move(deny_fields), id);

  return {{"type", "detail"},
          {"item", id},
          {"title", Tr("批准请求 #", "Approval request #", lang) + id},
          {"meta", std::move(meta)},
          {"body", std::move(body)},
          {"form", approve_form},
          {"approve_form", approve_form},
          {"deny_form", deny_form},
          {"forms", nlohmann::json::array({approve_form, deny_form})}};
}

namespace {

std::string HookDirectionLabel(const std::string& direction,
                               const std::string& lang) {
  return direction == "out" ? Tr("出站", "outbound", lang)
                            : Tr("入站", "inbound", lang);
}

std::string HookEndpointText(const nlohmann::json& hook,
                             const std::string& lang) {
  std::string endpoint = Text(hook, "endpoint");
  if (endpoint.empty()) {
    const std::string id = Text(hook, "id");
    if (!id.empty()) endpoint = "/api/v2/hook/" + id;
  }
  (void)lang;
  return endpoint;
}

void AddHookMeta(nlohmann::json& meta, const nlohmann::json& hook,
                 const std::string& lang) {
  const std::string id = Text(hook, "id");
  const std::string direction = Text(hook, "direction");
  AddMeta(meta, Tr("编号", "ID", lang), id);
  AddMeta(meta, Tr("名称", "Name", lang), Text(hook, "name"));
  AddMeta(meta, Tr("方向", "Direction", lang),
          HookDirectionLabel(direction, lang));
  AddMeta(meta, Tr("状态", "Status", lang),
          Flag(hook, "enabled", true) ? Tr("已启用", "Enabled", lang)
                                      : Tr("已停用", "Disabled", lang));
  if (direction == "out") {
    AddMeta(meta, Tr("目标 URL", "Target URL", lang),
            Text(hook, "target_url"));
    AddMeta(meta, Tr("格式", "Format", lang), Text(hook, "format"));
    AddMeta(meta, Tr("签名密钥", "Signing secret", lang),
            Flag(hook, "has_secret", false)
                ? Tr("已配置（仅创建时显示一次）",
                     "configured (shown only once at creation)", lang)
                : Tr("未配置", "not configured", lang));
    AddMeta(meta, Tr("自定义请求头", "Custom header", lang),
            Flag(hook, "has_auth", false) ? Tr("已配置", "configured", lang)
                                          : Tr("未配置", "not configured", lang));
  } else {
    AddMeta(meta, Tr("端点", "Endpoint", lang), HookEndpointText(hook, lang));
    AddMeta(meta, Tr("凭据提示", "Credential hint", lang),
            Text(hook, "token_hint"));
  }
  std::string last_status;
  if (hook.contains("last_status") && !hook.at("last_status").is_null()) {
    const nlohmann::json& raw = hook.at("last_status");
    if (raw.is_number_integer()) {
      last_status = std::to_string(raw.get<long long>());
    } else if (raw.is_string()) {
      last_status = raw.get<std::string>();
    }
  }
  AddMeta(meta, Tr("最近状态", "Last status", lang),
          last_status.empty() ? Tr("尚无", "none yet", lang) : last_status);
  AddMeta(meta, Tr("最近发送", "Last delivery", lang),
          Text(hook, "last_at"));
  AddMeta(meta, Tr("创建时间", "Created", lang),
          Text(hook, "created_at"));
}

}  // namespace

nlohmann::json HooksView(const nlohmann::json& payload,
                         const std::string& lang,
                         const std::string& message) {
  nlohmann::json items = nlohmann::json::array();
  const nlohmann::json* list = nullptr;
  if (payload.is_object() && payload.contains("hooks") &&
      payload.at("hooks").is_array()) {
    list = &payload.at("hooks");
  } else if (payload.is_object() && payload.contains("items") &&
             payload.at("items").is_array()) {
    list = &payload.at("items");
  }
  if (list != nullptr) {
    for (const auto& hook : *list) {
      if (!hook.is_object()) continue;
      const std::string id = Text(hook, "id");
      if (id.empty()) continue;
      const std::string name = Text(hook, "name");
      const std::string direction = Text(hook, "direction");
      const bool enabled = Flag(hook, "enabled", true);
      const std::string direction_label =
          HookDirectionLabel(direction, lang);
      nlohmann::json item = {
          {"id", id},
          {"title", name.empty() ? direction_label : name},
      };
      std::string subtitle = direction_label;
      if (direction == "out") {
        const std::string url = Text(hook, "target_url");
        if (!url.empty()) subtitle += " · " + url;
        const std::string format = Text(hook, "format");
        if (!format.empty()) subtitle += " · " + format;
      } else {
        const std::string endpoint = HookEndpointText(hook, lang);
        if (!endpoint.empty()) subtitle += " · " + endpoint;
        const std::string hint = Text(hook, "token_hint");
        if (!hint.empty()) subtitle += " · " + hint;
      }
      item["subtitle"] = subtitle;
      item["badge"] =
          enabled ? direction_label : Tr("已停用", "disabled", lang);
      if (!enabled) item["badge"] = Tr("已停用", "disabled", lang);
      items.push_back(std::move(item));
    }
  }

  nlohmann::json body = nlohmann::json::array();
  if (items.empty()) {
    body.push_back(Block(Tr(
        "还没有 Webhook。入站 Webhook 让脚本或手机把通知推到这个账号；出站 "
        "Webhook 把通知转发到你指定的 HTTP 地址。",
        "There are no webhooks yet. An inbound webhook lets scripts or "
        "phones push notices to this account; an outbound webhook forwards "
        "notices to an HTTP endpoint you choose.",
        lang)));
  } else {
    body.push_back(Block(Tr(
        "选择一条 Webhook 查看详情、发送测试或删除。凭据只在创建时显示一次，"
        "之后只保留提示。",
        "Select a webhook to see details, send a test or delete it. The "
        "credential is shown only once at creation; later only a hint stays.",
        lang)));
  }
  if (payload.is_object() && payload.contains("max") &&
      payload.at("max").is_number_integer()) {
    const long long max_hooks = payload.at("max").get<long long>();
    const long long used = static_cast<long long>(items.size());
    body.push_back(Block(Tr("已创建 ", "Created ", lang) +
                         std::to_string(used) + " / " +
                         std::to_string(max_hooks) + Tr(" 个", "", lang)));
  }
  if (!message.empty()) body.push_back(Block(message));

  nlohmann::json fields = nlohmann::json::array();
  fields.push_back(Field("name", Tr("名称（可选）", "Name (optional)", lang),
                         "text", "", false));
  fields.push_back(SelectField(
      "direction", Tr("方向", "Direction", lang), "in", true,
      nlohmann::json::array(
          {{{"value", "in"},
            {"label", Tr("入站（接收推送）", "Inbound (receive pushes)", lang)}},
           {{"value", "out"},
            {"label", Tr("出站（转发通知）", "Outbound (forward notices)",
                         lang)}}})));
  fields.push_back(Field(
      "target_url",
      Tr("目标 URL（仅出站，http/https）",
         "Target URL (outbound only, http/https)", lang),
      "text", "", false));
  fields.push_back(SelectField(
      "format", Tr("格式（仅出站）", "Format (outbound only)", lang), "json",
      false,
      nlohmann::json::array({{{"value", "json"}, {"label", "json"}},
                             {{"value", "ntfy"}, {"label", "ntfy"}},
                             {{"value", "generic"}, {"label", "generic"}}})));
  fields.push_back(Field(
      "secret",
      Tr("签名密钥（仅出站，留空自动生成）",
         "Signing secret (outbound only, blank = generate)", lang),
      "text", "", false));
  fields.push_back(Field(
      "header_auth",
      Tr("Authorization 头（仅出站，可选）",
         "Authorization header (outbound only, optional)", lang),
      "text", "", false));
  fields.push_back(Field("enabled", Tr("启用", "Enabled", lang), "bool",
                         "true", false));

  return {{"type", "list"},
          {"title", Tr("Webhook", "Webhooks", lang)},
          {"items", std::move(items)},
          {"body", std::move(body)},
          {"form", Form("hook.create",
                        Tr("新建 Webhook", "New webhook", lang),
                        std::move(fields), "")}};
}

nlohmann::json HookDetailView(const nlohmann::json& hook,
                              const std::string& lang,
                              const std::string& message) {
  if (!hook.is_object() || Text(hook, "id").empty()) {
    return ErrorView(Tr("找不到这个 Webhook", "That webhook was not found",
                        lang));
  }
  const std::string id = Text(hook, "id");
  const std::string name = Text(hook, "name");
  const std::string direction = Text(hook, "direction");
  const std::string direction_label = HookDirectionLabel(direction, lang);

  nlohmann::json meta = nlohmann::json::array();
  AddHookMeta(meta, hook, lang);

  nlohmann::json body = nlohmann::json::array();
  if (direction == "in") {
    body.push_back(Block(Tr(
        "入站 Webhook 用 Authorization: Bearer <令牌> 或 X-Hook-Token: <令牌> "
        "请求端点；JSON 可包含 title、body、level、link。每 2 秒最多接收一次。",
        "Send POST requests to the endpoint with Authorization: Bearer <token> "
        "or X-Hook-Token: <token>; the JSON body may carry title, body, level "
        "and link. At most one push is accepted every 2 seconds.",
        lang)));
  } else {
    body.push_back(Block(Tr(
        "出站 Webhook 会在有新通知时向目标地址发送请求，并使用签名密钥签名。"
        "目标地址受服务器网络策略限制。",
        "The outbound webhook sends a request to the target URL when a new "
        "notice appears and signs it with the secret. The target is subject "
        "to the server's network policy.",
        lang)));
  }
  if (!message.empty()) body.push_back(Block(message));

  nlohmann::json forms = nlohmann::json::array();
  if (direction == "out") {
    nlohmann::json test_fields = nlohmann::json::array();
    forms.push_back(Form("hook.test",
                         Tr("发送测试", "Send test", lang),
                         std::move(test_fields), id));
  }
  nlohmann::json delete_fields = nlohmann::json::array();
  delete_fields.push_back(Field("confirm",
                                Tr("确认删除这个 Webhook", "Confirm deletion",
                                   lang),
                                "bool", "false", true));
  nlohmann::json delete_form =
      Form("hook.delete", Tr("删除 Webhook", "Delete webhook", lang),
           std::move(delete_fields), id);
  forms.push_back(delete_form);

  return {{"type", "detail"},
          {"item", id},
          {"title", name.empty() ? direction_label : name},
          {"meta", std::move(meta)},
          {"body", std::move(body)},
          {"form", delete_form},
          {"forms", std::move(forms)}};
}

nlohmann::json HookCreatedView(const nlohmann::json& payload,
                               const std::string& lang) {
  const nlohmann::json hook =
      payload.is_object() && payload.contains("hook") &&
              payload.at("hook").is_object()
          ? payload.at("hook")
          : nlohmann::json::object();
  const std::string direction = Text(hook, "direction");
  const std::string token = Text(payload, "token");
  std::string endpoint = Text(payload, "endpoint");
  if (endpoint.empty()) endpoint = HookEndpointText(hook, lang);
  const std::string secret = Text(payload, "secret");

  std::string secret_text;
  if (!token.empty()) {
    if (!endpoint.empty()) secret_text += "Endpoint: " + endpoint + "\n";
    secret_text += "Token: " + token;
  } else if (!secret.empty()) {
    secret_text += "Secret: " + secret;
  }

  nlohmann::json body = nlohmann::json::array();
  body.push_back(Block(
      secret_text.empty()
          ? Tr("Webhook 已创建，但服务器没有返回凭据；可以删除后重新创建。",
               "The webhook was created, but the server returned no "
               "credential; delete and recreate it.",
               lang)
          : Tr("凭据只显示这一次，请立即保存。之后列表里只会保留提示。",
               "The credential is shown only once. Save it now; afterwards "
               "only a hint remains in the list.",
               lang)));
  if (!token.empty()) {
    body.push_back(Block(Tr(
        "入站推送时把令牌放在请求头 Authorization: Bearer <令牌> 或 "
        "X-Hook-Token: <令牌> 中，POST 到上面的端点。",
        "For inbound pushes, POST to the endpoint above with the token in "
        "the Authorization: Bearer <token> or X-Hook-Token: <token> header.",
        lang)));
  } else if (!secret.empty()) {
    body.push_back(Block(Tr(
        "出站请求会使用这个签名密钥；服务器已保存它，之后无法再查看。",
        "Outbound requests are signed with this secret; the server stores it "
        "and it cannot be viewed again.",
        lang)));
  }

  nlohmann::json view = {
      {"type", "detail"},
      {"title", Tr("Webhook 已创建", "Webhook created", lang)},
      {"body", std::move(body)},
  };
  if (!hook.empty()) {
    nlohmann::json meta = nlohmann::json::array();
    AddHookMeta(meta, hook, lang);
    view["meta"] = std::move(meta);
    const std::string id = Text(hook, "id");
    if (!id.empty()) view["item"] = id;
  }
  if (!secret_text.empty()) view["secret_text"] = secret_text;
  return view;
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
