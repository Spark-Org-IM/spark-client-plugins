// The notices extension: the Spark ORG "notices" page as an ABI 2 extension.
//
// Notices are site-wide announcements served by /api/v2/notices.json. They
// are public (no token needed) and carry a title, a body, a level and an
// optional link; dismissing one is per-visitor and stays in the web UI, so
// this extension is read-only.

#include "plugin/sdk.h"

#include <cctype>
#include <exception>
#include <string>

#include <nlohmann/json.hpp>

#include "common/text.h"
#include "notices/view.h"

namespace spark::notices_ext {
namespace {

using plugin_common::Tr;

std::string Describe(const nlohmann::json& payload) {
  if (payload.is_object() && payload.contains("error") &&
      payload.at("error").is_object()) {
    const auto& error = payload.at("error");
    const std::string message = error.value("message", std::string{});
    if (!message.empty()) return message;
    const std::string code = error.value("code", std::string{});
    if (!code.empty()) return code;
  }
  return "notices request failed";
}

bool IsError(const nlohmann::json& payload) {
  return payload.is_object() && payload.contains("error") &&
         payload.at("error").is_object();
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

class NoticesExtension : public plugin::Plugin {
 public:
  explicit NoticesExtension(const spark_host_api* api) : plugin::Plugin(api) {
    const nlohmann::json settings =
        nlohmann::json::parse(host().Settings(), nullptr, false);
    if (settings.is_object()) {
      lang_ = SafeLanguage(settings.value("language", std::string{}));
    }
  }

  std::string Id() const override { return "notices"; }
  std::string Name() const override { return "Notices"; }
  std::string Version() const override { return SPARK_PLUGIN_VERSION; }

  std::string ActionsJson() const override { return "[]"; }
  std::string RunJson(const std::string& action,
                      const std::string& input) override {
    (void)action;
    (void)input;
    return R"({"ok":false,)"
           R"("message":"the notices extension only provides pages"})";
  }

  std::string PagesJson() const override {
    return R"([{"id":"notices",)"
           R"("title":{"zh-cn":"通知","en-us":"Notices"},)"
           R"("icon":"notifications","order":5}])";
  }

  std::string TopbarJson() const override {
    return R"([{"id":"notices",)"
           R"("title":{"zh-cn":"通知","en-us":"Notices"},)"
           R"("icon":"notifications","kind":"page","target":"notices",)"
           R"("order":5}])";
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

    const nlohmann::json payload = Request("/api/v2/notices.json");
    if (IsError(payload)) return ErrorView(Describe(payload)).dump();
    if (!payload.is_object()) {
      return ErrorView(Tr("服务器返回了无法识别的数据",
                          "The server returned an unexpected document", lang_))
          .dump();
    }

    const std::string item = query.value("item", std::string{});
    if (!item.empty()) {
      std::string id = item;
      if (id.rfind("notice:", 0) == 0) id = id.substr(7);
      return DetailView(payload, id, lang_).dump();
    }
    return ListView(payload, lang_).dump();
  }

  std::string SubmitJson(const std::string& form) const override {
    (void)form;
    return R"({"ok":false,"message":"the notices page has no forms"})";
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

  std::string lang_ = "zh-cn";
};

}  // namespace spark::notices_ext

SPARK_PLUGIN_EXPORT(spark::notices_ext::NoticesExtension)
