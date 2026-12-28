#include "mod/SksTeams.h"

#include "event/TeamChangedEventEmitter.h"
#include "service/TeamService.h"
#include "sks/core/Core.h"
#include "sks/core/DbService.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerJoinEvent.h"
#include "ll/api/mod/RegisterHelper.h"

namespace sks::teams {

SksTeams& SksTeams::getInstance() {
    static SksTeams instance;
    return instance;
}

SksTeams::SksTeams() : mSelf(*ll::mod::NativeMod::current()) {}

SksTeams::~SksTeams() = default;

bool SksTeams::load() {
    auto& logger = getSelf().getLogger();
    logger.debug("Loading...");

    auto const configPath = getSelf().getConfigDir() / "config.json";
    if (!mConfig.load(configPath, logger)) {
        logger.error("Failed to initialize SKS-Teams configuration.");
        return false;
    }

    registerTeamChangedEventEmitter();
    return true;
}

bool SksTeams::enable() {
    auto& logger = getSelf().getLogger();
    logger.debug("Enabling...");

    mTeamService = std::make_shared<TeamService>(mConfig);
    if (auto res = mTeamService->initialize(); !res) {
        logger.error("Failed to initialize TeamService: {}", res.error().message());
        mTeamService.reset();
        return false;
    }

    auto& bus           = ll::event::EventBus::getInstance();
    mPlayerJoinListener = bus.emplaceListener<ll::event::PlayerJoinEvent>(
        [this, &logger](ll::event::PlayerJoinEvent& ev) {
            auto& player = ev.self();
            if (player.isSimulated()) {
                return;
            }
            auto const xuid = player.getXuid();
            if (xuid.empty() || !mTeamService) {
                return;
            }
            if (auto res = mTeamService->ensurePlayerTeam(xuid, player.getRealName()); !res) {
                logger.warn("Failed to ensure personal team for xuid '{}': {}", xuid, res.error().message());
            }
        },
        ll::event::EventPriority::Normal
    );

    return true;
}

bool SksTeams::disable() {
    getSelf().getLogger().debug("Disabling...");

    auto& bus = ll::event::EventBus::getInstance();
    if (mPlayerJoinListener) {
        bus.removeListener(mPlayerJoinListener);
        mPlayerJoinListener.reset();
    }

    sks::core::db().cancelByOwner("SKS-Teams");

    if (mTeamService) {
        mTeamService->shutdown();
        mTeamService.reset();
    }

    return true;
}

} // namespace sks::teams

LL_REGISTER_MOD(sks::teams::SksTeams, sks::teams::SksTeams::getInstance());
