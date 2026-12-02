# 新版站点 API 与扩展的对应关系

新版站点（`new.sparkorg.dpdns.org`）的接口都在 `/api/v2/` 下，自描述文件是
`site.json` / `schema.json` / `openapi.json`。这份表说明每个接口归谁用，
以及为什么没有做成扩展页面。

扩展只使用宿主代理的 `Request("@self", ...)`，永远拿不到账号令牌；需要权限
的写操作留在插件或客户端自身。

## 1. 公共内容接口 → 扩展页面

| 接口 | 内容 | 用它的扩展 / 页面 |
| --- | --- | --- |
| `GET /api/v2/site.json` | 站点名、语言、端点表 | `home`：主页标题 |
| `GET /api/v2/{lang}/news.json` | 新闻索引（`slug` / `date` / `title` / `url` / `priority` / `active`，分页） | `news` 列表；`home` 的“最新新闻” |
| `GET /api/v2/{lang}/news/{slug}.json` | 新闻全量（HTML 正文、地点、图片） | `news` 详情；`home` 详情；`search` 结果 |
| `GET /api/v2/home-news.json` | 首页新闻清单（`max` / `picks` / `items`） | `home` 的“置顶” |
| `GET /api/v2/notices.json` | 当前访客可见的站内公告 | `home` 的“通知”页 |
| `GET /api/v2/{lang}/contact.json` | 联系人索引 | `contact` 列表 |
| `GET /api/v2/{lang}/contact/{slug}.json` | 联系人详情（电话/邮箱/主页/社交/PGP 公钥） | `contact` 详情 |
| `GET /api/v2/{lang}/platform.json` | 平台索引（`slug` / `name` / `desc` / `url` / `pageUrl`） | `platform` 列表 |
| `GET /api/v2/{lang}/platform/{slug}.json` | 平台详情 | `platform` 详情 |
| `GET /api/v2/{lang}/search.json` | 跨类别搜索（`kinds` = news/contact/platform） | `search` 页 |
| `GET /api/v2/{lang}/user-search.json` | 成员搜索（**需登录**，按可见性过滤，不含账号邮箱） | `contact` 的“成员”页 |
| `GET /api/v2/{lang}/user/{username}.json` | 他人只读资料（本人/公开/登录可见；隐藏与不存在都是 404） | `contact` 的成员详情 |

约定：

- `notices.json` 的关闭动作（`POST /api/v2/notices/dismiss`）是**按访客的
  Web 会话**记的，扩展没有会话，所以通知页只读。
- 成员资料里的 PGP 公钥只是数据，扩展把它放进 `pgp_key`，由宿主执行
  `import_pgp`；扩展不跑 gpg、也看不到钥匙环。
- 成员搜索未登录时接口返回 `unauthenticated`，页面给出“请先在我的页登录”，
  而不是伪装成空结果。

## 2. 账号接口 → 客户端自身（不做成扩展）

登录、令牌、两步验证、通行密钥、sudo、邮箱验证、头像、Webhook 端点都属于
“客户端自己的账号”，页面在客户端里（`MePage` / 设置），不走扩展：

- `POST /api/v2/auth/login`、`/auth/login/2fa`、`/auth/logout`
- `POST /api/v2/auth/device/code`、`/auth/device/token`（设备码登录）
- `POST /api/v2/auth/token`（账号密码换个人令牌，CLI 用）
- `GET /api/v2/me.json`、`POST /api/v2/me`、`/me/email/*`、`/me/pgp/sync`
- `GET /api/v2/me/sudo.json`、`/me/sudo/*`、`/me/twofa/login`
- `GET /api/v2/me/webauthn.json`、`/me/webauthn/*`、`/auth/webauthn/*`
- `GET/POST /api/v2/me/tokens*`、`/me/hooks*`
- `GET /api/v2/oauth/providers.json`、`/oauth/identities*`

理由：扩展跑在宿主的代理后面，拿不到 cookie/令牌，也不该复制一套登录状态；
把这些塞进扩展只会多一个需要同步权限的入口。

## 3. 内容编辑接口 → 管理插件

| 接口 | 权限 | 归谁 |
| --- | --- | --- |
| `POST /api/v2/{kind}/save`、`/{kind}/{slug}/delete`、`/{kind}/batch` | `{kind}.edit` | `manage-news`（news）、`manage-forum`（forum） |
| `POST /api/v2/home-news/add`、`/remove`、`/reorder` | `news.edit` | `manage-news` 的置顶管理 |
| `GET /api/v2/admin/notices.json`、`/admin/notices/*` | `settings.manage` | 没有扩展；通知发布是站点管理动作 |

## 4. 站点管理接口 → 不属于扩展

这些是整站运维，不适合放到每个客户端里（也没有对应页面需求）：

- 用户与用户组：`/api/v2/users*`、`/groups*`
- 历史回滚：`/api/v2/history*`
- 站点设置与测试邮件/通知：`/api/v2/settings*`
- 令牌与 OAuth 客户端管理：`/api/v2/tokens*`、`/oauth/clients*`
- 日志、状态、缓存、调度：`/api/v2/logs.json`、`/status.json`、`/admin/cache*`、
  `/admin/scheduler.json`
- 备份与安装：`/api/v2/install/*`（重置固定 501）
- 入站 Webhook：`POST /api/v2/hook/{id}`（给外部系统用）

## 5. 页面路由与扩展的对照

网站路由：`/`（主页）、`/news`、`/notices`、`/platform`、`/contact`、`/about`、
`/setting`、`/donate`、`/docs/api-guide.html`。

- `/`、`/news`、`/notices`、`/platform`、`/contact` 有对应扩展页面。
- `/about`、`/donate` 是服务端渲染的静态说明，没有 JSON 接口；需要的话用
  `url` 打开网页，不在客户端内重复实现。
- `/setting` 是账号与站点设置，归客户端的“我的/设置”，不做扩展页。

## 6. Flarum 论坛管理 → `manage-forum`

论坛不走 `/api/v2`，两个 App 直连 Flarum JSON:API。读写都由客户端代理，
扩展看不到论坛令牌。

| 能力 | Flarum 端点 | 状态 |
| --- | --- | --- |
| 主题列表 / 详情 / 发帖 / 回复 | `GET/POST /api/discussions`、`/api/posts` | `forum` 扩展 |
| 置顶 / 锁定 / 隐藏 | `PATCH /api/discussions/{id}` | `manage-forum` 动作 |
| 删除主题 | `DELETE /api/discussions/{id}` | `manage-forum` 动作 |
| 举报队列 | `GET /api/flags` | `manage-forum` 页面（0.2.2+） |
| 举报详情 | `GET /api/posts/{id}?include=flags,flags.user,user,discussion` | 同上 |
| 处理举报（删除该帖全部举报标记） | `DELETE /api/posts/{id}/flags` | 同上，需输入帖子编号确认 |
| 编辑 / 删除单个帖子 | `PATCH/DELETE /api/posts/{id}` | 未接：`forum` 扩展只读，`manage-forum` 只删主题 |
| 用户封禁列表 | `GET /api/users?filter[suspended]=1` | 未接：需要 `searchUsers` + `user.suspend`，默认仅管理员 |
| 封禁 / 解封用户 | `PATCH /api/users/{id}` + `suspendedUntil` | 未接：高影响写操作，需要用户查找与二次确认 |
| 审核队列 | 取决于 `flarum-approval` 的过滤端点 | 未接：实测未确认列表端点 |
| 标签管理 | `/api/tags` | 未接：创建/修改标签是论坛后台配置 |

`DELETE /api/posts/{id}/flags` 返回 204 空 body；宿主目前把空 body 当成
`invalid_json` 错误。`manage-forum` 因此不直接相信 DELETE 的返回，而是再
读一次帖子的 `flags` 关系，以“举报是否还存在”判断成功与否。其他依赖
204 的删除动作（例如删除主题）仍会在成功时显示失败，宿主修复后再简化。

2026-12-03 用开发论坛实测（Service-Newsite 0.10.0 的桥接也读同一端点）：

- `GET /api/flags?include=user,post` 返回
  `data: [{type:"flags", id, attributes:{type, reason, reasonDetail, createdAt},
  relationships:{user, post}}]`；本论坛的 `type` 固定为 `"user"`。
- `GET /api/flags` 的合法 include 只有 `user`、`post`、`post.user`、
  `post.discussion`。加 `post.flags` 会被服务端以 400
  `invalid_parameter` 拒绝；`manage-forum` 的列表因此不请求 `post.flags`。
- 通过 flag 包含进来的 discussion 只带 `title` / `slug` / `isApproved`，
  没有 `isPrivateDiscussion`；要判断被举报内容是否私信，需要另外
  `GET /api/discussions/{id}`（详情页才做这一步）。
- 错误信封是 `{"errors":[{"status":"404","code":"not_found"}]}`，没有
  `detail` / `title`；宿主会包装成
  `{"error":{"status","code","message"}}`，其中 `message` 可能是整段原始
  JSON。`manage-forum` 因此优先按 `code` 给本地化提示，不把原始 JSON
  展示给用户。
- 帖子的 `contentPlain` 属性本论坛没有；`contentHtml` 与 `content` 都在。
  `manage-forum` 用 `contentHtml` 转纯文本，不依赖 `contentPlain`。
- 被举报私信的可见性由论坛权限
  `user.viewPrivateDiscussionsWhenFlagged` 决定；`/api/flags` 只返回当前
  账号能看到的内容，客户端不做额外过滤。
