// The home extension: the dashboard as an ABI 2 extension.
//
// It composes three public documents: site info (name), home-news picks and
// the latest news. Pinned picks keep the actions that manage them in the
// manage-news plugin; this page is read-only.
//
// The same package also renders the site-wide announcements (/notices.json)
// and the signed-in notification centre. Announcements stay read-only; only
// the centre offers mark-all-read and per-notice dismiss, both proxied through
// the host with the user's token.

#include "plugin/sdk.h"

#include <algorithm>
#include <cctype>
#include <ctime>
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
constexpr int kCenterPageSize = 50;
constexpr int kCenterDetailLimit = 100;
constexpr int kCenterDetailMaxPages = 50;

std::string Failure(const std::string& message) {
  return nlohmann::json{{"ok", false}, {"message", message}}.dump();
}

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

// Form documents come from the frontend, but a malformed one must not throw
// across the C ABI, so read scalars defensively.
std::string TextField(const nlohmann::json& object, const char* key) {
  if (!object.is_object() || !object.contains(key)) return {};
  const nlohmann::json& value = object.at(key);
  if (value.is_string()) return value.get<std::string>();
  if (value.is_number_integer()) return std::to_string(value.get<long long>());
  return {};
}

bool IsError(const nlohmann::json& payload) {
  return payload.is_object() && payload.contains("error") &&
         payload.at("error").is_object();
}

bool IsAuthError(const nlohmann::json& payload) {
  if (!IsError(payload)) return false;
  const std::string code =
      payload.at("error").value("code", std::string{});
  return code == "unauthenticated" || code == "unauthorized" ||
         code == "invalid_credentials";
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

// `next` is the opaque cursor the frontend echoes back; the centre uses the
// next offset because the API is offset-paginated.
int OffsetOf(const std::string& next) {
  if (next.empty()) return 0;
  try {
    return std::max(0, std::stoi(next));
  } catch (const std::exception&) {
    return 0;
  }
}

// Local timestamp formatted the way /api/v2/notices/state parses `until`.
std::string LocalStampAfterMinutes(int minutes) {
  const std::time_t now = std::time(nullptr);
  const std::time_t target = now + static_cast<std::time_t>(minutes) * 60;
  std::tm local{};
#if defined(_WIN32)
  if (::localtime_s(&local, &target) != 0) local = {};
#else
  if (::localtime_r(&target, &local) == nullptr) local = {};
#endif
  char buffer[32];
  std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &local);
  return buffer;
}

int SnoozeMinutes(const std::string& action) {
  if (action == "snooze-1h") return 60;
  if (action == "snooze-3h") return 180;
  if (action == "snooze-1d") return 1440;
  if (action == "snooze-3d") return 4320;
  return 0;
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
           R"("title":{"zh-cn":"公告","en-us":"Announcements"},)"
           R"("icon":"notices","order":5},)"
           R"({"id":"my-notices",)"
           R"("title":{"zh-cn":"个人通知","en-us":"My notices"},)"
           R"("icon":"notifications","order":6}])";
  }

  std::string TopbarJson() const override {
    return R"([{"id":"notices",)"
           R"("title":{"zh-cn":"公告","en-us":"Announcements"},)"
           R"("icon":"notices","kind":"page","target":"notices",)"
           R"("order":5},)"
           R"({"id":"my-notices",)"
           R"("title":{"zh-cn":"个人通知","en-us":"My notices"},)"
           R"("icon":"notifications","kind":"page","target":"my-notices",)"
           R"("order":6},)"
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

    // Three pages share one extension and one token: the dashboard, the
    // public announcement banner and the signed-in notification centre.
    const std::string page = query.value("page", std::string("home"));
    if (page == "my-notices") {
      if (!Authenticated()) return LoginRequiredView(lang_).dump();
      const std::string notice_item = query.value("item", std::string{});
      if (!notice_item.empty()) {
        std::string id = notice_item;
        if (id.rfind("notice:", 0) == 0) id = id.substr(7);
        // The centre endpoint returns at most 100 rows per page and a detail
        // request has no id lookup, so walk the pages until the row appears.
        int offset = 0;
        for (int page = 0; page < kCenterDetailMaxPages; ++page) {
          const nlohmann::json center =
              Request("/api/v2/notices.json?scope=center&limit=" +
                      std::to_string(kCenterDetailLimit) +
                      "&offset=" + std::to_string(offset));
          if (IsError(center)) {
            if (IsAuthError(center)) return LoginRequiredView(lang_).dump();
            return ErrorView(Describe(center)).dump();
          }
          if (!center.is_object()) {
            return ErrorView(Tr("服务器返回了无法识别的数据",
                                "The server returned an unexpected document",
                                lang_))
                .dump();
          }
          nlohmann::json detail = NoticeCenterDetailView(center, id, lang_);
          if (detail.value("type", std::string{}) != "error") {
            return detail.dump();
          }
          if (!center.value("hasMore", false)) break;
          const int limit = std::max(
              1, center.value("limit", kCenterDetailLimit));
          offset += limit;
        }
        return ErrorView(Tr("这条通知已经不存在了",
                            "This notice no longer exists", lang_))
            .dump();
      }
      const int offset = OffsetOf(query.value("next", std::string{}));
      const nlohmann::json center =
          Request("/api/v2/notices.json?scope=center&limit=" +
                  std::to_string(kCenterPageSize) +
                  "&offset=" + std::to_string(offset));
      if (IsError(center)) {
        if (IsAuthError(center)) return LoginRequiredView(lang_).dump();
        return ErrorView(Describe(center)).dump();
      }
      if (!center.is_object()) {
        return ErrorView(Tr("服务器返回了无法识别的数据",
                            "The server returned an unexpected document",
                            lang_))
            .dump();
      }
      return NoticesCenterView(center, lang_).dump();
    }

    if (page == "notices") {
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
    const nlohmann::json doc =
        nlohmann::json::parse(form, nullptr, false);
    if (doc.is_discarded() || !doc.is_object()) {
      return Failure(Tr("表单不是合法的 JSON", "Invalid form parameters",
                        lang_));
    }
    if (!Authenticated()) {
      return Failure(Tr("请先登录 Spark ORG 账号",
                        "Sign in to Spark ORG first", lang_));
    }

    const std::string action = TextField(doc, "action");
    if (action == "read-all") {
      const nlohmann::json result =
          Request("POST", "/api/v2/notices/read-all", "{}");
      if (IsError(result)) {
        if (IsAuthError(result)) {
          return Failure(Tr("登录已失效，请重新登录",
                            "Your sign-in expired; please sign in again",
                            lang_));
        }
        return Failure(Describe(result));
      }
      const int updated = result.value("updated", 0);
      if (updated <= 0) {
        return nlohmann::json{{"ok", true},
                              {"message", Tr("没有未读通知", "No unread notices",
                                             lang_)}}
            .dump();
      }
      return nlohmann::json{
          {"ok", true},
          {"message", Tr("已将 " + std::to_string(updated) + " 条通知标为已读",
                         "Marked " + std::to_string(updated) +
                             " notifications as read",
                         lang_)},
      }
          .dump();
    }

    if (action == "notice-action" || action == "dismiss") {
      const nlohmann::json* values_ptr = nullptr;
      if (doc.contains("values") && doc.at("values").is_object()) {
        values_ptr = &doc.at("values");
      }
      const nlohmann::json empty = nlohmann::json::object();
      const nlohmann::json& values = values_ptr != nullptr ? *values_ptr : empty;
      std::string raw_id = TextField(values, "id");
      if (raw_id.empty()) raw_id = TextField(doc, "id");
      if (raw_id.empty()) raw_id = TextField(doc, "item");
      if (raw_id.rfind("notice:", 0) == 0) raw_id = raw_id.substr(7);
      int id = 0;
      try {
        id = std::stoi(raw_id);
      } catch (const std::exception&) {
        id = 0;
      }
      if (id <= 0) {
        return Failure(Tr("缺少通知 id", "Missing notice id", lang_));
      }

      std::string requested = TextField(values, "action");
      if (action == "dismiss") requested = "read";
      if (requested.empty()) {
        return Failure(Tr("缺少通知操作", "Missing notice action", lang_));
      }
      std::string state_action = requested;
      nlohmann::json body = {{"id", id}};
      const int snooze_minutes = SnoozeMinutes(requested);
      if (snooze_minutes > 0) {
        state_action = "snooze";
        body["until"] = LocalStampAfterMinutes(snooze_minutes);
      } else if (requested == "snooze-custom") {
        const std::string until = TextField(values, "until");
        if (until.empty()) {
          return Failure(Tr("请填写推迟到的日期和时间（YYYY-MM-DD HH:MM）",
                            "Enter the snooze date and time (YYYY-MM-DD HH:MM)",
                            lang_));
        }
        state_action = "snooze";
        body["until"] = until;
      } else if (requested != "read" && requested != "done" &&
                 requested != "delete" && requested != "restore" &&
                 requested != "snooze") {
        return Failure(Tr("未知的通知操作", "Unknown notice action", lang_));
      }
      body["action"] = state_action;

      const nlohmann::json result =
          Request("POST", "/api/v2/notices/state", body.dump());
      if (IsError(result)) {
        if (IsAuthError(result)) {
          return Failure(Tr("登录已失效，请重新登录",
                            "Your sign-in expired; please sign in again",
                            lang_));
        }
        return Failure(Describe(result));
      }
      std::string message = Tr("已更新通知状态", "Notice updated", lang_);
      if (state_action == "read") {
        message = Tr("已标记为已读", "Marked as read", lang_);
      } else if (state_action == "done") {
        message = Tr("已标为已完成", "Marked as done", lang_);
      } else if (state_action == "snooze") {
        message = Tr("已推迟通知", "Notice snoozed", lang_);
      } else if (state_action == "delete") {
        message = Tr("已删除通知", "Notice deleted", lang_);
      } else if (state_action == "restore") {
        message = Tr("已恢复为未读", "Restored to unread", lang_);
      }
      return nlohmann::json{{"ok", true}, {"message", message}}.dump();
    }

    return Failure(
        Tr("未知的表单动作", "Unknown form action", lang_));
  }

 private:
  nlohmann::json Request(const std::string& method, const std::string& path,
                         const std::string& body) const {
    const std::string raw = host().Request("@self", method, path, body);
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

  nlohmann::json Request(const std::string& path) const {
    return Request("GET", path, "");
  }

  // ABI 2 host servers report whether a token is configured for the account
  // page. The API itself treats a missing/expired token as anonymous, so this
  // gate is what keeps public broadcasts out of the personal page. An older
  // host has no auth_status field; there we let the API decide, like the forum
  // plugin does.
  bool Authenticated() const {
    const std::string raw = host().AuthStatus();
    if (raw.empty()) return true;
    const nlohmann::json status = nlohmann::json::parse(raw, nullptr, false);
    return !status.is_object() || status.value("authenticated", true);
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
