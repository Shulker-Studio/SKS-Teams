#pragma once

#include "ll/api/event/ListenerBase.h"

#include <memory>
#include <mutex>
#include <string_view>

#if __has_include("sks/ranks/IRankService.h")
#define SKS_TEAMS_HAS_RANKS_API 1
namespace sks::ranks {
class IRankService;
}
#else
#define SKS_TEAMS_HAS_RANKS_API 0
#endif

namespace sks::teams {

class TeamService;

inline constexpr std::string_view kNodeTeamCommand     = "sks.teams.command.team";
inline constexpr std::string_view kNodePartyCreate     = "sks.teams.party.create";
inline constexpr std::string_view kNodePartyMaxMembers = "sks.teams.party.max_members";

class RankBridge {
public:
    RankBridge()  = default;
    ~RankBridge() = default;

    RankBridge(RankBridge const&)            = delete;
    RankBridge(RankBridge&&)                 = delete;
    RankBridge& operator=(RankBridge const&) = delete;
    RankBridge& operator=(RankBridge&&)      = delete;

    void subscribe(std::weak_ptr<TeamService> teamService);
    void unsubscribe();

    [[nodiscard]] static constexpr bool isApiHeaderAvailable() noexcept { return SKS_TEAMS_HAS_RANKS_API != 0; }
    [[nodiscard]] bool                  isConnected() const;

    [[nodiscard]] bool canUseTeamCommand(std::string_view xuid) const;
    [[nodiscard]] bool canCreateParty(std::string_view xuid, bool fallback) const;
    [[nodiscard]] int  getMaxPartyMembers(std::string_view xuid, int fallback) const;

private:
#if SKS_TEAMS_HAS_RANKS_API
    mutable std::mutex                        mMutex;
    std::weak_ptr<TeamService>                mTeamService;
    std::shared_ptr<sks::ranks::IRankService> mRankService;
    ll::event::ListenerPtr                    mSubscription;
    ll::event::ListenerPtr                    mTeamChangedListener;
#endif
};

} // namespace sks::teams
