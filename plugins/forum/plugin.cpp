// The forum extension: a Flarum reader contributed to every frontend as an
// extension page instead of being compiled into spark_core.
//
// The extension never sees the forum token. Requests go through
// Host::Request("forum", ...), so the host keeps the credentials and the
// extension only shapes paths and JSON:API bodies.

#include "plugin/sdk.h"

#include <algorithm>
#include <exception>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "forum/client.h"
#include "forum/models.h"
#include "forum/text.h"
#include "forum/view.h"

namespace spark::forum_ext {
namespace {

constexpr int kDefaultWidth = 80;
constexpr int kMinWidth = 40;
constexpr int kMaxWidth = 200;
constexpr int kPageSize = 20;

nlohmann::json ErrorView(const std::string& message) {
  return {{"type", "error"}, {"message", message}};
}

std::string Describe(const ForumError& error) {
  if (!error.message.empty()) return error.message;
  if (!error.code.empty()) return error.code;
  return "forum request failed";
}

// Renders a page label such as {"zh-cn":"论坛","en-us":"Forum"}. Falls back to
// the first string label so a frontend always has something to show.
std::string LocalizedLabel(const nlohmann::json& label,
                           const std::string& lang) {
  if (label.is_string()) return label.get<std::string>();
  if (!label.is_object() || label.empty()) return {};
  const std::string tag = ToLower(Trim(lang));
  const std::string base = tag.substr(0, tag.find('-'));
  for (const std::string& key : {tag, base}) {
    if (!key.empty() && label.contains(key) && label.at(key).is_string()) {
      return label.at(key).get<std::string>();
    }
  }
  for (const auto& [key, value] : label.items()) {
    (void)key;
    if (value.is_string()) return value.get<std::string>();
  }
  return {};
}

// "Jianyin Li · 3 条回复 · 2026-10-08 09:30"
std::string Subtitle(const ForumDiscussion& discussion,
                     const std::string& lang) {
  std::vector<std::string> parts;
  if (!discussion.author.empty()) {
    parts.push_back(Tr("作者 ", "by ", lang) + discussion.author);
  }
  if (discussion.commentCount == 1) {
    parts.push_back(Tr("1 条回复", "1 reply", lang));
  } else {
    parts.push_back(std::to_string(discussion.commentCount) +
                    Tr(" 条回复", " replies", lang));
  }
  if (discussion.privateDiscussion && discussion.participantCount > 0) {
    parts.push_back(std::to_string(discussion.participantCount) +
                    Tr(" 位参与者", " participants", lang));
  }
  const std::string date = FormatForumDate(
      discussion.lastPostedAt.empty() ? discussion.createdAt
                                      : discussion.lastPostedAt);
  if (!date.empty()) parts.push_back(date);

  std::string joined;
  for (const auto& part : parts) {
    if (!joined.empty()) joined += " · ";
    joined += part;
  }
  return joined;
}

nlohmann::json DiscussionItem(const ForumDiscussion& discussion,
                              const std::string& lang) {
  nlohmann::json item = {
      {"id", discussion.id},
      {"title", discussion.title.empty()
                    ? Tr("(无标题)", "(untitled)", lang)
                    : discussion.title},
      {"subtitle", Subtitle(discussion, lang)},
  };
  if (discussion.privateDiscussion) {
    item["badge"] = Tr("私信", "private", lang);
  } else if (discussion.sticky) {
    item["badge"] = Tr("置顶", "pinned", lang);
  } else if (discussion.locked) {
    item["badge"] = Tr("已锁定", "locked", lang);
  }
  if (!discussion.url.empty()) item["url"] = discussion.url;
  if (!discussion.tagNames.empty()) item["tags"] = discussion.tagNames;
  return item;
}

nlohmann::json ReplyForm(const std::string& discussionId,
                         const std::string& lang) {
  return {
      {"action", "reply"},
      {"item", discussionId},
      {"title", Tr("回复", "Reply", lang)},
      {"fields",
       nlohmann::json::array({
           {{"key", "content"},
            {"label", Tr("内容", "Content", lang)},
            {"type", "multiline"},
            {"required", true}},
       })},
  };
}

nlohmann::json CreateForm(const std::string& lang) {
  return {
      {"action", "create"},
      {"title", Tr("发新帖", "New topic", lang)},
      {"fields",
       nlohmann::json::array({
           {{"key", "title"},
            {"label", Tr("标题", "Title", lang)},
            {"type", "text"},
            {"required", true}},
           {{"key", "content"},
            {"label", Tr("内容", "Content", lang)},
            {"type", "multiline"},
            {"required", true}},
       })},
  };
}

nlohmann::json ListView(const ForumPage& page, const std::string& lang,
                        bool can_post, const std::string& title,
                        bool show_create) {
  nlohmann::json items = nlohmann::json::array();
  for (const auto& discussion : page.items) {
    items.push_back(DiscussionItem(discussion, lang));
  }
  nlohmann::json view = {
      {"type", "list"},
      {"title", title},
      {"items", items},
      // Opaque cursor for the next page, empty on the last page.
      {"next", page.next},
  };
  // Flarum rejects posts from anonymous visitors; hide the form instead of
  // showing one that can only fail. Private messages reuse this view but new
  // recipients cannot be picked here, so they get no create form.
  if (can_post && show_create) view["form"] = CreateForm(lang);
  return view;
}

nlohmann::json DetailView(const ForumThread& thread, const std::string& lang,
                          int width, bool can_post) {
  const ForumDiscussion& discussion = thread.discussion;
  nlohmann::json meta = nlohmann::json::array();
  if (!discussion.author.empty()) {
    meta.push_back({{"label", Tr("作者", "Author", lang)},
                    {"value", discussion.author}});
  }
  const std::string created = FormatForumDate(discussion.createdAt);
  if (!created.empty()) {
    meta.push_back(
        {{"label", Tr("发表于", "Posted", lang)}, {"value", created}});
  }
  meta.push_back({{"label", Tr("回复", "Replies", lang)},
                  {"value", std::to_string(discussion.commentCount)}});
  if (discussion.privateDiscussion) {
    meta.push_back({{"label", Tr("类型", "Type", lang)},
                    {"value", Tr("私信", "Private message", lang)}});
    if (discussion.participantCount > 0) {
      meta.push_back(
          {{"label", Tr("参与者", "Participants", lang)},
           {"value", std::to_string(discussion.participantCount)}});
    }
  }
  if (!discussion.url.empty()) {
    meta.push_back(
        {{"label", Tr("原文", "Source", lang)}, {"value", discussion.url}});
  }

  // The discussion body is rendered to terminal-width lines here and shipped
  // as one text block, so every frontend shows the same wrapping.
  std::string body;
  for (const auto& line :
       RenderForumThreadLines(thread, width, lang, /*include_title=*/false)) {
    body += line;
    body += '\n';
  }

  const nlohmann::json text_block = {{"kind", "text"},
                                     {"text", Trim(body)}};
  nlohmann::json view = {
      {"type", "detail"},
      {"item", discussion.id},
      {"title", discussion.title.empty()
                    ? Tr("(无标题)", "(untitled)", lang)
                    : discussion.title},
      {"meta", meta},
      {"body", nlohmann::json::array({text_block})},
  };
  if (can_post && (!discussion.privateDiscussion || discussion.canReply)) {
    view["form"] = ReplyForm(discussion.id, lang);
  }
  if (!thread.tags.empty()) {
    nlohmann::json tags = nlohmann::json::array();
    for (const auto& tag : thread.tags) {
      if (!tag.name.empty()) tags.push_back(tag.name);
    }
    if (!tags.empty()) view["tags"] = tags;
  }
  return view;
}

}  // namespace

class ForumExtension : public plugin::Plugin {
 public:
  explicit ForumExtension(const spark_host_api* api)
      : plugin::Plugin(api), client_(host()) {
    const nlohmann::json settings =
        nlohmann::json::parse(host().Settings(), nullptr, false);
    if (settings.is_object()) {
      lang_ = settings.value("language", std::string{});
      client_.SetOrigin(OriginFromUrl(settings.value("forum", std::string{})));
    }
    if (lang_.empty() || lang_ == "system") lang_ = "zh-cn";
  }

  std::string Id() const override { return "forum"; }
  std::string Name() const override { return "Forum"; }
  std::string Version() const override { return SPARK_PLUGIN_VERSION; }

  // The forum is a page, not a one-shot action, so the action menu stays
  // empty. ABI 1 hosts only ever call the action methods.
  std::string ActionsJson() const override { return "[]"; }
  std::string RunJson(const std::string& action,
                      const std::string& input) override {
    (void)action;
    (void)input;
    return R"({"ok":false,)"
           R"("message":"the forum extension only provides pages"})";
  }

  std::string PagesJson() const override {
    return R"([{"id":"forum",)"
           R"("title":{"zh-cn":"论坛","en-us":"Forum"},)"
           R"("icon":"forum","order":20},)"
           R"({"id":"messages",)"
           R"("title":{"zh-cn":"私信","en-us":"Messages"},)"
           R"("icon":"mail","order":21}])";
  }

  // The page is also offered as a top bar shortcut, so either frontend can
  // pin it next to its own entries.
  std::string TopbarJson() const override {
    return R"([{"id":"forum","title":{"zh-cn":"论坛","en-us":"Forum"},)"
           R"("icon":"forum","kind":"page","target":"forum","order":20}])";
  }

  std::string SettingsSchemaJson() const override {
    return R"({"fields":[{"key":"page_size",)"
           R"("label":{"zh-cn":"每页主题数","en-us":"Topics per page"},)"
           R"("help":{"zh-cn":"列表一页显示多少条主题（5–100）。",)"
           R"("en-us":"How many topics one page shows (5-100)."},)"
           R"("type":"number","default":"20"}]})";
  }

  // The forum reuses the server the client already has configured, so its
  // address comes from the user's settings and the host keeps the token.
  std::string ServerJson() const override {
    return R"({"kind":"host","service":"forum"})";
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
      // A discussion was opened; render the thread with its replies.
      auto thread = client_.Discussion(item);
      if (!thread.ok) return ErrorView(Describe(thread.error)).dump();
      return DetailView(thread.value, lang_, Width(query), CanPost()).dump();
    }

    // fof/byobu private discussions are the same resource as public topics,
    // but only recipients may list them. Without a forum session the request
    // would silently behave like the public list, so say what is missing.
    const bool messages =
        query.value("page", std::string{"forum"}) == "messages";
    if (messages && !Authenticated()) {
      return ErrorView(Tr("请先在「我的」页登录论坛，再查看私信",
                          "Sign in to the forum from the My page to read "
                          "messages",
                          lang_))
          .dump();
    }

    auto listing = messages
                       ? client_.PrivateDiscussions(
                             PageSize(), query.value("next", std::string{}))
                       : client_.Discussions(
                             PageSize(), query.value("next", std::string{}));
    if (!listing.ok) return ErrorView(Describe(listing.error)).dump();
    const std::string title =
        messages ? Tr("私信", "Messages", lang_) : Tr("论坛", "Forum", lang_);
    return ListView(listing.value, lang_, CanPost(), title, !messages).dump();
  }

  std::string SubmitJson(const std::string& form) const override {
    const nlohmann::json document = nlohmann::json::parse(form, nullptr, false);
    if (document.is_discarded() || !document.is_object()) {
      return Rejected(
          Tr("提交内容不是合法的 JSON", "Invalid form payload", lang_));
    }

    const nlohmann::json values =
        document.contains("values") && document.at("values").is_object()
            ? document.at("values")
            : nlohmann::json::object();
    const std::string action = document.value("action", std::string{});

    if (action == "reply") {
      return Reply(document.value("item", std::string{}),
                   values.value("content", std::string{}));
    }
    if (action == "create") {
      return Create(values.value("title", std::string{}),
                    values.value("content", std::string{}));
    }
    return Rejected(Tr("未知的表单动作: ", "unknown form action: ", lang_) +
                    action);
  }

 private:
  // Topics per page. Read from the host-owned settings once; the frontend
  // renders the schema from SettingsSchemaJson().
  int PageSize() const {
    if (page_size_ > 0) return page_size_;
    int size = kPageSize;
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
            size = kPageSize;
          }
        }
      }
    }
    page_size_ = std::clamp(size, 5, 100);
    return page_size_;
  }

  // Anonymous visitors may read but not post. An older host returns an empty
  // status string, in which case the previous behaviour is kept.
  bool Authenticated() const {
    const std::string raw = host().AuthStatus();
    if (raw.empty()) return true;
    const nlohmann::json status = nlohmann::json::parse(raw, nullptr, false);
    if (!status.is_object()) return true;
    return status.value("authenticated", true);
  }

  bool CanPost() const { return Authenticated(); }

  static int Width(const nlohmann::json& query) {
    int width = query.value("width", kDefaultWidth);
    return std::clamp(width, kMinWidth, kMaxWidth);
  }

  std::string Rejected(const std::string& message) const {
    nlohmann::json out = {{"ok", false}, {"message", message}};
    return out.dump();
  }

  std::string Accepted(const std::string& message,
                       const nlohmann::json& view) const {
    nlohmann::json out = {{"ok", true}, {"message", message}, {"view", view}};
    return out.dump();
  }

  std::string Reply(const std::string& discussionId,
                    const std::string& content) const {
    if (discussionId.empty()) {
      return Rejected(Tr("缺少帖子编号", "no discussion id", lang_));
    }
    if (content.empty()) {
      return Rejected(Tr("内容不能为空", "content must not be empty", lang_));
    }
    auto posted = client_.Reply(discussionId, content);
    if (!posted.ok) return Rejected(Describe(posted.error));

    // Reload the thread so the reply shows up in the returned view.
    auto thread = client_.Discussion(discussionId);
    if (!thread.ok) {
      return Rejected(Tr("回复已发布，但刷新失败: ",
                         "Posted, but reloading failed: ", lang_) +
                      Describe(thread.error));
    }
    return Accepted(Tr("已发布", "Posted", lang_),
                    DetailView(thread.value, lang_, kDefaultWidth, true));
  }

  std::string Create(const std::string& title,
                     const std::string& content) const {
    if (title.empty()) {
      return Rejected(Tr("标题不能为空", "title must not be empty", lang_));
    }
    if (content.empty()) {
      return Rejected(Tr("内容不能为空", "content must not be empty", lang_));
    }
    auto created = client_.CreateDiscussion(title, content, {});
    if (!created.ok) return Rejected(Describe(created.error));

    // Open the new discussion when the response carries its id; otherwise
    // fall back to the first page of the list.
    std::string id;
    if (created.value.is_object() && created.value.contains("data") &&
        created.value.at("data").is_object()) {
      const auto& data = created.value.at("data");
      if (data.contains("id")) {
        if (data.at("id").is_string()) {
          id = data.at("id").get<std::string>();
        } else if (data.at("id").is_number_integer()) {
          id = std::to_string(data.at("id").get<long long>());
        }
      }
    }
    if (!id.empty()) {
      auto thread = client_.Discussion(id);
      if (thread.ok) {
        return Accepted(Tr("已发布", "Posted", lang_),
                        DetailView(thread.value, lang_, kDefaultWidth, true));
      }
    }
    auto page = client_.Discussions(kPageSize);
    if (!page.ok) {
      return Accepted(Tr("已发布", "Posted", lang_), nlohmann::json::object());
    }
    return Accepted(Tr("已发布", "Posted", lang_),
                    ListView(page.value, lang_, true,
                             Tr("论坛", "Forum", lang_), true));
  }

  mutable ForumClient client_;
  std::string lang_ = "zh-cn";
  mutable int page_size_ = 0;
};

}  // namespace spark::forum_ext

SPARK_PLUGIN_EXPORT(spark::forum_ext::ForumExtension)
