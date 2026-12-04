// The service-source extension: one page that shows the service addresses the
// client is using and lets the user override them or trigger a sync.
//
// The addresses never come from the network directly: the host owns the
// configuration and the sync source. InstanceInfo() returns what is effective
// right now, SaveInstanceSettings() goes through the frontend's own settings
// flow (so a forum address is still probed with the current token) and
// SyncInstance() asks the frontend to fetch the services.json again. None of
// these callbacks expose tokens or the config file.
//
// Hosts older than 0.6.9 predate the callbacks and return an empty string, so
// the page degrades to an upgrade hint instead of failing in the frontend.

#include "plugin/sdk.h"

#include <algorithm>
#include <string>

#include <nlohmann/json.hpp>

#include "common/text.h"
#include "service-source/view.h"

namespace spark::service_source_ext {
namespace {

using plugin_common::ToLower;
using plugin_common::Trim;
using plugin_common::Tr;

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

std::string ErrorMessage(const nlohmann::json& payload,
                         const std::string& fallback) {
  if (payload.is_object() && payload.contains("error") &&
      payload.at("error").is_object()) {
    const nlohmann::json& error = payload.at("error");
    const std::string message = error.value("message", std::string{});
    if (!message.empty()) return message;
    const std::string code = error.value("code", std::string{});
    if (!code.empty()) return code;
  }
  return fallback;
}

bool IsKnownItem(const std::string& item) {
  return item == "main" || item == "status" || item == "forum" ||
         item == "sync";
}

nlohmann::json Rejected(const std::string& message) {
  return {{"ok", false}, {"message", message}};
}

std::string UpgradeHint(const std::string& lang) {
  return Tr("当前客户端不支持服务源管理，请升级到 0.6.9 或更新版本",
            "This client does not support service-source management; upgrade "
            "to 0.6.9 or newer",
            lang);
}

}  // namespace

class ServiceSourceExtension : public plugin::Plugin {
 public:
  explicit ServiceSourceExtension(const spark_host_api* api)
      : plugin::Plugin(api) {
    const nlohmann::json settings =
        nlohmann::json::parse(host().Settings(), nullptr, false);
    if (settings.is_object()) {
      lang_ = SafeLanguage(settings.value("language", std::string{}));
    }
  }

  std::string Id() const override { return "service-source"; }
  std::string Name() const override { return "Service source"; }
  std::string Version() const override { return SPARK_PLUGIN_VERSION; }

  std::string ActionsJson() const override { return "[]"; }
  std::string RunJson(const std::string& action,
                      const std::string& input) override {
    (void)action;
    (void)input;
    return Rejected(Tr("服务源扩展只提供页面",
                       "the service source extension only provides pages",
                       lang_))
        .dump();
  }

  std::string PagesJson() const override {
    return R"([{"id":"service-source",)"
           R"("title":{"zh-cn":"服务源","en-us":"Service source"},)"
           R"("order":90}])";
  }

  std::string TopbarJson() const override { return "[]"; }

  // The addresses come from the host, not from a server this module talks to.
  std::string ServerJson() const override {
    return R"({"kind":"none"})";
  }

  std::string ViewJson(const std::string& params) const override {
    const nlohmann::json query =
        nlohmann::json::parse(params, nullptr, false);
    if (query.is_discarded() || !query.is_object()) {
      return ErrorView(Tr("页面参数不是合法的 JSON", "Invalid page parameters",
                          lang_))
          .dump();
    }

    const nlohmann::json info =
        nlohmann::json::parse(host().InstanceInfo(), nullptr, false);
    if (!info.is_object()) {
      // Old hosts answer "" rather than a document; that is exactly the
      // graceful-degradation path.
      return ErrorView(UpgradeHint(lang_)).dump();
    }

    const std::string item = query.value("item", std::string{});
    if (item.empty()) return ListView(info, lang_).dump();
    if (item == "sync-now") return SyncView(info, lang_).dump();
    if (IsKnownItem(item)) {
      return DetailView(info, item, lang_, Width(query)).dump();
    }
    return ErrorView(Tr("未知的服务源条目", "Unknown service-source entry",
                        lang_))
        .dump();
  }

  std::string SubmitJson(const std::string& form) const override {
    const nlohmann::json document =
        nlohmann::json::parse(form, nullptr, false);
    if (document.is_discarded() || !document.is_object()) {
      return Rejected(
          Tr("提交内容不是合法的 JSON", "Invalid form payload", lang_))
          .dump();
    }

    const nlohmann::json values =
        document.contains("values") && document.at("values").is_object()
            ? document.at("values")
            : nlohmann::json::object();
    const std::string action = document.value("action", std::string{});

    if (action == "save") {
      const std::string item = document.value("item", std::string{});
      if (!IsKnownItem(item)) {
        return Rejected(Tr("未知的服务源条目", "Unknown service-source entry",
                           lang_))
            .dump();
      }
      const std::string value =
          Trim(values.value("value", std::string{}));
      nlohmann::json overrides = nlohmann::json::object();
      overrides[item] = value;
      const std::string result = host().SaveInstanceSettings(overrides.dump());
      if (result.empty()) return Rejected(UpgradeHint(lang_)).dump();

      const nlohmann::json parsed =
          nlohmann::json::parse(result, nullptr, false);
      if (!parsed.is_object()) {
        return Rejected(Tr("客户端返回了无法识别的结果",
                           "The client returned an unexpected result", lang_))
            .dump();
      }
      if (parsed.value("ok", false)) {
        return nlohmann::json{
            {"ok", true},
            {"message", Tr("已提交；客户端应用后会提示结果",
                           "Submitted; the client will report the result",
                           lang_)}}
            .dump();
      }
      return Rejected(ErrorMessage(
                          parsed,
                          Tr("客户端拒绝了这次修改", "The client rejected the change",
                             lang_)))
          .dump();
    }

    if (action == "sync") {
      const std::string result = host().SyncInstance();
      if (result.empty()) return Rejected(UpgradeHint(lang_)).dump();

      const nlohmann::json parsed =
          nlohmann::json::parse(result, nullptr, false);
      if (!parsed.is_object()) {
        return Rejected(Tr("客户端返回了无法识别的结果",
                           "The client returned an unexpected result", lang_))
            .dump();
      }
      if (parsed.value("ok", false)) {
        return nlohmann::json{
            {"ok", true},
            {"message", Tr("已开始同步；结果会以通知显示",
                           "Sync started; the result will be shown as a "
                           "notification",
                           lang_)}}
            .dump();
      }
      return Rejected(ErrorMessage(
                          parsed,
                          Tr("客户端没有开始同步", "The client did not start a sync",
                             lang_)))
          .dump();
    }

    return Rejected(Tr("未知的表单动作: ", "unknown form action: ", lang_) +
                    action)
        .dump();
  }

 private:
  static int Width(const nlohmann::json& query) {
    return std::clamp(query.value("width", 80), 40, 200);
  }

  std::string lang_ = "zh-cn";
};

}  // namespace spark::service_source_ext

SPARK_PLUGIN_EXPORT(spark::service_source_ext::ServiceSourceExtension)
