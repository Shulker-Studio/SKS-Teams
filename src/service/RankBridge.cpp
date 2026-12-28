#include "service/RankBridge.h"

#if SKS_TEAMS_HAS_RANKS_API
#include "service/TeamService.h"
#include "sks/ranks/IRankService.h"
#include "sks/ranks/RankTypes.h"
#include "sks/teams/TeamChangedEvent.h"
#include "sks/teams/TeamTypes.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/service/ServiceManager.h"

#include "nlohmann/json.hpp"
#endif

#include <algorithm>
#include <cctype>
#include <optional>
#include <string>

namespace sks::teams {

namespace {

#if SKS_TEAMS_HAS_RANKS_API
constexpr std::string_view kModName = "SKS-Teams";

std::optional<TeamType> parseExpectedTeamType(std::string_view paramsJson) {
    try {
        auto parsed = nlohmann::json::parse(paramsJson, nullptr, false);
        if (parsed.is_discarded() || !parsed.is_object()) {
            return std::nullopt;
        }
        auto const it = parsed.find("value");
        if (it == parsed.end() || !it->is_string()) {
            return std::nullopt;
        }
        std::string value = it->get<std::string>();
        for (char& c : value) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (value == "player") {
            return TeamType::Player;
        }
        if (value == "party") {
            return TeamType::Party;
        }
        return std::nullopt;
    } catch (...) {
        return std::nullopt;
    }
}
#endif

} // namespace

void RankBridge::subscribe(std::weak_ptr<TeamService> teamService) {
#if SKS_TEAMS_HAS_RANKS_API
    try {
        {
            std::lock_guard lock{mMutex};
            mTeamService = std::move(teamService);
        }

        auto serviceListener = ll::service::ServiceManager::getInstance().subscribeService<sks::ranks::IRankService>(
            [this](std::shared_ptr<sks::ranks::IRankService> const& service) {
                std::shared_ptr<sks::ranks::IRankService> oldService;
                std::weak_ptr<TeamService>                weakTeam;
                {
                    std::lock_guard lock{mMutex};
                    oldService   = std::move(mRankService);
                    mRankService = service;
                    weakTeam     = mTeamService;
                }
                if (oldService) {
                    try {
                        oldService->unregisterExtensionsByOwner(kModName);
                    } catch (...) {}
                    oldService.reset();
                }
                if (!service) {
                    return;
                }
                try {
                    service->registerKnownNode(
                        std::string{kNodeTeamCommand},
                        sks::ranks::NodeType::Bool,
                        "true",
                        kModName
                    );
                    service->registerKnownNode(
                        std::string{kNodePartyCreate},
                        sks::ranks::NodeType::Bool,
                        "true",
                        kModName
                    );
                    service->registerKnownNode(
                        std::string{kNodePartyMaxMembers},
                        sks::ranks::NodeType::Int,
                        "8",
                        kModName
                    );

                    static_cast<void>(service->registerConditionEvaluator(
                        kModName,
                        "in_team",
                        [weakTeam](std::string_view playerXuid, std::string_view) -> bool {
                            if (playerXuid.empty()) {
                                return false;
                            }
                            auto teamSvc = weakTeam.lock();
                            if (!teamSvc) {
                                return false;
                            }
                            auto const teamId = teamSvc->getPlayerTeamId(playerXuid);
                            return !teamId.empty() && teamSvc->getTeamType(teamId) == TeamType::Party;
                        }
                    ));

                    static_cast<void>(service->registerConditionEvaluator(
                        kModName,
                        "team_type",
                        [weakTeam](std::string_view playerXuid, std::string_view paramsJson) -> bool {
                            auto const expected = parseExpectedTeamType(paramsJson);
                            if (!expected.has_value() || playerXuid.empty()) {
                                return false;
                            }
                            auto teamSvc = weakTeam.lock();
                            if (!teamSvc) {
                                return false;
                            }
                            auto const teamId = teamSvc->getPlayerTeamId(playerXuid);
                            return !teamId.empty() && teamSvc->getTeamType(teamId) == *expected;
                        }
                    ));
                } catch (...) {}
            }
        );

        auto teamListener = ll::event::EventBus::getInstance().emplaceListener<TeamChangedEvent>(
            [this](TeamChangedEvent const& ev) {
                std::shared_ptr<sks::ranks::IRankService> svc;
                {
                    std::lock_guard lock{mMutex};
                    svc = mRankService;
                }
                if (!svc) {
                    return;
                }
                try {
                    if (ev.action() == TeamChangeAction::Disbanded || ev.xuid().empty()) {
                        svc->invalidateAll();
                    } else {
                        svc->invalidatePlayer(ev.xuid());
                    }
                } catch (...) {}
            }
        );

        std::lock_guard lock{mMutex};
        mSubscription        = std::move(serviceListener);
        mTeamChangedListener = std::move(teamListener);
    } catch (...) {}
#else
    static_cast<void>(teamService);
#endif
}

void RankBridge::unsubscribe() {
#if SKS_TEAMS_HAS_RANKS_API
    ll::event::ListenerPtr                    serviceListener;
    ll::event::ListenerPtr                    teamListener;
    std::shared_ptr<sks::ranks::IRankService> oldService;
    {
        std::lock_guard lock{mMutex};
        serviceListener = std::move(mSubscription);
        teamListener    = std::move(mTeamChangedListener);
        oldService      = std::move(mRankService);
        mTeamService.reset();
    }
    if (teamListener) {
        try {
            ll::event::EventBus::getInstance().removeListener(teamListener);
        } catch (...) {}
    }
    if (serviceListener) {
        try {
            ll::event::EventBus::getInstance().removeListener(serviceListener);
        } catch (...) {}
    }
    if (oldService) {
        try {
            oldService->unregisterExtensionsByOwner(kModName);
        } catch (...) {}
        oldService.reset();
    }
#endif
}

bool RankBridge::isConnected() const {
#if SKS_TEAMS_HAS_RANKS_API
    std::lock_guard lock{mMutex};
    return mRankService != nullptr;
#else
    return false;
#endif
}

bool RankBridge::canUseTeamCommand(std::string_view xuid) const {
#if SKS_TEAMS_HAS_RANKS_API
    std::shared_ptr<sks::ranks::IRankService> svc;
    {
        std::lock_guard lock{mMutex};
        svc = mRankService;
    }
    if (!svc) {
        return true;
    }
    try {
        return svc->getBool(xuid, kNodeTeamCommand).value_or(true);
    } catch (...) {
        return true;
    }
#else
    static_cast<void>(xuid);
    return true;
#endif
}

bool RankBridge::canCreateParty(std::string_view xuid, bool fallback) const {
#if SKS_TEAMS_HAS_RANKS_API
    std::shared_ptr<sks::ranks::IRankService> svc;
    {
        std::lock_guard lock{mMutex};
        svc = mRankService;
    }
    if (!svc) {
        return fallback;
    }
    try {
        return svc->getBool(xuid, kNodePartyCreate).value_or(fallback);
    } catch (...) {
        return fallback;
    }
#else
    static_cast<void>(xuid);
    return fallback;
#endif
}

int RankBridge::getMaxPartyMembers(std::string_view xuid, int fallback) const {
#if SKS_TEAMS_HAS_RANKS_API
    std::shared_ptr<sks::ranks::IRankService> svc;
    {
        std::lock_guard lock{mMutex};
        svc = mRankService;
    }
    if (!svc) {
        return fallback;
    }
    try {
        return std::max(1, svc->getInt(xuid, kNodePartyMaxMembers).value_or(fallback));
    } catch (...) {
        return fallback;
    }
#else
    static_cast<void>(xuid);
    return fallback;
#endif
}

} // namespace sks::teams
