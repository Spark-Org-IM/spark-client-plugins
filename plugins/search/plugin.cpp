// The search extension: the cross-category search page as an ABI 2 extension.
//
// It is the first page with an input: the view carries an `input` node and the
// frontend sends the typed value back as params.q. Results flatten the three
// groups into one list; each item id is "kind:slug".
//
// Two optional server features are used: `snippet=true` adds a plain-text
// excerpt around the match (shown as the row subtitle), and `kind=...` narrows
// the search to one category (a plugin setting, default all three).

#include "plugin/sdk.h"

#include <algorithm>
#include <cctype>
#include <exception>
#include <string>

#include <nlohmann/json.hpp>

#include "common/text.h"
#include "search/view.h"

namespace spark::search_ext {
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
  return "search request failed";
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

std::string KindOf(const std::string& item) {
  const std::size_t colon = item.find(':');
  return colon == std::string::npos ? std::string{} : item.substr(0, colon);
}

std::string SlugOf(const std::string& item) {
  const std::size_t colon = item.find(':');
  return colon == std::string::npos ? std::string{} : item.substr(colon + 1);
}

// The server's `kind` query parameter only accepts these values. Anything else
// falls back to searching all three public categories.
std::string SafeKind(const std::string& value) {
  const std::string kind = plugin_common::ToLower(plugin_common::Trim(value));
  if (kind == "news" || kind == "contact" || kind == "platform") return kind;
  return {};
}

}  // namespace

class SearchExtension : public plugin::Plugin {
 public:
  explicit SearchExtension(const spark_host_api* api) : plugin::Plugin(api) {
    const nlohmann::json settings =
        nlohmann::json::parse(host().Settings(), nullptr, false);
    if (settings.is_object()) {
      lang_ = SafeLanguage(settings.value("language", std::string{}));
    }
  }

  std::string Id() const override { return "search"; }
  std::string Name() const override { return "Search"; }
  std::string Version() const override { return SPARK_PLUGIN_VERSION; }

  std::string ActionsJson() const override { return "[]"; }
  std::string RunJson(const std::string& action,
                      const std::string& input) override {
    (void)action;
    (void)input;
    return R"({"ok":false,)"
           R"("message":"the search extension only provides pages"})";
  }

  std::string PagesJson() const override {
    return R"([{"id":"search",)"
           R"("title":{"zh-cn":"搜索","en-us":"Search"},)"
           R"("icon":"search","order":50}])";
  }

  std::string TopbarJson() const override {
    return R"([{"id":"search",)"
           R"("title":{"zh-cn":"搜索","en-us":"Search"},)"
           R"("icon":"search","kind":"page","target":"search","order":50}])";
  }

  std::string SettingsSchemaJson() const override {
    return R"({"fields":[{"key":"page_size",)"
           R"("label":{"zh-cn":"每页结果数","en-us":"Results per page"},)"
           R"("help":{"zh-cn":"一页显示多少条结果（5–100）。",)"
           R"("en-us":"How many results one page shows (5-100)."},)"
           R"("type":"number","default":"20"},)"
           R"({"key":"kind",)"
           R"("label":{"zh-cn":"搜索范围","en-us":"Search scope"},)"
           R"("help":{"zh-cn":"all 同时搜新闻、联系与平台；也可只搜一类。",)"
           R"("en-us":"all searches news, contacts and platforms; pick one to narrow it."},)"
           R"("type":"choice","default":"all",)"
           R"("choices":["all","news","contact","platform"]}]})";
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
      const std::string kind = KindOf(item);
      const std::string slug = SlugOf(item);
      if (kind.empty() || slug.empty()) {
        return ErrorView(Tr("搜索结果缺少类型", "The result has no kind", lang_))
            .dump();
      }
      const nlohmann::json payload =
          Request("/api/v2/" + UrlEncode(lang_) + "/" + UrlEncode(kind) + "/" +
                  UrlEncode(slug) + ".json");
      if (IsError(payload)) return ErrorView(Describe(payload)).dump();
      if (!payload.is_object()) {
        return ErrorView(Tr("服务器返回了无法识别的数据",
                            "The server returned an unexpected document",
                            lang_))
            .dump();
      }
      return DetailView(kind, payload, lang_, query.value("width", 80),
                        BaseUrl())
          .dump();
    }

    const std::string q = query.value("q", std::string{});
    if (plugin_common::Trim(q).empty()) {
      // Nothing typed yet: show the input and an empty list.
      return ListView(nlohmann::json::object(), lang_, q).dump();
    }

    std::string path = "/api/v2/" + UrlEncode(lang_) +
                       "/search.json?q=" + UrlEncode(q) +
                       "&limit=" + std::to_string(PageSize()) +
                       "&snippet=true";
    const std::string kind = ScopeKind();
    if (!kind.empty()) path += "&kind=" + UrlEncode(kind);
    const std::string next = query.value("next", std::string{});
    if (!next.empty()) path += "&offset=" + UrlEncode(next);

    const nlohmann::json payload = Request(path);
    if (IsError(payload)) return ErrorView(Describe(payload)).dump();
    if (!payload.is_object()) {
      return ErrorView(Tr("服务器返回了无法识别的数据",
                          "The server returned an unexpected document", lang_))
          .dump();
    }
    return ListView(payload, lang_, q).dump();
  }

  std::string SubmitJson(const std::string& form) const override {
    (void)form;
    return R"({"ok":false,"message":"the search page has no forms"})";
  }

 private:
  // The instance address comes from the host (client 0.6.9+); older hosts
  // return nothing and the contact avatar stays a site-relative path.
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

  // Empty means "all three categories" (the server default when `kind` is
  // omitted). The values match the settings schema and the server's enum.
  std::string ScopeKind() const {
    if (!scope_loaded_) {
      std::string kind = "all";
      const nlohmann::json settings =
          nlohmann::json::parse(host().PluginSettings(), nullptr, false);
      if (settings.is_object()) {
        const nlohmann::json& values =
            settings.contains("values") && settings.at("values").is_object()
                ? settings.at("values")
                : settings;
        if (values.contains("kind")) {
          const nlohmann::json& raw = values.at("kind");
          if (raw.is_string()) kind = raw.get<std::string>();
        }
      }
      scope_ = SafeKind(kind);
      scope_loaded_ = true;
    }
    return scope_;
  }

  std::string lang_ = "zh-cn";
  mutable int page_size_ = 0;
  mutable std::string scope_;
  mutable bool scope_loaded_ = false;
};

}  // namespace spark::search_ext

SPARK_PLUGIN_EXPORT(spark::search_ext::SearchExtension)
