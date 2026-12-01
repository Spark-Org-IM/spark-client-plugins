// The members extension: the Spark ORG member directory as an ABI 2 page.
//
// /api/v2/{lang}/user-search.json needs a signed-in account and
// /api/v2/{lang}/user/<name>.json follows the site's visibility rules; the
// host proxies both with the stored personal token, so the extension never
// sees it. Profiles may carry an ASCII-armored PGP key; importing it is a
// host action (import_pgp), never done here.

#include "plugin/sdk.h"

#include <algorithm>
#include <cctype>
#include <exception>
#include <string>

#include <nlohmann/json.hpp>

#include "common/text.h"
#include "members/view.h"

namespace spark::members_ext {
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
  return "member request failed";
}

bool IsError(const nlohmann::json& payload) {
  return payload.is_object() && payload.contains("error") &&
         payload.at("error").is_object();
}

bool IsUnauthenticated(const nlohmann::json& payload) {
  if (!IsError(payload)) return false;
  const auto& error = payload.at("error");
  const std::string code = error.value("code", std::string{});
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

class MembersExtension : public plugin::Plugin {
 public:
  explicit MembersExtension(const spark_host_api* api) : plugin::Plugin(api) {
    const nlohmann::json settings =
        nlohmann::json::parse(host().Settings(), nullptr, false);
    if (settings.is_object()) {
      lang_ = SafeLanguage(settings.value("language", std::string{}));
    }
  }

  std::string Id() const override { return "members"; }
  std::string Name() const override { return "Members"; }
  std::string Version() const override { return SPARK_PLUGIN_VERSION; }

  std::string ActionsJson() const override { return "[]"; }
  std::string RunJson(const std::string& action,
                      const std::string& input) override {
    (void)action;
    (void)input;
    return R"({"ok":false,)"
           R"("message":"the members extension only provides pages"})";
  }

  std::string PagesJson() const override {
    return R"([{"id":"members",)"
           R"("title":{"zh-cn":"成员","en-us":"Members"},)"
           R"("icon":"members","order":45}])";
  }

  std::string TopbarJson() const override {
    return R"([{"id":"members",)"
           R"("title":{"zh-cn":"成员","en-us":"Members"},)"
           R"("icon":"members","kind":"page","target":"members",)"
           R"("order":45}])";
  }

  std::string SettingsSchemaJson() const override {
    return R"({"fields":[{"key":"page_size",)"
           R"("label":{"zh-cn":"每页人数","en-us":"Members per page"},)"
           R"("help":{"zh-cn":"一次搜索返回多少人（5–100）。",)"
           R"("en-us":"How many members one search returns (5-100)."},)"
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

    const std::string item = query.value("item", std::string{});
    if (!item.empty()) {
      const nlohmann::json profile = Request(
          "/api/v2/" + UrlEncode(lang_) + "/user/" + UrlEncode(item) + ".json");
      if (IsUnauthenticated(profile)) return LoginRequiredView(lang_).dump();
      if (IsError(profile)) return ErrorView(Describe(profile)).dump();
      if (!profile.is_object()) {
        return ErrorView(Tr("服务器返回了无法识别的数据",
                            "The server returned an unexpected document", lang_))
            .dump();
      }
      return DetailView(profile, lang_).dump();
    }

    const std::string q = plugin_common::Trim(query.value("q", std::string{}));
    if (q.empty()) {
      // Nothing typed yet: show the search box and an empty list.
      return ListView(nlohmann::json::object(), q, lang_).dump();
    }

    std::string path = "/api/v2/" + UrlEncode(lang_) +
                       "/user-search.json?q=" + UrlEncode(q) +
                       "&limit=" + std::to_string(PageSize());
    const std::string next = query.value("next", std::string{});
    if (!next.empty()) path += "&offset=" + UrlEncode(next);

    const nlohmann::json payload = Request(path);
    if (IsUnauthenticated(payload)) return LoginRequiredView(lang_).dump();
    if (IsError(payload)) return ErrorView(Describe(payload)).dump();
    if (!payload.is_object()) {
      return ErrorView(Tr("服务器返回了无法识别的数据",
                          "The server returned an unexpected document", lang_))
          .dump();
    }
    return ListView(payload, q, lang_).dump();
  }

  std::string SubmitJson(const std::string& form) const override {
    (void)form;
    return R"({"ok":false,"message":"the members page has no forms"})";
  }

 private:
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
    int count = kDefaultPageSize;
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
          count = raw.get<int>();
        } else if (raw.is_string()) {
          try {
            count = std::stoi(raw.get<std::string>());
          } catch (const std::exception&) {
            count = kDefaultPageSize;
          }
        }
      }
    }
    return std::clamp(count, 5, 100);
  }

  std::string lang_ = "zh-cn";
};

}  // namespace spark::members_ext

SPARK_PLUGIN_EXPORT(spark::members_ext::MembersExtension)
