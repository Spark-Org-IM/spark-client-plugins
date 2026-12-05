#include "contact/view.h"

#include <algorithm>
#include <string>
#include <vector>

#include "common/text.h"

namespace spark::contact_ext {
namespace {

using plugin_common::Tr;

std::string Text(const nlohmann::json& object, const char* key) {
  if (!object.is_object() || !object.contains(key)) return {};
  const nlohmann::json& value = object.at(key);
  return value.is_string() ? value.get<std::string>() : std::string{};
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

// homepages and social links are [{name,url}]; render name (url).
std::string JoinLinks(const nlohmann::json& array) {
  if (!array.is_array()) return {};
  std::string out;
  for (const auto& entry : array) {
    if (!entry.is_object()) continue;
    const std::string name = entry.value("name", std::string{});
    const std::string url = entry.value("url", std::string{});
    if (name.empty() && url.empty()) continue;
    if (!out.empty()) out += " / ";
    if (name.empty()) {
      out += url;
    } else if (url.empty()) {
      out += name;
    } else {
      out += name + " (" + url + ")";
    }
  }
  return out;
}

void AddMeta(nlohmann::json& meta, const std::string& label,
             const std::string& value) {
  if (value.empty()) return;
  meta.push_back({{"label", label}, {"value", value}});
}

}  // namespace

nlohmann::json ErrorView(const std::string& message) {
  return {{"type", "error"}, {"message", message}};
}

nlohmann::json ListView(const nlohmann::json& page, const std::string& lang,
                        const std::string& query) {
  nlohmann::json items = nlohmann::json::array();
  if (page.is_object() && page.contains("items") && page.at("items").is_array()) {
    for (const auto& entry : page.at("items")) {
      if (!entry.is_object()) continue;
      const std::string slug = Text(entry, "slug");
      if (slug.empty()) continue;
      nlohmann::json item = {
          {"id", slug},
          {"title", Text(entry, "name")},
          {"subtitle", Text(entry, "title")},
      };
      const std::string url = Text(entry, "url");
      if (!url.empty()) item["url"] = url;
      items.push_back(std::move(item));
    }
  }

  nlohmann::json view = {
      {"type", "list"},
      {"title", Tr("联系", "Contacts", lang)},
      {"items", std::move(items)},
      {"input",
       {{"key", "q"},
        {"label",
         {{"zh-cn", "搜索姓名或职务"},
          {"en-us", "Search name or title"}}},
        {"value", query}}},
  };
  if (page.is_object() && page.value("hasMore", false)) {
    const int limit = page.value("limit", 20);
    const int offset = page.value("offset", 0);
    view["next"] = std::to_string(offset + limit);
  }
  return view;
}

nlohmann::json SearchPage(const nlohmann::json& payload) {
  nlohmann::json page = {
      {"items", nlohmann::json::array()},
      {"limit", 20},
      {"offset", 0},
      {"hasMore", false},
  };
  if (!payload.is_object()) return page;
  if (payload.contains("groups") && payload.at("groups").is_object()) {
    const nlohmann::json& groups = payload.at("groups");
    if (groups.contains("contact") && groups.at("contact").is_object()) {
      const nlohmann::json& group = groups.at("contact");
      if (group.contains("items") && group.at("items").is_array()) {
        page["items"] = group.at("items");
      }
    }
  }
  page["limit"] = payload.value("limit", 20);
  page["offset"] = payload.value("offset", 0);
  page["hasMore"] = payload.value("hasMore", false);
  return page;
}

nlohmann::json DetailView(const nlohmann::json& item, const std::string& lang,
                          int width, const std::string& base_url) {
  (void)width;  // the detail has no wrapping text
  nlohmann::json meta = nlohmann::json::array();
  AddMeta(meta, Tr("职务", "Title", lang), Text(item, "title"));

  // The site may link a contact to a site account ("账号为主"). The handle and
  // display name are plain text; the avatar is a site-relative path, so it is
  // resolved against the instance address when the host provides one.
  if (item.contains("user") && item.at("user").is_object()) {
    const nlohmann::json& user = item.at("user");
    const std::string name = Text(user, "name");
    const std::string handle = Text(user, "handle");
    std::string account;
    if (!name.empty() && !handle.empty() && name != handle) {
      account = name + " (@" + handle + ")";
    } else if (!handle.empty()) {
      account = "@" + handle;
    } else {
      account = name;
    }
    AddMeta(meta, Tr("账号", "Account", lang), account);
    std::string avatar = Text(user, "avatar");
    if (!avatar.empty() && avatar.rfind("http://", 0) != 0 &&
        avatar.rfind("https://", 0) != 0 && !base_url.empty()) {
      std::string root = base_url;
      while (!root.empty() && root.back() == '/') root.pop_back();
      avatar = root + (avatar.front() == '/' ? "" : "/") + avatar;
    }
    AddMeta(meta, Tr("头像", "Avatar", lang), avatar);
  }

  std::string tel = JoinStrings(item.contains("tel") ? item.at("tel")
                                                    : nlohmann::json{});
  const std::string tel_extra =
      JoinStrings(item.contains("telExtra") ? item.at("telExtra")
                                            : nlohmann::json{});
  if (!tel_extra.empty()) tel += (tel.empty() ? "" : " / ") + tel_extra;
  AddMeta(meta, Tr("电话", "Phone", lang), tel);

  std::string email = JoinStrings(item.contains("email") ? item.at("email")
                                                        : nlohmann::json{});
  const std::string email_extra =
      JoinStrings(item.contains("emailExtra") ? item.at("emailExtra")
                                              : nlohmann::json{});
  if (!email_extra.empty()) email += (email.empty() ? "" : " / ") + email_extra;
  AddMeta(meta, Tr("邮箱", "Email", lang), email);

  std::string homepage = JoinLinks(
      item.contains("homepage") ? item.at("homepage") : nlohmann::json{});
  const std::string homepage_extra =
      JoinLinks(item.contains("homepageExtra") ? item.at("homepageExtra")
                                                : nlohmann::json{});
  if (!homepage_extra.empty()) {
    homepage += (homepage.empty() ? "" : " / ") + homepage_extra;
  }
  AddMeta(meta, Tr("主页", "Homepage", lang), homepage);
  AddMeta(meta, Tr("社交", "Social", lang),
          JoinLinks(item.contains("social") ? item.at("social")
                                            : nlohmann::json{}));
  AddMeta(meta, "PGP", Text(item, "pgpFingerprint"));

  nlohmann::json view = {
      {"type", "detail"},
      {"item", Text(item, "slug")},
      {"title", Text(item, "name")},
      {"meta", std::move(meta)},
  };
  const std::string url = Text(item, "url");
  if (!url.empty()) view["url"] = url;
  // The frontend offers to import it; the extension never runs gpg.
  const std::string pgp_key = Text(item, "pgpKey");
  if (!pgp_key.empty()) view["pgp_key"] = pgp_key;
  return view;
}

}  // namespace spark::contact_ext
