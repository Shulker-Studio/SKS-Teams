# SKS-Teams

> SKS Teams — Shulker Studio Suite (SKS)

Shulker Studio Suite（SKS）队伍插件：提供 `Player` / `Party` / `Server` 三态队伍模型、双向盟友系统、可扩展动态属性、队内私聊 `/tc` 与原生表单管理界面。

当前版本：**`v0.1.0`**（[Releases](https://github.com/Shulker-Studio/SKS-Teams/releases)）｜适用环境：**Windows x64 Server · LeviLamina `26.60.*`**

## 核心功能

- **三态队伍模型**：统一管理 `Player`（个人队）、`Party`（组队）与 `Server`（系统队），支持邀请、加入、退出、踢人、升/降职、转让队长与自动解散，持久化至 `SKS-Core`。
- **双向盟友系统**：支持盟友申请、同意、拒绝、解除与对称持久化。
- **动态属性与表单**：可扩展属性注册（`display_name`、`description`、`color`、`free_to_join`、`max_msg_history_size`），接入 `SKS-Core` UI 导航中心。
- **队内私聊与双语**：提供 `/tc [message]` 发送队内消息或切换聊天模式，内置 `zh_CN` / `en_US` 语言文件。
- **公开契约与软联动**：纯头文件 `sks-teams-api` 导出 `ITeamService` 与 `TeamChangedEvent`；安装 `SKS-Ranks` 时自动注册 `in_team` / `team_type` IoC 条件与权限校验。

## 依赖

- 必需：`LeviLamina 26.60.*`、`SKS-Core ^0.1.0`
- 可选：`SKS-Ranks`（权限检查与 `in_team` / `team_type` 条件联动）

## 安装

使用 [lip](https://github.com/futrime/lip) 安装（推荐，会自动安装 `SKS-Core`）：

```bash
lip install github.com/Shulker-Studio/SKS-Teams
```

或前往 [GitHub Releases](https://github.com/Shulker-Studio/SKS-Teams/releases) 下载 `SKS-Teams-server-windows-x64.zip`，解压至服务器 `mods/` 目录。

## 指令

| 指令 | 权限 | 说明 |
| :--- | :--- | :--- |
| `/team` | 全员（`sks.teams.command.team`） | 打开队伍管理主表单 |
| `/team create <name>` | 玩家（`sks.teams.party.create`） | 创建组队（`PartyTeam`） |
| `/team info [team]` | 玩家 | 查看队伍详情 |
| `/team list [player\|party\|server]` | 玩家 | 按类型列出队伍 |
| `/team join <team>` | 玩家 | 加入开放或受邀的组队 |
| `/team leave` | 队员 | 退出当前组队 |
| `/team <invite\|kick\|promote\|demote\|transfer> <player>` | 角色校验 | 邀请、踢出、升/降职、转让队长 |
| `/team settings` | Owner / Officer | 打开队伍动态属性设置表单 |
| `/team ally <add\|accept\|deny\|del> <team>` | Owner / Officer | 双向确认制管理盟友 |
| `/team ally list` | Owner / Officer | 查看盟友与待处理请求 |
| `/team server create <slug> [name]` | OP | 创建系统队（`ServerTeam`） |
| `/team server <del\|settings> <team>` | OP | 删除或配置系统队 |
| `/team disband <team>` | OP | 强制解散指定组队 |
| `/tc [message]` | 队员 | 带参发送队内私聊；无参切换队内聊天模式 |

## 导出 PAPI 占位符

- `sks_team_id`：当前所在队伍 ID
- `sks_team_name`：当前所在队伍名称
- `sks_team_tag`：当前所在队伍标签
- `sks_team_color`：当前所在队伍颜色

## 开发者接入

在下游插件的 `xmake.lua` 中引入纯头文件契约包 `sks-teams-api`（零 `.lib` 链接）：

```lua
add_repositories("shulker-repo https://github.com/Shulker-Studio/xmake-repo.git")
add_requires("sks-teams-api 0.1.0")
```

## 构建（Server）

```bash
xmake f -y -p windows -a x64 -m release --target_type=server
xmake
```

构建产物位于 `bin/` 目录。

## 许可证

本项目采用 [GNU Affero General Public License v3.0](LICENSE) 开源协议。
