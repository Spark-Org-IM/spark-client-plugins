// The contact extension: the Spark ORG "contact" and "members" pages as one
// ABI 2 extension.
//
// Both pages are about people: contact is the public team list, members is the
// signed-in member directory. List and detail come from
// /api/v2/{lang}/contact*.json and /api/v2/{lang}/user*.json; either detail may
// carry an ASCII-armored PGP key. Importing it is a host action (import_pgp),
// so the extension never runs gpg and never sees the keyring. Keeping both in
// one package also keeps them on the same account token the host proxies.

#include "plugin/sdk.h"

#include <algorithm>
#include <cctype>
#include <exception>
#include <string>

#include <nlohmann/json.hpp>

#include "common/text.h"
#include "contact/members_view.h"
#include "contact/view.h"

namespace spark::contact_ext {
namespace {

using plugin_common::Tr;

constexpr int kDefaultPageSize = 20;

std::string Describe(const nlohmann::json& payload) {
  if (payload.is_object() && payload.contains("error") &&
      payload.at("error").is_object()) {
    const auto& error = payload.at("error");
    const std::string message = error.value("message", std::string{});
    if (!message.empty()) return message;
    const std::string code = error.value("code", std::string{});
    if (!code.empty()) return code;
  }
  return "contact request failed";
}

bool IsError(const nlohmann::json& payload) {
  return payload.is_object() && payload.contains("error") &&
         payload.at("error").is_object();
}

// Member search needs a signed-in account; the host reports that as an error
// code rather than an HTTP status.
bool IsUnauthenticated(const nlohmann::json& payload) {
  if (!IsError(payload)) return false;
  const std::string code =
      payload.at("error").value("code", std::string{});
  return code == "unauthenticated" || code == "unauthorized" ||
         code == "forbidden";
}

std::string UrlEncode(const std::string& value) {
  static const char* kHex = "0123456789ABCDEF";
  std::string out;
  for (const unsigned char c : value) {
    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(kHex[c >> 4]);
      out.push_back(kHex[c & 0x0F]);
    }
  }
  return out;
}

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

}  // namespace

class ContactExtension : public plugin::Plugin {
 public:
  explicit ContactExtension(const spark_host_api* api) : plugin::Plugin(api) {
    const nlohmann::json settings =
        nlohmann::json::parse(host().Settings(), nullptr, false);
    if (settings.is_object()) {
      lang_ = SafeLanguage(settings.value("language", std::string{}));
    }
  }

  std::string Id() const override { return "contact"; }
  std::string Name() const override { return "Contacts"; }
  std::string Version() const override { return SPARK_PLUGIN_VERSION; }

  std::string ActionsJson() const override { return "[]"; }
  std::string RunJson(const std::string& action,
                      const std::string& input) override {
    (void)action;
    (void)input;
    return R"({"ok":false,)"
           R"("message":"the contact extension only provides pages"})";
  }

  std::string PagesJson() const override {
    return R"([{"id":"contact",)"
           R"("title":{"zh-cn":"联系","en-us":"Contacts"},)"
           R"("icon":"contact","order":40},)"
           R"({"id":"members",)"
           R"("title":{"zh-cn":"成员","en-us":"Members"},)"
           R"("icon":"members","order":45}])";
  }

  std::string TopbarJson() const override {
    return R"([{"id":"contact",)"
           R"("title":{"zh-cn":"联系","en-us":"Contacts"},)"
           R"("icon":"contact","kind":"page","target":"contact","order":40},)"
           R"({"id":"members",)"
           R"("title":{"zh-cn":"成员","en-us":"Members"},)"
           R"("icon":"members","kind":"page","target":"members","order":45}])";
  }

  std::string SettingsSchemaJson() const override {
    return R"({"fields":[{"key":"page_size",)"
           R"("label":{"zh-cn":"每页条目数","en-us":"Entries per page"},)"
           R"("help":{"zh-cn":"一页显示多少条联系人/成员（5–100）。",)"
           R"("en-us":"How many contacts or members one page shows (5-100)."},)"
           R"("type":"number","default":"20"}]})";
  }

  std::string ServerJson() const override {
    return R"({"kind":"host","service":"api"})";
  }

  std::string ViewJson(const std::string& params) const override {
    const nlohmann::json query =
        nlohmann::json::parse(params, nullptr, false);
    if (query.is_discarded() || !query.is_object()) {
      return ErrorView(Tr("页面参数不是合法的 JSON", "Invalid page parameters",
                          lang_))
          .dump();
    }

    // One extension, two pages about people: the public contact list and the
    // signed-in member directory.
    if (query.value("page", std::string("contact")) == "members") {
      const std::string member = query.value("item", std::string{});
      if (!member.empty()) {
        const nlohmann::json profile = Request(
            "/api/v2/" + UrlEncode(lang_) + "/user/" + UrlEncode(member) +
            ".json");
        if (IsUnauthenticated(profile)) return LoginRequiredView(lang_).dump();
        if (IsError(profile)) return ErrorView(Describe(profile)).dump();
        if (!profile.is_object()) {
          return ErrorView(Tr("服务器返回了无法识别的数据",
                              "The server returned an unexpected document",
                              lang_))
              .dump();
        }
        return MemberDetailView(profile, lang_).dump();
      }

      const std::string q =
          plugin_common::Trim(query.value("q", std::string{}));
      if (q.empty()) {
        // Nothing typed yet: show the search box and an empty list.
        return MembersListView(nlohmann::json::object(), q, lang_).dump();
      }

      std::string path = "/api/v2/" + UrlEncode(lang_) +
                         "/user-search.json?q=" + UrlEncode(q) +
                         "&limit=" + std::to_string(PageSize());
      const std::string member_next = query.value("next", std::string{});
      if (!member_next.empty()) path += "&offset=" + UrlEncode(member_next);

      const nlohmann::json payload = Request(path);
      if (IsUnauthenticated(payload)) return LoginRequiredView(lang_).dump();
      if (IsError(payload)) return ErrorView(Describe(payload)).dump();
      if (!payload.is_object()) {
        return ErrorView(Tr("服务器返回了无法识别的数据",
                            "The server returned an unexpected document", lang_))
            .dump();
      }
      return MembersListView(payload, q, lang_).dump();
    }

    const std::string item = query.value("item", std::string{});
    if (!item.empty()) {
      const nlohmann::json payload =
          Request("/api/v2/" + UrlEncode(lang_) + "/contact/" +
                  UrlEncode(item) + ".json");
      if (IsError(payload)) return ErrorView(Describe(payload)).dump();
      if (!payload.is_object()) {
        return ErrorView(Tr("服务器返回了无法识别的数据",
                            "The server returned an unexpected document",
                            lang_))
            .dump();
      }
      return DetailView(payload, lang_, query.value("width", 80), BaseUrl())
          .dump();
    }

    const std::string q =
        plugin_common::Trim(query.value("q", std::string{}));
    std::string path;
    if (q.empty()) {
      path = "/api/v2/" + UrlEncode(lang_) +
             "/contact.json?limit=" + std::to_string(PageSize());
    } else {
      // The site has no contact-only search endpoint; its public cross-kind
      // search takes kind=contact and groups the hits by kind.
      path = "/api/v2/" + UrlEncode(lang_) + "/search.json?q=" + UrlEncode(q) +
             "&kind=contact&limit=" + std::to_string(PageSize());
    }
    const std::string next = query.value("next", std::string{});
    if (!next.empty()) path += "&offset=" + UrlEncode(next);

    const nlohmann::json payload = Request(path);
    if (IsError(payload)) return ErrorView(Describe(payload)).dump();
    if (!payload.is_object()) {
      return ErrorView(Tr("服务器返回了无法识别的数据",
                          "The server returned an unexpected document", lang_))
          .dump();
    }
    if (!q.empty()) return ListView(SearchPage(payload), lang_, q).dump();
    return ListView(payload, lang_, q).dump();
  }

  std::string SubmitJson(const std::string& form) const override {
    (void)form;
    return R"({"ok":false,)"
           R"("message":"the contact and member pages have no forms"})";
  }

 private:
  // The instance address comes from the host (client 0.6.9+); older hosts
  // return nothing and the avatar stays a site-relative path.
  std::string BaseUrl() const {
    const nlohmann::json info =
        nlohmann::json::parse(host().InstanceInfo(), nullptr, false);
    if (!info.is_object()) return {};
    return info.value("main", std::string{});
  }

  nlohmann::json Request(const std::string& path) const {
    const std::string raw = host().Request("@self", "GET", path);
    if (raw.empty()) {
      return {{"error",
               {{"code", "no_host"},
                {"message", Tr("宿主没有提供 API 代理",
                               "The host did not proxy the request", lang_)}}}};
    }
    const nlohmann::json parsed = nlohmann::json::parse(raw, nullptr, false);
    if (parsed.is_discarded()) {
      return {{"error",
               {{"code", "invalid_json"},
                {"message", Tr("服务器返回了无法解析的 JSON",
                               "The server returned invalid JSON", lang_)}}}};
    }
    return parsed;
  }

  int PageSize() const {
    if (page_size_ > 0) return page_size_;
    int size = kDefaultPageSize;
    const nlohmann::json settings =
        nlohmann::json::parse(host().PluginSettings(), nullptr, false);
    if (settings.is_object()) {
      const nlohmann::json& values =
          settings.contains("values") && settings.at("values").is_object()
              ? settings.at("values")
              : settings;
      if (values.contains("page_size")) {
        const nlohmann::json& raw = values.at("page_size");
        if (raw.is_number_integer()) {
          size = raw.get<int>();
        } else if (raw.is_string()) {
          try {
            size = std::stoi(raw.get<std::string>());
          } catch (const std::exception&) {
            size = kDefaultPageSize;
          }
        }
      }
    }
    page_size_ = std::clamp(size, 5, 100);
    return page_size_;
  }

  std::string lang_ = "zh-cn";
  mutable int page_size_ = 0;
};

}  // namespace spark::contact_ext

SPARK_PLUGIN_EXPORT(spark::contact_ext::ContactExtension)
