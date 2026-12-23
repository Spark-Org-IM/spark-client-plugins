#include <cstdio>
#include <string>

#include <nlohmann/json.hpp>

#include "home/notices_view.h"

namespace {

int Fail(const char* message) {
  std::fprintf(stderr, "notices test failed: %s\n", message);
  return 1;
}

const nlohmann::json kPayload = nlohmann::json::parse(R"({
  "notices": [
    {"id": 2, "title": "测试中", "body": "等等", "level": "success",
     "link": "", "target": "all"},
    {"id": 1, "title": "维护公告", "body": "今晚\n22:00 维护",
     "level": "warning", "link": "https://status.example.org/",
     "target": "user", "user": "jianyin",
     "startsAt": "2026-12-01 20:00:00", "endsAt": "2026-12-01 23:00:00"}
  ]})");

const nlohmann::json kCenter = nlohmann::json::parse(R"({
  "notices": [
    {"id": 7, "title": "广播", "body": "", "level": "info",
     "target": "all", "read": true, "createdAt": "2026-12-02 10:00:00"},
    {"id": 8, "title": "私信", "body": "你好", "level": "info",
     "target": "user", "read": false, "createdAt": "2026-12-02 11:00:00",
     "startsAt": "2026-12-02 00:00:00", "endsAt": "2026-12-03 00:00:00"}
  ],
  "unread": 3, "hasMore": true, "limit": 2, "offset": 0})");

}  // namespace

int main() {
  const nlohmann::json list =
      spark::home_ext::NoticesListView(kPayload, "zh-cn");
  if (list.value("type", "") != "list") return Fail("list type");
  if (list.value("title", "") != "公告") return Fail("list title");
  if (list.at("items").size() != 2) return Fail("list items");

  const auto& first = list.at("items").at(0);
  if (first.value("id", "") != "notice:2") return Fail("item id");
  if (first.value("badge", "") != "成功") return Fail("item badge");
  if (first.value("subtitle", "") != "等等") {
    return Fail("broadcast subtitle stays plain");
  }

  const auto& second = list.at("items").at(1);
  if (second.value("subtitle", "").rfind("个人 · ", 0) != 0) {
    return Fail("personal subtitle prefix");
  }
  if (second.value("subtitle", "").find('\n') != std::string::npos) {
    return Fail("subtitle must be one line");
  }
  if (second.value("url", "") != "https://status.example.org/") {
    return Fail("item url");
  }

  const nlohmann::json detail =
      spark::home_ext::NoticeDetailView(kPayload, "1", "zh-cn");
  if (detail.value("type", "") != "detail") return Fail("detail type");
  if (detail.value("title", "") != "维护公告") return Fail("detail title");
  if (detail.value("url", "") != "https://status.example.org/") {
    return Fail("detail url");
  }
  std::string text;
  for (const auto& block : detail.at("body")) {
    if (block.value("kind", "") == "text") {
      text += block.value("text", "");
    }
  }
  if (text.find("22:00") == std::string::npos) return Fail("detail body");
  bool level = false;
  bool audience = false;
  bool window = false;
  for (const auto& entry : detail.at("meta")) {
    if (entry.value("label", "") == "等级" &&
        entry.value("value", "") == "警告") {
      level = true;
    }
    if (entry.value("label", "") == "受众" &&
        entry.value("value", "") == "个人") {
      audience = true;
    }
    if (entry.value("label", "") == "生效时间" &&
        entry.value("value", "") == "2026-12-01 20:00:00") {
      window = true;
    }
  }
  if (!level) return Fail("detail level meta");
  if (!audience) return Fail("detail audience meta");
  if (!window) return Fail("detail start meta");

  // A notice without a body still renders one explanatory block.
  const nlohmann::json empty = nlohmann::json::parse(
      R"({"notices":[{"id":3,"title":"空","body":"","level":"info"}]})");
  const nlohmann::json empty_detail =
      spark::home_ext::NoticeDetailView(empty, "3", "zh-cn");
  if (empty_detail.at("body").size() != 1) return Fail("empty body block");
  if (empty_detail.at("body").at(0).value("text", "").find("没有正文") ==
      std::string::npos) {
    return Fail("empty body text");
  }
  // The list falls back to the posting time when the body is empty.
  const nlohmann::json dated = nlohmann::json::parse(
      R"({"notices":[{"id":4,"title":"时间","body":"",
                      "createdAt":"2026-12-01 13:40:45"}]})");
  if (spark::home_ext::NoticesListView(dated, "zh-cn")
          .at("items").at(0).value("subtitle", "") != "2026-12-01 13:40:45") {
    return Fail("subtitle date fallback");
  }

  if (spark::home_ext::NoticeDetailView(kPayload, "9", "zh-cn")
          .value("type", "") != "error") {
    return Fail("missing notice");
  }

  if (spark::home_ext::ErrorView("boom").value("type", "") != "error") {
    return Fail("error view");
  }

  const nlohmann::json english =
      spark::home_ext::NoticesListView(kPayload, "en-us");
  if (english.value("title", "") != "Announcements") {
    return Fail("en-us title");
  }

  // Notification centre: broadcast/targeted rows, state labels, page meta
  // and the one-click mark-all form.
  const nlohmann::json kCenterStates = nlohmann::json::parse(R"({
    "notices": [
      {"id": 10, "title": "群组提醒", "body": "组内活动", "level": "info",
       "target": "group", "read": false, "done": false,
       "snoozedUntil": null, "createdAt": "2026-12-03 10:00:00"},
      {"id": 9, "title": "已完成事项", "body": "已处理", "level": "info",
       "target": "mixed", "read": true, "done": true,
       "snoozedUntil": null, "createdAt": "2026-12-03 09:00:00"},
      {"id": 8, "title": "推迟事项", "body": "稍后", "level": "info",
       "target": "user", "read": false, "done": false,
       "snoozedUntil": "2026-12-04 08:00:00",
       "createdAt": "2026-12-03 08:00:00"}
    ],
    "unread": 3, "hasMore": true, "limit": 50, "offset": 0})");
  const nlohmann::json center =
      spark::home_ext::NoticesCenterView(kCenterStates, "zh-cn");
  if (center.value("type", "") != "list") return Fail("center type");
  if (center.value("title", "") != "个人通知（3 条未读）") {
    return Fail("center unread title");
  }
  if (center.at("items").size() != 3) return Fail("center items");
  if (center.value("next", "") != "50") return Fail("center next");
  if (!center.contains("form") ||
      center.at("form").value("action", "") != "read-all") {
    return Fail("center read-all form");
  }

  const auto& group = center.at("items").at(0);
  if (group.value("subtitle", "").rfind("群组 · ", 0) != 0) {
    return Fail("center group prefix");
  }
  if (group.value("badge", "") != "未读") return Fail("center unread badge");

  const auto& done = center.at("items").at(1);
  if (done.value("subtitle", "").rfind("用户与群组 · ", 0) != 0) {
    return Fail("center mixed prefix");
  }
  if (done.value("badge", "") != "已完成") return Fail("center done badge");

  const auto& snoozed = center.at("items").at(2);
  if (snoozed.value("badge", "").rfind("推迟至 ", 0) != 0) {
    return Fail("center snooze badge");
  }

  const nlohmann::json personal_detail =
      spark::home_ext::NoticeCenterDetailView(kCenter, "8", "zh-cn");
  if (personal_detail.value("type", "") != "detail") {
    return Fail("center detail type");
  }
  if (!personal_detail.contains("form") ||
      personal_detail.at("form").value("action", "") != "notice-action" ||
      personal_detail.at("form").value("id", "") != "8") {
    return Fail("center action form");
  }
  bool has_action_select = false;
  bool has_until = false;
  for (const auto& field : personal_detail.at("form").at("fields")) {
    if (field.value("key", "") == "action" &&
        field.value("type", "") == "select") {
      has_action_select = true;
      bool has_snooze = false;
      bool has_delete = false;
      bool has_restore = false;
      for (const auto& option : field.at("options")) {
        const std::string value = option.value("value", "");
        if (value == "snooze-1d") has_snooze = true;
        if (value == "delete") has_delete = true;
        if (value == "restore") has_restore = true;
      }
      if (!has_snooze || !has_delete || !has_restore) {
        return Fail("center action options");
      }
    }
    if (field.value("key", "") == "until") has_until = true;
  }
  if (!has_action_select) return Fail("center action select");
  if (!has_until) return Fail("center until field");
  bool type_personal = false;
  bool state_unread = false;
  bool state_snoozed = false;
  for (const auto& entry : personal_detail.at("meta")) {
    if (entry.value("label", "") == "类型" &&
        entry.value("value", "") == "个人") {
      type_personal = true;
    }
    if (entry.value("label", "") == "状态" &&
        entry.value("value", "") == "未读") {
      state_unread = true;
    }
    if (entry.value("label", "") == "状态" &&
        entry.value("value", "").rfind("推迟至 ", 0) == 0) {
      state_snoozed = true;
    }
  }
  if (!type_personal) return Fail("center detail type meta");
  if (!state_unread) return Fail("center detail read meta");

  const nlohmann::json broadcast_detail =
      spark::home_ext::NoticeCenterDetailView(kCenter, "7", "zh-cn");
  if (!broadcast_detail.contains("form") ||
      broadcast_detail.at("form").value("action", "") != "notice-action") {
    return Fail("center broadcast detail actions");
  }
  const nlohmann::json done_detail =
      spark::home_ext::NoticeCenterDetailView(kCenterStates, "9", "zh-cn");
  if (!done_detail.contains("form") ||
      done_detail.at("form").at("fields").at(0).value("initial", "") !=
          "restore") {
    return Fail("done row defaults to restore");
  }
  (void)state_snoozed;

  const nlohmann::json no_unread =
      nlohmann::json::parse(R"({"notices":[],"unread":0,"hasMore":false})");
  const nlohmann::json empty_center =
      spark::home_ext::NoticesCenterView(no_unread, "zh-cn");
  if (empty_center.value("title", "") != "个人通知") {
    return Fail("center zero-unread title");
  }
  if (empty_center.contains("form")) return Fail("no form without unread");

  const nlohmann::json login = spark::home_ext::LoginRequiredView("zh-cn");
  if (login.value("type", "") != "text") return Fail("login view type");
  if (login.value("text", "").find("登录") == std::string::npos) {
    return Fail("login view hint");
  }
  if (spark::home_ext::LoginRequiredView("en-us")
          .value("text", "").find("Sign in") == std::string::npos) {
    return Fail("login view en");
  }

  std::printf("notices view tests passed\n");
  return 0;
}
