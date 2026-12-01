#include "notices/view.h"

#include <string>

#include "common/text.h"

namespace spark::notices_ext {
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

// Notices may contain newlines; list rows are one line, so collapse runs of
// whitespace and cap the length.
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

}  // namespace

nlohmann::json ErrorView(const std::string& message) {
  return {{"type", "error"}, {"message", message}};
}

nlohmann::json ListView(const nlohmann::json& payload,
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
      {"title", Tr("通知", "Notices", lang)},
      {"items", std::move(items)},
  };
}

nlohmann::json DetailView(const nlohmann::json& payload, const std::string& id,
                          const std::string& lang) {
  const nlohmann::json* notice = FindNotice(payload, id);
  if (notice == nullptr) {
    return ErrorView(Tr("这条通知已经不存在了", "This notice no longer exists",
                       lang));
  }
  nlohmann::json meta = nlohmann::json::array();
  const std::string level = LevelLabel(Text(*notice, "level"), lang);
  if (!level.empty()) {
    meta.push_back({{"label", Tr("等级", "Level", lang)}, {"value", level}});
  }
  const std::string created = Text(*notice, "createdAt");
  if (!created.empty()) {
    meta.push_back({{"label", Tr("发布时间", "Posted", lang)},
                    {"value", created}});
  }
  if (!notice->value("active", true)) {
    meta.push_back({{"label", Tr("状态", "Status", lang)},
                    {"value", Tr("已下线", "Inactive", lang)}});
  }

  nlohmann::json body = nlohmann::json::array();
  const std::string text = plugin_common::Trim(Text(*notice, "body"));
  if (!text.empty()) {
    body.push_back({{"kind", "text"}, {"text", text}});
  } else {
    body.push_back({{"kind", "text"},
                    {"text", Tr("这条通知没有正文。", "This notice has no body.",
                                lang)}});
  }

  const std::string title = Text(*notice, "title");
  nlohmann::json view = {
      {"type", "detail"},
      {"item", "notice:" + id},
      {"title", title.empty() ? Tr("通知", "Notice", lang) : title},
      {"meta", std::move(meta)},
      {"body", std::move(body)},
  };
  const std::string link = Text(*notice, "link");
  if (!link.empty()) view["url"] = link;
  return view;
}

}  // namespace spark::notices_ext
