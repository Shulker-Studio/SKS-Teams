#include "mod/SksTeams.h"

#include "chat/TeamChatHandler.h"
#include "command/TeamCommand.h"
#include "event/TeamChangedEventEmitter.h"
#include "service/TeamService.h"
#include "sks/core/Core.h"
#include "sks/core/CoreReloadEvent.h"
#include "sks/core/DbService.h"
#include "sks/core/PlaceholderService.h"
#include "sks/core/Types.h"
#include "sks/core/UiHubService.h"
#include "ui/TeamForms.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerJoinEvent.h"
#include "ll/api/mod/RegisterHelper.h"
#include "ll/api/service/Bedrock.h"
#include "ll/api/service/ServiceManager.h"

#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include <optional>
#include <string>
#include <string_view>

namespace sks::teams {

namespace {

constexpr std::string_view kModName   = "SKS-Teams";
constexpr std::string_view kHubItemId = "teams.main";

} // namespace

SksTeams& SksTeams::getInstance() {
    static SksTeams instance;
    return instance;
}

SksTeams::SksTeams() : mSelf(*ll::mod::NativeMod::current()) {}

SksTeams::~SksTeams() = default;

void SksTeams::registerHubEntry() {
    sks::core::HubEntry entry{};
    entry.ownerMod = std::string{kModName};
    entry.id       = std::string{kHubItemId};
    entry.labelKey = mConfig.translate("teams.hub.entry");
    entry.order    = 10;
    entry.onClick  = [](std::string_view playerXuid) {
        auto level = ll::service::getLevel();
        if (!level) {
            return;
        }
        auto* player = level->findPlayer([playerXuid](Player const& candidate) {
            return candidate.getXuid() == playerXuid;
        });
        if (player != nullptr && !player->isSimulated()) {
            openTeamMainMenu(*player);
        }
    };
    static_cast<void>(sks::core::uiHub().registerEntry(std::move(entry)));
}

void SksTeams::registerPlaceholders() {
    auto&                      papi    = sks::core::placeholder();
    std::weak_ptr<TeamService> weakSvc = mTeamService;

    static_cast<void>(papi.registerPlaceholder(
        kModName,
        "sks_team_id",
        [weakSvc](std::string_view playerXuid, std::string_view) -> std::optional<std::string> {
            if (playerXuid.empty()) {
                return std::nullopt;
            }
            auto svc = weakSvc.lock();
            if (!svc) {
                return std::nullopt;
            }
            auto teamId = svc->getPlayerTeamId(playerXuid);
            if (teamId.empty()) {
                return std::nullopt;
            }
            return teamId;
        }
    ));

    static_cast<void>(papi.registerPlaceholder(
        kModName,
        "sks_team_name",
        [weakSvc](std::string_view playerXuid, std::string_view) -> std::optional<std::string> {
            if (playerXuid.empty()) {
                return std::nullopt;
            }
            auto svc = weakSvc.lock();
            if (!svc) {
                return std::nullopt;
            }
            auto const teamId = svc->getPlayerTeamId(playerXuid);
            if (teamId.empty()) {
                return std::nullopt;
            }
            auto name = svc->getTeamDisplayName(teamId);
            if (name.empty()) {
                return std::nullopt;
            }
            return name;
        }
    ));

    static_cast<void>(papi.registerPlaceholder(
        kModName,
        "sks_team_color",
        [weakSvc](std::string_view playerXuid, std::string_view) -> std::optional<std::string> {
            if (playerXuid.empty()) {
                return std::nullopt;
            }
            auto svc = weakSvc.lock();
            if (!svc) {
                return std::nullopt;
            }
            auto const teamId = svc->getPlayerTeamId(playerXuid);
            if (teamId.empty()) {
                return std::nullopt;
            }
            auto color = svc->getTeamColor(teamId);
            if (color.empty()) {
                return std::string{"§f"};
            }
            return color;
        }
    ));

    static_cast<void>(papi.registerPlaceholder(
        kModName,
        "sks_team_tag",
        [weakSvc](std::string_view playerXuid, std::string_view) -> std::optional<std::string> {
            if (playerXuid.empty()) {
                return std::nullopt;
            }
            auto svc = weakSvc.lock();
            if (!svc) {
                return std::nullopt;
            }
            auto const teamId = svc->getPlayerTeamId(playerXuid);
            if (teamId.empty() || svc->getTeamType(teamId) != TeamType::Party) {
                return std::nullopt;
            }
            auto const name = svc->getTeamDisplayName(teamId);
            if (name.empty()) {
                return std::nullopt;
            }
            auto color = svc->getTeamColor(teamId);
            if (color.empty()) {
                color = "§f";
            }
            return "[" + color + name + "§r] ";
        }
    ));
}

bool SksTeams::load() {
    auto& logger = getSelf().getLogger();
    logger.debug("Loading...");

    auto const configPath = getSelf().getConfigDir() / "config.json";
    if (!mConfig.load(configPath, logger)) {
        logger.error("Failed to initialize SKS-Teams configuration.");
        return false;
    }

    static_cast<void>(mConfig.loadLang(getSelf().getLangDir(), logger));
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

    mChatHandler = std::make_shared<TeamChatHandler>(*mTeamService);
    mChatHandler->enable();

    auto& bus = ll::event::EventBus::getInstance();
    mCoreReloadListener = bus.emplaceListener<sks::core::CoreReloadEvent>(
        [this, &logger](sks::core::CoreReloadEvent&) {
            auto const configPath = getSelf().getConfigDir() / "config.json";
            static_cast<void>(mConfig.reload(configPath, logger));
            static_cast<void>(mConfig.loadLang(getSelf().getLangDir(), logger));
            registerHubEntry();
            logger.info("Reloaded SKS-Teams configuration and language files.");
        }
    );

    mRankBridge.subscribe(mTeamService);
    if (!RankBridge::isApiHeaderAvailable()) {
        logger.info("sks-ranks-api header not present; running with local TeamsConfig defaults.");
    }

    if (!ll::service::ServiceManager::getInstance().registerService(mTeamService)) {
        logger.warn("Failed to register ITeamService with ServiceManager.");
    }

    registerPlaceholders();
    registerHubEntry();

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

    registerTeamCommands();
    return true;
}

bool SksTeams::disable() {
    getSelf().getLogger().debug("Disabling...");

    auto& bus = ll::event::EventBus::getInstance();
    if (mPlayerJoinListener) {
        bus.removeListener(mPlayerJoinListener);
        mPlayerJoinListener.reset();
    }
    if (mCoreReloadListener) {
        bus.removeListener(mCoreReloadListener);
        mCoreReloadListener.reset();
    }

    if (mChatHandler) {
        mChatHandler->disable();
        mChatHandler.reset();
    }

    sks::core::placeholder().unregisterByOwner(kModName);
    mRankBridge.unsubscribe();
    ll::service::ServiceManager::getInstance().unregisterService(getSelf());
    sks::core::uiHub().unregisterByOwner(kModName);
    sks::core::db().cancelByOwner(kModName);

    if (mTeamService) {
        mTeamService->shutdown();
        mTeamService.reset();
    }

    return true;
}

} // namespace sks::teams

LL_REGISTER_MOD(sks::teams::SksTeams, sks::teams::SksTeams::getInstance());
