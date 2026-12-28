#pragma once

#include "ll/api/io/Logger.h"

#include <filesystem>
#include <shared_mutex>

namespace sks::teams {

struct TeamsConfig {
    int  version                = 1;
    int  defaultMaxPartyMembers = 8;
    int  inviteExpireSeconds    = 300;
    int  maxMsgHistory          = 50;
    bool allowPartyCreate       = true;
};

class TeamsConfigManager {
public:
    TeamsConfigManager()  = default;
    ~TeamsConfigManager() = default;

    TeamsConfigManager(TeamsConfigManager const&)            = delete;
    TeamsConfigManager(TeamsConfigManager&&)                 = delete;
    TeamsConfigManager& operator=(TeamsConfigManager const&) = delete;
    TeamsConfigManager& operator=(TeamsConfigManager&&)      = delete;

    bool load(std::filesystem::path const& configPath, ll::io::Logger& logger);
    bool reload(std::filesystem::path const& configPath, ll::io::Logger& logger);

    [[nodiscard]] TeamsConfig get() const;

private:
    mutable std::shared_mutex mMutex;
    TeamsConfig               mConfig;
};

} // namespace sks::teams
