# 论坛扩展与 Flarum 能力对照

这份表只讨论 `plugins/forum`。管理动作（置顶 / 锁定 / 隐藏 / 删除主题）仍在
`plugins/manage-forum`，论坛后台操作不在客户端扩展里做。

探测依据：`~/spark-api.md` §2（2026-12-02 实测）、Flarum 1.x 与
`fof/byobu` 1.x 源码、Service-Newsite 0.10.0 的通知中心与 Flarum 桥接
（`GET /api/v2/notices.json?scope=center`），以及
`https://forum.sparkorg.dpdns.org/api` 的游客响应。

## 1. 已经接入

| 能力 | 端点 / 字段 | 说明 |
| --- | --- | --- |
| 主题列表 | `GET /api/discussions` | `page[limit]` / `page[offset]` / `sort=-lastPostedAt`，带标签和作者 |
| 主题详情 | `GET /api/discussions/{id}` | 解析 `included` 里的帖子和用户，正文转纯文本 |
| 回复 | `POST /api/posts` | 表单只在论坛已登录时出现 |
| 发新帖 | `POST /api/discussions` | 暂不带标签；标签写入仍用 `manage-forum` |
| 私信列表 | `GET /api/discussions?filter[q]=is:private` | FoF Byōbu 的 `is:private` 搜索词，复用主题列表 |
| 私信详情 / 回复 | `GET /api/discussions/{id}`、`POST /api/posts` | 与公开主题同构；详情显示“私信 / 类型 / 参与者” |
| 论坛举报通知 | `GET /api/v2/notices.json?scope=center`（主站） | 只取桥接导入的 `event=forum.flag`，详情给“打开链接”入口直达讨论 |
| 登录态 | 宿主 `auth_status` | 未登录时隐藏发帖/回复表单，私信页给出登录提示 |
| 论坛地址 | 宿主设置里的 `forum` | 只用来拼接 `/d/{slug}` 外链，令牌由宿主保管 |

私信列表使用与 byobu 前端相同的参数：

```text
GET /api/discussions
  ?filter[q]=is:private
  &page[limit]=20
  &page[offset]=0
  &sort=-lastPostedAt
```

服务端把结果限定为当前登录用户参与的讨论。游客调用时 `is:private` 搜索词会被
跳过，结果等同于公开列表，所以扩展先检查登录态，未登录直接返回提示。

论坛举报通知不走 Flarum 的 `/api/notifications`，而是读主站通知中心：

```text
GET /api/v2/notices.json?scope=center&limit=20&offset=0
→ {notices: [{id,title,body,level,event,link,read,createdAt,…}], unread,
   hasMore, limit, offset}
```

扩展只保留 `event == "forum.flag"` 的行，列表显示标题、时间与正文摘要，详情
显示等级/时间/已读状态和完整正文；`link` 就是被举报讨论的地址，宿主按普通
`url` 字段提供“打开链接/打开讨论”。这个请求走宿主的 `"api"` 服务，需要
Spark ORG 主站账号；论坛令牌不参与。主站对匿名调用返回的是公开公告而不是
401，所以扩展在首屏没有举报行时会再请求一次 `/api/v2/me.json`，未登录就给出
登录提示，而不是显示空列表。普通公告可能占满一页，扩展会向后多看最多 3 页，
把夹在公告之间的举报找出来；游标仍然按服务端 `offset + limit` 前进。普通站点
公告仍由 home 扩展的“通知”页展示，两个页面按 `event` 分开，不互相重复。

## 2. 已安装但还没接入

| 能力 | 现状 | 没接的原因 |
| --- | --- | --- |
| 点赞 | `PATCH /api/posts/{id}` + `attributes.isLiked` | 视图文档的详情页只有一个 `form`，快捷键 context 也只有讨论 id，没有“当前选中的帖子”。需要宿主先提供逐帖操作能力，见 §4 |
| 举报 / 撤销举报 | `POST /api/flags`、`DELETE /api/posts/{id}/flags` | 同上，必须先能选中某个帖子；另外需要 `discussion.viewFlags` 权限 |
| Flarum 个人通知 | `GET /api/notifications` | 返回的 `content` 是每种通知自己的 JSON 数据（点赞、提及、byobu 回复等类型各不同），不是可直接显示的文本；Flarum 前端按 `contentType` 分别渲染。主站通知中心只覆盖桥接导入的举报，不能代替这部分，仍需逐类型映射和从 subject 反查讨论 |
| 标记 Flarum 通知已读 | `PATCH /api/notifications/read` | 依赖上面的个人通知列表；“全部已读”没有撤销，先不单独做。主站通知中心的 `dismiss` / `read-all` 也只服务它自己的通知，本次未接 |
| 新建私信 | `POST /api/discussions` + `recipientUsers` | 需要先搜索并选择收件人，论坛当前也还没给普通用户 `canStartPrivateDiscussion` 权限（游客响应为 `false`） |
| 编辑 / 删除自己的帖子 | `PATCH /api/posts/{id}`、`DELETE /api/posts/{id}` | 需要逐帖操作；删除后的列表回退和确认流程也要宿主配合 |
| 标签筛选 | `GET /api/discussions?filter[tag]=...`、`GET /api/tags` | 标签已经显示在列表和详情里；单独的标签页不是本次缺口，且需要新的列表入口 |
| 审批 / 待审 | `isApproved` 已解析 | 当前只在数据里保留，没有“待审”入口；发帖后是否进入审核由论坛策略决定 |
| 订阅 / 提及 / emoji / 昵称 | 服务器已装 | 昵称通过 `displayName` 已显示；提及和订阅目前只通过通知体现；emoji 和 markdown 在 HTML 转纯文本时按普通文本处理 |
| 锁定 / 置顶 | `isLocked` / `isSticky` 已解析并显示徽标 | 修改动作属于 `manage-forum`，不在浏览扩展里做 |
| 封禁 | 论坛后台能力 | 管理端动作，不做进客户端 |

## 3. 需要服务端 / 管理端

1. 给普通用户授予 byobu 的“Create private discussions with users”，否则只能
   查看和回复别人发起的私信。
2. 建议打开 byobu 的 `hide_from_all_discussions_page`，让公开主题列表和
   “私信”页各自干净；扩展本身不依赖这个开关。
3. 点赞需要给用户组 `discussion.likePosts`；举报需要版主/管理员有
   `discussion.viewFlags`。
4. 被举报私信的可见性依赖 `discussion.viewFlags` +
   `user.viewPrivateDiscussionsWhenFlagged`，且 `flarum-flags` 启用；这是论坛
   策略，不是客户端开关。
5. 论坛举报通知由 Service-Newsite 的 Flarum 桥接导入到主站通知中心，目标
   账号由桥接配置决定（通常是管理员）；扩展只读，不负责导入或去重。
6. Flarum 个人通知取决于论坛实际安装的扩展（likes / mentions / byobu 等）。
   扩展只调用 `GET /api/notifications`，不假设某个类型一定存在。
7. 通知中心按主站语言（cookie / `Accept-Language` / 默认 zh-cn）本地化，而宿主
   的 `"api"` 代理不发送 cookie 和 `Accept-Language`，所以中英双语界面里论坛
   通知标题/正文会显示主站默认语言。要跟着客户端语言切换，需要主站给这几个
   读接口加 `lang` 参数，或宿主允许扩展附加请求头；本次没有自行加。

## 4. 需要宿主新增的能力（本次没有自行加 API）

- **逐帖操作**：详情视图目前只能挂一个 `form`，页面快捷键的 context 只有
  `page` / `item`（`item` 是讨论 id）。点赞、举报、编辑、删除都需要“选中某条
  回复”并以帖子 id 调用插件。可选做法：
  - 在 `detail` 的 `body` 块上增加可选的帖子 id / 动作，或
  - 允许多个 `form`，或
  - 在快捷键 context 里带上选中的帖子 id。
- **字段为空的动作表单**：如果以后要做“通知全部已读”，宿主需要接受没有字段
  的表单；目前 `form.fields` 是主要输入方式，本次不依赖它。

在这些能力落地前，把点赞/举报硬塞进一个“输入帖子 ID”的文本表单会破坏现有
页面结构，所以只记录，不在扩展里另造一套 API。
