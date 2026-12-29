#pragma once

#include "sks/teams/TeamTypes.h"

#include "ll/api/service/Service.h"

#include <optional>
#include <string>
#include <string_view>

namespace sks::teams {

class ITeamService : public ll::service::ServiceImpl<ITeamService, 2> {
public:
    ~ITeamService() override = default;

    [[nodiscard]] virtual std::string getPlayerTeamId(std::string_view xuid) const           = 0;
    [[nodiscard]] virtual TeamType    getTeamType(std::string_view teamId) const             = 0;
    [[nodiscard]] virtual std::string getTeamDisplayName(std::string_view teamId) const      = 0;
    [[nodiscard]] virtual std::string getTeamColor(std::string_view teamId) const            = 0;
    [[nodiscard]] virtual bool        isSameTeam(std::string_view xuidA, std::string_view xuidB) const = 0;
    [[nodiscard]] virtual bool        isAlly(std::string_view teamIdA, std::string_view teamIdB) const = 0;

    /// Returns the owner XUID for the given prefixed teamId ("p:..." / "t:..." / "s:...").
    /// Returns std::nullopt when the team does not exist or ownerXuid is empty (e.g., ServerTeam).
    [[nodiscard]] virtual std::optional<std::string> getTeamOwner(std::string_view teamId) const = 0;

    /// Returns the member's role in the given prefixed teamId ("p:..." / "t:..." / "s:...").
    /// Note: pending invitees return TeamRole::Invited (0); callers authorizing active membership
    /// must verify `*role >= TeamRole::Member`.
    [[nodiscard]] virtual std::optional<TeamRole> getMemberRole(
        std::string_view teamId,
        std::string_view xuid
    ) const = 0;

    virtual bool                                       registerProperty(TeamPropertyDef def) = 0;
    [[nodiscard]] virtual std::optional<std::string>   getProperty(
        std::string_view teamId,
        std::string_view key
    ) const = 0;
    virtual bool setProperty(std::string_view teamId, std::string_view key, std::string_view value) = 0;
};

} // namespace sks::teams
