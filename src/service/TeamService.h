#pragma once

#include "config/TeamsConfig.h"
#include "model/TeamModels.h"
#include "property/PropertyRegistry.h"
#include "sks/teams/ITeamService.h"
#include "storage/TeamRepository.h"

#include "ll/api/Expected.h"

#include <cstdint>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace sks::teams {

class TeamService final : public ITeamService {
public:
    explicit TeamService(TeamsConfigManager const& config);
    ~TeamService() override = default;

    TeamService(TeamService const&)            = delete;
    TeamService(TeamService&&)                 = delete;
    TeamService& operator=(TeamService const&) = delete;
    TeamService& operator=(TeamService&&)      = delete;

    ll::Expected<> initialize();
    void           shutdown();

    // Personal team auto-creation on join.
    ll::Expected<std::string> ensurePlayerTeam(std::string_view xuid, std::string_view playerName = {});

    // ITeamService implementation.
    [[nodiscard]] std::string getPlayerTeamId(std::string_view xuid) const override;
    [[nodiscard]] TeamType    getTeamType(std::string_view teamId) const override;
    [[nodiscard]] std::string getTeamDisplayName(std::string_view teamId) const override;
    [[nodiscard]] std::string getTeamColor(std::string_view teamId) const override;
    [[nodiscard]] bool        isSameTeam(std::string_view xuidA, std::string_view xuidB) const override;
    [[nodiscard]] bool        isAlly(std::string_view teamIdA, std::string_view teamIdB) const override;
    [[nodiscard]] std::optional<std::string> getTeamOwner(std::string_view teamId) const override;
    [[nodiscard]] std::optional<TeamRole>    getMemberRole(
        std::string_view teamId,
        std::string_view xuid
    ) const override;

    bool                                       registerProperty(TeamPropertyDef def) override;
    [[nodiscard]] std::optional<std::string>   getProperty(
        std::string_view teamId,
        std::string_view key
    ) const override;
    bool setProperty(std::string_view teamId, std::string_view key, std::string_view value) override;

    // PartyTeam & ServerTeam state machine.
    ll::Expected<std::string> createParty(
        std::string_view    creatorXuid,
        std::string_view    displayName,
        std::optional<bool> allowCreateOverride = std::nullopt
    );
    ll::Expected<std::string> createServerTeam(std::string_view slug, std::string_view displayName);

    ll::Expected<> inviteMember(std::string_view actorXuid, std::string_view targetXuid);
    ll::Expected<> joinTeam(
        std::string_view   playerXuid,
        std::string_view   teamId,
        std::optional<int> maxMembersOverride = std::nullopt
    );
    ll::Expected<> kickMember(std::string_view actorXuid, std::string_view targetXuid);
    ll::Expected<> promoteMember(std::string_view actorXuid, std::string_view targetXuid);
    ll::Expected<> demoteMember(std::string_view actorXuid, std::string_view targetXuid);
    ll::Expected<> transferOwnership(std::string_view actorXuid, std::string_view targetXuid);
    ll::Expected<> leaveParty(std::string_view playerXuid);
    ll::Expected<> forceDisband(std::string_view teamId);

    // Bidirectional ally confirmation state machine.
    ll::Expected<> requestAlly(std::string_view actorXuid, std::string_view targetTeamId);
    ll::Expected<> acceptAlly(std::string_view actorXuid, std::string_view requesterTeamId);
    ll::Expected<> denyAlly(std::string_view actorXuid, std::string_view requesterTeamId);
    ll::Expected<> removeAlly(std::string_view actorXuid, std::string_view allyTeamId);

    // Read-only snapshots for internal callers/commands/UI.
    [[nodiscard]] std::optional<TeamRecord>       getTeamSnapshot(std::string_view teamId) const;
    [[nodiscard]] std::vector<PendingAllyRequest> getIncomingAllyRequests(std::string_view teamId) const;
    [[nodiscard]] size_t                          getActiveMemberCount(std::string_view teamId) const;
    [[nodiscard]] std::vector<TeamRecord>         listTeams(std::optional<TeamType> typeFilter = std::nullopt) const;
    [[nodiscard]] std::vector<std::string>        getPendingInvitesForPlayer(std::string_view xuid);
    [[nodiscard]] std::optional<std::string>      resolveTeamId(std::string_view teamIdOrName) const;
    [[nodiscard]] int                             getTeamMaxMsgHistory(std::string_view teamId) const;

    [[nodiscard]] PropertyRegistry&       propertyRegistry() noexcept { return mPropertyRegistry; }
    [[nodiscard]] PropertyRegistry const& propertyRegistry() const noexcept { return mPropertyRegistry; }
    [[nodiscard]] TeamRepository&         repository() noexcept { return mRepo; }

private:
    struct PendingEvent {
        std::string      teamId;
        std::string      xuid;
        TeamChangeAction action = TeamChangeAction::Created;
    };

    void rebuildActiveIndexLocked();

    [[nodiscard]] std::string resolveActiveTeamIdLocked(std::string_view xuid) const;
    [[nodiscard]] size_t      countActiveMembersLocked(TeamRecord const& team) const;
    [[nodiscard]] std::string generatePartyIdLocked() const;
    [[nodiscard]] std::vector<PendingEvent> removeTeamFromMemoryLocked(std::string const& teamId);
    void                                    erasePendingAllyForTeamLocked(std::string_view teamId);
    void                                    clearPendingAllyPairLocked(
                                            std::string const& teamIdA,
                                            std::string const& teamIdB
                                        );

    static void publishEvents(std::vector<PendingEvent> const& events);

    TeamsConfigManager const& mConfig;
    TeamRepository            mRepo;
    PropertyRegistry          mPropertyRegistry;

    mutable std::shared_mutex                                                    mMutex;
    std::unordered_map<std::string, TeamRecord>                                  mTeamsById;
    std::unordered_map<std::string, std::string>                                 mActiveTeamByXuid;
    std::unordered_map<std::string, std::unordered_map<std::string, int64_t>>    mInviteExpiresAt;
    std::unordered_map<std::string, std::unordered_map<std::string, PendingAllyRequest>> mPendingAllyRequests;
};

} // namespace sks::teams
