#pragma once

#include "sks/teams/TeamTypes.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace sks::teams {

inline constexpr std::string_view kPropDisplayName       = "sks.teams.display_name";
inline constexpr std::string_view kPropDescription       = "sks.teams.description";
inline constexpr std::string_view kPropColor             = "sks.teams.color";
inline constexpr std::string_view kPropFreeToJoin        = "sks.teams.free_to_join";
inline constexpr std::string_view kPropMaxMsgHistorySize = "sks.teams.max_msg_history_size";
inline constexpr std::string_view kDefaultTeamColor      = "§f";

enum class TeamRole : int32_t {
    Invited = 0,
    Member  = 1,
    Officer = 2,
    Owner   = 3,
};

[[nodiscard]] constexpr bool isActiveRole(TeamRole role) noexcept {
    return static_cast<int32_t>(role) >= static_cast<int32_t>(TeamRole::Member);
}

[[nodiscard]] constexpr bool canManageTeam(TeamRole role) noexcept {
    return role == TeamRole::Officer || role == TeamRole::Owner;
}

struct TeamMemberRecord {
    std::string xuid;
    TeamRole    role     = TeamRole::Invited;
    int64_t     joinedAt = 0;
};

struct TeamRecord {
    std::string                                       teamId;
    TeamType                                          type = TeamType::Player;
    std::string                                       ownerXuid;
    int64_t                                           createdAt = 0;
    std::unordered_map<std::string, TeamMemberRecord> members;
    std::unordered_set<std::string>                   allies;
    std::unordered_map<std::string, std::string>      properties;
};

struct PendingAllyRequest {
    std::string fromTeamId;
    std::string toTeamId;
    std::string requesterXuid;
    int64_t     createdAt = 0;
};

struct LoadedTeamData {
    std::unordered_map<std::string, TeamRecord> teams;
};

[[nodiscard]] inline std::string makePlayerTeamId(std::string_view xuid) {
    std::string id;
    id.reserve(2 + xuid.size());
    id.append("p:");
    id.append(xuid);
    return id;
}

[[nodiscard]] inline std::string makeServerTeamId(std::string_view slug) {
    std::string id;
    id.reserve(2 + slug.size());
    id.append("s:");
    id.append(slug);
    return id;
}

[[nodiscard]] inline TeamType inferTeamTypeFromId(std::string_view teamId) noexcept {
    if (teamId.starts_with("t:")) {
        return TeamType::Party;
    }
    if (teamId.starts_with("s:")) {
        return TeamType::Server;
    }
    return TeamType::Player;
}

} // namespace sks::teams
