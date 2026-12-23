// Optional plugin: forum management through the host's forum proxy.
//
// It never sees the forum token. Every request is sent by the client, which
// adds the token and enforces the same origin as the configured forum.
#include <cctype>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "common/text.h"
#include "manage-forum/moderation.h"
#include "plugin/sdk.h"

namespace {

using nlohmann::json;

namespace plugin_common = spark::plugin_common;

std::string Trim(const std::string& text) {
  std::size_t begin = 0;
  std::size_t end = text.size();
  while (begin < end &&
         std::isspace(static_cast<unsigned char>(text[begin]))) {
    ++begin;
  }
  while (end > begin &&
         std::isspace(static_cast<unsigned char>(text[end - 1]))) {
    --end;
  }
  return text.substr(begin, end - begin);
}

// Flarum ids are numeric in practice; refuse anything that could change the
// request path.
bool SafeId(const std::string& id) {
  if (id.empty()) return false;
  for (char c : id) {
    const bool ok = std::isalnum(static_cast<unsigned char>(c)) || c == '-' ||
                    c == '_';
    if (!ok) return false;
  }
  return true;
}

std::vector<std::string> SplitTags(const std::string& text) {
  std::vector<std::string> tags;
  std::string current;
  for (char c : text) {
    if (c == ',' || std::isspace(static_cast<unsigned char>(c))) {
      const std::string value = Trim(current);
      if (!value.empty()) tags.push_back(value);
      current.clear();
    } else {
      current.push_back(c);
    }
  }
  const std::string value = Trim(current);
  if (!value.empty()) tags.push_back(value);
  return tags;
}

class ForumManagePlugin : public spark::plugin::Plugin {
 public:
  explicit ForumManagePlugin(const spark_host_api* api)
      : spark::plugin::Plugin(api) {
    const json settings = json::parse(host().Settings(), nullptr, false);
    if (settings.is_object()) {
      lang_ = settings.value("language", std::string{});
    }
    if (lang_.empty() || lang_ == "system") lang_ = "zh-cn";
  }

  std::string Id() const override { return "manage-forum"; }
  std::string Name() const override { return "论坛管理"; }
  std::string Version() const override { return "0.2.1"; }

  std::string ActionsJson() const override {
    json actions = json::array();
    actions.push_back({
        {"id", "create-discussion"},
        {"title", "发布主题"},
        {"description", "新建论坛主题；标签填标签 ID，逗号分隔，可留空"},
        {"fields",
         json::array({
             {{"key", "title"}, {"label", "标题"}, {"type", "text"},
              {"required", true}},
             {{"key", "content"},
              {"label", "正文"},
              {"type", "multiline"},
              {"required", true}},
             {{"key", "tags"},
              {"label", "标签 ID（逗号分隔，可留空）"},
              {"type", "text"}},
         })},
    });
    actions.push_back({
        {"id", "reply-discussion"},
        {"title", "回复主题"},
        {"description", "在指定主题下发送回复"},
        {"fields",
         json::array({
             {{"key", "discussion"},
              {"label", "主题 ID"},
              {"type", "text"},
              {"required", true}},
             {{"key", "content"},
              {"label", "回复内容"},
              {"type", "multiline"},
              {"required", true}},
         })},
    });
    actions.push_back({
        {"id", "update-discussion"},
        {"title", "修改主题"},
        {"description", "修改标题、置顶、锁定或隐藏；留空的字段保持不变"},
        {"fields",
         json::array({
             {{"key", "discussion"},
              {"label", "主题 ID"},
              {"type", "text"},
              {"required", true}},
             {{"key", "title"}, {"label", "新标题（可留空）"}, {"type", "text"}},
             {{"key", "sticky"},
              {"label", "置顶（true / false，可留空）"},
              {"type", "text"}},
             {{"key", "locked"},
              {"label", "锁定（true / false，可留空）"},
              {"type", "text"}},
             {{"key", "hidden"},
              {"label", "隐藏（true / false，可留空）"},
              {"type", "text"}},
         })},
    });
    actions.push_back({
        {"id", "delete-discussion"},
        {"title", "删除主题"},
        {"description", "删除指定主题；需要论坛权限"},
        {"fields",
         json::array({
             {{"key", "discussion"},
              {"label", "主题 ID"},
              {"type", "text"},
              {"required", true}},
         })},
    });
    return actions.dump();
  }

  std::string RunJson(const std::string& action,
                      const std::string& input) override {
    const json values = json::parse(input, nullptr, false);
    if (values.is_discarded() || !values.is_object()) {
      return Fail("输入不是有效的 JSON 对象");
    }

    if (action == "create-discussion") return CreateDiscussion(values);
    if (action == "reply-discussion") return ReplyDiscussion(values);
    if (action == "update-discussion") return UpdateDiscussion(values);
    if (action == "delete-discussion") return DeleteDiscussion(values);
    return Fail("未知动作: " + action);
  }

  // The report queue is the page half of this module. It goes through the
  // same forum proxy as the actions; the host keeps the token.
  std::string PagesJson() const override {
    return R"([{"id":"reports",)"
           R"("title":{"zh-cn":"举报队列","en-us":"Reports"},)"
           R"("icon":"forum","order":60}])";
  }

  std::string ServerJson() const override {
    return R"({"kind":"host","service":"forum"})";
  }

  std::string ViewJson(const std::string& params) const override {
    const json query = json::parse(params, nullptr, false);
    if (query.is_discarded() || !query.is_object()) {
      return ErrorView(plugin_common::Tr(
                           "页面参数不是合法的 JSON", "Invalid page parameters",
                           lang_))
          .dump();
    }

    const std::string item = Field(query, "item");
    if (!item.empty()) {
      return spark::manage_forum::ReportDetailView(host(), lang_, item,
                                                   Width(query))
          .dump();
    }
    return spark::manage_forum::ReportsListView(host(), lang_,
                                                Field(query, "next"))
        .dump();
  }

  std::string SubmitJson(const std::string& form) const override {
    const json document = json::parse(form, nullptr, false);
    if (document.is_discarded() || !document.is_object()) {
      return Fail(plugin_common::Tr("提交内容不是合法的 JSON",
                                    "Invalid form payload", lang_));
    }
    const json values =
        document.contains("values") && document.at("values").is_object()
            ? document.at("values")
            : json::object();
    const std::string action = Field(document, "action");
    if (action == "resolve-report") {
      return spark::manage_forum::ResolveReport(
                 host(), lang_, Field(document, "item"),
                 Field(values, "confirm"))
          .dump();
    }
    return Fail(plugin_common::Tr("未知的表单动作: ",
                                  "unknown form action: ", lang_) +
                action);
  }

 private:
  static json ErrorView(const std::string& message) {
    return {{"type", "error"}, {"message", message}};
  }

  static std::string Field(const json& object, const char* key) {
    if (!object.is_object() || !object.contains(key)) return {};
    const json& value = object.at(key);
    return value.is_string() ? value.get<std::string>() : std::string{};
  }

  static int Width(const json& query) {
    if (query.contains("width")) {
      const json& value = query.at("width");
      if (value.is_number_integer()) return value.get<int>();
    }
    return 80;
  }

  std::string CreateDiscussion(const json& values) const {
    const std::string title = Trim(values.value("title", std::string{}));
    const std::string content = values.value("content", std::string{});
    if (title.empty()) return Fail("标题不能为空");
    if (Trim(content).empty()) return Fail("正文不能为空");

    json tags = json::array();
    for (const std::string& id :
         SplitTags(values.value("tags", std::string{}))) {
      if (!SafeId(id)) return Fail("标签 ID 不合法: " + id);
      tags.push_back({{"type", "tags"}, {"id", id}});
    }

    const json body = {
        {"data",
         {{"type", "discussions"},
          {"attributes", {{"title", title}, {"content", content}}},
          {"relationships", {{"tags", {{"data", tags}}}}}}},
    };
    return Forward(
        host().ForumRequest("POST", "/api/discussions", body.dump()));
  }

  std::string ReplyDiscussion(const json& values) const {
    const std::string id = Trim(values.value("discussion", std::string{}));
    const std::string content = values.value("content", std::string{});
    if (!SafeId(id)) return Fail("主题 ID 不合法");
    if (Trim(content).empty()) return Fail("回复内容不能为空");

    const json body = {
        {"data",
         {{"type", "posts"},
          {"attributes", {{"content", content}}},
          {"relationships",
           {{"discussion",
             {{"data", {{"type", "discussions"}, {"id", id}}}}}}}}},
    };
    return Forward(host().ForumRequest("POST", "/api/posts", body.dump()));
  }

  std::string UpdateDiscussion(const json& values) const {
    const std::string id = Trim(values.value("discussion", std::string{}));
    if (!SafeId(id)) return Fail("主题 ID 不合法");

    json attributes = json::object();
    const std::string title = Trim(values.value("title", std::string{}));
    if (!title.empty()) attributes["title"] = title;

    // The action fields keep the friendly names, while Flarum's JSON:API
    // expects the serialized attributes isSticky / isLocked / isHidden.
    const struct {
      const char* field;
      const char* attribute;
    } flags[] = {
        {"sticky", "isSticky"},
        {"locked", "isLocked"},
        {"hidden", "isHidden"},
    };
    for (const auto& flag : flags) {
      const std::string raw = Trim(values.value(flag.field, std::string{}));
      if (raw.empty()) continue;
      bool value = false;
      if (raw == "true" || raw == "1" || raw == "yes" || raw == "on") {
        value = true;
      } else if (raw == "false" || raw == "0" || raw == "no" ||
                 raw == "off") {
        value = false;
      } else {
        return Fail(std::string(flag.field) + " 需要 true 或 false");
      }
      attributes[flag.attribute] = value;
    }
    if (attributes.empty()) return Fail("没有需要修改的字段");

    const json body = {
        {"data",
         {{"type", "discussions"}, {"id", id}, {"attributes", attributes}}},
    };
    return Forward(host().ForumRequest(
        "PATCH", "/api/discussions/" + id, body.dump()));
  }

  std::string DeleteDiscussion(const json& values) const {
    const std::string id = Trim(values.value("discussion", std::string{}));
    if (!SafeId(id)) return Fail("主题 ID 不合法");
    return Forward(host().ForumRequest("DELETE", "/api/discussions/" + id, ""));
  }

  static std::string Fail(const std::string& message) {
    return json{{"ok", false}, {"message", message}}.dump();
  }

  static std::string Ok(const std::string& message) {
    return json{{"ok", true}, {"message", message}, {"refresh", "forum"}}.dump();
  }

  static std::string Forward(const std::string& response) {
    const json parsed = json::parse(response, nullptr, false);
    if (parsed.is_discarded()) return Fail("服务端返回了无效的 JSON");
    if (parsed.is_object()) {
      auto text = [](const json& object, const char* key) -> std::string {
        if (!object.is_object() || !object.contains(key)) return {};
        const json& value = object.at(key);
        return value.is_string() ? value.get<std::string>() : std::string{};
      };
      // The host wraps upstream failures as {"error":{...}} (and a few old
      // paths use a plain string), while an unwrapped Flarum reply is
      // {"errors":[{code,detail,title}]}. Both are failures.
      if (parsed.contains("error")) {
        const auto& error = parsed.at("error");
        std::string message;
        if (error.is_object()) {
          message = text(error, "message");
          if (message.empty()) message = text(error, "code");
        } else if (error.is_string()) {
          message = error.get<std::string>();
        }
        if (message.empty()) message = "请求失败";
        return Fail(message);
      }
      if (parsed.contains("errors")) {
        const auto& errors = parsed.at("errors");
        if (errors.is_array() && !errors.empty()) {
          const auto& first = errors.front();
          std::string message;
          if (first.is_object()) {
            message = text(first, "detail");
            if (message.empty()) message = text(first, "title");
            if (message.empty()) message = text(first, "code");
          } else if (first.is_string()) {
            message = first.get<std::string>();
          }
          if (message.empty()) message = "请求失败";
          return Fail(message);
        }
        if (!errors.is_array() && !errors.is_null()) {
          return Fail("请求失败");
        }
      }
    }
    return Ok("完成");
  }

  std::string lang_ = "zh-cn";
};

}  // namespace

SPARK_PLUGIN_EXPORT(ForumManagePlugin)
