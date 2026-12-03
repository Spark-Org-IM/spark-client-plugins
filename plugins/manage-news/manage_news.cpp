// Example optional plugin: news / home-pick management.
//
// It only talks to the Spark ORG API through the host callbacks, so it never
// sees the account token and does not link spark_core or any UI toolkit.
#include <cctype>
#include <cstddef>
#include <map>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

#include "common/text.h"
#include "plugin/sdk.h"

namespace {

using nlohmann::json;

namespace plugin_common = spark::plugin_common;

// The server slug rule: lowercase letters and digits separated by single
// hyphens. Delete builds the request path from the slug, so validate it here
// as well.
bool ValidSlug(const std::string& slug) {
  if (slug.empty() || slug.front() == '-' || slug.back() == '-') return false;
  bool previous_dash = false;
  for (char c : slug) {
    const bool alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    if (alnum) {
      previous_dash = false;
      continue;
    }
    if (c == '-' && !previous_dash) {
      previous_dash = true;
      continue;
    }
    return false;
  }
  return true;
}

std::string SafeLanguage(std::string value) {
  value = plugin_common::ToLower(plugin_common::Trim(value));
  if (value.empty() || value == "system") return "zh-cn";
  for (const char c : value) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
    if (!ok) return "zh-cn";
  }
  return value;
}

class NewsAdminPlugin : public spark::plugin::Plugin {
 public:
  explicit NewsAdminPlugin(const spark_host_api* api)
      : spark::plugin::Plugin(api) {
    const json settings = json::parse(host().Settings(), nullptr, false);
    if (settings.is_object()) {
      lang_ = SafeLanguage(settings.value("language", std::string{}));
    }
  }

  std::string Id() const override { return "manage-news"; }
  std::string Name() const override { return "新闻管理"; }
  std::string Version() const override { return "0.2.1"; }

  std::string ActionsJson() const override {
    json actions = json::array();
    actions.push_back({
        {"id", "save-news"},
        {"title", T("保存新闻", "Save news")},
        {"description",
         T("按 slug 创建或更新一条新闻，正文使用 JSON 对象。填写“版本”会带 "
           "If-Match，期间有人改过则 412 拒绝而不是覆盖；“*”表示条目必须已存"
           "在。旧宿主不支持请求头时自动退化为最后写入者获胜。",
           "Create or update a news item by slug; the body is a JSON object. "
           "A version sends If-Match, so a concurrent edit answers 412 "
           "instead of being overwritten; \"*\" requires the item to exist. "
           "An older host without header support falls back to last writer "
           "wins.")},
        {"scopes", {"news.edit"}},
        {"fields",
         json::array({
             {{"key", "slug"}, {"label", "Slug"}, {"type", "text"},
              {"required", true}},
             {{"key", "json"},
              {"label", T("新闻 JSON", "News JSON")},
              {"type", "multiline"},
              {"required", true},
              {"initial", "{}"}},
             {{"key", "version"},
              {"label", T("版本（可选，乐观锁）",
                          "Version (optional, optimistic lock)")},
              {"type", "text"}},
         })},
    });
    actions.push_back({
        {"id", "delete-news"},
        {"title", T("删除新闻", "Delete news")},
        {"description",
         T("删除指定 slug 的新闻；需要再次输入 slug 确认。历史保留，可在站点后台恢复。"
           "填写“版本”会带 If-Match，期间有人改过则拒绝删除。",
           "Delete the news item with this slug; type the slug again to "
           "confirm. History is kept and can be restored from the site "
           "admin. A version sends If-Match, so a concurrent edit makes the "
           "delete fail instead of removing the new content.")},
        {"scopes", {"news.edit"}},
        {"fields",
         json::array({
             {{"key", "slug"}, {"label", "Slug"}, {"type", "text"},
              {"required", true}},
             {{"key", "confirm"},
              {"label", T("确认：再次输入 slug", "Confirm: type the slug again")},
              {"type", "text"},
              {"required", true}},
             {{"key", "version"},
              {"label", T("版本（可选，乐观锁）",
                          "Version (optional, optimistic lock)")},
              {"type", "text"}},
         })},
    });
    actions.push_back({
        {"id", "batch-news"},
        {"title", T("批量保存/删除新闻", "Batch save/delete news")},
        {"description",
         T("一次提交 1–100 个操作，整批在一个事务里执行；任一项失败则全部不写入。需要输入 BATCH 确认。",
           "Submit 1-100 operations in one transaction; if any item fails "
           "nothing is written. Type BATCH to confirm.")},
        {"scopes", {"news.edit"}},
        {"fields",
         json::array({
             {{"key", "operations"},
              {"label", T("操作 JSON 数组", "Operations JSON array")},
              {"type", "multiline"},
              {"required", true},
              {"initial", "[]"}},
             {{"key", "confirm"},
              {"label", T("确认：输入 BATCH", "Confirm: type BATCH")},
              {"type", "text"},
              {"required", true}},
         })},
    });
    actions.push_back({
        {"id", "home-add"},
        {"title", T("加入主页置顶", "Add home pick")},
        {"description",
         T("把新闻加入主页置顶列表；最多 5 条，已在列表中或没有匹配的 slug 时服务端拒绝。",
           "Add a news item to the home picks; the list holds at most 5 and "
           "the server refuses duplicates or unknown slugs.")},
        {"scopes", {"news.edit"}},
        {"fields",
         json::array({
             {{"key", "slug"}, {"label", "Slug"}, {"type", "text"},
              {"required", true}},
         })},
    });
    actions.push_back({
        {"id", "home-remove"},
        {"title", T("移出主页置顶", "Remove home pick")},
        {"description",
         T("把新闻从主页置顶列表移除；不在列表中时不改动任何内容。",
           "Remove a news item from the home picks; nothing changes when it "
           "is not in the list.")},
        {"scopes", {"news.edit"}},
        {"fields",
         json::array({
             {{"key", "slug"}, {"label", "Slug"}, {"type", "text"},
              {"required", true}},
         })},
    });
    actions.push_back({
        {"id", "home-reorder"},
        {"title", T("重排主页置顶", "Reorder home picks")},
        {"description",
         T("按给出的顺序重排主页置顶，必须恰好是当前清单的一个排列；清单已被他人改动时服务端拒绝。",
           "Reorder the home picks; the list must be a permutation of the "
           "current picks. A concurrent change is refused by the server.")},
        {"scopes", {"news.edit"}},
        {"fields",
         json::array({
             {{"key", "picks"},
              {"label", T("置顶顺序（逗号分隔或 JSON 数组）",
                          "Picks order (comma-separated or a JSON array)")},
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
      return Fail(T("输入不是有效的 JSON 对象", "Input is not a JSON object"));
    }
    if (action == "save-news") return SaveNews(values);
    if (action == "delete-news") return DeleteNews(values);
    if (action == "batch-news") return BatchNews(values);
    if (action == "home-add") return HomeAdd(values);
    if (action == "home-remove") return HomeRemove(values);
    if (action == "home-reorder") return HomeReorder(values);
    return Fail(T("未知动作: ", "Unknown action: ") + action);
  }

 private:
  std::string T(const std::string& zh, const std::string& en) const {
    return plugin_common::Tr(zh, en, lang_);
  }

  // Form values arrive as strings. Any other JSON type is treated as empty
  // instead of letting nlohmann's value() throw on a type mismatch.
  static std::string TextField(const json& values, const char* key) {
    if (!values.is_object() || !values.contains(key)) return {};
    const json& value = values.at(key);
    return value.is_string() ? value.get<std::string>() : std::string{};
  }

  bool English() const { return lang_.rfind("en", 0) == 0; }

  std::string InvalidSlug() const {
    return T("slug 不合法：仅小写字母、数字、单短横线分隔",
             "Invalid slug: use lowercase letters, digits and single hyphens");
  }

  std::string SaveNews(const json& values) const {
    const std::string slug =
        plugin_common::Trim(TextField(values, "slug"));
    if (!ValidSlug(slug)) return Fail(InvalidSlug());
    const json data =
        json::parse(TextField(values, "json"), nullptr, false);
    if (data.is_discarded() || !data.is_object()) {
      return Fail(T("新闻 JSON 必须是对象", "News JSON must be an object"));
    }

    json body;
    std::string error;
    std::map<std::string, std::string> headers;
    if (!ConditionalHeaders(values, &headers, &error)) return Fail(error);
    if (!Decode(host().Request("api", "POST", "/api/v2/news/save",
                               json{{"slug", slug}, {"data", data}}.dump(),
                               headers),
                &body, &error)) {
      return Fail(error);
    }
    const std::string op = body.value("op", std::string("update"));
    const bool changed = body.value("changed", true);
    const int version = body.value("version", 0);
    std::string message;
    if (!changed) {
      message = T("内容未变化", "No changes") + ": news/" + slug;
    } else if (op == "create") {
      message = T("已创建新闻", "Created news") + ": " + slug;
    } else {
      message = T("已更新新闻", "Updated news") + ": " + slug;
    }
    if (version > 0) {
      message += T("，版本 ", ", version ") + std::to_string(version);
    }
    return Ok(message);
  }

  std::string DeleteNews(const json& values) const {
    const std::string slug =
        plugin_common::Trim(TextField(values, "slug"));
    const std::string confirm =
        plugin_common::Trim(TextField(values, "confirm"));
    if (!ValidSlug(slug)) return Fail(InvalidSlug());
    if (confirm != slug) {
      return Fail(T("确认 slug 与要删除的 slug 不一致，未执行删除",
                    "The confirmation does not match the slug; nothing was "
                    "deleted"));
    }

    json body;
    std::string error;
    std::map<std::string, std::string> headers;
    if (!ConditionalHeaders(values, &headers, &error)) return Fail(error);
    if (!Decode(host().Request("api", "POST",
                               "/api/v2/news/" + slug + "/delete", "{}",
                               headers),
                &body, &error)) {
      return Fail(error);
    }
    const int op_id = body.value("opId", 0);
    std::string message = T("已删除新闻", "Deleted news") + ": " + slug;
    if (op_id > 0) {
      message += T("，历史 #", ", history #") + std::to_string(op_id);
    }
    return Ok(message);
  }

  std::string BatchNews(const json& values) const {
    const std::string confirm =
        plugin_common::Trim(TextField(values, "confirm"));
    if (plugin_common::ToLower(confirm) != "batch") {
      return Fail(T("确认值不是 BATCH，未执行批量操作",
                    "Confirmation is not BATCH; the batch was not run"));
    }

    json operations;
    std::string error;
    if (!ParseOperations(TextField(values, "operations"),
                         &operations, &error)) {
      return Fail(error);
    }

    json body;
    if (!Decode(host().ApiRequest(
                    "POST", "/api/v2/news/batch",
                    json{{"operations", operations}}.dump()),
                &body, &error)) {
      return Fail(error);
    }
    const json summary = body.value("summary", json::object());
    const std::string separator = English() ? ", " : "、";
    std::string message = T("批量完成", "Batch completed") + ": ";
    message += T("新建 ", "created ") +
               std::to_string(summary.value("created", 0)) + separator;
    message += T("更新 ", "updated ") +
               std::to_string(summary.value("updated", 0)) + separator;
    message += T("删除 ", "deleted ") +
               std::to_string(summary.value("deleted", 0)) + separator;
    message += T("未变化 ", "unchanged ") +
               std::to_string(summary.value("unchanged", 0));
    return Ok(message);
  }

  std::string HomeAdd(const json& values) const {
    const std::string slug =
        plugin_common::Trim(TextField(values, "slug"));
    if (!ValidSlug(slug)) return Fail(InvalidSlug());

    json body;
    std::string error;
    if (!Decode(host().ApiRequest("POST", "/api/v2/home-news/add",
                                  json{{"slug", slug}}.dump()),
                &body, &error)) {
      return Fail(error);
    }
    return Ok(T("已加入主页置顶", "Added home pick") + ": " + slug + " (" +
              PicksCount(body) + ")");
  }

  std::string HomeRemove(const json& values) const {
    const std::string slug =
        plugin_common::Trim(TextField(values, "slug"));
    if (!ValidSlug(slug)) return Fail(InvalidSlug());

    json body;
    std::string error;
    if (!Decode(host().ApiRequest("POST", "/api/v2/home-news/remove",
                                  json{{"slug", slug}}.dump()),
                &body, &error)) {
      return Fail(error);
    }
    if (!body.value("changed", false)) {
      return Ok(T("该新闻不在主页置顶中，未做改动",
                  "The news item is not a home pick; nothing changed"));
    }
    return Ok(T("已移出主页置顶", "Removed home pick") + ": " + slug + " (" +
              PicksCount(body) + ")");
  }

  std::string HomeReorder(const json& values) const {
    json picks;
    std::string error;
    if (!ParsePicks(TextField(values, "picks"), &picks, &error)) {
      return Fail(error);
    }

    json body;
    if (!Decode(host().ApiRequest(
                    "POST", "/api/v2/home-news/reorder",
                    json{{"picks", picks}}.dump()),
                &body, &error)) {
      return Fail(error);
    }
    if (!body.value("changed", false)) {
      return Ok(T("主页置顶顺序未变化", "The home pick order is unchanged"));
    }
    const json ordered = body.value("picks", picks);
    return Ok(T("已重排主页置顶", "Home picks reordered") + ": " +
              JoinPicks(ordered));
  }

  bool ParseOperations(const std::string& raw, json* operations,
                       std::string* error) const {
    const json parsed = json::parse(raw, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_array() || parsed.empty() ||
        parsed.size() > 100) {
      *error = T("operations 须为 1–100 个操作的 JSON 数组",
                 "operations must be a JSON array of 1-100 items");
      return false;
    }

    json out = json::array();
    for (std::size_t i = 0; i < parsed.size(); ++i) {
      const json& entry = parsed.at(i);
      const std::string index = "operations." + std::to_string(i);
      if (!entry.is_object()) {
        *error = index + T(" 必须是对象", " must be an object");
        return false;
      }
      std::string op =
          plugin_common::ToLower(plugin_common::Trim(TextField(entry, "op")));
      if (op.empty()) op = "save";
      const std::string slug =
          plugin_common::Trim(TextField(entry, "slug"));
      if (!ValidSlug(slug)) {
        *error = index + ": " + InvalidSlug();
        return false;
      }
      if (op == "delete") {
        out.push_back({{"op", "delete"}, {"slug", slug}});
        continue;
      }
      if (op != "save") {
        *error = index + T(".op 只能是 save 或 delete",
                           ".op must be save or delete");
        return false;
      }
      if (!entry.contains("data") || !entry.at("data").is_object()) {
        *error = index + T(".data 必须是对象",
                           ".data must be an object");
        return false;
      }
      out.push_back(
          {{"op", "save"}, {"slug", slug}, {"data", entry.at("data")}});
    }
    *operations = std::move(out);
    return true;
  }

  bool ParsePicks(const std::string& raw, json* picks,
                  std::string* error) const {
    json out = json::array();
    auto add = [&](const std::string& value) -> bool {
      const std::string slug = plugin_common::Trim(value);
      if (slug.empty()) return true;
      if (!ValidSlug(slug)) {
        *error = InvalidSlug() + ": " + slug;
        return false;
      }
      for (const auto& existing : out) {
        if (existing.is_string() && existing.get<std::string>() == slug) {
          *error = T("重复的 slug: ", "Duplicate slug: ") + slug;
          return false;
        }
      }
      out.push_back(slug);
      return true;
    };

    const json parsed = json::parse(raw, nullptr, false);
    if (parsed.is_array()) {
      for (const auto& entry : parsed) {
        if (!entry.is_string()) {
          *error = T("JSON 数组里只能放 slug 字符串",
                     "A JSON array may only contain slug strings");
          return false;
        }
        if (!add(entry.get<std::string>())) return false;
      }
    } else {
      std::string current;
      for (const char c : raw) {
        if (c == ',' || std::isspace(static_cast<unsigned char>(c))) {
          if (!add(current)) return false;
          current.clear();
        } else {
          current.push_back(c);
        }
      }
      if (!add(current)) return false;
    }

    if (out.empty()) {
      *error = T("置顶顺序不能为空", "The picks order cannot be empty");
      return false;
    }
    *picks = std::move(out);
    return true;
  }

  // Builds the If-Match header from the optional "version" field. Empty means
  // "no precondition"; "*" means "the row must already exist". An older host
  // without request-header support drops the header, so the write degrades to
  // last writer wins instead of failing.
  bool ConditionalHeaders(const json& values,
                          std::map<std::string, std::string>* headers,
                          std::string* error) const {
    const std::string version =
        plugin_common::Trim(TextField(values, "version"));
    if (version.empty()) return true;
    bool valid = true;
    if (version != "*") {
      for (const char c : version) {
        if (c < '0' || c > '9') {
          valid = false;
          break;
        }
      }
    }
    if (!valid) {
      *error = T("版本须为 * 或一个数字修订号",
                 "Version must be \"*\" or a numeric revision");
      return false;
    }
    (*headers)["If-Match"] = version;
    return true;
  }

  bool Decode(const std::string& response, json* parsed,
              std::string* error) const {
    const json value = json::parse(response, nullptr, false);
    if (value.is_discarded()) {
      *error = T("服务端返回了无效的 JSON",
                 "The server returned invalid JSON");
      return false;
    }
    if (value.is_object() && value.contains("error")) {
      const json& error_value = value.at("error");
      std::string message;
      if (error_value.is_object()) {
        message = TextField(error_value, "message");
        if (message.empty()) message = TextField(error_value, "code");
        if (TextField(error_value, "code") == "precondition_failed" &&
            error_value.contains("current_version") &&
            error_value.at("current_version").is_number()) {
          message += T("（当前版本 ", " (current version ");
          message += error_value.at("current_version").dump();
          message += T("，请重新读取后再写）",
                       "; read the item again before writing)");
        }
      } else if (error_value.is_string()) {
        message = error_value.get<std::string>();
      }
      *error = message.empty() ? T("请求失败", "Request failed") : message;
      return false;
    }
    if (!value.is_object()) {
      *error = T("服务端返回了无法识别的数据",
                 "The server returned an unexpected document");
      return false;
    }
    *parsed = value;
    return true;
  }

  std::string PicksCount(const json& body) const {
    const int max = body.value("max", 0);
    int count = 0;
    if (body.contains("picks") && body.at("picks").is_array()) {
      count = static_cast<int>(body.at("picks").size());
    }
    if (max > 0) {
      return std::to_string(count) + "/" + std::to_string(max);
    }
    return std::to_string(count);
  }

  std::string JoinPicks(const json& picks) const {
    std::string out;
    if (!picks.is_array()) return out;
    for (const auto& pick : picks) {
      if (!pick.is_string()) continue;
      if (!out.empty()) out += " → ";
      out += pick.get<std::string>();
    }
    return out;
  }

  std::string Fail(const std::string& message) const {
    return json{{"ok", false}, {"message", message}}.dump();
  }

  std::string Ok(const std::string& message) const {
    return json{{"ok", true}, {"message", message}, {"refresh", "news"}}
        .dump();
  }

  std::string lang_ = "zh-cn";
};

}  // namespace

SPARK_PLUGIN_EXPORT(NewsAdminPlugin)
