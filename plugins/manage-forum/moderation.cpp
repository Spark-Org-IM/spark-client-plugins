// The report queue page of manage-forum.
//
// Flarum's flags extension exposes the queue as JSON:API:
//   GET    /api/flags                 one entry per flagged post
//   GET    /api/posts/{id}            flagged post plus its flags
//   DELETE /api/posts/{id}/flags      resolve every flag on that post
//
// All requests go through Host::Request("forum", ...); this file never sees
// the forum token. Visibility is decided by Flarum: an account without
// `discussion.viewFlags` only sees its own reports.

#include "manage-forum/moderation.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <utility>
#include <vector>

#include "common/text.h"

namespace spark::manage_forum {

namespace plugin_common = spark::plugin_common;
using plugin_common::Tr;

namespace {

using nlohmann::json;

constexpr int kExcerptWidth = 60;
constexpr int kMinWrapWidth = 30;
constexpr int kMaxWrapWidth = 200;

// Keep path building as strict as the action plugin: ids are numeric in
// practice and must not be able to change the request path.
bool SafeId(const std::string& id) {
  if (id.empty()) return false;
  for (char c : id) {
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' &&
        c != '_') {
      return false;
    }
  }
  return true;
}

std::string Text(const json& object, const char* key) {
  if (!object.is_object() || !object.contains(key)) return {};
  const json& value = object.at(key);
  if (value.is_string()) return value.get<std::string>();
  if (value.is_number_integer()) {
    return std::to_string(value.get<long long>());
  }
  if (value.is_number_unsigned()) {
    return std::to_string(value.get<unsigned long long>());
  }
  return {};
}

std::string Attribute(const json& resource, const char* key) {
  if (!resource.is_object() || !resource.contains("attributes")) return {};
  return Text(resource.at("attributes"), key);
}

std::string RelationshipId(const json& resource, const char* name) {
  if (!resource.is_object() || !resource.contains("relationships")) return {};
  const json& relationships = resource.at("relationships");
  if (!relationships.is_object() || !relationships.contains(name)) return {};
  const json& relationship = relationships.at(name);
  if (!relationship.is_object() || !relationship.contains("data")) return {};
  const json& data = relationship.at("data");
  return data.is_object() ? Text(data, "id") : std::string{};
}

const json* FindIncluded(const json& payload, const char* type,
                         const std::string& id) {
  if (!payload.is_object() || !payload.contains("included")) return nullptr;
  const json& included = payload.at("included");
  if (!included.is_array()) return nullptr;
  for (const auto& entry : included) {
    if (!entry.is_object()) continue;
    if (Text(entry, "type") != type) continue;
    if (!id.empty() && Text(entry, "id") != id) continue;
    return &entry;
  }
  return nullptr;
}

std::string UserName(const json* user, const std::string& id,
                     const std::string& lang) {
  if (user != nullptr) {
    std::string name = Attribute(*user, "displayName");
    if (name.empty()) name = Attribute(*user, "username");
    if (!name.empty()) return name;
  }
  if (id.empty()) return Tr("未知用户", "unknown user", lang);
  return Tr("用户 #", "user #", lang) + id;
}

std::string ReasonLabel(const std::string& reason, const std::string& lang) {
  if (reason == "spam") return Tr("垃圾内容", "Spam", lang);
  if (reason == "off_topic" || reason == "off-topic") {
    return Tr("跑题", "Off-topic", lang);
  }
  if (reason == "inappropriate") {
    return Tr("不当内容", "Inappropriate", lang);
  }
  if (reason == "other") return Tr("其他", "Other", lang);
  return reason.empty() ? Tr("举报", "Report", lang) : reason;
}

// 0.10.0's forum bridge accepts both `reason` and `reasonText`; Flarum itself
// only serializes `reason`.
std::string FlagReason(const json& flag) {
  std::string reason = Attribute(flag, "reason");
  if (reason.empty()) reason = Attribute(flag, "reasonText");
  return reason;
}

int CountFlagsForPost(const json& payload, const std::string& post_id) {
  if (!payload.is_object() || !payload.contains("included")) return 0;
  const json& included = payload.at("included");
  if (!included.is_array()) return 0;
  int count = 0;
  for (const auto& entry : included) {
    if (!entry.is_object()) continue;
    if (Text(entry, "type") == "flags" &&
        RelationshipId(entry, "post") == post_id) {
      ++count;
    }
  }
  return count;
}

// One short line from the post body. Flarum returns HTML, so strip it first
// and wrap by terminal cells instead of bytes to keep UTF-8 intact.
std::string Excerpt(const std::string& html, int width) {
  const std::string plain = plugin_common::StripHtml(html);
  if (plain.empty()) return {};
  const auto lines = plugin_common::WrapText(
      plain, static_cast<std::size_t>(std::max(10, width)));
  return lines.empty() ? std::string{} : lines.front();
}

std::string PostTitle(const json& payload, const json* post,
                      const std::string& post_id, const std::string& lang) {
  if (post != nullptr) {
    const json* discussion = FindIncluded(
        payload, "discussions", RelationshipId(*post, "discussion"));
    if (discussion != nullptr) {
      const std::string title = Attribute(*discussion, "title");
      if (!title.empty()) return title;
    }
    const std::string excerpt = Excerpt(Attribute(*post, "contentHtml"),
                                        kExcerptWidth);
    if (!excerpt.empty()) return excerpt;
  }
  return Tr("帖子 #", "Post #", lang) + post_id;
}

std::string FormatTimestamp(const std::string& raw) {
  return plugin_common::FormatDate(raw, "minute");
}

std::string JoinParts(const std::vector<std::string>& parts) {
  std::string joined;
  for (const std::string& part : parts) {
    if (part.empty()) continue;
    if (!joined.empty()) joined += " · ";
    joined += part;
  }
  return joined;
}

json ErrorView(const std::string& message) {
  return {{"type", "error"}, {"message", message}};
}

struct Response {
  bool ok = false;
  json value;
  std::string message;
};

bool HasError(const json& payload) {
  if (!payload.is_object()) return false;
  if (payload.contains("error") && payload.at("error").is_object()) {
    return true;
  }
  return payload.contains("errors") && payload.at("errors").is_array() &&
         !payload.at("errors").empty();
}

// The host wraps upstream failures as {"error":{...}}, while an unwrapped
// Flarum reply is {"errors":[...]}. This forum only sends status and code, so
// the code is often the only useful part; never echo a raw JSON body back to
// the user.
bool LooksLikeJson(const std::string& text) {
  const std::size_t begin = text.find_first_not_of(" \t\r\n");
  if (begin == std::string::npos) return false;
  if (text[begin] != '{' && text[begin] != '[') return false;
  const std::size_t end = text.find_last_not_of(" \t\r\n");
  return end != std::string::npos && (text[end] == '}' || text[end] == ']');
}

std::string FriendlyCode(const std::string& code, const std::string& lang) {
  if (code == "not_found" || code == "http_404") {
    return Tr("论坛找不到该内容", "The forum could not find it", lang);
  }
  if (code == "invalid_parameter" || code == "http_400") {
    return Tr("论坛拒绝了请求参数", "The forum rejected the request", lang);
  }
  if (code == "permission_denied" || code == "forbidden" ||
      code == "http_403") {
    return Tr("当前账号没有权限", "The account lacks permission", lang);
  }
  if (code == "not_authenticated" || code == "unauthorized" ||
      code == "http_401") {
    return Tr("论坛登录已失效，请重新登录",
              "The forum sign-in expired; sign in again", lang);
  }
  if (code == "csrf_token_mismatch") {
    return Tr("论坛拒绝了没有令牌的写请求",
              "The forum rejected a write without its token", lang);
  }
  if (code == "http_429") {
    return Tr("请求过于频繁，请稍后再试",
              "Too many requests; try again later", lang);
  }
  if (code.rfind("http_5", 0) == 0) {
    return Tr("论坛服务暂时不可用", "The forum is temporarily unavailable",
              lang);
  }
  if (code == "network_error") {
    return Tr("无法连接论坛", "Cannot reach the forum", lang);
  }
  if (code == "invalid_json") {
    return Tr("论坛返回了无效的 JSON", "The forum returned invalid JSON", lang);
  }
  return {};
}

std::string ErrorMessage(const json& payload, const std::string& fallback,
                         const std::string& lang) {
  std::string code;
  std::string message;
  if (payload.is_object()) {
    if (payload.contains("error") && payload.at("error").is_object()) {
      const json& error = payload.at("error");
      code = Text(error, "code");
      message = Text(error, "message");
    } else if (payload.contains("errors") &&
               payload.at("errors").is_array() &&
               !payload.at("errors").empty() &&
               payload.at("errors").front().is_object()) {
      const json& error = payload.at("errors").front();
      code = Text(error, "code");
      message = Text(error, "detail");
      if (message.empty()) message = Text(error, "title");
    }
  }
  if (!message.empty() && !LooksLikeJson(message)) return message;
  const std::string friendly = FriendlyCode(code, lang);
  if (!friendly.empty()) return friendly;
  if (!code.empty()) return fallback + " (" + code + ")";
  return fallback;
}

Response Request(const plugin::Host& host, const std::string& method,
                 const std::string& path, const std::string& lang) {
  const std::string raw = host.Request("forum", method, path, "");
  if (raw.empty()) {
    Response response;
    response.message = Tr("论坛没有返回数据", "The forum returned no data", lang);
    return response;
  }
  json payload = json::parse(raw, nullptr, false);
  if (payload.is_discarded()) {
    Response response;
    response.message = Tr("论坛返回了无效的 JSON",
                          "The forum returned invalid JSON", lang);
    return response;
  }
  if (HasError(payload)) {
    Response response;
    response.message = ErrorMessage(
        payload, Tr("论坛请求失败", "The forum request failed", lang), lang);
    return response;
  }
  Response response;
  response.ok = true;
  response.value = std::move(payload);
  return response;
}

bool IsErrorView(const json& view) {
  return view.is_object() && view.value("type", std::string{}) == "error";
}

json Accepted(const std::string& message, const json& view) {
  json out = {{"ok", true}, {"message", message}};
  if (!view.is_null() && !view.empty() && !IsErrorView(view)) {
    out["view"] = view;
  }
  return out;
}

json Rejected(const std::string& message) {
  return {{"ok", false}, {"message", message}};
}

}  // namespace

json ReportsListView(const plugin::Host& host, const std::string& lang,
                     const std::string& next) {
  (void)next;
  // Flarum's ListFlagsController groups by post and returns the whole queue;
  // it does not apply page[limit], so this list has no cursor. Allowed
  // includes are limited to user, post, post.user and post.discussion.
  const std::string path =
      "/api/flags?include=post,post.user,post.discussion,user";
  const Response response = Request(host, "GET", path, lang);
  if (!response.ok) return ErrorView(response.message);
  if (!response.value.is_object() || !response.value.contains("data") ||
      !response.value.at("data").is_array()) {
    return ErrorView(Tr("论坛返回了无法识别的举报列表",
                        "The forum returned an unexpected report list", lang));
  }

  json items = json::array();
  for (const auto& flag : response.value.at("data")) {
    if (!flag.is_object()) continue;
    const std::string post_id = RelationshipId(flag, "post");
    if (!SafeId(post_id)) continue;

    const json* post = FindIncluded(response.value, "posts", post_id);
    const std::string reporter_id = RelationshipId(flag, "user");
    const json* reporter =
        FindIncluded(response.value, "users", reporter_id);
    const std::string reason = FlagReason(flag);

    std::vector<std::string> parts;
    if (reporter != nullptr || !reporter_id.empty()) {
      parts.push_back(Tr("举报人 ", "by ", lang) +
                      UserName(reporter, reporter_id, lang));
    }
    if (!reason.empty()) parts.push_back(ReasonLabel(reason, lang));
    const std::string date = FormatTimestamp(Attribute(flag, "createdAt"));
    if (!date.empty()) parts.push_back(date);

    json item = {
        {"id", post_id},
        {"title", PostTitle(response.value, post, post_id, lang)},
        {"subtitle", JoinParts(parts)},
    };
    const std::string reason_label = ReasonLabel(reason, lang);
    if (!reason_label.empty()) item["badge"] = reason_label;
    items.push_back(std::move(item));
  }

  if (items.empty()) {
    return {{"type", "text"},
            {"title", Tr("举报队列", "Reports", lang)},
            {"text", Tr("没有待处理的举报", "No pending reports", lang)}};
  }
  return {{"type", "list"},
          {"title", Tr("举报队列", "Reports", lang)},
          {"items", std::move(items)}};
}

json ReportDetailView(const plugin::Host& host, const std::string& lang,
                      const std::string& item, int width) {
  if (!SafeId(item)) {
    return ErrorView(Tr("帖子编号不合法", "Invalid post id", lang));
  }

  const std::string path =
      "/api/posts/" + item + "?include=flags,flags.user,user,discussion";
  const Response response = Request(host, "GET", path, lang);
  if (!response.ok) return ErrorView(response.message);
  if (!response.value.is_object() || !response.value.contains("data") ||
      !response.value.at("data").is_object()) {
    return ErrorView(Tr("论坛返回了无法识别的帖子",
                        "The forum returned an unexpected post", lang));
  }

  const json& post = response.value.at("data");
  const std::string post_id = Text(post, "id").empty() ? item : Text(post, "id");
  const std::string discussion_id = RelationshipId(post, "discussion");
  const json* discussion =
      FindIncluded(response.value, "discussions", discussion_id);
  const std::string author_id = RelationshipId(post, "user");
  const json* author = FindIncluded(response.value, "users", author_id);
  const int flag_count = CountFlagsForPost(response.value, post_id);

  // Discussions included through another resource only carry title/slug, so
  // isPrivateDiscussion needs its own request. A failure here is cosmetic: the
  // post itself is already visible through the flag permission.
  bool is_private = false;
  int participant_count = 0;
  if (!discussion_id.empty()) {
    const Response discussion_response =
        Request(host, "GET", "/api/discussions/" + discussion_id, lang);
    if (discussion_response.ok && discussion_response.value.is_object() &&
        discussion_response.value.contains("data") &&
        discussion_response.value.at("data").is_object() &&
        discussion_response.value.at("data").contains("attributes") &&
        discussion_response.value.at("data").at("attributes").is_object()) {
      const json& attributes =
          discussion_response.value.at("data").at("attributes");
      if (attributes.contains("isPrivateDiscussion") &&
          attributes.at("isPrivateDiscussion").is_boolean()) {
        is_private = attributes.at("isPrivateDiscussion").get<bool>();
      }
      if (attributes.contains("participantCount") &&
          attributes.at("participantCount").is_number_integer()) {
        participant_count = attributes.at("participantCount").get<int>();
      }
    }
  }

  json meta = json::array();
  const std::string author_name = UserName(author, author_id, lang);
  if (!author_name.empty()) {
    meta.push_back(
        {{"label", Tr("作者", "Author", lang)}, {"value", author_name}});
  }
  if (discussion != nullptr) {
    const std::string discussion_title = Attribute(*discussion, "title");
    if (!discussion_title.empty()) {
      meta.push_back({{"label", Tr("主题", "Topic", lang)},
                      {"value", discussion_title}});
    }
  }
  if (is_private) {
    meta.push_back({{"label", Tr("类型", "Type", lang)},
                    {"value", Tr("私信", "Private message", lang)}});
    if (participant_count > 0) {
      meta.push_back({{"label", Tr("参与者", "Participants", lang)},
                      {"value", std::to_string(participant_count)}});
    }
  }
  const std::string number = Attribute(post, "number");
  if (!number.empty()) {
    meta.push_back(
        {{"label", Tr("楼层", "Post", lang)}, {"value", "#" + number}});
  }
  const std::string created = FormatTimestamp(Attribute(post, "createdAt"));
  if (!created.empty()) {
    meta.push_back(
        {{"label", Tr("发表于", "Posted", lang)}, {"value", created}});
  }
  if (flag_count > 0) {
    meta.push_back({{"label", Tr("举报数", "Reports", lang)},
                    {"value", std::to_string(flag_count)}});
  }

  std::string content = plugin_common::StripHtml(Attribute(post, "contentHtml"));
  if (content.empty()) content = Tr("(无内容)", "(no content)", lang);
  const int wrap_width = std::clamp(width, kMinWrapWidth, kMaxWrapWidth);
  std::string wrapped;
  for (const std::string& line : plugin_common::WrapText(
           content, static_cast<std::size_t>(wrap_width))) {
    if (!wrapped.empty()) wrapped += '\n';
    wrapped += line;
  }

  json body = json::array();
  body.push_back({{"kind", "text"}, {"text", std::move(wrapped)}});

  if (flag_count == 0) {
    body.push_back({{"kind", "text"},
                    {"text", Tr("没有可见的举报记录",
                                "No visible reports for this post", lang)}});
  } else if (response.value.contains("included") &&
             response.value.at("included").is_array()) {
    for (const auto& flag : response.value.at("included")) {
      if (!flag.is_object()) continue;
      if (Text(flag, "type") != "flags") continue;
      if (RelationshipId(flag, "post") != post_id) continue;

      const std::string reporter_id = RelationshipId(flag, "user");
      const json* reporter =
          FindIncluded(response.value, "users", reporter_id);
      std::string text =
          Tr("举报人: ", "Reported by: ", lang) +
          UserName(reporter, reporter_id, lang);
      const std::string date = FormatTimestamp(Attribute(flag, "createdAt"));
      if (!date.empty()) text += " · " + date;
      text += "\n" + Tr("原因: ", "Reason: ", lang) +
              ReasonLabel(FlagReason(flag), lang);
      const std::string detail = Attribute(flag, "reasonDetail");
      if (!detail.empty()) {
        text += "\n" + Tr("补充: ", "Details: ", lang) + detail;
      }
      body.push_back({{"kind", "text"}, {"text", std::move(text)}});
    }
  }

  json view = {
      {"type", "detail"},
      {"item", post_id},
      {"title", PostTitle(response.value, &post, post_id, lang)},
      {"meta", std::move(meta)},
      {"body", std::move(body)},
  };
  if (flag_count > 0) {
    json form = {
        {"action", "resolve-report"},
        {"item", post_id},
        {"title", Tr("处理举报", "Resolve reports", lang)},
        {"fields",
         json::array({
             {{"key", "confirm"},
              {"label", Tr("再次输入帖子编号 ", "Type post id ", lang) +
                            post_id + Tr(" 以确认", " to confirm", lang)},
              {"type", "text"},
              {"required", true}},
         })},
    };
    view["form"] = std::move(form);
  }
  return view;
}

json ResolveReport(const plugin::Host& host, const std::string& lang,
                   const std::string& item, const std::string& confirm) {
  if (!SafeId(item)) {
    return Rejected(Tr("帖子编号不合法", "Invalid post id", lang));
  }
  if (plugin_common::Trim(confirm) != item) {
    return Rejected(Tr("确认编号不匹配，未处理举报",
                       "The confirmation does not match; nothing was changed",
                       lang));
  }

  const Response deleted =
      Request(host, "DELETE", "/api/posts/" + item + "/flags", lang);
  if (deleted.ok) {
    return Accepted(Tr("已处理举报", "Reports resolved", lang),
                    ReportsListView(host, lang, ""));
  }

  // Hosts before 0.6.6 turn an empty 204 body into
  // {"error":{"code":"invalid_json"}}, so a successful delete can look like a
  // failure. Read the post back and use the remaining flags as the source of
  // truth.
  const Response check =
      Request(host, "GET", "/api/posts/" + item + "?include=flags", lang);
  const int remaining = check.ok ? CountFlagsForPost(check.value, item) : -1;
  if (remaining > 0) {
    return Rejected(Tr("举报仍然存在，可能没有处理权限",
                       "The reports are still there; the account may lack "
                       "permission",
                       lang));
  }
  if (remaining < 0) return Rejected(deleted.message);

  return Accepted(Tr("已处理举报", "Reports resolved", lang),
                  ReportsListView(host, lang, ""));
}

}  // namespace spark::manage_forum
