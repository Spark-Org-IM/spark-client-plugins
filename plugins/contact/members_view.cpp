#include "contact/members_view.h"

#include <string>

#include "common/text.h"

namespace spark::contact_ext {
namespace {

using plugin_common::Tr;

std::string Text(const nlohmann::json& object, const char* key) {
  if (!object.is_object() || !object.contains(key)) return {};
  const nlohmann::json& value = object.at(key);
  return value.is_string() ? value.get<std::string>() : std::string{};
}

std::string RoleLabel(const std::string& role, const std::string& lang) {
  if (role == "admin") return Tr("管理员", "Admin", lang);
  if (role == "guest") return Tr("访客", "Guest", lang);
  if (role == "user") return Tr("成员", "Member", lang);
  return role;
}

std::string JoinStrings(const nlohmann::json& array) {
  if (!array.is_array()) return {};
  std::string out;
  for (const auto& entry : array) {
    if (!entry.is_string()) continue;
    if (!out.empty()) out += " / ";
    out += entry.get<std::string>();
  }
  return out;
}

void AddMeta(nlohmann::json& meta, const std::string& label,
             const std::string& value) {
  if (value.empty()) return;
  meta.push_back({{"label", label}, {"value", value}});
}

std::string DisplayNameOf(const nlohmann::json& user) {
  const std::string full = Text(user, "fullName");
  if (!full.empty()) return full;
  return Text(user, "username");
}

}  // namespace

nlohmann::json LoginRequiredView(const std::string& lang) {
  return ErrorView(Tr("成员搜索需要先登录 Spark ORG 账号，请在“我的”页登录"
                      "后重试。",
                      "Member search needs a Spark ORG account. Sign in on "
                      "the Me page and try again.",
                      lang));
}

nlohmann::json MembersListView(const nlohmann::json& payload,
                               const std::string& query,
                               const std::string& lang) {
  nlohmann::json items = nlohmann::json::array();
  if (payload.is_object() && payload.contains("users") &&
      payload.at("users").is_array()) {
    for (const auto& user : payload.at("users")) {
      if (!user.is_object()) continue;
      const std::string username = Text(user, "username");
      if (username.empty()) continue;
      const std::string role = Text(user, "role");
      nlohmann::json item = {
          {"id", username},
          {"title", DisplayNameOf(user)},
          {"subtitle", RoleLabel(role, lang)},
      };
      const std::string emails = JoinStrings(
          user.contains("emails") ? user.at("emails") : nlohmann::json{});
      if (!emails.empty()) {
        item["subtitle"] =
            item["subtitle"].get<std::string>() + " · " + emails;
      }
      if (role == "admin") item["badge"] = Tr("管理员", "Admin", lang);
      items.push_back(std::move(item));
    }
  }

  nlohmann::json view = {
      {"type", "list"},
      {"title", Tr("成员", "Members", lang)},
      {"items", std::move(items)},
      {"input",
       {{"key", "q"},
        {"label",
         {{"zh-cn", "搜索用户名或显示名"},
          {"en-us", "Search username or name"}}},
        {"value", query}}},
  };

  // The users endpoint pages with offset/limit but has no cursor token; build
  // one from the numbers it returns.
  if (payload.is_object() && payload.value("hasMore", false)) {
    const int limit = payload.value("limit", 20);
    const int offset = payload.value("offset", 0);
    view["next"] = std::to_string(offset + limit);
  }
  return view;
}

nlohmann::json MemberDetailView(const nlohmann::json& envelope,
                                const std::string& lang) {
  if (!envelope.is_object() || !envelope.contains("user") ||
      !envelope.at("user").is_object()) {
    return ErrorView(Tr("服务器返回了无法识别的用户资料",
                       "The server returned an unexpected profile", lang));
  }
  const nlohmann::json& user = envelope.at("user");
  const std::string username = Text(user, "username");

  nlohmann::json meta = nlohmann::json::array();
  AddMeta(meta, Tr("用户名", "Username", lang), username);
  AddMeta(meta, Tr("角色", "Role", lang), RoleLabel(Text(user, "role"), lang));
  AddMeta(meta, Tr("最近在线", "Last seen", lang),
          Text(user, "lastSeenAt"));

  std::string email = Text(user, "displayEmail");
  if (email.empty()) {
    email = JoinStrings(
        user.contains("emails") ? user.at("emails") : nlohmann::json{});
  }
  AddMeta(meta, Tr("邮箱", "Email", lang), email);

  std::string pgp = Text(user, "pgpFingerprint");
  if (!pgp.empty()) {
    const std::string algorithm = Text(user, "pgpAlgorithm");
    if (!algorithm.empty()) pgp += " (" + algorithm + ")";
    const std::string created = Text(user, "pgpCreatedAt");
    if (!created.empty()) {
      pgp += Tr(" · 创建于 ", " · created ", lang) + created;
    }
    if (user.value("pgpRevoked", false)) pgp += Tr(" · 已吊销", " · revoked",
                                                   lang);
    const int self_sigs = user.value("pgpSelfSignatures", 0);
    const int third_party = user.value("pgpThirdPartySignatures", 0);
    if (self_sigs > 0 || third_party > 0) {
      pgp += " · " + Tr("自签名 ", "self-signed ", lang) +
             std::to_string(self_sigs) + Tr(" / 第三方 ", " / third-party ",
                                            lang) +
             std::to_string(third_party);
    }
    AddMeta(meta, "PGP", pgp);
  }

  nlohmann::json view = {
      {"type", "detail"},
      {"item", username},
      {"title", DisplayNameOf(user)},
      {"meta", std::move(meta)},
  };
  const std::string key = Text(user, "pgpPublicKey");
  if (!key.empty()) view["pgp_key"] = key;
  return view;
}

}  // namespace spark::contact_ext
