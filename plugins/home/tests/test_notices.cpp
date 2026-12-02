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

}  // namespace

int main() {
  const nlohmann::json list =
      spark::home_ext::NoticesListView(kPayload, "zh-cn");
  if (list.value("type", "") != "list") return Fail("list type");
  if (list.value("title", "") != "通知") return Fail("list title");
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
  if (english.value("title", "") != "Notices") return Fail("en-us title");
  std::printf("notices view tests passed\n");
  return 0;
}
