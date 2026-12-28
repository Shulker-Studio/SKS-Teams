#pragma once

#include "model/TeamModels.h"

#include "ll/api/Expected.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sks::teams {

class TeamRepository {
public:
    TeamRepository()  = default;
    ~TeamRepository() = default;

    TeamRepository(TeamRepository const&)            = delete;
    TeamRepository(TeamRepository&&)                 = delete;
    TeamRepository& operator=(TeamRepository const&) = delete;
    TeamRepository& operator=(TeamRepository&&)      = delete;

    ll::Expected<> migrate();

    [[nodiscard]] ll::Expected<LoadedTeamData> loadAll();

    ll::Expected<> createTeamWithOwner(
        TeamRecord const&                                  team,
        std::optional<TeamMemberRecord> const&             ownerMember,
        std::vector<std::pair<std::string, std::string>> const& initialProps
    );

    ll::Expected<> upsertMember(std::string_view teamId, TeamMemberRecord const& member);
    ll::Expected<> updateMemberRole(std::string_view teamId, std::string_view xuid, TeamRole role);
    ll::Expected<> removeMember(std::string_view teamId, std::string_view xuid);

    ll::Expected<> transferOwnerAndRemoveMember(
        std::string_view teamId,
        std::string_view leavingOwnerXuid,
        std::string_view newOwnerXuid
    );
    ll::Expected<> transferOwnership(
        std::string_view teamId,
        std::string_view oldOwnerXuid,
        std::string_view newOwnerXuid
    );

    ll::Expected<> deleteTeam(std::string_view teamId);

    ll::Expected<> addAllyPair(std::string_view teamIdA, std::string_view teamIdB, int64_t createdAt);
    ll::Expected<> removeAllyPair(std::string_view teamIdA, std::string_view teamIdB);

    ll::Expected<> setProperty(std::string_view teamId, std::string_view key, std::string_view value);

    void appendMessageAsync(
        std::string_view teamId,
        std::string_view senderXuid,
        std::string_view senderName,
        std::string_view content,
        int64_t          sentAt,
        int              maxHistory
    );
};

} // namespace sks::teams
