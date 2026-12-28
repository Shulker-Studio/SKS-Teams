#include "service/RankBridge.h"

#if SKS_TEAMS_HAS_RANKS_API
#include "sks/ranks/IRankService.h"
#include "sks/ranks/RankTypes.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/service/ServiceManager.h"
#endif

#include <algorithm>
#include <string>

namespace sks::teams {

void RankBridge::subscribe() {
#if SKS_TEAMS_HAS_RANKS_API
    try {
        auto listener = ll::service::ServiceManager::getInstance().subscribeService<sks::ranks::IRankService>(
            [this](std::shared_ptr<sks::ranks::IRankService> const& service) {
                std::shared_ptr<sks::ranks::IRankService> oldService;
                {
                    std::lock_guard lock{mMutex};
                    oldService   = std::move(mRankService);
                    mRankService = service;
                }
                oldService.reset();
                if (!service) {
                    return;
                }
                try {
                    service->registerKnownNode(
                        std::string{kNodeTeamCommand},
                        sks::ranks::NodeType::Bool,
                        "true",
                        "SKS-Teams"
                    );
                    service->registerKnownNode(
                        std::string{kNodePartyCreate},
                        sks::ranks::NodeType::Bool,
                        "true",
                        "SKS-Teams"
                    );
                    service->registerKnownNode(
                        std::string{kNodePartyMaxMembers},
                        sks::ranks::NodeType::Int,
                        "8",
                        "SKS-Teams"
                    );
                } catch (...) {}
            }
        );
        std::lock_guard lock{mMutex};
        mSubscription = std::move(listener);
    } catch (...) {}
#endif
}

void RankBridge::unsubscribe() {
#if SKS_TEAMS_HAS_RANKS_API
    ll::event::ListenerPtr                    listener;
    std::shared_ptr<sks::ranks::IRankService> oldService;
    {
        std::lock_guard lock{mMutex};
        listener   = std::move(mSubscription);
        oldService = std::move(mRankService);
    }
    oldService.reset();
    if (listener) {
        try {
            ll::event::EventBus::getInstance().removeListener(listener);
        } catch (...) {}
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
