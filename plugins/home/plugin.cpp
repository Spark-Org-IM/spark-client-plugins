// The home extension: the dashboard as an ABI 2 extension.
//
// It composes three public documents: site info (name), home-news picks and
// the latest news. Pinned picks keep the actions that manage them in the
// manage-news plugin; this page is read-only.

#include "plugin/sdk.h"

#include <algorithm>
#include <cctype>
#include <exception>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "common/text.h"
#include "home/notices_view.h"
#include "home/view.h"

namespace spark::home_ext {
namespace {

using plugin_common::Tr;

constexpr int kLatestCount = 5;

std::string Describe(const nlohmann::json& payload) {
  if (payload.is_object() && payload.contains("error") &&
      payload.at("error").is_object()) {
    const auto& error = payload.at("error");
    const std::string message = error.value("message", std::string{});
    if (!message.empty()) return message;
    const std::string code = error.value("code", std::string{});
    if (!code.empty()) return code;
  }
  return "home request failed";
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

std::string SlugOf(const std::string& item) {
  const std::size_t colon = item.find(':');
  return colon == std::string::npos ? std::string{} : item.substr(colon + 1);
}

}  // namespace

class HomeExtension : public plugin::Plugin {
 public:
  explicit HomeExtension(const spark_host_api* api) : plugin::Plugin(api) {
    const nlohmann::json settings =
        nlohmann::json::parse(host().Settings(), nullptr, false);
    if (settings.is_object()) {
      lang_ = SafeLanguage(settings.value("language", std::string{}));
    }
  }

  std::string Id() const override { return "home"; }
  std::string Name() const override { return "Home"; }
  std::string Version() const override { return SPARK_PLUGIN_VERSION; }

  std::string ActionsJson() const override { return "[]"; }
  std::string RunJson(const std::string& action,
                      const std::string& input) override {
    (void)action;
    (void)input;
    return R"({"ok":false,)"
           R"("message":"the home extension only provides pages"})";
  }

  std::string PagesJson() const override {
    return R"([{"id":"home",)"
           R"("title":{"zh-cn":"主页","en-us":"Home"},)"
           R"("icon":"home","order":0},)"
           R"({"id":"notices",)"
           R"("title":{"zh-cn":"通知","en-us":"Notices"},)"
           R"("icon":"notifications","order":5}])";
  }

  std::string TopbarJson() const override {
    return R"([{"id":"notices",)"
           R"("title":{"zh-cn":"通知","en-us":"Notices"},)"
           R"("icon":"notifications","kind":"page","target":"notices",)"
           R"("order":5},)"
           R"({"id":"home",)"
           R"("title":{"zh-cn":"主页","en-us":"Home"},)"
           R"("icon":"home","kind":"page","target":"home","order":0}])";
  }

  std::string SettingsSchemaJson() const override {
    return R"({"fields":[{"key":"latest_count",)"
           R"("label":{"zh-cn":"最新新闻条数","en-us":"Latest news count"},)"
           R"("help":{"zh-cn":"主页最多显示多少条新闻（3–12）。",)"
           R"("en-us":"How many news items the home page shows (3-12)."},)"
           R"("type":"number","default":"5"}]})";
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

    // Two pages share one extension and one token: the dashboard and the
    // site-wide notice board.
    if (query.value("page", std::string("home")) == "notices") {
      const nlohmann::json notices = Request("/api/v2/notices.json");
      if (IsError(notices)) return ErrorView(Describe(notices)).dump();
      if (!notices.is_object()) {
        return ErrorView(Tr("服务器返回了无法识别的数据",
                            "The server returned an unexpected document", lang_))
            .dump();
      }
      const std::string notice_item = query.value("item", std::string{});
      if (!notice_item.empty()) {
        std::string id = notice_item;
        if (id.rfind("notice:", 0) == 0) id = id.substr(7);
        return NoticeDetailView(notices, id, lang_).dump();
      }
      return NoticesListView(notices, lang_).dump();
    }

    const std::string item = query.value("item", std::string{});
    if (!item.empty()) {
      const std::string slug = SlugOf(item);
      if (slug.empty()) {
        return ErrorView(Tr("条目缺少 slug", "The item has no slug", lang_))
            .dump();
      }
      const nlohmann::json news =
          Request("/api/v2/" + UrlEncode(lang_) + "/news/" +
                  UrlEncode(slug) + ".json");
      if (IsError(news)) return ErrorView(Describe(news)).dump();
      if (!news.is_object()) {
        return ErrorView(Tr("服务器返回了无法识别的数据",
                            "The server returned an unexpected document",
                            lang_))
            .dump();
      }
      return DetailView(slug, news, lang_, query.value("width", 80)).dump();
    }

    const nlohmann::json site = Request("/api/v2/site.json");
    if (IsError(site)) return ErrorView(Describe(site)).dump();

    const nlohmann::json picks = Request("/api/v2/home-news.json");
    if (IsError(picks)) return ErrorView(Describe(picks)).dump();

    // The news index returns inactive rows unless the filter is explicit, and
    // the dashboard should only advertise published items.
    const nlohmann::json latest =
        Request("/api/v2/" + UrlEncode(lang_) + "/news.json?limit=" +
                std::to_string(LatestCount()) + "&active=true");
    if (IsError(latest)) return ErrorView(Describe(latest)).dump();

    return HomeView(site, picks, latest, lang_).dump();
  }

  std::string SubmitJson(const std::string& form) const override {
    (void)form;
    return R"({"ok":false,)"
           R"("message":"the home page has no forms; install manage-news to edit picks"})";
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

  int LatestCount() const {
    int count = kLatestCount;
    const nlohmann::json settings =
        nlohmann::json::parse(host().PluginSettings(), nullptr, false);
    if (settings.is_object()) {
      const nlohmann::json& values =
          settings.contains("values") && settings.at("values").is_object()
              ? settings.at("values")
              : settings;
      if (values.contains("latest_count")) {
        const nlohmann::json& raw = values.at("latest_count");
        if (raw.is_number_integer()) {
          count = raw.get<int>();
        } else if (raw.is_string()) {
          try {
            count = std::stoi(raw.get<std::string>());
          } catch (const std::exception&) {
            count = kLatestCount;
          }
        }
      }
    }
    return std::clamp(count, 3, 12);
  }

  std::string lang_ = "zh-cn";
};

}  // namespace spark::home_ext

SPARK_PLUGIN_EXPORT(spark::home_ext::HomeExtension)
