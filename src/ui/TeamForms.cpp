#include "ui/TeamForms.h"

#include "chat/TeamChatHandler.h"
#include "mod/SksTeams.h"
#include "property/PropertyRegistry.h"
#include "service/RankBridge.h"
#include "service/TeamService.h"
#include "sks/core/Core.h"
#include "sks/core/IdentityService.h"
#include "sks/core/UiHubService.h"
#include "sks/ui/FormHelper.hpp"

#include "ll/api/form/CustomForm.h"
#include "ll/api/form/ModalForm.h"
#include "ll/api/service/Bedrock.h"

#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include "fmt/format.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace sks::teams {

namespace {

constexpr std::string_view kModName = "SKS-Teams";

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

std::string fmt3(std::string_view tmpl, std::string const& a, std::string const& b, std::string const& c) {
    try {
        return fmt::vformat(tmpl, fmt::make_format_args(a, b, c));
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

std::string roleLabel(TeamRole role, std::string_view locale) {
    switch (role) {
    case TeamRole::Invited:
        return tr("teams.role.invited", locale);
    case TeamRole::Member:
        return tr("teams.role.member", locale);
    case TeamRole::Officer:
        return tr("teams.role.officer", locale);
    case TeamRole::Owner:
        return tr("teams.role.owner", locale);
    default:
        return tr("teams.role.member", locale);
    }
}

std::string resolvePlayerDisplayName(std::string_view xuid) {
    if (auto* online = findOnlineByXuid(xuid); online != nullptr) {
        return online->getRealName();
    }
    if (auto cached = sks::core::identity().resolveNameByXuid(xuid); cached.has_value() && !cached->empty()) {
        return *cached;
    }
    return std::string{xuid};
}

std::string formattedTeamName(TeamService const& svc, std::string_view teamId) {
    return svc.getTeamColor(teamId) + svc.getTeamDisplayName(teamId) + "§r";
}

void pushMainNav(std::string_view playerXuid) {
    sks::core::uiHub().pushNav(kModName, playerXuid, [](std::string_view xuid) {
        if (auto* p = findOnlineByXuid(xuid); p != nullptr) {
            openTeamMainMenu(*p);
        }
    });
}

void pushMembersNav(std::string_view playerXuid, std::string teamId) {
    sks::core::uiHub().pushNav(kModName, playerXuid, [teamId = std::move(teamId)](std::string_view xuid) {
        if (auto* p = findOnlineByXuid(xuid); p != nullptr) {
            openMembersMenu(*p, teamId);
        }
    });
}

void pushAlliesNav(std::string_view playerXuid, std::string teamId) {
    sks::core::uiHub().pushNav(kModName, playerXuid, [teamId = std::move(teamId)](std::string_view xuid) {
        if (auto* p = findOnlineByXuid(xuid); p != nullptr) {
            openAlliesMenu(*p, teamId);
        }
    });
}

void pushServerTeamsNav(std::string_view playerXuid) {
    sks::core::uiHub().pushNav(kModName, playerXuid, [](std::string_view xuid) {
        if (auto* p = findOnlineByXuid(xuid); p != nullptr) {
            openServerTeamsMenu(*p);
        }
    });
}

template <typename FallbackFn>
void popNavOrFallback(Player& player, FallbackFn&& fallback) {
    if (!sks::core::uiHub().popAndOpenNav(player.getXuid())) {
        fallback(player);
    }
}

std::string extractInputString(ll::form::CustomFormResult const& res, std::string const& name) {
    if (!res.has_value()) {
        return {};
    }
    auto const it = res->find(name);
    if (it == res->end()) {
        return {};
    }
    if (auto const* str = std::get_if<std::string>(&it->second); str != nullptr) {
        return *str;
    }
    return {};
}

bool extractToggleBool(ll::form::CustomFormResult const& res, std::string const& name, bool fallback) {
    if (!res.has_value()) {
        return fallback;
    }
    auto const it = res->find(name);
    if (it == res->end()) {
        return fallback;
    }
    if (auto const* v = std::get_if<uint64>(&it->second); v != nullptr) {
        return *v != 0;
    }
    if (auto const* d = std::get_if<double>(&it->second); d != nullptr) {
        return *d != 0.0;
    }
    return fallback;
}

size_t extractDropdownIndex(ll::form::CustomFormResult const& res, std::string const& name) {
    if (!res.has_value()) {
        return 0;
    }
    auto const it = res->find(name);
    if (it == res->end()) {
        return 0;
    }
    if (auto const* v = std::get_if<uint64>(&it->second); v != nullptr) {
        return static_cast<size_t>(*v);
    }
    if (auto const* d = std::get_if<double>(&it->second); d != nullptr) {
        return *d < 0.0 ? 0 : static_cast<size_t>(*d);
    }
    return 0;
}

void openMemberActionMenu(Player& player, std::string const& teamId, std::string const& targetXuid) {
    auto svc = SksTeams::getInstance().teamService();
    if (!svc) {
        return;
    }
    auto const locale    = player.getLocaleCode();
    auto const actorXuid = player.getXuid();

    auto const actorRoleOpt  = svc->getMemberRole(teamId, actorXuid);
    auto const targetRoleOpt = svc->getMemberRole(teamId, targetXuid);
    if (!actorRoleOpt.has_value() || !targetRoleOpt.has_value()) {
        popNavOrFallback(player, [teamId](Player& p) { openMembersMenu(p, teamId); });
        return;
    }

    auto const actorRole  = *actorRoleOpt;
    auto const targetRole = *targetRoleOpt;
    auto const targetName = resolvePlayerDisplayName(targetXuid);

    sks::ui::PagedSimpleForm form{
        "sks.teams.member_action",
        fmt1(tr("teams.ui.member_action.title", locale), targetName),
        fmt2(tr("teams.ui.member_action.content", locale), targetName, roleLabel(targetRole, locale))
    };
    form.setPrevLabel(tr("teams.common.prev_page", locale))
        .setNextLabel(tr("teams.common.next_page", locale))
        .setBackLabel(tr("teams.common.back", locale));

    if (actorXuid != targetXuid && actorRole == TeamRole::Owner && targetRole == TeamRole::Member) {
        form.addItem(tr("teams.ui.member_action.promote", locale), [teamId, targetXuid](Player& p) {
            auto s = SksTeams::getInstance().teamService();
            if (!s) {
                return;
            }
            auto const loc = p.getLocaleCode();
            if (auto res = s->promoteMember(p.getXuid(), targetXuid); !res) {
                p.sendMessage(fmt1(tr("teams.common.error", loc), res.error().message()));
            } else {
                p.sendMessage(fmt1(tr("teams.cmd.promote.success", loc), resolvePlayerDisplayName(targetXuid)));
            }
            popNavOrFallback(p, [teamId](Player& pl) { openMembersMenu(pl, teamId); });
        });
    }

    if (actorXuid != targetXuid && actorRole == TeamRole::Owner && targetRole == TeamRole::Officer) {
        form.addItem(tr("teams.ui.member_action.demote", locale), [teamId, targetXuid](Player& p) {
            auto s = SksTeams::getInstance().teamService();
            if (!s) {
                return;
            }
            auto const loc = p.getLocaleCode();
            if (auto res = s->demoteMember(p.getXuid(), targetXuid); !res) {
                p.sendMessage(fmt1(tr("teams.common.error", loc), res.error().message()));
            } else {
                p.sendMessage(fmt1(tr("teams.cmd.demote.success", loc), resolvePlayerDisplayName(targetXuid)));
            }
            popNavOrFallback(p, [teamId](Player& pl) { openMembersMenu(pl, teamId); });
        });
    }

    if (actorXuid != targetXuid && actorRole == TeamRole::Owner && isActiveRole(targetRole)) {
        form.addItem(tr("teams.ui.member_action.transfer", locale), [teamId, targetXuid](Player& p) {
            auto s = SksTeams::getInstance().teamService();
            if (!s) {
                return;
            }
            auto const loc = p.getLocaleCode();
            if (auto res = s->transferOwnership(p.getXuid(), targetXuid); !res) {
                p.sendMessage(fmt1(tr("teams.common.error", loc), res.error().message()));
            } else {
                p.sendMessage(fmt1(tr("teams.cmd.transfer.success", loc), resolvePlayerDisplayName(targetXuid)));
            }
            popNavOrFallback(p, [teamId](Player& pl) { openMembersMenu(pl, teamId); });
        });
    }

    if (actorXuid != targetXuid && static_cast<int32_t>(actorRole) > static_cast<int32_t>(targetRole)) {
        form.addItem(tr("teams.ui.member_action.kick", locale), [teamId, targetXuid](Player& p) {
            auto s = SksTeams::getInstance().teamService();
            if (!s) {
                return;
            }
            auto const loc = p.getLocaleCode();
            if (auto res = s->kickMember(p.getXuid(), targetXuid); !res) {
                p.sendMessage(fmt1(tr("teams.common.error", loc), res.error().message()));
            } else {
                p.sendMessage(fmt1(tr("teams.cmd.kick.success", loc), resolvePlayerDisplayName(targetXuid)));
                if (auto* kicked = findOnlineByXuid(targetXuid); kicked != nullptr) {
                    kicked->sendMessage(tr("teams.cmd.kick.notify", kicked->getLocaleCode()));
                }
            }
            popNavOrFallback(p, [teamId](Player& pl) { openMembersMenu(pl, teamId); });
        });
    }

    form.sendTo(player);
}

void openLeaveConfirmModal(Player& player, std::string const& teamId) {
    auto svc = SksTeams::getInstance().teamService();
    if (!svc) {
        return;
    }
    auto const locale = player.getLocaleCode();
    ll::form::ModalForm modal{
        sks::ui::formatTitle("sks.teams.leave", tr("teams.ui.leave.title", locale)),
        fmt1(tr("teams.ui.leave.content", locale), formattedTeamName(*svc, teamId)),
        tr("teams.common.confirm", locale),
        tr("teams.common.cancel", locale)
    };
    modal.sendTo(
        player,
        [](Player& p, ll::form::ModalFormResult selected, ll::form::FormCancelReason reason) {
            if (!reason.has_value() && selected == ll::form::ModalFormSelectedButton::Upper) {
                auto s = SksTeams::getInstance().teamService();
                if (!s) {
                    return;
                }
                auto const loc = p.getLocaleCode();
                if (auto res = s->leaveParty(p.getXuid()); !res) {
                    p.sendMessage(fmt1(tr("teams.common.error", loc), res.error().message()));
                } else {
                    p.sendMessage(tr("teams.cmd.leave.success", loc));
                }
            }
            openTeamMainMenu(p);
        }
    );
}

void openAllyRequestForm(Player& player, std::string const& teamId) {
    auto const           locale = player.getLocaleCode();
    ll::form::CustomForm form{sks::ui::formatTitle("sks.teams.ally_add", tr("teams.ui.allies.add_title", locale))};
    form.appendInput(
        "target",
        tr("teams.ui.allies.add_input", locale),
        tr("teams.ui.allies.add_placeholder", locale)
    );
    form.setSubmitButton(tr("teams.common.confirm", locale));
    form.sendTo(player, [teamId](Player& p, ll::form::CustomFormResult const& res, ll::form::FormCancelReason reason) {
        if (reason.has_value() || !res.has_value()) {
            popNavOrFallback(p, [teamId](Player& pl) { openAlliesMenu(pl, teamId); });
            return;
        }
        auto s = SksTeams::getInstance().teamService();
        if (!s) {
            return;
        }
        auto const loc      = p.getLocaleCode();
        auto const target   = extractInputString(res, "target");
        auto const resolved = s->resolveTeamId(target);
        if (!resolved.has_value()) {
            p.sendMessage(fmt1(tr("teams.common.team_not_found", loc), target));
            popNavOrFallback(p, [teamId](Player& pl) { openAlliesMenu(pl, teamId); });
            return;
        }
        if (auto reqRes = s->requestAlly(p.getXuid(), *resolved); !reqRes) {
            p.sendMessage(fmt1(tr("teams.common.error", loc), reqRes.error().message()));
        } else {
            p.sendMessage(fmt1(tr("teams.cmd.ally.requested", loc), formattedTeamName(*s, *resolved)));
        }
        popNavOrFallback(p, [teamId](Player& pl) { openAlliesMenu(pl, teamId); });
    });
}

void openIncomingAllyActionMenu(Player& player, std::string const& teamId, std::string const& requesterTeamId) {
    auto svc = SksTeams::getInstance().teamService();
    if (!svc) {
        return;
    }
    auto const locale  = player.getLocaleCode();
    auto const reqName = formattedTeamName(*svc, requesterTeamId);

    sks::ui::PagedSimpleForm form{
        "sks.teams.ally_request",
        fmt1(tr("teams.ui.allies.req_title", locale), reqName),
        fmt2(tr("teams.ui.allies.req_content", locale), reqName, requesterTeamId)
    };
    form.setPrevLabel(tr("teams.common.prev_page", locale))
        .setNextLabel(tr("teams.common.next_page", locale))
        .setBackLabel(tr("teams.common.back", locale));

    form.addItem(tr("teams.ui.allies.accept", locale), [teamId, requesterTeamId](Player& p) {
        auto s = SksTeams::getInstance().teamService();
        if (!s) {
            return;
        }
        auto const loc = p.getLocaleCode();
        if (auto res = s->acceptAlly(p.getXuid(), requesterTeamId); !res) {
            p.sendMessage(fmt1(tr("teams.common.error", loc), res.error().message()));
        } else {
            p.sendMessage(fmt1(tr("teams.cmd.ally.accepted", loc), formattedTeamName(*s, requesterTeamId)));
        }
        popNavOrFallback(p, [teamId](Player& pl) { openAlliesMenu(pl, teamId); });
    });

    form.addItem(tr("teams.ui.allies.deny", locale), [teamId, requesterTeamId](Player& p) {
        auto s = SksTeams::getInstance().teamService();
        if (!s) {
            return;
        }
        auto const loc = p.getLocaleCode();
        if (auto res = s->denyAlly(p.getXuid(), requesterTeamId); !res) {
            p.sendMessage(fmt1(tr("teams.common.error", loc), res.error().message()));
        } else {
            p.sendMessage(fmt1(tr("teams.cmd.ally.denied", loc), formattedTeamName(*s, requesterTeamId)));
        }
        popNavOrFallback(p, [teamId](Player& pl) { openAlliesMenu(pl, teamId); });
    });

    form.sendTo(player);
}

void openRemoveAllyConfirm(Player& player, std::string const& teamId, std::string const& allyTeamId) {
    auto svc = SksTeams::getInstance().teamService();
    if (!svc) {
        return;
    }
    auto const locale = player.getLocaleCode();
    ll::form::ModalForm modal{
        sks::ui::formatTitle("sks.teams.ally_remove", tr("teams.ui.allies.remove_title", locale)),
        fmt2(tr("teams.ui.allies.remove_content", locale), formattedTeamName(*svc, allyTeamId), allyTeamId),
        tr("teams.common.confirm", locale),
        tr("teams.common.cancel", locale)
    };
    modal.sendTo(
        player,
        [teamId, allyTeamId](Player& p, ll::form::ModalFormResult selected, ll::form::FormCancelReason reason) {
            if (!reason.has_value() && selected == ll::form::ModalFormSelectedButton::Upper) {
                auto s = SksTeams::getInstance().teamService();
                if (!s) {
                    return;
                }
                auto const loc = p.getLocaleCode();
                if (auto res = s->removeAlly(p.getXuid(), allyTeamId); !res) {
                    p.sendMessage(fmt1(tr("teams.common.error", loc), res.error().message()));
                } else {
                    p.sendMessage(fmt1(tr("teams.cmd.ally.removed", loc), formattedTeamName(*s, allyTeamId)));
                }
            }
            openAlliesMenu(p, teamId);
        }
    );
}

void openCreateServerTeamForm(Player& player) {
    auto const           locale = player.getLocaleCode();
    ll::form::CustomForm form{sks::ui::formatTitle("sks.teams.server_create", tr("teams.ui.server.create_title", locale))};
    form.appendInput("slug", tr("teams.ui.server.slug_label", locale), "spawn_zone");
    form.appendInput("name", tr("teams.ui.server.name_label", locale), "Spawn");
    form.setSubmitButton(tr("teams.common.confirm", locale));
    form.sendTo(player, [](Player& p, ll::form::CustomFormResult const& res, ll::form::FormCancelReason reason) {
        if (reason.has_value() || !res.has_value()) {
            openServerTeamsMenu(p);
            return;
        }
        auto s = SksTeams::getInstance().teamService();
        if (!s || !p.isOperator()) {
            return;
        }
        auto const loc  = p.getLocaleCode();
        auto const slug = extractInputString(res, "slug");
        auto const name = extractInputString(res, "name");
        if (auto createRes = s->createServerTeam(slug, name); !createRes) {
            p.sendMessage(fmt1(tr("teams.common.error", loc), createRes.error().message()));
        } else {
            p.sendMessage(fmt2(tr("teams.cmd.server.created", loc), formattedTeamName(*s, createRes.value()), createRes.value()));
        }
        openServerTeamsMenu(p);
    });
}

void openServerTeamActionMenu(Player& player, std::string const& teamId) {
    auto svc = SksTeams::getInstance().teamService();
    if (!svc || !player.isOperator()) {
        return;
    }
    auto const locale = player.getLocaleCode();
    auto const name   = formattedTeamName(*svc, teamId);

    sks::ui::PagedSimpleForm form{
        "sks.teams.server_action",
        fmt1(tr("teams.ui.server.action_title", locale), name),
        teamId
    };
    form.setPrevLabel(tr("teams.common.prev_page", locale))
        .setNextLabel(tr("teams.common.next_page", locale))
        .setBackLabel(tr("teams.common.back", locale));

    form.addItem(tr("teams.ui.server.settings_btn", locale), [teamId](Player& p) {
        pushServerTeamsNav(p.getXuid());
        openSettingsForm(p, teamId);
    });

    form.addItem(tr("teams.ui.server.delete_btn", locale), [teamId, name](Player& p) {
        auto const loc = p.getLocaleCode();
        ll::form::ModalForm modal{
            sks::ui::formatTitle("sks.teams.server_delete", tr("teams.ui.server.delete_btn", loc)),
            fmt2(tr("teams.ui.server.delete_confirm", loc), name, teamId),
            tr("teams.common.confirm", loc),
            tr("teams.common.cancel", loc)
        };
        modal.sendTo(p, [teamId](Player& pl, ll::form::ModalFormResult selected, ll::form::FormCancelReason reason) {
            if (!reason.has_value() && selected == ll::form::ModalFormSelectedButton::Upper) {
                auto s = SksTeams::getInstance().teamService();
                if (!s || !pl.isOperator()) {
                    return;
                }
                auto const ploc = pl.getLocaleCode();
                if (auto res = s->forceDisband(teamId); !res) {
                    pl.sendMessage(fmt1(tr("teams.common.error", ploc), res.error().message()));
                } else {
                    pl.sendMessage(fmt1(tr("teams.cmd.server.deleted", ploc), teamId));
                }
            }
            openServerTeamsMenu(pl);
        });
    });

    form.sendTo(player);
}

} // namespace

void openTeamMainMenu(Player& player) {
    auto& app = SksTeams::getInstance();
    auto  svc = app.teamService();
    if (!svc) {
        return;
    }

    auto const locale = player.getLocaleCode();
    auto const xuid   = player.getXuid();
    auto const teamId = svc->getPlayerTeamId(xuid);
    auto const type   = svc->getTeamType(teamId);
    auto const role   = svc->getMemberRole(teamId, xuid).value_or(TeamRole::Owner);
    auto const snap   = svc->getTeamSnapshot(teamId);

    size_t const memberCount = snap.has_value() ? svc->getActiveMemberCount(teamId) : 0;
    size_t const allyCount   = snap.has_value() ? snap->allies.size() : 0;
    bool const   tcOn        = app.chatHandler() != nullptr && app.chatHandler()->isToggled(xuid);

    std::string const overview = fmt6(
        tr("teams.ui.main.overview", locale),
        formattedTeamName(*svc, teamId),
        teamId,
        typeLabel(type, locale),
        std::to_string(memberCount),
        std::to_string(allyCount),
        tr(tcOn ? "teams.ui.main.tc_on" : "teams.ui.main.tc_off", locale)
    );

    sks::ui::PagedSimpleForm form{"sks.teams.main", tr("teams.ui.main.title", locale), overview};
    form.setPrevLabel(tr("teams.common.prev_page", locale))
        .setNextLabel(tr("teams.common.next_page", locale))
        .setBackLabel(tr("teams.common.back", locale));

    form.addItem(tr("teams.ui.btn.members", locale), [teamId](Player& p) {
        pushMainNav(p.getXuid());
        openMembersMenu(p, teamId);
    });

    if (type == TeamType::Player) {
        if (app.rankBridge().canCreateParty(xuid, app.config().get().allowPartyCreate)) {
            form.addItem(tr("teams.ui.btn.create_party", locale), [](Player& p) {
                pushMainNav(p.getXuid());
                openCreatePartyForm(p);
            });
        }
        form.addItem(tr("teams.ui.btn.join_party", locale), [](Player& p) {
            pushMainNav(p.getXuid());
            openJoinMenu(p);
        });
    }

    if (type == TeamType::Party && canManageTeam(role)) {
        form.addItem(tr("teams.ui.btn.invite", locale), [](Player& p) {
            pushMainNav(p.getXuid());
            openInviteForm(p);
        });
    }

    form.addItem(tr("teams.ui.btn.allies", locale), [teamId](Player& p) {
        pushMainNav(p.getXuid());
        openAlliesMenu(p, teamId);
    });

    if (canManageTeam(role)) {
        form.addItem(tr("teams.ui.btn.settings", locale), [teamId](Player& p) {
            pushMainNav(p.getXuid());
            openSettingsForm(p, teamId);
        });
    }

    form.addItem(tr("teams.ui.btn.toggle_tc", locale), [](Player& p) {
        auto chat = SksTeams::getInstance().chatHandler();
        if (!chat) {
            return;
        }
        bool const enabled = chat->toggleMode(p.getXuid());
        p.sendMessage(tr(enabled ? "teams.chat.toggled_on" : "teams.chat.toggled_off", p.getLocaleCode()));
        openTeamMainMenu(p);
    });

    if (type == TeamType::Party) {
        form.addItem(tr("teams.ui.btn.leave_party", locale), [teamId](Player& p) { openLeaveConfirmModal(p, teamId); });
    }

    form.addItem(tr("teams.ui.btn.browse", locale), [](Player& p) {
        pushMainNav(p.getXuid());
        openTeamListMenu(p);
    });

    if (player.isOperator()) {
        form.addItem(tr("teams.ui.btn.server_teams", locale), [](Player& p) {
            pushMainNav(p.getXuid());
            openServerTeamsMenu(p);
        });
    }

    form.sendTo(player);
}

void openMembersMenu(Player& player, std::string const& teamId) {
    auto svc = SksTeams::getInstance().teamService();
    if (!svc) {
        return;
    }
    auto const locale    = player.getLocaleCode();
    auto const actorXuid = player.getXuid();
    auto const snap      = svc->getTeamSnapshot(teamId);

    std::vector<TeamMemberRecord> activeMembers;
    if (snap.has_value()) {
        for (auto const& [xuid, member] : snap->members) {
            static_cast<void>(xuid);
            if (isActiveRole(member.role)) {
                activeMembers.push_back(member);
            }
        }
    }
    std::ranges::sort(activeMembers, [](TeamMemberRecord const& a, TeamMemberRecord const& b) {
        if (a.role != b.role) {
            return static_cast<int32_t>(a.role) > static_cast<int32_t>(b.role);
        }
        return a.joinedAt < b.joinedAt;
    });

    auto const actorRole = svc->getMemberRole(teamId, actorXuid);
    bool const canManage = actorRole.has_value() && canManageTeam(*actorRole);

    sks::ui::PagedSimpleForm form{
        "sks.teams.members",
        tr("teams.ui.members.title", locale),
        activeMembers.empty() ? tr("teams.ui.members.empty", locale) : formattedTeamName(*svc, teamId)
    };
    form.setPrevLabel(tr("teams.common.prev_page", locale))
        .setNextLabel(tr("teams.common.next_page", locale))
        .setBackLabel(tr("teams.common.back", locale));

    for (auto const& member : activeMembers) {
        auto const name  = resolvePlayerDisplayName(member.xuid);
        auto const label = name + " §7[" + roleLabel(member.role, locale) + "]";
        auto const mxuid = member.xuid;
        form.addItem(label, [teamId, mxuid, canManage](Player& p) {
            if (!canManage || p.getXuid() == mxuid) {
                openMembersMenu(p, teamId);
                return;
            }
            pushMembersNav(p.getXuid(), teamId);
            openMemberActionMenu(p, teamId, mxuid);
        });
    }

    form.sendTo(player);
}

void openCreatePartyForm(Player& player) {
    auto const           locale = player.getLocaleCode();
    ll::form::CustomForm form{sks::ui::formatTitle("sks.teams.create", tr("teams.ui.create.title", locale))};
    form.appendInput(
        "name",
        tr("teams.ui.create.name_label", locale),
        tr("teams.ui.create.name_placeholder", locale)
    );
    form.setSubmitButton(tr("teams.common.confirm", locale));
    form.sendTo(player, [](Player& p, ll::form::CustomFormResult const& res, ll::form::FormCancelReason reason) {
        if (reason.has_value() || !res.has_value()) {
            popNavOrFallback(p, [](Player& pl) { openTeamMainMenu(pl); });
            return;
        }
        auto& app = SksTeams::getInstance();
        auto  svc = app.teamService();
        if (!svc) {
            return;
        }
        auto const loc   = p.getLocaleCode();
        auto const name  = extractInputString(res, "name");
        bool const allow = app.rankBridge().canCreateParty(p.getXuid(), app.config().get().allowPartyCreate);
        if (auto createRes = svc->createParty(p.getXuid(), name, allow); !createRes) {
            p.sendMessage(fmt1(tr("teams.common.error", loc), createRes.error().message()));
        } else {
            p.sendMessage(
                fmt2(tr("teams.cmd.create.success", loc), formattedTeamName(*svc, createRes.value()), createRes.value())
            );
        }
        popNavOrFallback(p, [](Player& pl) { openTeamMainMenu(pl); });
    });
}

void openInviteForm(Player& player) {
    auto const               locale    = player.getLocaleCode();
    auto const               actorXuid = player.getXuid();
    std::vector<std::string> onlineNames;
    onlineNames.emplace_back("-");

    if (auto level = ll::service::getLevel(); level) {
        level->forEachPlayer([&onlineNames, &actorXuid](Player& candidate) {
            if (!candidate.isSimulated() && candidate.getXuid() != actorXuid) {
                onlineNames.push_back(candidate.getRealName());
            }
            return true;
        });
    }

    ll::form::CustomForm form{sks::ui::formatTitle("sks.teams.invite", tr("teams.ui.invite.title", locale))};
    form.appendDropdown("online", tr("teams.ui.invite.online_dropdown", locale), onlineNames, 0);
    form.appendInput(
        "manual",
        tr("teams.ui.invite.manual_input", locale),
        tr("teams.ui.invite.manual_placeholder", locale)
    );
    form.setSubmitButton(tr("teams.common.confirm", locale));

    form.sendTo(
        player,
        [onlineNames = std::move(onlineNames)](
            Player&                            p,
            ll::form::CustomFormResult const&  res,
            ll::form::FormCancelReason         reason
        ) {
            if (reason.has_value() || !res.has_value()) {
                popNavOrFallback(p, [](Player& pl) { openTeamMainMenu(pl); });
                return;
            }
            auto svc = SksTeams::getInstance().teamService();
            if (!svc) {
                return;
            }
            auto const  loc        = p.getLocaleCode();
            std::string targetName = extractInputString(res, "manual");
            if (targetName.empty()) {
                size_t const idx = extractDropdownIndex(res, "online");
                if (idx > 0 && idx < onlineNames.size()) {
                    targetName = onlineNames[idx];
                }
            }
            if (targetName.empty()) {
                popNavOrFallback(p, [](Player& pl) { openTeamMainMenu(pl); });
                return;
            }

            std::optional<std::string> targetXuid;
            if (auto level = ll::service::getLevel(); level) {
                if (auto* online = level->getPlayer(targetName); online != nullptr) {
                    targetXuid = online->getXuid();
                }
            }
            if (!targetXuid.has_value()) {
                targetXuid = sks::core::identity().resolveXuidByName(targetName);
            }
            if (!targetXuid.has_value() || targetXuid->empty()) {
                p.sendMessage(fmt1(tr("teams.common.player_not_found", loc), targetName));
                popNavOrFallback(p, [](Player& pl) { openTeamMainMenu(pl); });
                return;
            }

            if (auto invRes = svc->inviteMember(p.getXuid(), *targetXuid); !invRes) {
                p.sendMessage(fmt1(tr("teams.common.error", loc), invRes.error().message()));
            } else {
                p.sendMessage(fmt1(tr("teams.cmd.invite.success", loc), targetName));
                if (auto* online = findOnlineByXuid(*targetXuid); online != nullptr) {
                    auto const tid = svc->getPlayerTeamId(p.getXuid());
                    online->sendMessage(
                        fmt2(tr("teams.cmd.invite.received", online->getLocaleCode()), formattedTeamName(*svc, tid), tid)
                    );
                }
            }
            popNavOrFallback(p, [](Player& pl) { openTeamMainMenu(pl); });
        }
    );
}

void openJoinMenu(Player& player) {
    auto& app = SksTeams::getInstance();
    auto  svc = app.teamService();
    if (!svc) {
        return;
    }

    auto const locale = player.getLocaleCode();
    auto const xuid   = player.getXuid();

    auto const                      invitedIds = svc->getPendingInvitesForPlayer(xuid);
    std::unordered_set<std::string> invitedSet{invitedIds.begin(), invitedIds.end()};
    auto const                      parties = svc->listTeams(TeamType::Party);

    std::vector<std::pair<std::string, bool>> entries; // (teamId, isInvited)
    for (auto const& id : invitedIds) {
        entries.emplace_back(id, true);
    }
    for (auto const& team : parties) {
        if (invitedSet.contains(team.teamId)) {
            continue;
        }
        auto const free = svc->getProperty(team.teamId, kPropFreeToJoin).value_or("false");
        if (free == "true" || free == "1") {
            entries.emplace_back(team.teamId, false);
        }
    }

    sks::ui::PagedSimpleForm form{
        "sks.teams.join",
        tr("teams.ui.join.title", locale),
        entries.empty() ? tr("teams.ui.join.empty", locale) : tr("teams.ui.join.content", locale)
    };
    form.setPrevLabel(tr("teams.common.prev_page", locale))
        .setNextLabel(tr("teams.common.next_page", locale))
        .setBackLabel(tr("teams.common.back", locale));

    for (auto const& [tid, isInvited] : entries) {
        std::string const badge = tr(isInvited ? "teams.ui.join.badge_invited" : "teams.ui.join.badge_open", locale);
        std::string const label = badge + " " + formattedTeamName(*svc, tid) + " §7(" + tid + ")";
        form.addItem(label, [tid](Player& p) {
            auto& a = SksTeams::getInstance();
            auto  s = a.teamService();
            if (!s) {
                return;
            }
            auto const loc        = p.getLocaleCode();
            auto const defaultMax = a.config().get().defaultMaxPartyMembers;
            auto const snap       = s->getTeamSnapshot(tid);
            int const  cap        = (snap.has_value() && !snap->ownerXuid.empty())
                                        ? a.rankBridge().getMaxPartyMembers(snap->ownerXuid, defaultMax)
                                        : defaultMax;
            if (auto res = s->joinTeam(p.getXuid(), tid, cap); !res) {
                p.sendMessage(fmt1(tr("teams.common.error", loc), res.error().message()));
                openJoinMenu(p);
                return;
            }
            p.sendMessage(fmt2(tr("teams.cmd.join.success", loc), formattedTeamName(*s, tid), tid));
            popNavOrFallback(p, [](Player& pl) { openTeamMainMenu(pl); });
        });
    }

    form.sendTo(player);
}

void openAlliesMenu(Player& player, std::string const& teamId) {
    auto svc = SksTeams::getInstance().teamService();
    if (!svc) {
        return;
    }

    auto const locale   = player.getLocaleCode();
    auto const snap     = svc->getTeamSnapshot(teamId);
    auto const incoming = svc->getIncomingAllyRequests(teamId);
    auto const role     = svc->getMemberRole(teamId, player.getXuid());
    bool const canEdit  = role.has_value() && canManageTeam(*role);

    std::vector<std::string> allyIds;
    if (snap.has_value()) {
        allyIds.assign(snap->allies.begin(), snap->allies.end());
        std::ranges::sort(allyIds);
    }

    sks::ui::PagedSimpleForm form{
        "sks.teams.allies",
        tr("teams.ui.allies.title", locale),
        fmt2(
            tr("teams.ui.allies.content", locale),
            std::to_string(allyIds.size()),
            std::to_string(incoming.size())
        )
    };
    form.setPrevLabel(tr("teams.common.prev_page", locale))
        .setNextLabel(tr("teams.common.next_page", locale))
        .setBackLabel(tr("teams.common.back", locale));

    if (canEdit) {
        form.addItem(tr("teams.ui.allies.add_btn", locale), [teamId](Player& p) {
            pushAlliesNav(p.getXuid(), teamId);
            openAllyRequestForm(p, teamId);
        });
    }

    for (auto const& req : incoming) {
        std::string const reqId = req.fromTeamId;
        std::string const label =
            tr("teams.ui.allies.req_prefix", locale) + " " + formattedTeamName(*svc, reqId) + " §7(" + reqId + ")";
        form.addItem(label, [teamId, reqId, canEdit](Player& p) {
            if (!canEdit) {
                openAlliesMenu(p, teamId);
                return;
            }
            pushAlliesNav(p.getXuid(), teamId);
            openIncomingAllyActionMenu(p, teamId, reqId);
        });
    }

    for (auto const& allyId : allyIds) {
        std::string const label =
            tr("teams.ui.allies.ally_prefix", locale) + " " + formattedTeamName(*svc, allyId) + " §7(" + allyId + ")";
        form.addItem(label, [teamId, allyId, canEdit](Player& p) {
            if (!canEdit) {
                openAlliesMenu(p, teamId);
                return;
            }
            openRemoveAllyConfirm(p, teamId, allyId);
        });
    }

    form.sendTo(player);
}

void openSettingsForm(Player& player, std::string const& teamId) {
    auto svc = SksTeams::getInstance().teamService();
    if (!svc) {
        return;
    }

    auto const locale = player.getLocaleCode();
    auto const defs   = svc->propertyRegistry().listAll();

    ll::form::CustomForm form{
        sks::ui::formatTitle("sks.teams.settings", tr("teams.ui.settings.title", locale))
    };

    auto const& palette = PropertyRegistry::colorPalette();
    std::vector<std::string> colorLabels;
    colorLabels.reserve(palette.size());
    for (auto const& opt : palette) {
        colorLabels.push_back(tr(opt.labelKey, locale));
    }

    for (auto const& def : defs) {
        std::string const label = tr(def.displayNameKey, locale);
        std::string const desc  = def.descriptionKey.empty() ? std::string{} : tr(def.descriptionKey, locale);
        std::string const cur   = svc->getProperty(teamId, def.key).value_or(def.defaultValue);

        switch (def.type) {
        case TeamPropType::Bool: {
            bool const checked = (cur == "true" || cur == "1");
            form.appendToggle(def.key, label, checked, desc);
            break;
        }
        case TeamPropType::Color: {
            size_t defaultIdx = palette.size() > 0 ? palette.size() - 1 : 0;
            for (size_t i = 0; i < palette.size(); ++i) {
                if (palette[i].code == cur) {
                    defaultIdx = i;
                    break;
                }
            }
            form.appendDropdown(def.key, label, colorLabels, defaultIdx, desc);
            break;
        }
        case TeamPropType::Int:
        case TeamPropType::String:
        default: {
            form.appendInput(def.key, label, def.defaultValue, cur, desc);
            break;
        }
        }
    }

    form.setSubmitButton(tr("teams.common.submit", locale));
    form.sendTo(
        player,
        [teamId, defs](Player& p, ll::form::CustomFormResult const& res, ll::form::FormCancelReason reason) {
            if (reason.has_value() || !res.has_value()) {
                static_cast<void>(sks::core::uiHub().popAndOpenNav(p.getXuid()));
                return;
            }
            auto s = SksTeams::getInstance().teamService();
            if (!s) {
                return;
            }
            auto const loc = p.getLocaleCode();
            bool const allowed = (s->getTeamType(teamId) == TeamType::Server)
                                     ? p.isOperator()
                                     : [&]() {
                                           auto const role = s->getMemberRole(teamId, p.getXuid());
                                           return role.has_value() && canManageTeam(*role);
                                       }();
            if (!allowed) {
                p.sendMessage(tr("teams.common.no_permission", loc));
                static_cast<void>(sks::core::uiHub().popAndOpenNav(p.getXuid()));
                return;
            }
            auto const& pal = PropertyRegistry::colorPalette();

            size_t saved   = 0;
            size_t skipped = 0;
            std::string firstErr;

            for (auto const& def : defs) {
                std::string newVal;
                switch (def.type) {
                case TeamPropType::Bool:
                    newVal = extractToggleBool(res, def.key, false) ? "true" : "false";
                    break;
                case TeamPropType::Color: {
                    size_t const idx = extractDropdownIndex(res, def.key);
                    newVal           = idx < pal.size() ? std::string{pal[idx].code} : std::string{kDefaultTeamColor};
                    break;
                }
                case TeamPropType::Int:
                case TeamPropType::String:
                default:
                    newVal = extractInputString(res, def.key);
                    break;
                }

                std::string const oldVal = s->getProperty(teamId, def.key).value_or(def.defaultValue);
                if (newVal == oldVal) {
                    continue;
                }
                if (auto check = s->propertyRegistry().validateAndNormalize(def.key, newVal); !check) {
                    ++skipped;
                    if (firstErr.empty()) {
                        firstErr = def.key + ": " + check.error().message();
                    }
                    continue;
                }
                if (s->setProperty(teamId, def.key, newVal)) {
                    ++saved;
                } else {
                    ++skipped;
                    if (firstErr.empty()) {
                        firstErr = def.key;
                    }
                }
            }

            if (skipped == 0) {
                p.sendMessage(fmt1(tr("teams.cmd.settings.saved", loc), std::to_string(saved)));
            } else {
                p.sendMessage(
                    fmt3(tr("teams.cmd.settings.partial", loc), std::to_string(saved), std::to_string(skipped), firstErr)
                );
            }
            static_cast<void>(sks::core::uiHub().popAndOpenNav(p.getXuid()));
        }
    );
}

void openTeamListMenu(Player& player) {
    auto svc = SksTeams::getInstance().teamService();
    if (!svc) {
        return;
    }

    auto const locale = player.getLocaleCode();
    auto const teams  = svc->listTeams();

    sks::ui::PagedSimpleForm form{
        "sks.teams.list",
        tr("teams.ui.list.title", locale),
        teams.empty() ? tr("teams.ui.list.empty", locale) : std::string{}
    };
    form.setPrevLabel(tr("teams.common.prev_page", locale))
        .setNextLabel(tr("teams.common.next_page", locale))
        .setBackLabel(tr("teams.common.back", locale));

    for (auto const& team : teams) {
        std::string const tid   = team.teamId;
        std::string const label = "§7[" + typeLabel(team.type, locale) + "] " + formattedTeamName(*svc, tid) + " §7(" +
                                  std::to_string(svc->getActiveMemberCount(tid)) + ")";
        form.addItem(label, [tid](Player& p) {
            auto s = SksTeams::getInstance().teamService();
            if (!s) {
                return;
            }
            auto const loc  = p.getLocaleCode();
            auto const snap = s->getTeamSnapshot(tid);
            if (!snap.has_value()) {
                p.sendMessage(fmt1(tr("teams.common.team_not_found", loc), tid));
                return;
            }
            auto const free = s->getProperty(tid, kPropFreeToJoin).value_or("false");
            auto const desc = s->getProperty(tid, kPropDescription).value_or("");
            p.sendMessage(fmt1(tr("teams.cmd.info.header", loc), formattedTeamName(*s, tid)));
            p.sendMessage(fmt6(
                tr("teams.cmd.info.body", loc),
                tid,
                typeLabel(snap->type, loc),
                std::to_string(s->getActiveMemberCount(tid)),
                std::to_string(snap->allies.size()),
                free,
                desc.empty() ? tr("teams.common.none", loc) : desc
            ));
            openTeamListMenu(p);
        });
    }

    form.sendTo(player);
}

void openServerTeamsMenu(Player& player) {
    auto svc = SksTeams::getInstance().teamService();
    if (!svc || !player.isOperator()) {
        return;
    }

    auto const locale = player.getLocaleCode();
    auto const teams  = svc->listTeams(TeamType::Server);

    sks::ui::PagedSimpleForm form{"sks.teams.server_list", tr("teams.ui.server.title", locale)};
    form.setPrevLabel(tr("teams.common.prev_page", locale))
        .setNextLabel(tr("teams.common.next_page", locale))
        .setBackLabel(tr("teams.common.back", locale));

    form.addItem(tr("teams.ui.server.create_btn", locale), [](Player& p) { openCreateServerTeamForm(p); });

    for (auto const& team : teams) {
        std::string const tid   = team.teamId;
        std::string const label = formattedTeamName(*svc, tid) + " §7(" + tid + ")";
        form.addItem(label, [tid](Player& p) { openServerTeamActionMenu(p, tid); });
    }

    form.sendTo(player);
}

} // namespace sks::teams
