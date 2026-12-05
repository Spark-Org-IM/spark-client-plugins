#include <cstdio>
#include <cstdlib>
#include <string>

#include <nlohmann/json.hpp>

#include "forum/models.h"
#include "forum/text.h"
#include "forum/view.h"

namespace {

int g_failures = 0;

void Check(bool condition, const char* expression, int line) {
  if (condition) return;
  std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
  ++g_failures;
}

#define CHECK(expr) Check((expr), #expr, __LINE__)

}  // namespace

using namespace spark::forum_ext;

int main() {
  // Forum / Flarum JSON:API parsing -----------------------------------------
  {
    const auto list = nlohmann::json::parse(R"({
      "links": {
        "next": "https://forum.example/api/discussions?page[offset]=2&page[limit]=2&sort=-lastPostedAt"
      },
      "data": [
        {
          "type": "discussions",
          "id": "11",
          "attributes": {
            "title": "新站点",
            "slug": "11-xin-zhan-dian",
            "commentCount": 3,
            "createdAt": "2026-10-07T14:01:20+00:00",
            "lastPostedAt": "2026-10-08T09:30:00+00:00",
            "isApproved": true,
            "isSticky": false,
            "isLocked": false,
            "canSticky": true,
            "canLock": true,
            "canHide": true,
            "canDelete": true,
            "canRename": true,
            "canTag": true
          },
          "relationships": {
            "lastPostedUser": {"data": {"type": "users", "id": "2"}},
            "firstPost": {"data": {"type": "posts", "id": "34"}},
            "tags": {"data": [
              {"type": "tags", "id": "1"},
              {"type": "tags", "id": "2"}
            ]}
          }
        },
        {
          "type": "discussions",
          "id": "8",
          "attributes": {
            "title": "公告",
            "slug": "8-gong-gao",
            "commentCount": 1,
            "createdAt": "2026-06-20T09:00:34+00:00",
            "lastPostedAt": "2026-06-20T09:07:00+00:00",
            "isApproved": true,
            "isSticky": true,
            "isLocked": true,
            "participantCount": 2,
            "isPrivateDiscussion": true,
            "canReply": true
          },
          "relationships": {
            "user": {"data": {"type": "users", "id": "2"}},
            "tags": {"data": []}
          }
        }
      ],
      "included": [
        {
          "type": "users",
          "id": "2",
          "attributes": {"username": "hoewllo", "displayName": "Jianyin Li"}
        },
        {
          "type": "tags",
          "id": "1",
          "attributes": {"name": "General", "slug": "general", "position": 0}
        },
        {
          "type": "tags",
          "id": "2",
          "attributes": {"name": "Service", "slug": "service", "position": null}
        }
      ]
    })");

    const ForumPage page = ParseForumDiscussions(list);
    CHECK(page.items.size() == 2);
    CHECK(page.hasMore);
    CHECK(page.next.find("page[offset]=2") != std::string::npos);
    CHECK(page.items[0].title == "新站点");
    CHECK(page.items[0].author == "Jianyin Li");
    CHECK(page.items[0].commentCount == 3);
    CHECK(page.items[0].tagNames.size() == 2);
    CHECK(page.items[0].tagNames[0] == "General");
    CHECK(page.items[0].tagSlugs.size() == 2);
    CHECK(page.items[0].tagSlugs[0] == "general");
    CHECK(page.items[0].tagSlugs[1] == "service");
    CHECK(page.items[0].firstPostId == "34");
    CHECK(!page.items[0].sticky);
    CHECK(page.items[0].canSticky);
    CHECK(page.items[0].canLock);
    CHECK(page.items[0].canRename);
    CHECK(page.items[0].canDelete);
    CHECK(page.items[1].sticky);
    CHECK(page.items[1].locked);
    CHECK(!page.items[0].privateDiscussion);
    CHECK(!page.items[0].canReply);
    CHECK(page.items[1].privateDiscussion);
    CHECK(page.items[1].canReply);
    CHECK(page.items[1].participantCount == 2);
    CHECK(FormatForumDate(page.items[0].lastPostedAt) == "2026-10-08 09:30");

    const auto thread_json = nlohmann::json::parse(R"({
      "data": {
        "type": "discussions",
        "id": "11",
        "attributes": {
          "title": "新站点",
          "slug": "11-xin-zhan-dian",
          "commentCount": 1,
          "createdAt": "2026-10-07T14:01:20+00:00",
          "isApproved": true,
          "isSticky": false,
          "isLocked": false
        },
        "relationships": {
          "posts": {"data": [
            {"type": "posts", "id": "34"},
            {"type": "posts", "id": "35"}
          ]},
          "tags": {"data": [
            {"type": "tags", "id": "2"},
            {"type": "tags", "id": "1"}
          ]}
        }
      },
      "included": [
        {"type": "users", "id": "2",
         "attributes": {"username": "hoewllo", "displayName": "Jianyin Li"}},
        {
          "type": "posts",
          "id": "34",
          "attributes": {
            "number": 1,
            "createdAt": "2026-10-07T14:01:20+00:00",
            "contentType": "comment",
            "contentHtml": "<p><a href=\"https://new.example\">New Site</a></p><p>欢迎探索</p>",
            "canEdit": true,
            "canDelete": false,
            "canLike": true,
            "canFlag": true,
            "likesCount": 1
          },
          "relationships": {
            "user": {"data": {"type": "users", "id": "2"}},
            "likes": {"data": [{"type": "users", "id": "2"}]}
          }
        },
        {
          "type": "posts",
          "id": "35",
          "attributes": {
            "number": 2,
            "createdAt": "2026-10-07T14:02:20+00:00",
            "contentType": "discussionTagged",
            "content": [[], ["1"]]
          },
          "relationships": {"user": {"data": {"type": "users", "id": "2"}}}
        },
        {"type": "tags", "id": "1",
         "attributes": {"name": "General", "position": 0}},
        {"type": "tags", "id": "2",
         "attributes": {"name": "Service", "position": null}}
      ]
    })");

    const ForumThread thread = ParseForumThread(thread_json);
    CHECK(thread.discussion.title == "新站点");
    CHECK(thread.tags.size() == 2);
    CHECK(thread.tags[0].name == "General");
    CHECK(thread.posts.size() == 2);
    CHECK(thread.posts[0].number == 1);
    CHECK(thread.posts[0].author == "Jianyin Li");
    CHECK(thread.posts[0].authorId == "2");
    CHECK(thread.posts[0].canEdit);
    CHECK(!thread.posts[0].canDelete);
    CHECK(thread.posts[0].canLike);
    CHECK(thread.posts[0].canFlag);
    CHECK(thread.posts[0].likesCount == 1);
    CHECK(thread.posts[0].likedUserIds.size() == 1);
    CHECK(thread.posts[0].likedUserIds[0] == "2");
    CHECK(thread.posts[1].contentType == "discussionTagged");

    const auto lines = RenderForumThreadLines(thread, 60, "zh-cn");
    std::string joined;
    for (const auto& line : lines) joined += line + "\n";
    CHECK(joined.find("新站点") != std::string::npos);
    CHECK(joined.find("Jianyin Li") != std::string::npos);
    CHECK(joined.find("New Site") != std::string::npos);
    CHECK(joined.find("欢迎探索") != std::string::npos);
    CHECK(joined.find("<p>") == std::string::npos);
    CHECK(joined.find("discussionTagged") == std::string::npos);

    const auto auth = ParseForumAuth(
        nlohmann::json::parse(R"({"token": "flarum_token", "userId": 2})"));
    CHECK(auth.token == "flarum_token");
    CHECK(auth.userId == "2");

    const auto user = ParseForumUser(nlohmann::json::parse(R"({
      "data": {"type": "users", "id": "2",
               "attributes": {"username": "hoewllo",
                              "displayName": "Jianyin Li"}}
    })"));
    CHECK(user.id == "2");
    CHECK(ForumDisplayName(user) == "Jianyin Li");

    const auto profile = ParseForumProfile(nlohmann::json::parse(R"({
      "data": {"type": "users", "id": "2",
               "attributes": {"username": "hoewllo",
                              "displayName": "Jianyin Li",
                              "bio": "<p>Hello</p>",
                              "joinTime": "2026-06-01T08:00:00+00:00",
                              "lastSeenAt": "2026-12-04T10:00:00+00:00",
                              "discussionCount": 4,
                              "commentCount": 9},
               "relationships": {"groups": {"data": [
                 {"type": "groups", "id": "1"}
               ]}}},
      "included": [
        {"type": "groups", "id": "1",
         "attributes": {"nameSingular": "管理员", "color": "#B72A2A"}}
      ]
    })"));
    CHECK(profile.id == "2");
    CHECK(profile.username == "hoewllo");
    CHECK(profile.bioHtml.find("Hello") != std::string::npos);
    CHECK(profile.discussionCount == 4);
    CHECK(profile.commentCount == 9);
    CHECK(profile.groups.size() == 1);
    CHECK(profile.groups[0].name == "管理员");
  }

  // Main-site notification centre (forum bridge rows) ----------------------
  {
    const auto center = nlohmann::json::parse(R"({
      "notices": [
        {
          "id": 7,
          "title": "论坛：有内容被举报",
          "body": "讨论：新站点\n举报人：Jianyin Li\nhttps://forum.example/d/11",
          "level": "warn",
          "event": "forum.flag",
          "link": "https://forum.example/d/11",
          "target": "user",
          "user": 2,
          "active": true,
          "createdAt": "2026-12-03T10:00:00+00:00",
          "read": false
        },
        {
          "id": 6,
          "title": "维护通知",
          "body": "今晚维护",
          "level": "info",
          "event": "notice.publish",
          "link": "",
          "read": true
        }
      ],
      "unread": 1,
      "hasMore": true,
      "limit": 20,
      "offset": 0
    })");

    const ForumNoticePage alerts = ParseForumNotices(center);
    CHECK(alerts.items.size() == 2);
    CHECK(alerts.items[0].id == "7");
    CHECK(alerts.items[0].event == "forum.flag");
    CHECK(alerts.items[0].level == "warn");
    CHECK(!alerts.items[0].read);
    CHECK(alerts.items[0].link == "https://forum.example/d/11");
    CHECK(alerts.items[0].createdAt == "2026-12-03T10:00:00+00:00");
    CHECK(alerts.items[1].event == "notice.publish");
    CHECK(alerts.items[1].read);
    CHECK(alerts.unread == 1);
    CHECK(alerts.hasMore);
    CHECK(alerts.limit == 20);
    CHECK(alerts.offset == 0);
  }

  // Text helpers the extension carries instead of linking spark_core --------
  {
    CHECK(StripHtml("a<br>b") == "a\nb");
    CHECK(StripHtml("<p>Hello &amp; <b>world</b></p><p>Second</p>") ==
          "Hello & world\n\nSecond");
    CHECK(DisplayWidth("abc") == 3);
    CHECK(DisplayWidth("中文") == 4);
    CHECK(Tr("中文", "English", "en-us") == "English");
    CHECK(Tr("中文", "English", "zh-cn") == "中文");
    CHECK(Trim("  x  ") == "x");
  }

  if (g_failures != 0) {
    std::fprintf(stderr, "%d test(s) failed\n", g_failures);
    return EXIT_FAILURE;
  }
  std::printf("all tests passed\n");
  return EXIT_SUCCESS;
}
