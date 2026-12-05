# Spark ORG 可选插件

官方提供的可安装插件，**独立于主项目**：不放进 `spark-client` 的源码树，
不参与它的构建、测试或打包。主项目只负责加载插件和提供稳定的 C ABI。

每个插件/扩展都是单独的共享对象，只使用 `plugin/api.h` / `plugin/sdk.h`，
不链接 `spark_core`、GTK 或 FTXUI。客户端没装插件时行为完全不变。

## 插件

| 目录 | id | 作用 | 所需权限 |
| --- | --- | --- | --- |
| `plugins/manage-news` | `manage-news` | 保存/删除/批量新闻，主页置顶增删与重排 | 令牌 scope `news.edit` |
| `plugins/manage-forum` | `manage-forum` | 发布主题、回复、修改（置顶/锁定/隐藏）、删除主题；举报队列页面 | 论坛账号自身的权限 |

`manage-forum` 不声明主站令牌 scope：它使用的是论坛账号，最终权限由论坛
判断。插件只把 JSON 交给客户端代理，永远看不到令牌。

`manage-forum` 除了动作，还通过 ABI 2 的页面接口提供一个“举报队列”页：
列出当前账号可见的举报，详情显示被举报帖子与举报理由；处理时要求再次输入
帖子编号确认，再删除该帖的举报标记。权限仍由 Flarum 判断，没有
`discussion.viewFlags` 的账号只能看到自己的举报。这个页需要 ABI 2，所以
`sparkapp-plugin-forum` 包依赖 `spark-plugin-abi-2`。

## 扩展

扩展和插件用同一套 ABI，但贡献的是**页面**而不是一次性动作：客户端问宿主
要页面列表，再渲染扩展返回的视图文档（`list` / `detail` / `text` /
`error` 加附带表单）。因此论坛页在 TUI 和 GTK 里长得一致，前端也不需要为
每个功能写代码。

| 目录 | id | 作用 | 所需权限 |
| --- | --- | --- | --- |
| `plugins/forum` | `forum`、`messages`、`alerts` | 论坛页面：主题列表、主题详情、回复、发新帖；帖子操作（点赞/编辑/删除/举报/作者资料）；私信列表/详情/回复/发起私信；论坛举报通知 | 论坛账号自身的权限；论坛通知需主站账号 |
| `plugins/platform` | `platform` | 平台页面：列表、搜索、详情、打开外链 | 无（复用主站 API） |
| `plugins/service-source` | `service-source` | 服务源页面：查看/修改主站、状态页、论坛和 `services.json` 地址，触发同步 | 无（地址由宿主提供，不含令牌） |
| `plugins/account` | `account`、`security`、`tokens` | 账户自助页面：资料编辑、两步验证/恢复码、个人令牌 | 主站账号，写操作需要令牌带 `profile.write` |
| `plugins/contact` | `contact`、`members` | 联系页 + 成员页：联系人名单/搜索、详情（含关联站点账号）、成员搜索/资料、PGP 公钥导入 | 成员搜索需登录 Spark ORG 账号 |
| `plugins/news` | `news` | 新闻页面：列表（关键词过滤）、详情、HTML 转纯文本 | 无（只读；编辑用 `manage-news`） |
| `plugins/search` | `search` | 搜索页面：关键词输入、命中上下文摘要、跨类别结果（可限定一类） | 无（复用主站 API） |
| `plugins/home` | `home`、`notices`、`my-notices` | 主页 + 公告页 + 个人通知：站点名、置顶/最新新闻、站内公告、未读数与已读操作 | 公告只读；个人通知需登录 Spark ORG 账号 |

`plugins/service-source` 使用客户端 0.6.9 起的 `instance_info` /
`instance_settings_save` / `instance_sync` 回调：页面只拿到有效地址和手动
值，修改仍走客户端自己的设置流程（换论坛地址前由客户端用现有令牌探测）。
旧客户端没有这些回调，页面会显示升级提示。

`plugins/account` 是唯一会写账号的扩展：`account` 页改显示名、密码和可见性
（`POST /api/v2/me`），`security` 页管理验证器、恢复码和登录时的两步验证
要求，`tokens` 页列出/新建/撤销个人令牌。验证器密钥、恢复码和新令牌明文
只通过详情视图的一次性 `secret_text` 字段返回（客户端 0.7.0 起支持），
不在正文、日志或设置里重复；写操作要求客户端令牌带 `profile.write`，
否则页面直接提示缺少权限。

新版站点每个接口归谁用、为什么没有对应的扩展页面，见
[`docs/api-map.md`](docs/api-map.md)。

`plugins/forum` 取代 0.5.0 之前编进 `sparkapp-core` 的论坛页。它需要
ABI 2（`pages_json` / `view_json` / `submit_json`），所以包依赖
`spark-plugin-abi-2`；管理动作（置顶 / 锁定 / 隐藏 / 删除）仍是
`manage-forum` 插件，两者可以分别安装。

论坛登录后还会出现“私信”页：FoF Byōbu 把私密讨论放在普通讨论表里，用
`filter[q]=is:private` 过滤，详情和回复因此复用主题页的代码。未登录时页面
提示先登录，而不是把公开列表伪装成私信；新建私信需要先选收件人，暂未实现。

“论坛通知”页读取主站通知中心 `GET /api/v2/notices.json?scope=center`，
只显示 Flarum 桥接导入的 `event=forum.flag` 举报通知（标题/正文/时间/外链），
详情里有“打开链接”入口直达被举报的讨论。它需要主站账号，未登录时给出提示；
普通站点公告仍留在 home 扩展的“公告”页；登录后的个人通知在“个人通知”页。论坛能力与扩展的完整对照见
[`docs/forum-gaps.md`](docs/forum-gaps.md)。

扩展还能声明另外几类接口（详见主项目 `dev-docs/PLUGINS.md`）：

- `topbar_json`：顶栏 / 侧栏入口；
- `settings_schema_json`：设置项，值由宿主保存在插件数据目录，
  扩展用 `Host::PluginSettings()` / `SavePluginSettings()` 读写；
- `server_json`：选择“不用服务器 / 复用客户端已有服务器 / 自定义服务器”，
  请求统一写 `Host::Request("@self", ...)`，由宿主解析；
- 宿主侧 `notify`（通知）、`auth_status` / `auth_login` / `auth_logout`
  （登录）——身份和令牌不跨 ABI。

`plugins/forum` 用 `{"kind":"host","service":"forum"}` 复用客户端已经配置的
论坛地址，登录态决定是否显示发帖表单，设置里提供“每页主题数”。

插件动作会自动成为 TUI / GTK 顶栏的候选（默认隐藏并收进“已折叠”），
在“设置 → 顶栏元素”里可以显示、排序或移出折叠组。

## 构建

需要先从主项目取得 SDK 头文件，二选一：

- 安装 `sparkapp-core`，头文件在 `/usr/include/spark-client/`；
- 或者直接指向 `spark-client` 源码树的顶层 `src/`：

```sh
cmake -S . -B build \
  -DSPARK_PLUGIN_SDK_INCLUDE_DIR=/path/to/spark-client/src
cmake --build build
ctest --test-dir build --output-on-failure
```

产物是 `build/spark-manage-news.so`、`build/spark-manage-forum.so` 和
`build/sparkapp-extension-forum.so`。

需要 Debian 二进制包和源码包时，用仓库自带的 `debian/`：

```sh
SPARK_PLUGIN_SDK_INCLUDE_DIR=/path/to/spark-client/src \
  dpkg-buildpackage -us -uc -b -d
packaging/build-source.sh
```

- 二进制包在仓库的上级目录：
  `sparkapp-plugin-news_<version>_<arch>.deb`、
  `sparkapp-plugin-forum_<version>_<arch>.deb`、
  `sparkapp-extension-forum_<version>_<arch>.deb`
- 源码包在 `build/source/`：`.dsc`、`.tar.xz`、`.changes`、`.buildinfo`

## 安装

`.deb` 安装（推荐）：

```sh
# 从源码构建
sudo apt install ./sparkapp-extension-forum_*.deb

# 从 Release 的 apt-repo 包（每个扩展一个目录）
arch=$(dpkg --print-architecture)
tar -xzf spark-client-plugins_<version>_apt-repo.tar.gz
sudo apt install ./spark-client-plugins-<version>/extensions/forum/*_${arch}.deb
# 全部扩展 + 管理插件
sudo apt install ./spark-client-plugins-<version>/extensions/*/*_${arch}.deb \
                 ./spark-client-plugins-<version>/plugins/*/*_${arch}.deb
```

`apt-repo` 包的目录结构（`<id>` 就是扩展 / 插件 id）：

```text
spark-client-plugins-<version>/
├── extensions/<id>/    # sparkapp-extension-<id> 的 amd64 + arm64 .deb
├── plugins/<id>/       # sparkapp-plugin-<id> 的 amd64 + arm64 .deb
├── modules/<arch>/     # 未打包的 .so（手工安装用）
├── source/             # .dsc、源码 tar、_source.changes、各架构 .buildinfo
├── README.md  LICENSE  VERSION  SHA256SUMS
```

包依赖 `sparkapp-core` 和虚拟包 `spark-plugin-abi-<N>`；旧版 core 没有插件
SDK 时会被 `apt` 拒绝，不会装上不兼容的插件。

也可以只复制共享对象。客户端按以下顺序查找插件：

1. `$SPARK_PLUGIN_PATH`（冒号分隔）；
2. `$XDG_DATA_HOME/spark-client/plugins`（默认
   `~/.local/share/spark-client/plugins`）；
3. `<libdir>/spark-client/plugins`。

手工安装可以直接放进用户目录：

```sh
mkdir -p ~/.local/share/spark-client/plugins
cp build/spark-manage-news.so build/spark-manage-forum.so \
  build/sparkapp-extension-forum.so \
  ~/.local/share/spark-client/plugins/
```

## 与主项目的兼容性

- `SPARK_PLUGIN_ABI_VERSION` 定义在 `plugin/api.h`；主项目打包时会提供
  `spark-plugin-abi-<N>` 虚拟包，插件应依赖对应的 ABI。
- ABI 不兼容的插件会被加载器跳过，不影响客户端启动。
- 插件是受信任的本机代码；宿主已限制它能拿到的配置（没有令牌、密码或
  加密数据），但不会在进程内做文件系统隔离。

## CI 与发布

- `.github/workflows/ci.yml`：非 `main` 分支推送和所有 PR 都会构建、测试
  amd64 / arm64，不发布。构建使用 ccache，缓存按源码哈希复用。
- `.github/workflows/deps.yml`：每天 00:00 UTC 定时和手动运行；先升级系统包
  （编译器、CMake 等），再解析上游 `spark-client` 的插件 SDK、刷新 SDK 缓存，
  并用最新 SDK 重新构建测试。
- `.github/workflows/release.yml`：合并到 `main` 后构建所有架构和源码包，
  发布 **3 个** tar 并发布为 `v<version>`：
  - `spark-client-plugins_<version>_linux-amd64.tar.gz`：amd64 `.so`
  - `spark-client-plugins_<version>_linux-arm64.tar.gz`：arm64 `.so`
  - `spark-client-plugins_<version>_apt-repo.tar.gz`：所有发布文件，按扩展分组：
    `extensions/<id>/` 和 `plugins/<id>/` 下是各架构 `.deb`，`source/` 是
    源码包与 `.buildinfo`，`modules/<arch>/` 是 `.so`，另有文档和
    `SHA256SUMS`。`rpp-release-tool` 默认向下扫描 3 级，可直接指向解压目录
    发布到 apt 源（单个 `spark-client-plugins` 源码包 + 全部二进制包）。

  插件不等待 tag；非 `main` 分支只检查，不发布。

## 许可证

MIT，见 [`LICENSE`](LICENSE)。第三方 `nlohmann/json` 也是 MIT，
许可证在 [`third_party/nlohmann/LICENSE.MIT`](third_party/nlohmann/LICENSE.MIT)。
