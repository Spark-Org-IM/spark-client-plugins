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
constexpr int kAlertPageSize = 20;
// Guard the notification-centre scans against a server that claims hasMore
// forever or ignores the offset cursor.
constexpr int kMaxAlertScanPages = 100;
// Item ids on the alerts page are namespaced so they cannot be mistaken for
// a Flarum discussion id.
constexpr char kAlertPrefix[] = "alert:";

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

nlohmann::json NewMessageForm(const std::string& lang) {
  return {
      {"action", "message"},
      {"title", Tr("发起私信", "New private message", lang)},
      {"fields",
       nlohmann::json::array({
           {{"key", "recipient"},
            {"label", Tr("收件人用户名", "Recipient username", lang)},
            {"type", "text"},
            {"required", true}},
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

std::string LevelLabel(const std::string& level, const std::string& lang) {
  if (level == "success") return Tr("成功", "Success", lang);
  if (level == "warn") return Tr("警告", "Warning", lang);
  if (level == "danger") return Tr("严重", "Critical", lang);
  if (level == "info") return Tr("信息", "Info", lang);
  return level;
}

// Collapses the multi-line notice body into one list subtitle. The bridge puts
// "discussion / reporter / reason / excerpt / link" on separate lines.
std::string NoticeExcerpt(const std::string& body) {
  std::string out;
  for (const std::string& line : SplitLines(body)) {
    const std::string part = Trim(line);
    if (part.empty()) continue;
    if (!out.empty()) out += " · ";
    out += part;
  }
  return out;
}

nlohmann::json AlertItem(const ForumNotice& notice, const std::string& lang) {
  const std::string date = FormatForumDate(notice.createdAt);
  std::string subtitle = NoticeExcerpt(notice.body);
  if (!date.empty()) {
    if (!subtitle.empty()) subtitle = date + " · " + subtitle;
    else subtitle = date;
  }
  nlohmann::json item = {
      {"id", std::string(kAlertPrefix) + notice.id},
      {"title", notice.title.empty()
                    ? Tr("论坛通知", "Forum alert", lang)
                    : notice.title},
      {"subtitle", subtitle},
  };
  if (!notice.read) item["badge"] = Tr("未读", "unread", lang);
  if (!notice.link.empty()) item["url"] = notice.link;
  return item;
}

int AdvanceAlertOffset(const ForumNoticePage& page, int current_offset) {
  const int step = page.limit > 0 ? page.limit : kAlertPageSize;
  const int base = std::max(page.offset, current_offset);
  return base + step;
}

// The centre also carries ordinary site announcements; this page is only about
// rows imported by the Flarum bridge.
bool HasForumFlags(const ForumNoticePage& page) {
  for (const auto& notice : page.items) {
    if (notice.event == "forum.flag") return true;
  }
  return false;
}

nlohmann::json AlertListView(const ForumNoticePage& page,
                             const std::string& lang) {
  nlohmann::json items = nlohmann::json::array();
  for (const auto& notice : page.items) {
    if (notice.event != "forum.flag") continue;
    items.push_back(AlertItem(notice, lang));
  }
  const int step = page.limit > 0 ? page.limit : kAlertPageSize;
  return {
      {"type", "list"},
      {"title", Tr("论坛通知", "Forum alerts", lang)},
      {"items", items},
      {"next", page.hasMore ? std::to_string(page.offset + step)
                            : std::string{}},
  };
}

nlohmann::json AlertDetailView(const ForumNotice& notice,
                               const std::string& lang) {
  nlohmann::json meta = nlohmann::json::array();
  meta.push_back(
      {{"label", Tr("等级", "Level", lang)},
       {"value", LevelLabel(notice.level, lang)}});
  const std::string date = FormatForumDate(notice.createdAt);
  if (!date.empty()) {
    meta.push_back(
        {{"label", Tr("时间", "Time", lang)}, {"value", date}});
  }
  meta.push_back({{"label", Tr("状态", "Status", lang)},
                  {"value", notice.read ? Tr("已读", "read", lang)
                                        : Tr("未读", "unread", lang)}});

  std::string body = Trim(notice.body);
  if (body.empty()) body = Tr("(无内容)", "(no content)", lang);
  const nlohmann::json text_block = {{"kind", "text"}, {"text", body}};
  nlohmann::json view = {
      {"type", "detail"},
      {"item", std::string(kAlertPrefix) + notice.id},
      {"title", notice.title.empty()
                    ? Tr("论坛通知", "Forum alert", lang)
                    : notice.title},
      {"meta", meta},
      {"body", nlohmann::json::array({text_block})},
  };
  if (!notice.link.empty()) view["url"] = notice.link;
  return view;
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

// A post counts as liked when Flarum 2 says so or when the likes relation
// lists the viewer (Flarum 1.x).
bool PostLiked(const ForumPost& post, const std::string& viewer) {
  if (post.isLiked) return true;
  if (viewer.empty()) return false;
  return std::find(post.likedUserIds.begin(), post.likedUserIds.end(),
                   viewer) != post.likedUserIds.end();
}

std::string PostLabel(const ForumPost& post, const std::string& lang,
                      bool first) {
  std::string label = "#" + std::to_string(post.number);
  if (!post.author.empty()) label += " " + post.author;
  if (first) label += Tr("（楼主）", " (op)", lang);
  return label;
}

// One form covers reply + per-post actions. The frontends render `select`
// fields, so the action and target are picked rather than typed.
nlohmann::json PostOpsForm(const ForumThread& thread, const std::string& lang,
                           const std::string& viewer, bool can_post) {
  std::vector<const ForumPost*> posts;
  for (const auto& post : thread.posts) {
    if (post.contentType != "comment") continue;
    posts.push_back(&post);
  }
  if (posts.empty()) return nlohmann::json();

  // The action list belongs to the post selected by default (`posts.front()`,
  // also the default value of the `post` select below). Flarum exposes the
  // real per-post permissions and the viewer's like state; never advertise a
  // mutually exclusive pair at once.
  const ForumPost& current = *posts.front();
  const bool liked = PostLiked(current, viewer);

  nlohmann::json actions = nlohmann::json::array();
  if (can_post && thread.discussion.canReply) {
    actions.push_back(
        {{"value", "reply"}, {"label", Tr("回复主题", "Reply", lang)}});
  }
  actions.push_back({{"value", "profile"},
                     {"label", Tr("查看作者资料", "Author profile", lang)}});
  // Match Android's post menu: any signed-in viewer sees the single action
  // for the post's current like state, never both at once.
  if (can_post) {
    if (liked) {
      actions.push_back({{"value", "unlike"},
                         {"label", Tr("取消点赞", "Remove like", lang)}});
    } else {
      actions.push_back(
          {{"value", "like"}, {"label", Tr("点赞", "Like", lang)}});
    }
  }
  if (can_post && current.canEdit) {
    actions.push_back(
        {{"value", "edit"}, {"label", Tr("编辑帖子", "Edit post", lang)}});
  }
  if (can_post && current.canDelete) {
    actions.push_back(
        {{"value", "delete"}, {"label", Tr("删除帖子", "Delete post", lang)}});
  }
  if (can_post && current.canFlag) {
    actions.push_back(
        {{"value", "report"}, {"label", Tr("举报帖子", "Report post", lang)}});
  }

  nlohmann::json targets = nlohmann::json::array();
  for (const ForumPost* post : posts) {
    const bool first = post->number == 1 || post->id == thread.discussion.firstPostId;
    targets.push_back({{"value", post->id},
                       {"label", PostLabel(*post, lang, first)}});
  }

  nlohmann::json fields = nlohmann::json::array();
  fields.push_back({{"key", "action"},
                    {"label", Tr("操作", "Action", lang)},
                    {"type", "select"},
                    {"required", true},
                    {"initial", actions.front().value("value", "")},
                    {"options", actions}});
  fields.push_back({{"key", "post"},
                    {"label", Tr("帖子", "Post", lang)},
                    {"type", "select"},
                    {"required", true},
                    {"initial", targets.front().value("value", "")},
                    {"options", targets}});
  fields.push_back({{"key", "content"},
                    {"label", Tr("内容（回复 / 编辑时填写）",
                                 "Content (reply / edit)", lang)},
                    {"type", "multiline"},
                    {"initial", HtmlToMarkdown(current.contentHtml)}});
  fields.push_back({{"key", "reason"},
                    {"label", Tr("举报理由（可选）",
                                 "Report reason (optional)", lang)},
                    {"type", "text"}});
  fields.push_back({{"key", "confirm"},
                    {"label", Tr("确认删除（仅删除时勾选）",
                                 "Confirm deletion (delete only)", lang)},
                    {"type", "bool"},
                    {"initial", "false"}});

  return {
      {"action", "ops"},
      {"item", thread.discussion.id},
      {"title", Tr("帖子操作", "Post actions", lang)},
      {"fields", fields},
  };
}

nlohmann::json ProfileView(const ForumUserProfile& profile,
                           const std::string& lang,
                           const std::string& back_item,
                           const std::string& origin, bool can_post) {
  nlohmann::json meta = nlohmann::json::array();
  if (!profile.username.empty()) {
    meta.push_back(
        {{"label", Tr("用户名", "Username", lang)},
         {"value", "@" + profile.username}});
  }
  const std::string joined = FormatForumDate(profile.joinTime);
  if (!joined.empty()) {
    meta.push_back(
        {{"label", Tr("加入时间", "Joined", lang)}, {"value", joined}});
  }
  const std::string seen = FormatForumDate(profile.lastSeenAt);
  if (!seen.empty()) {
    meta.push_back(
        {{"label", Tr("最近在线", "Last seen", lang)}, {"value", seen}});
  }
  meta.push_back({{"label", Tr("主题数", "Topics", lang)},
                  {"value", std::to_string(profile.discussionCount)}});
  meta.push_back({{"label", Tr("回复数", "Replies", lang)},
                  {"value", std::to_string(profile.commentCount)}});
  std::string groups;
  for (const auto& group : profile.groups) {
    if (group.name.empty()) continue;
    if (!groups.empty()) groups += ", ";
    groups += group.name;
  }
  if (!groups.empty()) {
    meta.push_back(
        {{"label", Tr("用户组", "Groups", lang)}, {"value", groups}});
  }

  std::string body = StripHtml(profile.bioHtml);
  if (body.empty()) body = Tr("（暂无简介）", "(no bio)", lang);
  const nlohmann::json text_block = {{"kind", "text"}, {"text", body}};
  nlohmann::json view = {
      {"type", "detail"},
      {"item", profile.id},
      {"back_item", back_item},
      {"title", profile.displayName.empty() ? profile.username
                                            : profile.displayName},
      {"meta", meta},
      {"body", nlohmann::json::array({text_block})},
  };
  if (!origin.empty() && !profile.username.empty()) {
    view["url"] = origin + "/u/" + profile.username;
  }
  if (can_post && !profile.id.empty()) {
    view["form"] = {
        {"action", "message_user"},
        {"item", profile.id},
        {"title", Tr("发私信", "Send a private message", lang)},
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
  return view;
}

nlohmann::json DetailView(const ForumThread& thread, const std::string& lang,
                          int width, bool can_post,
                          const std::string& viewer = {},
                          const std::string& origin = {}) {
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
  const nlohmann::json ops = PostOpsForm(thread, lang, viewer, can_post);
  if (ops.is_object() && !ops.empty()) view["form"] = ops;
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
           R"("icon":"mail","order":21},)"
           R"({"id":"alerts",)"
           R"("title":{"zh-cn":"论坛通知","en-us":"Forum alerts"},)"
           R"("icon":"notifications","order":22}])";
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
      if (item.rfind(kAlertPrefix, 0) == 0) {
        return AlertDetail(item.substr(sizeof(kAlertPrefix) - 1));
      }
      // A discussion was opened; render the thread with its replies.
      auto thread = client_.Discussion(item);
      if (!thread.ok) return ErrorView(Describe(thread.error)).dump();
      return DetailView(thread.value, lang_, Width(query), CanPost(),
                        ViewerId(), client_.Origin())
          .dump();
    }

    const std::string page_id =
        query.value("page", std::string{"forum"});
    if (page_id == "alerts") return Alerts(query);

    // fof/byobu private discussions are the same resource as public topics,
    // but only recipients may list them. Without a forum session the request
    // would silently behave like the public list, so say what is missing.
    const bool messages = page_id == "messages";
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
    nlohmann::json view =
        ListView(listing.value, lang_, CanPost(), title, !messages);
    if (messages && CanPost()) view["form"] = NewMessageForm(lang_);
    return view.dump();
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
    if (action == "ops") {
      return Ops(document.value("item", std::string{}), values);
    }
    if (action == "message_user") {
      return SendPrivateMessage(document.value("item", std::string{}),
                                values);
    }
    if (action == "message") {
      return NewMessage(values);
    }
    return Rejected(Tr("未知的表单动作: ", "unknown form action: ", lang_) +
                    action);
  }

 private:
  // Alert pages read the main site's notification centre through the host's
  // "api" service. Only rows imported by the Flarum bridge are shown here;
  // ordinary site announcements stay in the home extension's notices page.
  std::string Alerts(const nlohmann::json& query) const {
    int offset = 0;
    const std::string next = query.value("next", std::string{});
    if (!next.empty()) {
      try {
        offset = std::stoi(next);
      } catch (const std::exception&) {
        offset = 0;
      }
    }
    auto page = FetchNoticeCenter(host(), kAlertPageSize, offset);
    if (!page.ok) return AlertError(page.error).dump();

    // An anonymous visitor gets the main site's public broadcasts only, so the
    // bridge rows are invisible and the list would look like "no alerts".
    // Ask /me.json before falling through to an empty page. Signed-in users
    // walk pages until a forum flag appears or the server says hasMore=false;
    // ordinary announcements may fill several pages.
    if (!HasForumFlags(page.value)) {
      if (!MainSiteSignedIn(host())) {
        return ErrorView(
                   Tr("论坛通知需要登录 Spark ORG 主站账号",
                      "Forum alerts need a signed-in Spark ORG account", lang_))
            .dump();
      }
      int scanned = 1;
      while (!HasForumFlags(page.value) && page.value.hasMore &&
             scanned < kMaxAlertScanPages) {
        const int next_offset = AdvanceAlertOffset(page.value, offset);
        if (next_offset <= offset) break;
        offset = next_offset;
        auto next_page = FetchNoticeCenter(host(), kAlertPageSize, offset);
        if (!next_page.ok) return AlertError(next_page.error).dump();
        page = std::move(next_page);
        ++scanned;
      }
    }
    return AlertListView(page.value, lang_).dump();
  }

  std::string AlertDetail(const std::string& id) const {
    if (id.empty()) {
      return ErrorView(Tr("缺少通知编号", "no alert id", lang_)).dump();
    }
    // The centre has no per-id endpoint. The requested limit must stay within
    // what the main site accepts (<= 100), so keep paging until the row is
    // found or hasMore=false, with a hard scan cap against broken cursors.
    int offset = 0;
    for (int scanned = 0; scanned < kMaxAlertScanPages; ++scanned) {
      auto page = FetchNoticeCenter(host(), kAlertPageSize, offset);
      if (!page.ok) return AlertError(page.error).dump();
      for (const auto& notice : page.value.items) {
        if (notice.id == id && notice.event == "forum.flag") {
          return AlertDetailView(notice, lang_).dump();
        }
      }
      if (!page.value.hasMore) break;
      const int next_offset = AdvanceAlertOffset(page.value, offset);
      if (next_offset <= offset) break;
      offset = next_offset;
    }
    return ErrorView(Tr("通知不存在或已过期",
                        "This alert no longer exists", lang_))
        .dump();
  }

  nlohmann::json AlertError(const ForumError& error) const {
    if (error.code == "unauthenticated") {
      return ErrorView(
          Tr("论坛通知需要登录 Spark ORG 主站账号",
             "Forum alerts need a signed-in Spark ORG account", lang_));
    }
    return ErrorView(Describe(error));
  }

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

  // Flarum 1.x only lists liker ids, so likes need the signed-in user id.
  // Older hosts may return no user object; an empty id simply means "not
  // liked", which is the same answer an anonymous visitor gets.
  std::string ViewerId() const {
    const nlohmann::json status =
        nlohmann::json::parse(host().AuthStatus(), nullptr, false);
    if (!status.is_object() || !status.contains("user") ||
        !status.at("user").is_object()) {
      return {};
    }
    return status.at("user").value("id", std::string{});
  }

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

  std::string Ops(const std::string& discussionId,
                  const nlohmann::json& values) const {
    if (discussionId.empty()) {
      return Rejected(Tr("缺少帖子编号", "no discussion id", lang_));
    }
    const std::string action = values.value("action", std::string{});
    const std::string postId = values.value("post", std::string{});
    const std::string content = values.value("content", std::string{});
    const std::string reason = Trim(values.value("reason", std::string{}));

    auto thread = client_.Discussion(discussionId);
    if (!thread.ok) return Rejected(Describe(thread.error));

    const ForumPost* post = nullptr;
    for (const auto& candidate : thread.value.posts) {
      if (candidate.id == postId) {
        post = &candidate;
        break;
      }
    }

    std::string message;
    if (action == "profile") {
      if (post == nullptr || post->authorId.empty()) {
        return Rejected(Tr("这个帖子没有可用的作者资料",
                           "This post has no author profile", lang_));
      }
      auto profile = client_.Profile(post->authorId);
      if (!profile.ok) return Rejected(Describe(profile.error));
      return Accepted(std::string{}, ProfileView(profile.value, lang_,
                                                 discussionId,
                                                 client_.Origin(), CanPost()));
    }

    if (action == "reply") {
      if (content.empty()) {
        return Rejected(
            Tr("回复内容不能为空", "The reply must not be empty", lang_));
      }
      auto posted = client_.Reply(discussionId, content);
      if (!posted.ok) return Rejected(Describe(posted.error));
      message = Tr("已回复", "Replied", lang_);
    } else if (action == "edit") {
      if (post == nullptr) {
        return Rejected(Tr("请选择要编辑的帖子", "Pick a post to edit", lang_));
      }
      if (Trim(content).empty()) {
        // Never overwrite an existing post with an empty body when a host
        // failed to apply the prefilled initial content and the user simply
        // submitted the form.
        return Rejected(
            Tr("帖子内容不能为空，原内容保持不变",
               "The post must not be empty; the original was kept", lang_));
      }
      auto edited = client_.UpdatePost(postId, content);
      if (!edited.ok) return Rejected(Describe(edited.error));
      message = Tr("已保存", "Saved", lang_);
    } else if (action == "delete") {
      if (post == nullptr) {
        return Rejected(
            Tr("请选择要删除的帖子", "Pick a post to delete", lang_));
      }
      if (values.value("confirm", std::string{}) != "true") {
        return Rejected(
            Tr("请勾选“确认删除”后再提交",
               "Tick the confirmation box before deleting", lang_));
      }
      auto deleted = client_.DeletePost(postId);
      if (!deleted.ok) return Rejected(Describe(deleted.error));
      message = Tr("已删除", "Deleted", lang_);
    } else if (action == "like" || action == "unlike") {
      if (post == nullptr) {
        return Rejected(Tr("请选择帖子", "Pick a post", lang_));
      }
      const bool liked = action == "like";
      auto updated = client_.SetPostLiked(postId, liked);
      if (!updated.ok) return Rejected(Describe(updated.error));
      message = liked ? Tr("已点赞", "Liked", lang_)
                      : Tr("已取消点赞", "Like removed", lang_);
    } else if (action == "report") {
      if (post == nullptr) {
        return Rejected(Tr("请选择要举报的帖子", "Pick a post to report", lang_));
      }
      const std::string effective =
          reason.empty()
              ? Tr("来自 Spark 桌面客户端的举报",
                   "Reported from the Spark desktop client", lang_)
              : reason;
      auto reported = client_.ReportPost(postId, effective);
      if (!reported.ok) return Rejected(Describe(reported.error));
      message = Tr("已举报", "Reported", lang_);
    } else if (action == "unreport") {
      if (post == nullptr) {
        return Rejected(
            Tr("请选择要撤销举报的帖子", "Pick a post", lang_));
      }
      auto withdrawn = client_.UnreportPost(postId);
      if (!withdrawn.ok) return Rejected(Describe(withdrawn.error));
      message = Tr("已撤销举报", "Report withdrawn", lang_);
    } else {
      return Rejected(Tr("未知的帖子操作: ", "unknown post action: ", lang_) +
                      action);
    }

    auto refreshed = client_.Discussion(discussionId);
    if (!refreshed.ok) {
      // Deleting the first post removes the whole discussion on Flarum.
      if (action == "delete") {
        auto page = client_.Discussions(PageSize());
        if (page.ok) {
          return Accepted(message,
                          ListView(page.value, lang_, CanPost(),
                                   Tr("论坛", "Forum", lang_), true));
        }
      }
      return Rejected(
          message + Tr("，但刷新失败: ", ", but refreshing failed: ", lang_) +
          Describe(refreshed.error));
    }
    return Accepted(message,
                    DetailView(refreshed.value, lang_, kDefaultWidth,
                               CanPost(), ViewerId(), client_.Origin()));
  }

  // Creates a Byobu private discussion with one recipient. The recipient is
  // a resolved user id, so both the username search and a profile's "send a
  // message" form share this path.
  std::string SendPrivateMessage(const std::string& recipientId,
                                 const nlohmann::json& values) const {
    const std::string title = values.value("title", std::string{});
    const std::string content = values.value("content", std::string{});
    if (title.empty() || content.empty()) {
      return Rejected(
          Tr("标题和内容都不能为空", "Title and content are required", lang_));
    }
    if (!CanPost()) {
      return Rejected(
          Tr("请先登录论坛", "Sign in to the forum first", lang_));
    }
    if (recipientId.empty()) {
      return Rejected(
          Tr("缺少收件人", "The recipient is missing", lang_));
    }

    auto created = client_.CreatePrivateDiscussion(title, content,
                                                   {recipientId});
    if (!created.ok) return Rejected(Describe(created.error));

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
        return Accepted(Tr("已发送", "Sent", lang_),
                        DetailView(thread.value, lang_, kDefaultWidth, true,
                                   ViewerId(), client_.Origin()));
      }
    }
    auto page = client_.PrivateDiscussions(PageSize());
    if (!page.ok) {
      return Accepted(Tr("已发送", "Sent", lang_), nlohmann::json::object());
    }
    return Accepted(Tr("已发送", "Sent", lang_),
                    ListView(page.value, lang_, true,
                             Tr("私信", "Messages", lang_), false));
  }

  std::string NewMessage(const nlohmann::json& values) const {
    const std::string recipient = Trim(values.value("recipient", std::string{}));
    const std::string title = values.value("title", std::string{});
    const std::string content = values.value("content", std::string{});
    if (recipient.empty()) {
      return Rejected(
          Tr("请输入收件人用户名", "Enter the recipient username", lang_));
    }
    if (title.empty() || content.empty()) {
      return Rejected(
          Tr("标题和内容都不能为空", "Title and content are required", lang_));
    }
    if (!CanPost()) {
      return Rejected(
          Tr("请先登录论坛", "Sign in to the forum first", lang_));
    }

    auto results = client_.SearchUsers(recipient);
    if (!results.ok) return Rejected(Describe(results.error));
    const std::string wanted = ToLower(recipient);
    const ForumUser* found = nullptr;
    for (const auto& user : results.value) {
      if (ToLower(user.username) == wanted) {
        found = &user;
        break;
      }
    }
    // A fuzzy search result (even when it is the only row) is not enough to
    // send a private message: require an exact username match until the UI
    // can present an explicit recipient picker.
    if (found == nullptr || found->id.empty()) {
      return Rejected(Tr("找不到精确匹配的用户: ", "No exact username match: ",
                         lang_) +
                      recipient);
    }

    return SendPrivateMessage(found->id, values);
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
                    DetailView(thread.value, lang_, kDefaultWidth, true,
                               ViewerId(), client_.Origin()));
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
                        DetailView(thread.value, lang_, kDefaultWidth, true,
                                   ViewerId(), client_.Origin()));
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
