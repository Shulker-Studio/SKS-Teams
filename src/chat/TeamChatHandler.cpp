#include "chat/TeamChatHandler.h"

#include "service/TeamService.h"
#include "storage/TeamRepository.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerChatEvent.h"
#include "ll/api/event/player/PlayerDisconnectEvent.h"
#include "ll/api/service/Bedrock.h"

#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include <chrono>

namespace sks::teams {

namespace {

int64_t currentUnixSeconds() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

} // namespace

TeamChatHandler::TeamChatHandler(TeamService& teamService) : mTeamService(teamService) {}

TeamChatHandler::~TeamChatHandler() { disable(); }

void TeamChatHandler::enable() {
    auto& bus = ll::event::EventBus::getInstance();

    // Must run at EventPriority::High (above SKS-Ranks Normal) and cancel toggled team chat.
    mChatListener = bus.emplaceListener<ll::event::PlayerChatEvent>(
        [this](ll::event::PlayerChatEvent& ev) {
            if (ev.isCancelled()) {
                return;
            }
            auto& player = ev.self();
            if (player.isSimulated()) {
                return;
            }
            auto const xuid = player.getXuid();
            if (xuid.empty() || !isToggled(xuid)) {
                return;
            }
            ev.cancel();
            static_cast<void>(sendTeamMessage(player, ev.message()));
        },
        ll::event::EventPriority::High
    );

    mDisconnectListener = bus.emplaceListener<ll::event::PlayerDisconnectEvent>(
        [this](ll::event::PlayerDisconnectEvent& ev) {
            auto& player = ev.self();
            if (player.isSimulated()) {
                return;
            }
            auto const xuid = player.getXuid();
            if (xuid.empty()) {
                return;
            }
            std::lock_guard lock{mMutex};
            mTeamChatToggled.erase(xuid);
        }
    );
}

void TeamChatHandler::disable() {
    auto& bus = ll::event::EventBus::getInstance();
    if (mChatListener) {
        bus.removeListener(mChatListener);
        mChatListener.reset();
    }
    if (mDisconnectListener) {
        bus.removeListener(mDisconnectListener);
        mDisconnectListener.reset();
    }
    std::lock_guard lock{mMutex};
    mTeamChatToggled.clear();
}

bool TeamChatHandler::toggleMode(std::string_view xuid) {
    if (xuid.empty()) {
        return false;
    }
    std::string     key{xuid};
    std::lock_guard lock{mMutex};
    if (auto it = mTeamChatToggled.find(key); it != mTeamChatToggled.end()) {
        mTeamChatToggled.erase(it);
        return false;
    }
    mTeamChatToggled.insert(std::move(key));
    return true;
}

bool TeamChatHandler::isToggled(std::string_view xuid) const {
    if (xuid.empty()) {
        return false;
    }
    std::lock_guard lock{mMutex};
    return mTeamChatToggled.contains(std::string{xuid});
}

bool TeamChatHandler::sendTeamMessage(Player& sender, std::string_view message) {
    if (message.empty()) {
        return false;
    }

    auto const senderXuid = sender.getXuid();
    if (senderXuid.empty()) {
        return false;
    }

    auto const teamId = mTeamService.getPlayerTeamId(senderXuid);
    if (teamId.empty()) {
        return false;
    }

    auto const senderName  = sender.getRealName();
    auto const teamColor   = mTeamService.getTeamColor(teamId);
    auto const displayName = mTeamService.getTeamDisplayName(teamId);

    // Build message via direct concatenation so user input is never interpreted as a format string.
    std::string formatted;
    formatted.reserve(teamColor.size() + displayName.size() + senderName.size() + message.size() + 24);
    formatted.append("§8[");
    formatted.append(teamColor);
    formatted.append(displayName);
    formatted.append("§8] §f<");
    formatted.append(senderName);
    formatted.append("> §r");
    formatted.append(message);

    if (auto level = ll::service::getLevel(); level) {
        level->forEachPlayer([this, &teamId, &formatted](Player& target) {
            if (target.isSimulated()) {
                return true;
            }
            auto const targetXuid = target.getXuid();
            if (!targetXuid.empty() && mTeamService.getPlayerTeamId(targetXuid) == teamId) {
                target.sendMessage(formatted);
            }
            return true;
        });
    } else {
        sender.sendMessage(formatted);
    }

    int const maxHistory = mTeamService.getTeamMaxMsgHistory(teamId);
    mTeamService.repository().appendMessageAsync(teamId, senderXuid, senderName, message, currentUnixSeconds(), maxHistory);
    return true;
}

} // namespace sks::teams
