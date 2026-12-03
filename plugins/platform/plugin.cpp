// The platform extension: the Spark ORG "platform" page contributed to every
// frontend as an extension page.
//
// The page is pure list + detail. Requests go through
// Host::Request("@self", ...); the host resolves the configured API server
// and adds the account token, so the extension never sees credentials.

#include "plugin/sdk.h"

#include <algorithm>
#include <cctype>
#include <exception>
#include <string>

#include <nlohmann/json.hpp>

#include "common/text.h"
#include "platform/view.h"

namespace spark::platform_ext {
namespace {

using plugin_common::ToLower;
using plugin_common::Trim;
using plugin_common::Tr;

constexpr int kDefaultPageSize = 20;
constexpr int kDefaultWidth = 80;

std::string Describe(const nlohmann::json& payload) {
  if (payload.is_object() && payload.contains("error") &&
      payload.at("error").is_object()) {
    const auto& error = payload.at("error");
    const std::string message = error.value("message", std::string{});
    if (!message.empty()) return message;
    const std::string code = error.value("code", std::string{});
    if (!code.empty()) return code;
  }
  return "platform request failed";
}

bool IsError(const nlohmann::json& payload) {
  return payload.is_object() && payload.contains("error") &&
         payload.at("error").is_object();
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

// Language codes are path segments; anything unexpected falls back to the
// default so a broken setting cannot escape /api/v2/.
std::string SafeLanguage(const std::string& value) {
  const std::string lang = ToLower(Trim(value));
  if (lang.empty() || lang == "system") return "zh-cn";
  for (const char c : lang) {
    if (!((c >= 'a' && c <= 'z') || c == '-' || (c >= '0' && c <= '9'))) {
      return "zh-cn";
    }
  }
  return lang;
}

}  // namespace

class PlatformExtension : public plugin::Plugin {
 public:
  explicit PlatformExtension(const spark_host_api* api) : plugin::Plugin(api) {
    const nlohmann::json settings =
        nlohmann::json::parse(host().Settings(), nullptr, false);
    if (settings.is_object()) lang_ = SafeLanguage(settings.value(
        "language", std::string{}));
  }

  std::string Id() const override { return "platform"; }
  std::string Name() const override { return "Platforms"; }
  std::string Version() const override { return SPARK_PLUGIN_VERSION; }

  std::string ActionsJson() const override { return "[]"; }
  std::string RunJson(const std::string& action,
                      const std::string& input) override {
    (void)action;
    (void)input;
    return R"({"ok":false,)"
           R"("message":"the platform extension only provides pages"})";
  }

  std::string PagesJson() const override {
    return R"([{"id":"platform",)"
           R"("title":{"zh-cn":"平台","en-us":"Platforms"},)"
           R"("icon":"platform","order":30}])";
  }

  std::string TopbarJson() const override {
    return R"([{"id":"platform",)"
           R"("title":{"zh-cn":"平台","en-us":"Platforms"},)"
           R"("icon":"platform","kind":"page","target":"platform","order":30}])";
  }

  std::string SettingsSchemaJson() const override {
    return R"({"fields":[{"key":"page_size",)"
           R"("label":{"zh-cn":"每页条目数","en-us":"Entries per page"},)"
           R"("help":{"zh-cn":"一页显示多少条平台（5–100）。",)"
           R"("en-us":"How many platforms one page shows (5-100)."},)"
           R"("type":"number","default":"20"}]})";
  }

  // The platform list is part of the authenticated Spark ORG API, so reuse
  // whatever server the user already configured.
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
      const nlohmann::json payload =
          Request("/api/v2/" + UrlEncode(lang_) + "/platform/" +
                  UrlEncode(item) + ".json");
      if (IsError(payload)) return ErrorView(Describe(payload)).dump();
      if (!payload.is_object()) {
        return ErrorView(Tr("平台返回了无法识别的数据",
                            "The server returned an unexpected document", lang_))
            .dump();
      }
      return DetailView(payload, lang_, Width(query)).dump();
    }

    std::string path = "/api/v2/" + UrlEncode(lang_) +
                       "/platform.json?limit=" + std::to_string(PageSize());
    // The collection endpoint does the fuzzy match over name/desc, so the
    // page keeps no index of its own.
    const std::string q = Trim(query.value("q", std::string{}));
    if (!q.empty()) path += "&q=" + UrlEncode(q);
    const std::string next = query.value("next", std::string{});
    if (!next.empty()) path += "&offset=" + UrlEncode(next);

    const nlohmann::json payload = Request(path);
    if (IsError(payload)) return ErrorView(Describe(payload)).dump();
    if (!payload.is_object()) {
      return ErrorView(Tr("平台返回了无法识别的数据",
                          "The server returned an unexpected document", lang_))
          .dump();
    }
    return ListView(payload, lang_, q).dump();
  }

  std::string SubmitJson(const std::string& form) const override {
    (void)form;
    return R"({"ok":false,"message":"the platform page has no forms"})";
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

  static int Width(const nlohmann::json& query) {
    return std::clamp(query.value("width", kDefaultWidth), 40, 200);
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

}  // namespace spark::platform_ext

SPARK_PLUGIN_EXPORT(spark::platform_ext::PlatformExtension)
