#include "command/TeamCommand.h"

#include "chat/TeamChatHandler.h"
#include "mod/SksTeams.h"
#include "service/RankBridge.h"
#include "service/TeamService.h"
#include "sks/core/Core.h"
#include "sks/core/IdentityService.h"
#include "sks/core/UiHubService.h"
#include "ui/TeamForms.h"

#include "ll/api/command/CommandHandle.h"
#include "ll/api/command/CommandRegistrar.h"
#include "ll/api/service/Bedrock.h"

#include "mc/server/commands/CommandOrigin.h"
#include "mc/server/commands/CommandOutput.h"
#include "mc/server/commands/CommandPermissionLevel.h"
#include "mc/server/commands/CommandRawText.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include "fmt/format.h"

#include <cctype>
#include <optional>
#include <string>
#include <string_view>

namespace sks::teams {

struct CreatePartyParam {
    CommandRawText name;
};

struct TargetTypeParam {
    std::string type;
};

struct TargetPlayerParam {
    std::string player;
};

struct TargetTeamParam {
    std::string team;
};

struct ServerCreateSlugParam {
    std::string slug;
};

struct ServerCreateFullParam {
    std::string slug;
    std::string displayName;
};

struct TeamChatMsgParam {
    CommandRawText message;
};

namespace {

std::string tr(std::string_view key, std::string_view locale) {
    return SksTeams::getInstance().config().translate(key, locale);
}

std::string fmt1(std::string_view tmpl, std::string const& a) {
    try {
        return fmt::vformat(tmpl, fmt::make_format_args(a));
    } catch (...) {
        return std::string{tmpl};
    }
}

std::string fmt2(std::string_view tmpl, std::string const& a, std::string const& b) {
    try {
        return fmt::vformat(tmpl, fmt::make_format_args(a, b));
    } catch (...) {
        return std::string{tmpl};
    }
}

std::string fmt6(
    std::string_view   tmpl,
    std::string const& a,
    std::string const& b,
    std::string const& c,
    std::string const& d,
    std::string const& e,
    std::string const& f
) {
    try {
        return fmt::vformat(tmpl, fmt::make_format_args(a, b, c, d, e, f));
    } catch (...) {
        return std::string{tmpl};
    }
}

std::string toLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char const c : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::string typeLabel(TeamType type, std::string_view locale) {
    switch (type) {
    case TeamType::Player:
        return tr("teams.type.player", locale);
    case TeamType::Party:
        return tr("teams.type.party", locale);
    case TeamType::Server:
        return tr("teams.type.server", locale);
    default:
        return tr("teams.type.player", locale);
    }
}

std::string formattedTeamName(TeamService const& svc, std::string_view teamId) {
    return svc.getTeamColor(teamId) + svc.getTeamDisplayName(teamId) + "§r";
}

Player* requirePlayer(CommandOrigin const& origin, CommandOutput& output, bool checkRankNode = true) {
    auto const locale = origin.getLocaleCode();
    if (origin.getOriginType() != CommandOriginType::Player) {
        output.error(tr("teams.common.player_only", locale));
        return nullptr;
    }
    auto* entity = origin.getEntity();
    if (entity == nullptr) {
        output.error(tr("teams.common.player_only", locale));
        return nullptr;
    }
    auto* player = static_cast<Player*>(entity);
    if (player->isSimulated()) {
        return nullptr;
    }
    if (checkRankNode && !SksTeams::getInstance().rankBridge().canUseTeamCommand(player->getXuid())) {
        output.error(tr("teams.common.no_permission", locale));
        return nullptr;
    }
    return player;
}

std::optional<std::string> resolveTargetXuid(std::string_view nameOrXuid) {
    if (nameOrXuid.empty()) {
        return std::nullopt;
    }
    if (auto level = ll::service::getLevel(); level) {
        if (auto* online = level->getPlayer(std::string{nameOrXuid}); online != nullptr) {
            return online->getXuid();
        }
    }
    if (auto cached = sks::core::identity().resolveXuidByName(nameOrXuid); cached.has_value() && !cached->empty()) {
        return cached;
    }
    return std::nullopt;
}

Player* findOnlineByXuid(std::string_view xuid) {
    if (xuid.empty()) {
        return nullptr;
    }
    auto level = ll::service::getLevel();
    if (!level) {
        return nullptr;
    }
    return level->findPlayer([xuid](Player const& candidate) { return candidate.getXuid() == xuid; });
}

void printTeamInfo(CommandOutput& output, TeamService const& svc, std::string_view teamId, std::string_view locale) {
    auto const snap = svc.getTeamSnapshot(teamId);
    if (!snap.has_value()) {
        output.error(fmt1(tr("teams.common.team_not_found", locale), std::string{teamId}));
        return;
    }
    auto const free = svc.getProperty(teamId, kPropFreeToJoin).value_or("false");
    auto const desc = svc.getProperty(teamId, kPropDescription).value_or("");
    output.success(fmt1(tr("teams.cmd.info.header", locale), formattedTeamName(svc, teamId)));
    output.success(fmt6(
        tr("teams.cmd.info.body", locale),
        std::string{teamId},
        typeLabel(snap->type, locale),
        std::to_string(svc.getActiveMemberCount(teamId)),
        std::to_string(snap->allies.size()),
        free,
        desc.empty() ? tr("teams.common.none", locale) : desc
    ));
}

} // namespace

void registerTeamCommands() {
    auto& app       = SksTeams::getInstance();
    auto& registrar = ll::command::CommandRegistrar::getServerInstance();

    auto& teamCmd =
        registrar.getOrCreateCommand("team", app.config().translate("teams.cmd.team.desc"), CommandPermissionLevel::Any);

    // /team
    teamCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        sks::core::uiHub().clearNav(player->getXuid());
        openTeamMainMenu(*player);
    });

    // /team create <name>
    teamCmd.overload<CreatePartyParam>()
        .text("create")
        .required("name")
        .execute([](CommandOrigin const& origin, CommandOutput& output, CreatePartyParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            auto&      a      = SksTeams::getInstance();
            auto       svc    = a.teamService();
            auto const locale = origin.getLocaleCode();
            if (!svc) {
                return;
            }
            bool const allow = a.rankBridge().canCreateParty(player->getXuid(), a.config().get().allowPartyCreate);
            auto       res   = svc->createParty(player->getXuid(), params.name.mText, allow);
            if (!res) {
                output.error(fmt1(tr("teams.common.error", locale), res.error().message()));
                return;
            }
            output.success(fmt2(tr("teams.cmd.create.success", locale), formattedTeamName(*svc, res.value()), res.value()));
        });

    // /team info
    teamCmd.overload().text("info").execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        auto svc = SksTeams::getInstance().teamService();
        if (!svc) {
            return;
        }
        printTeamInfo(output, *svc, svc->getPlayerTeamId(player->getXuid()), origin.getLocaleCode());
    });

    // /team info <team>
    teamCmd.overload<TargetTeamParam>()
        .text("info")
        .required("team")
        .execute([](CommandOrigin const& origin, CommandOutput& output, TargetTeamParam const& params) {
            auto       svc    = SksTeams::getInstance().teamService();
            auto const locale = origin.getLocaleCode();
            if (!svc) {
                return;
            }
            auto const resolved = svc->resolveTeamId(params.team);
            if (!resolved.has_value()) {
                output.error(fmt1(tr("teams.common.team_not_found", locale), params.team));
                return;
            }
            printTeamInfo(output, *svc, *resolved, locale);
        });

    auto const printTeamList = [](CommandOutput& output, TeamService const& svc, std::optional<TeamType> filter, std::string_view locale) {
        auto const teams = svc.listTeams(filter);
        if (teams.empty()) {
            output.success(tr("teams.cmd.list.empty", locale));
            return;
        }
        output.success(fmt1(tr("teams.cmd.list.header", locale), std::to_string(teams.size())));
        for (auto const& team : teams) {
            output.success(
                "§7- [{}] {} §7({}) §8[{}]",
                typeLabel(team.type, locale),
                formattedTeamName(svc, team.teamId),
                team.teamId,
                svc.getActiveMemberCount(team.teamId)
            );
        }
    };

    // /team list
    teamCmd.overload().text("list").execute([printTeamList](CommandOrigin const& origin, CommandOutput& output) {
        auto svc = SksTeams::getInstance().teamService();
        if (!svc) {
            return;
        }
        printTeamList(output, *svc, std::nullopt, origin.getLocaleCode());
    });

    // /team list <type>
    teamCmd.overload<TargetTypeParam>()
        .text("list")
        .required("type")
        .execute([printTeamList](CommandOrigin const& origin, CommandOutput& output, TargetTypeParam const& params) {
            auto       svc    = SksTeams::getInstance().teamService();
            auto const locale = origin.getLocaleCode();
            if (!svc) {
                return;
            }
            auto const t = toLowerAscii(params.type);
            std::optional<TeamType> filter;
            if (t == "player" || t == "personal") {
                filter = TeamType::Player;
            } else if (t == "party") {
                filter = TeamType::Party;
            } else if (t == "server") {
                filter = TeamType::Server;
            } else {
                output.error(fmt1(tr("teams.cmd.list.invalid_type", locale), params.type));
                return;
            }
            printTeamList(output, *svc, filter, locale);
        });

    // /team invite <player>
    teamCmd.overload<TargetPlayerParam>()
        .text("invite")
        .required("player")
        .execute([](CommandOrigin const& origin, CommandOutput& output, TargetPlayerParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            auto       svc    = SksTeams::getInstance().teamService();
            auto const locale = origin.getLocaleCode();
            if (!svc) {
                return;
            }
            auto const targetXuid = resolveTargetXuid(params.player);
            if (!targetXuid.has_value()) {
                output.error(fmt1(tr("teams.common.player_not_found", locale), params.player));
                return;
            }
            if (auto res = svc->inviteMember(player->getXuid(), *targetXuid); !res) {
                output.error(fmt1(tr("teams.common.error", locale), res.error().message()));
                return;
            }
            output.success(fmt1(tr("teams.cmd.invite.success", locale), params.player));
            if (auto* online = findOnlineByXuid(*targetXuid); online != nullptr) {
                auto const tid = svc->getPlayerTeamId(player->getXuid());
                online->sendMessage(
                    fmt2(tr("teams.cmd.invite.received", online->getLocaleCode()), formattedTeamName(*svc, tid), tid)
                );
            }
        });

    // /team join <team>
    teamCmd.overload<TargetTeamParam>()
        .text("join")
        .required("team")
        .execute([](CommandOrigin const& origin, CommandOutput& output, TargetTeamParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            auto&      a      = SksTeams::getInstance();
            auto       svc    = a.teamService();
            auto const locale = origin.getLocaleCode();
            if (!svc) {
                return;
            }
            auto const resolved = svc->resolveTeamId(params.team);
            if (!resolved.has_value()) {
                output.error(fmt1(tr("teams.common.team_not_found", locale), params.team));
                return;
            }
            auto const defaultMax = a.config().get().defaultMaxPartyMembers;
            auto const snap       = svc->getTeamSnapshot(*resolved);
            int const  cap = (snap.has_value() && !snap->ownerXuid.empty())
                                 ? a.rankBridge().getMaxPartyMembers(snap->ownerXuid, defaultMax)
                                 : defaultMax;
            if (auto res = svc->joinTeam(player->getXuid(), *resolved, cap); !res) {
                output.error(fmt1(tr("teams.common.error", locale), res.error().message()));
                return;
            }
            output.success(fmt2(tr("teams.cmd.join.success", locale), formattedTeamName(*svc, *resolved), *resolved));
        });

    // /team leave
    teamCmd.overload().text("leave").execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        auto       svc    = SksTeams::getInstance().teamService();
        auto const locale = origin.getLocaleCode();
        if (!svc) {
            return;
        }
        if (auto res = svc->leaveParty(player->getXuid()); !res) {
            output.error(fmt1(tr("teams.common.error", locale), res.error().message()));
            return;
        }
        output.success(tr("teams.cmd.leave.success", locale));
    });

    // /team kick <player>
    teamCmd.overload<TargetPlayerParam>()
        .text("kick")
        .required("player")
        .execute([](CommandOrigin const& origin, CommandOutput& output, TargetPlayerParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            auto       svc    = SksTeams::getInstance().teamService();
            auto const locale = origin.getLocaleCode();
            if (!svc) {
                return;
            }
            auto const targetXuid = resolveTargetXuid(params.player);
            if (!targetXuid.has_value()) {
                output.error(fmt1(tr("teams.common.player_not_found", locale), params.player));
                return;
            }
            if (auto res = svc->kickMember(player->getXuid(), *targetXuid); !res) {
                output.error(fmt1(tr("teams.common.error", locale), res.error().message()));
                return;
            }
            output.success(fmt1(tr("teams.cmd.kick.success", locale), params.player));
            if (auto* online = findOnlineByXuid(*targetXuid); online != nullptr) {
                online->sendMessage(tr("teams.cmd.kick.notify", online->getLocaleCode()));
            }
        });

    // /team promote <player>
    teamCmd.overload<TargetPlayerParam>()
        .text("promote")
        .required("player")
        .execute([](CommandOrigin const& origin, CommandOutput& output, TargetPlayerParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            auto       svc    = SksTeams::getInstance().teamService();
            auto const locale = origin.getLocaleCode();
            if (!svc) {
                return;
            }
            auto const targetXuid = resolveTargetXuid(params.player);
            if (!targetXuid.has_value()) {
                output.error(fmt1(tr("teams.common.player_not_found", locale), params.player));
                return;
            }
            if (auto res = svc->promoteMember(player->getXuid(), *targetXuid); !res) {
                output.error(fmt1(tr("teams.common.error", locale), res.error().message()));
                return;
            }
            output.success(fmt1(tr("teams.cmd.promote.success", locale), params.player));
        });

    // /team demote <player>
    teamCmd.overload<TargetPlayerParam>()
        .text("demote")
        .required("player")
        .execute([](CommandOrigin const& origin, CommandOutput& output, TargetPlayerParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            auto       svc    = SksTeams::getInstance().teamService();
            auto const locale = origin.getLocaleCode();
            if (!svc) {
                return;
            }
            auto const targetXuid = resolveTargetXuid(params.player);
            if (!targetXuid.has_value()) {
                output.error(fmt1(tr("teams.common.player_not_found", locale), params.player));
                return;
            }
            if (auto res = svc->demoteMember(player->getXuid(), *targetXuid); !res) {
                output.error(fmt1(tr("teams.common.error", locale), res.error().message()));
                return;
            }
            output.success(fmt1(tr("teams.cmd.demote.success", locale), params.player));
        });

    // /team transfer <player>
    teamCmd.overload<TargetPlayerParam>()
        .text("transfer")
        .required("player")
        .execute([](CommandOrigin const& origin, CommandOutput& output, TargetPlayerParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            auto       svc    = SksTeams::getInstance().teamService();
            auto const locale = origin.getLocaleCode();
            if (!svc) {
                return;
            }
            auto const targetXuid = resolveTargetXuid(params.player);
            if (!targetXuid.has_value()) {
                output.error(fmt1(tr("teams.common.player_not_found", locale), params.player));
                return;
            }
            if (auto res = svc->transferOwnership(player->getXuid(), *targetXuid); !res) {
                output.error(fmt1(tr("teams.common.error", locale), res.error().message()));
                return;
            }
            output.success(fmt1(tr("teams.cmd.transfer.success", locale), params.player));
        });

    // /team ally list
    teamCmd.overload().text("ally").text("list").execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        auto       svc    = SksTeams::getInstance().teamService();
        auto const locale = origin.getLocaleCode();
        if (!svc) {
            return;
        }
        auto const tid      = svc->getPlayerTeamId(player->getXuid());
        auto const snap     = svc->getTeamSnapshot(tid);
        auto const incoming = svc->getIncomingAllyRequests(tid);

        std::string allyText;
        if (snap.has_value() && !snap->allies.empty()) {
            for (auto const& aid : snap->allies) {
                if (!allyText.empty()) {
                    allyText += ", ";
                }
                allyText += formattedTeamName(*svc, aid) + " (" + aid + ")";
            }
        } else {
            allyText = tr("teams.common.none", locale);
        }

        std::string reqText;
        if (!incoming.empty()) {
            for (auto const& req : incoming) {
                if (!reqText.empty()) {
                    reqText += ", ";
                }
                reqText += formattedTeamName(*svc, req.fromTeamId) + " (" + req.fromTeamId + ")";
            }
        } else {
            reqText = tr("teams.common.none", locale);
        }

        output.success(fmt1(tr("teams.cmd.ally.list.header", locale), formattedTeamName(*svc, tid)));
        output.success(fmt1(tr("teams.cmd.ally.list.allies", locale), allyText));
        output.success(fmt1(tr("teams.cmd.ally.list.incoming", locale), reqText));
    });

    // /team ally add <team>
    teamCmd.overload<TargetTeamParam>()
        .text("ally")
        .text("add")
        .required("team")
        .execute([](CommandOrigin const& origin, CommandOutput& output, TargetTeamParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            auto       svc    = SksTeams::getInstance().teamService();
            auto const locale = origin.getLocaleCode();
            if (!svc) {
                return;
            }
            auto const resolved = svc->resolveTeamId(params.team);
            if (!resolved.has_value()) {
                output.error(fmt1(tr("teams.common.team_not_found", locale), params.team));
                return;
            }
            if (auto res = svc->requestAlly(player->getXuid(), *resolved); !res) {
                output.error(fmt1(tr("teams.common.error", locale), res.error().message()));
                return;
            }
            output.success(fmt1(tr("teams.cmd.ally.requested", locale), formattedTeamName(*svc, *resolved)));
        });

    // /team ally accept <team>
    teamCmd.overload<TargetTeamParam>()
        .text("ally")
        .text("accept")
        .required("team")
        .execute([](CommandOrigin const& origin, CommandOutput& output, TargetTeamParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            auto       svc    = SksTeams::getInstance().teamService();
            auto const locale = origin.getLocaleCode();
            if (!svc) {
                return;
            }
            auto const resolved = svc->resolveTeamId(params.team);
            if (!resolved.has_value()) {
                output.error(fmt1(tr("teams.common.team_not_found", locale), params.team));
                return;
            }
            if (auto res = svc->acceptAlly(player->getXuid(), *resolved); !res) {
                output.error(fmt1(tr("teams.common.error", locale), res.error().message()));
                return;
            }
            output.success(fmt1(tr("teams.cmd.ally.accepted", locale), formattedTeamName(*svc, *resolved)));
        });

    // /team ally deny <team>
    teamCmd.overload<TargetTeamParam>()
        .text("ally")
        .text("deny")
        .required("team")
        .execute([](CommandOrigin const& origin, CommandOutput& output, TargetTeamParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            auto       svc    = SksTeams::getInstance().teamService();
            auto const locale = origin.getLocaleCode();
            if (!svc) {
                return;
            }
            auto const resolved = svc->resolveTeamId(params.team);
            if (!resolved.has_value()) {
                output.error(fmt1(tr("teams.common.team_not_found", locale), params.team));
                return;
            }
            if (auto res = svc->denyAlly(player->getXuid(), *resolved); !res) {
                output.error(fmt1(tr("teams.common.error", locale), res.error().message()));
                return;
            }
            output.success(fmt1(tr("teams.cmd.ally.denied", locale), formattedTeamName(*svc, *resolved)));
        });

    // /team ally remove <team>
    teamCmd.overload<TargetTeamParam>()
        .text("ally")
        .text("remove")
        .required("team")
        .execute([](CommandOrigin const& origin, CommandOutput& output, TargetTeamParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            auto       svc    = SksTeams::getInstance().teamService();
            auto const locale = origin.getLocaleCode();
            if (!svc) {
                return;
            }
            auto const resolved = svc->resolveTeamId(params.team);
            if (!resolved.has_value()) {
                output.error(fmt1(tr("teams.common.team_not_found", locale), params.team));
                return;
            }
            if (auto res = svc->removeAlly(player->getXuid(), *resolved); !res) {
                output.error(fmt1(tr("teams.common.error", locale), res.error().message()));
                return;
            }
            output.success(fmt1(tr("teams.cmd.ally.removed", locale), formattedTeamName(*svc, *resolved)));
        });

    // /team settings
    teamCmd.overload().text("settings").execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        auto       svc    = SksTeams::getInstance().teamService();
        auto const locale = origin.getLocaleCode();
        if (!svc) {
            return;
        }
        auto const tid  = svc->getPlayerTeamId(player->getXuid());
        auto const role = svc->getMemberRole(tid, player->getXuid());
        if (!role.has_value() || !canManageTeam(*role)) {
            output.error(tr("teams.common.no_permission", locale));
            return;
        }
        sks::core::uiHub().clearNav(player->getXuid());
        openSettingsForm(*player, tid);
    });

    auto const handleServerCreate = [](CommandOrigin const& origin,
                                       CommandOutput&       output,
                                       std::string_view     slug,
                                       std::string_view     display) {
        auto const locale = origin.getLocaleCode();
        if (origin.getPermissionsLevel() < CommandPermissionLevel::GameDirectors) {
            output.error(tr("teams.common.op_only", locale));
            return;
        }
        auto svc = SksTeams::getInstance().teamService();
        if (!svc) {
            return;
        }
        auto res = svc->createServerTeam(slug, display);
        if (!res) {
            output.error(fmt1(tr("teams.common.error", locale), res.error().message()));
            return;
        }
        output.success(
            fmt2(tr("teams.cmd.server.created", locale), formattedTeamName(*svc, res.value()), res.value())
        );
    };

    // /team server create <slug>
    teamCmd.overload<ServerCreateSlugParam>()
        .text("server")
        .text("create")
        .required("slug")
        .execute(
            [handleServerCreate](
                CommandOrigin const&         origin,
                CommandOutput&               output,
                ServerCreateSlugParam const& params
            ) { handleServerCreate(origin, output, params.slug, params.slug); }
        );

    // /team server create <slug> <displayName>
    teamCmd.overload<ServerCreateFullParam>()
        .text("server")
        .text("create")
        .required("slug")
        .required("displayName")
        .execute(
            [handleServerCreate](
                CommandOrigin const&         origin,
                CommandOutput&               output,
                ServerCreateFullParam const& params
            ) { handleServerCreate(origin, output, params.slug, params.displayName); }
        );

    // /team server delete <team>
    teamCmd.overload<TargetTeamParam>()
        .text("server")
        .text("delete")
        .required("team")
        .execute([](CommandOrigin const& origin, CommandOutput& output, TargetTeamParam const& params) {
            auto const locale = origin.getLocaleCode();
            if (origin.getPermissionsLevel() < CommandPermissionLevel::GameDirectors) {
                output.error(tr("teams.common.op_only", locale));
                return;
            }
            auto svc = SksTeams::getInstance().teamService();
            if (!svc) {
                return;
            }
            auto const resolved = svc->resolveTeamId(params.team);
            if (!resolved.has_value() || svc->getTeamType(*resolved) != TeamType::Server) {
                output.error(fmt1(tr("teams.common.team_not_found", locale), params.team));
                return;
            }
            if (auto res = svc->forceDisband(*resolved); !res) {
                output.error(fmt1(tr("teams.common.error", locale), res.error().message()));
                return;
            }
            output.success(fmt1(tr("teams.cmd.server.deleted", locale), *resolved));
        });

    // /team server settings <team>
    teamCmd.overload<TargetTeamParam>()
        .text("server")
        .text("settings")
        .required("team")
        .execute([](CommandOrigin const& origin, CommandOutput& output, TargetTeamParam const& params) {
            auto const locale = origin.getLocaleCode();
            if (origin.getPermissionsLevel() < CommandPermissionLevel::GameDirectors) {
                output.error(tr("teams.common.op_only", locale));
                return;
            }
            auto* player = requirePlayer(origin, output, false);
            if (player == nullptr) {
                return;
            }
            auto svc = SksTeams::getInstance().teamService();
            if (!svc) {
                return;
            }
            auto const resolved = svc->resolveTeamId(params.team);
            if (!resolved.has_value() || svc->getTeamType(*resolved) != TeamType::Server) {
                output.error(fmt1(tr("teams.common.team_not_found", locale), params.team));
                return;
            }
            sks::core::uiHub().clearNav(player->getXuid());
            openSettingsForm(*player, *resolved);
        });

    // /team force-disband <team>
    teamCmd.overload<TargetTeamParam>()
        .text("force-disband")
        .required("team")
        .execute([](CommandOrigin const& origin, CommandOutput& output, TargetTeamParam const& params) {
            auto const locale = origin.getLocaleCode();
            if (origin.getPermissionsLevel() < CommandPermissionLevel::GameDirectors) {
                output.error(tr("teams.common.op_only", locale));
                return;
            }
            auto svc = SksTeams::getInstance().teamService();
            if (!svc) {
                return;
            }
            auto const resolved = svc->resolveTeamId(params.team);
            if (!resolved.has_value()) {
                output.error(fmt1(tr("teams.common.team_not_found", locale), params.team));
                return;
            }
            if (auto res = svc->forceDisband(*resolved); !res) {
                output.error(fmt1(tr("teams.common.error", locale), res.error().message()));
                return;
            }
            output.success(fmt1(tr("teams.cmd.force_disband.success", locale), *resolved));
        });

    // /tc [message]
    auto& tcCmd =
        registrar.getOrCreateCommand("tc", app.config().translate("teams.cmd.tc.desc"), CommandPermissionLevel::Any);

    tcCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output, false);
        if (player == nullptr) {
            return;
        }
        auto chat = SksTeams::getInstance().chatHandler();
        if (!chat) {
            return;
        }
        auto const locale  = origin.getLocaleCode();
        bool const enabled = chat->toggleMode(player->getXuid());
        output.success(tr(enabled ? "teams.chat.toggled_on" : "teams.chat.toggled_off", locale));
    });

    tcCmd.overload<TeamChatMsgParam>().required("message").execute(
        [](CommandOrigin const& origin, CommandOutput& output, TeamChatMsgParam const& params) {
            auto* player = requirePlayer(origin, output, false);
            if (player == nullptr) {
                return;
            }
            auto chat = SksTeams::getInstance().chatHandler();
            if (!chat) {
                return;
            }
            auto const locale = origin.getLocaleCode();
            if (params.message.mText.empty()) {
                output.error(tr("teams.chat.empty", locale));
                return;
            }
            static_cast<void>(chat->sendTeamMessage(*player, params.message.mText));
        }
    );
}

} // namespace sks::teams
