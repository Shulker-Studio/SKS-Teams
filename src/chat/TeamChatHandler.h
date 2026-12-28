#pragma once

#include "ll/api/event/ListenerBase.h"

#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>

class Player;

namespace sks::teams {

class TeamService;

class TeamChatHandler {
public:
    explicit TeamChatHandler(TeamService& teamService);
    ~TeamChatHandler();

    TeamChatHandler(TeamChatHandler const&)            = delete;
    TeamChatHandler(TeamChatHandler&&)                 = delete;
    TeamChatHandler& operator=(TeamChatHandler const&) = delete;
    TeamChatHandler& operator=(TeamChatHandler&&)      = delete;

    void enable();
    void disable();

    bool toggleMode(std::string_view xuid);
    [[nodiscard]] bool isToggled(std::string_view xuid) const;

    bool sendTeamMessage(Player& sender, std::string_view message);

private:
    TeamService&                    mTeamService;
    mutable std::mutex              mMutex;
    std::unordered_set<std::string> mTeamChatToggled;
    ll::event::ListenerPtr          mChatListener;
    ll::event::ListenerPtr          mDisconnectListener;
};

} // namespace sks::teams
