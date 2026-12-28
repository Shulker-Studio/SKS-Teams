#pragma once

#include "config/TeamsConfig.h"
#include "service/RankBridge.h"

#include "ll/api/event/ListenerBase.h"
#include "ll/api/mod/NativeMod.h"

#include <memory>

namespace sks::teams {

class TeamChatHandler;
class TeamService;

class SksTeams {
public:
    static SksTeams& getInstance();

    SksTeams();
    ~SksTeams();

    SksTeams(SksTeams const&)            = delete;
    SksTeams(SksTeams&&)                 = delete;
    SksTeams& operator=(SksTeams const&) = delete;
    SksTeams& operator=(SksTeams&&)      = delete;

    [[nodiscard]] ll::mod::NativeMod&                getSelf() const { return mSelf; }
    [[nodiscard]] TeamsConfigManager&                config() { return mConfig; }
    [[nodiscard]] TeamsConfigManager const&          config() const { return mConfig; }
    [[nodiscard]] RankBridge&                        rankBridge() { return mRankBridge; }
    [[nodiscard]] RankBridge const&                  rankBridge() const { return mRankBridge; }
    [[nodiscard]] std::shared_ptr<TeamService>       teamService() const { return mTeamService; }
    [[nodiscard]] std::shared_ptr<TeamChatHandler>   chatHandler() const { return mChatHandler; }

    /// @return True if the mod is loaded successfully.
    bool load();

    /// @return True if the mod is enabled successfully.
    bool enable();

    /// @return True if the mod is disabled successfully.
    bool disable();

private:
    void registerHubEntry();
    void registerPlaceholders();

    ll::mod::NativeMod&              mSelf;
    TeamsConfigManager               mConfig;
    RankBridge                       mRankBridge;
    std::shared_ptr<TeamService>     mTeamService;
    std::shared_ptr<TeamChatHandler> mChatHandler;
    ll::event::ListenerPtr           mPlayerJoinListener;
    ll::event::ListenerPtr           mCoreReloadListener;
};

} // namespace sks::teams
