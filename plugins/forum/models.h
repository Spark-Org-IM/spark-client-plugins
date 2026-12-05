#pragma once

#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace spark::forum_ext {

struct ForumTag {
  std::string id;
  std::string name;
  std::string slug;
  std::string color;
  std::string icon;
  int position = 999;
  int discussionCount = 0;
};

struct ForumUser {
  std::string id;
  std::string username;
  std::string displayName;
  std::string avatarUrl;
  std::string slug;
};

struct ForumDiscussion {
  std::string id;
  std::string title;
  std::string slug;
  std::string url;
  std::string createdAt;
  std::string lastPostedAt;
  std::string author;
  std::string authorId;
  std::string firstPostId;
  std::vector<std::string> tagNames;
  std::vector<std::string> tagSlugs;
  int commentCount = 0;
  int participantCount = 0;
  bool sticky = false;
  bool locked = false;
  bool approved = true;
  // fof/byobu keeps private discussions in the regular discussion table and
  // marks them with isPrivateDiscussion.
  bool privateDiscussion = false;
  bool canReply = false;
  bool canSticky = false;
  bool canLock = false;
  bool canHide = false;
  bool canDelete = false;
  bool canRename = false;
  bool canTag = false;
};

struct ForumPost {
  std::string id;
  std::string createdAt;
  std::string contentType;
  std::string contentHtml;
  std::string author;
  std::string authorId;
  int number = 0;
  int likesCount = 0;
  bool edited = false;
  // Flarum 2 exposes `isLiked`; 1.x only lists the liker ids under
  // relationships.likes, so the CLI also keeps those for the viewer check.
  bool isLiked = false;
  std::vector<std::string> likedUserIds;
  bool canEdit = false;
  bool canDelete = false;
  bool canLike = false;
  bool canFlag = false;
};

struct ForumThread {
  ForumDiscussion discussion;
  std::vector<ForumTag> tags;
  std::vector<ForumPost> posts;
};

struct ForumGroup {
  std::string id;
  std::string name;
  std::string color;
  std::string icon;
};

// Public profile from /api/users/{id}; Flarum includes groups in `included`.
struct ForumUserProfile {
  std::string id;
  std::string username;
  std::string displayName;
  std::string avatarUrl;
  std::string bioHtml;
  std::string joinTime;
  std::string lastSeenAt;
  int discussionCount = 0;
  int commentCount = 0;
  std::vector<ForumGroup> groups;
};

struct ForumPage {
  std::vector<ForumDiscussion> items;
  std::string next;  // links.next (absolute URL); empty means the last page
  bool hasMore = false;
};

// One row of the main site's notification centre (/api/v2/notices.json with
// scope=center). The Flarum bridge imports reports as event=forum.flag with a
// link back to the discussion; the extension reads that instead of decoding
// Flarum's per-notification-type `content` payload.
struct ForumNotice {
  std::string id;
  std::string title;
  std::string body;
  std::string level;
  std::string event;
  std::string link;
  std::string createdAt;
  bool read = false;
};

struct ForumNoticePage {
  std::vector<ForumNotice> items;
  int unread = 0;
  bool hasMore = false;
  int limit = 0;
  int offset = 0;
};

struct ForumAuth {
  std::string token;
  std::string userId;
  ForumUser user;
};

// Parsers for Flarum's JSON:API responses. All properties are optional on
// purpose: included resources may be missing or reduced to a few fields.
ForumPage ParseForumDiscussions(const nlohmann::json& json);
ForumThread ParseForumThread(const nlohmann::json& json);
ForumUser ParseForumUser(const nlohmann::json& json);
ForumUserProfile ParseForumProfile(const nlohmann::json& json);
ForumAuth ParseForumAuth(const nlohmann::json& json);
ForumTag ParseForumTag(const nlohmann::json& json);
ForumNoticePage ParseForumNotices(const nlohmann::json& json);

// Compact author label: displayName, then username.
std::string ForumDisplayName(const ForumUser& user);

// Turns Flarum's ISO 8601 timestamps into a compact "YYYY-MM-DD HH:MM" string.
std::string FormatForumDate(const std::string& iso);

}  // namespace spark::forum_ext
