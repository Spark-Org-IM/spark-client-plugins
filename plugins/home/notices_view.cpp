#include "home/notices_view.h"

#include <string>

#include "common/text.h"

namespace spark::home_ext {
namespace {

using plugin_common::Tr;

constexpr std::size_t kMaxSubtitle = 120;

std::string Text(const nlohmann::json& object, const char* key) {
  if (!object.is_object() || !object.contains(key)) return {};
  const nlohmann::json& value = object.at(key);
  return value.is_string() ? value.get<std::string>() : std::string{};
}

std::string IdOf(const nlohmann::json& notice) {
  if (!notice.is_object() || !notice.contains("id")) return {};
  const nlohmann::json& id = notice.at("id");
  if (id.is_number_integer()) return std::to_string(id.get<long long>());
  if (id.is_string()) return id.get<std::string>();
  return {};
}

std::string LevelLabel(const std::string& level, const std::string& lang) {
  if (level == "success") return Tr("成功", "Success", lang);
  if (level == "warning" || level == "warn") return Tr("警告", "Warning", lang);
  if (level == "error" || level == "danger") return Tr("错误", "Error", lang);
  if (level == "info") return Tr("提示", "Info", lang);
  return {};
}

// Broadcast notices are the default; only targeted ones need a marker.
std::string AudienceLabel(const nlohmann::json& notice,
                          const std::string& lang) {
  const std::string target = Text(notice, "target");
  if (target == "user") return Tr("个人", "Personal", lang);
  if (target == "group") return Tr("群组", "Group", lang);
  if (target == "mixed") return Tr("用户与群组", "Users and groups", lang);
  return {};
}

// The centre mixes broadcasts and targeted notices, so every row gets a type.
std::string TypeLabel(const nlohmann::json& notice, const std::string& lang) {
  const std::string target = Text(notice, "target");
  if (target == "user") return Tr("个人", "Personal", lang);
  if (target == "group") return Tr("群组", "Group", lang);
  if (target == "mixed") return Tr("用户与群组", "Users and groups", lang);
  return Tr("公告", "Announcement", lang);
}

std::string ReadLabel(bool read, const std::string& lang) {
  return read ? Tr("已读", "Read", lang) : Tr("未读", "Unread", lang);
}

std::string StatusLabel(const nlohmann::json& notice, const std::string& lang) {
  if (notice.is_object() && notice.value("done", false)) {
    return Tr("已完成", "Done", lang);
  }
  const std::string snoozed = Text(notice, "snoozedUntil");
  if (!snoozed.empty()) {
    return Tr("推迟至 ", "Snoozed until ", lang) +
           plugin_common::FormatDate(snoozed, "minute");
  }
  return ReadLabel(notice.is_object() && notice.value("read", false), lang);
}

std::string OneLine(const std::string& text) {
  std::string out;
  bool space = false;
  for (const char c : text) {
    if (c == '\n' || c == '\r' || c == '\t' || c == ' ') {
      space = !out.empty();
      continue;
    }
    if (space) {
      out.push_back(' ');
      space = false;
    }
    out.push_back(c);
  }
  if (plugin_common::DisplayWidth(out) > static_cast<int>(kMaxSubtitle)) {
    std::string clipped;
    std::size_t i = 0;
    while (i < out.size() && plugin_common::DisplayWidth(clipped) <
                                 static_cast<int>(kMaxSubtitle) - 1) {
      char32_t cp = 0;
      const std::size_t n = plugin_common::Utf8Decode(out, i, cp);
      if (n == 0) break;
      clipped.append(out, i, n);
      i += n;
    }
    out = clipped + "…";
  }
  return out;
}

const nlohmann::json* FindNotice(const nlohmann::json& payload,
                                 const std::string& id) {
  if (!payload.is_object() || !payload.contains("notices") ||
      !payload.at("notices").is_array()) {
    return nullptr;
  }
  for (const auto& notice : payload.at("notices")) {
    if (IdOf(notice) == id) return &notice;
  }
  return nullptr;
}

// Shared detail document for the banner and the centre. The centre adds the
// type/read state and, for unread personal rows, a one-click dismiss form.
nlohmann::json NoticeDetailFromRow(const nlohmann::json& notice,
                                   const std::string& id,
                                   const std::string& lang, bool center,
                                   bool can_dismiss) {
  nlohmann::json meta = nlohmann::json::array();
  const std::string level = LevelLabel(Text(notice, "level"), lang);
  if (!level.empty()) {
    meta.push_back({{"label", Tr("等级", "Level", lang)}, {"value", level}});
  }
  if (center) {
    meta.push_back(
        {{"label", Tr("类型", "Type", lang)}, {"value", TypeLabel(notice, lang)}});
  } else {
    const std::string audience = AudienceLabel(notice, lang);
    if (!audience.empty()) {
      meta.push_back(
          {{"label", Tr("受众", "Audience", lang)}, {"value", audience}});
    }
  }
  const std::string created = Text(notice, "createdAt");
  if (!created.empty()) {
    meta.push_back({{"label", Tr("发布时间", "Posted", lang)},
                    {"value", created}});
  }
  // Scheduling is optional; the public endpoint omits the fields when unset.
  const std::string starts = Text(notice, "startsAt");
  if (!starts.empty()) {
    meta.push_back({{"label", Tr("生效时间", "Starts", lang)},
                    {"value", starts}});
  }
  const std::string ends = Text(notice, "endsAt");
  if (!ends.empty()) {
    meta.push_back(
        {{"label", Tr("结束时间", "Ends", lang)}, {"value", ends}});
  }
  if (center) {
    meta.push_back(
        {{"label", Tr("状态", "Status", lang)},
         {"value", StatusLabel(notice, lang)}});
    const std::string snoozed = Text(notice, "snoozedUntil");
    if (!snoozed.empty()) {
      meta.push_back(
          {{"label", Tr("推迟到", "Snoozed until", lang)},
           {"value", plugin_common::FormatDate(snoozed, "minute")}});
    }
    if (notice.value("done", false)) {
      const std::string type = TypeLabel(notice, lang);
      meta.push_back(
          {{"label", Tr("完成状态", "Completion", lang)},
           {"value", Tr("已归档到「已完成」", "Archived as done", lang) + " · " + type}});
    }
  }
  if (!notice.value("active", true)) {
    meta.push_back({{"label", Tr("状态", "Status", lang)},
                    {"value", Tr("已下线", "Inactive", lang)}});
  }

  nlohmann::json body = nlohmann::json::array();
  const std::string text = plugin_common::Trim(Text(notice, "body"));
  if (!text.empty()) {
    body.push_back({{"kind", "text"}, {"text", text}});
  } else {
    body.push_back({{"kind", "text"},
                    {"text", Tr("这条通知没有正文。", "This notice has no body.",
                                lang)}});
  }

  const std::string title = Text(notice, "title");
  const std::string fallback_title =
      center ? Tr("通知", "Notice", lang) : Tr("公告", "Announcement", lang);
  nlohmann::json view = {
      {"type", "detail"},
      {"item", "notice:" + id},
      {"title", title.empty() ? fallback_title : title},
      {"meta", std::move(meta)},
      {"body", std::move(body)},
  };
  const std::string link = Text(notice, "link");
  if (!link.empty()) view["url"] = link;
  if (can_dismiss) {
    // No fields: the frontend submits the form in one action. The extra `id`
    // is carried through SubmitJson along with `values`.
    view["form"] = {{"action", "dismiss"},
                    {"title", Tr("标记已读", "Mark read", lang)},
                    {"id", id},
                    {"fields", nlohmann::json::array()}};
  }
  return view;
}

}  // namespace

nlohmann::json NoticesListView(const nlohmann::json& payload,
                               const std::string& lang) {
  nlohmann::json items = nlohmann::json::array();
  if (payload.is_object() && payload.contains("notices") &&
      payload.at("notices").is_array()) {
    for (const auto& notice : payload.at("notices")) {
      if (!notice.is_object()) continue;
      const std::string id = IdOf(notice);
      if (id.empty()) continue;
      const std::string title = Text(notice, "title");
      std::string subtitle = OneLine(Text(notice, "body"));
      if (subtitle.empty()) subtitle = OneLine(Text(notice, "createdAt"));
      const std::string audience = AudienceLabel(notice, lang);
      if (!audience.empty()) {
        subtitle = subtitle.empty() ? audience : audience + " · " + subtitle;
      }
      nlohmann::json item = {
          {"id", "notice:" + id},
          {"title", title.empty() ? Tr("（无标题）", "(untitled)", lang)
                                  : title},
          {"subtitle", std::move(subtitle)},
      };
      const std::string level = LevelLabel(Text(notice, "level"), lang);
      if (!level.empty()) item["badge"] = level;
      const std::string link = Text(notice, "link");
      if (!link.empty()) item["url"] = link;
      items.push_back(std::move(item));
    }
  }

  return {
      {"type", "list"},
      {"title", Tr("公告", "Announcements", lang)},
      {"items", std::move(items)},
  };
}

nlohmann::json NoticeDetailView(const nlohmann::json& payload,
                                const std::string& id,
                                const std::string& lang) {
  const nlohmann::json* notice = FindNotice(payload, id);
  if (notice == nullptr) {
    return ErrorView(Tr("这条通知已经不存在了", "This notice no longer exists",
                       lang));
  }
  return NoticeDetailFromRow(*notice, id, lang, false, false);
}

nlohmann::json NoticesCenterView(const nlohmann::json& payload,
                                 const std::string& lang) {
  int unread = 0;
  if (payload.is_object()) unread = payload.value("unread", 0);
  const bool has_more = payload.is_object() && payload.value("hasMore", false);

  nlohmann::json items = nlohmann::json::array();
  if (payload.is_object() && payload.contains("notices") &&
      payload.at("notices").is_array()) {
    for (const auto& notice : payload.at("notices")) {
      if (!notice.is_object()) continue;
      const std::string id = IdOf(notice);
      if (id.empty()) continue;
      const std::string title = Text(notice, "title");
      std::string subtitle = OneLine(Text(notice, "body"));
      if (subtitle.empty()) subtitle = OneLine(Text(notice, "createdAt"));
      const std::string type = TypeLabel(notice, lang);
      subtitle = subtitle.empty() ? type : type + " · " + subtitle;
      nlohmann::json item = {
          {"id", "notice:" + id},
          {"title", title.empty() ? Tr("（无标题）", "(untitled)", lang)
                                  : title},
          {"subtitle", std::move(subtitle)},
      };
      if (notice.value("done", false)) {
        item["badge"] = Tr("已完成", "Done", lang);
      } else if (!Text(notice, "snoozedUntil").empty()) {
        item["badge"] =
            Tr("推迟至 ", "Snoozed until ", lang) +
            plugin_common::FormatDate(Text(notice, "snoozedUntil"), "minute");
      } else if (!notice.value("read", false)) {
        item["badge"] = Tr("未读", "Unread", lang);
      }
      const std::string link = Text(notice, "link");
      if (!link.empty()) item["url"] = link;
      items.push_back(std::move(item));
    }
  }

  std::string title = Tr("个人通知", "My notices", lang);
  if (unread > 0) {
    title = Tr("个人通知（", "My notices (", lang) + std::to_string(unread) +
            Tr(" 条未读）", " unread)", lang);
  }

  nlohmann::json view = {
      {"type", "list"},
      {"title", std::move(title)},
      {"items", std::move(items)},
  };
  if (has_more) {
    const int limit = payload.value("limit", 50);
    const int offset = payload.value("offset", 0);
    view["next"] = std::to_string(offset + limit);
  }
  if (unread > 0) {
    view["form"] = {{"action", "read-all"},
                    {"title", Tr("全部已读", "Mark all read", lang)},
                    {"fields", nlohmann::json::array()}};
  }
  return view;
}

nlohmann::json NoticeCenterDetailView(const nlohmann::json& payload,
                                      const std::string& id,
                                      const std::string& lang) {
  const nlohmann::json* notice = FindNotice(payload, id);
  if (notice == nullptr) {
    return ErrorView(Tr("这条通知已经不存在了", "This notice no longer exists",
                       lang));
  }
  const bool done = notice->value("done", false);
  const std::string snoozed = Text(*notice, "snoozedUntil");
  const std::string default_action =
      (done || !snoozed.empty()) ? "restore"
                                 : (notice->value("read", false) ? "done" : "read");
  nlohmann::json options = nlohmann::json::array();
  auto add_option = [&options](const std::string& value,
                               const std::string& label) {
    options.push_back({{"value", value}, {"label", label}});
  };
  add_option("read", Tr("标为已读", "Mark read", lang));
  add_option("done", Tr("标为已完成", "Mark done", lang));
  add_option("snooze-1h", Tr("推迟 1 小时", "Snooze 1 hour", lang));
  add_option("snooze-3h", Tr("推迟 3 小时", "Snooze 3 hours", lang));
  add_option("snooze-1d", Tr("推迟 1 天", "Snooze 1 day", lang));
  add_option("snooze-3d", Tr("推迟 3 天", "Snooze 3 days", lang));
  add_option("snooze-custom", Tr("推迟到指定时间", "Snooze until a time", lang));
  add_option("delete", Tr("删除", "Delete", lang));
  add_option("restore", Tr("恢复为未读", "Restore to unread", lang));

  nlohmann::json fields = nlohmann::json::array();
  fields.push_back({{"key", "action"},
                    {"label", Tr("操作", "Action", lang)},
                    {"type", "select"},
                    {"required", true},
                    {"initial", default_action},
                    {"options", std::move(options)}});
  fields.push_back({{"key", "until"},
                    {"label", Tr("推迟到（YYYY-MM-DD HH:MM，仅“推迟到指定时间”需要）",
                                 "Snooze until (YYYY-MM-DD HH:MM, custom snooze only)",
                                 lang)},
                    {"type", "text"},
                    {"required", false},
                    {"initial", ""}});

  nlohmann::json detail = NoticeDetailFromRow(*notice, id, lang, true, false);
  detail["form"] = {{"action", "notice-action"},
                    {"title", Tr("管理这条通知", "Manage this notice", lang)},
                    {"id", id},
                    {"fields", std::move(fields)}};
  return detail;
}

nlohmann::json LoginRequiredView(const std::string& lang) {
  return {
      {"type", "text"},
      {"title", Tr("个人通知", "My notices", lang)},
      {"text",
       Tr("请先在“我的”页登录 Spark ORG 账号。个人通知需要登录后查看；公告仍可在“公告”页阅读。",
          "Sign in to Spark ORG from Me first. Personal notices need a "
          "signed-in account; announcements remain available on the "
          "Announcements page.",
          lang)},
  };
}

}  // namespace spark::home_ext
