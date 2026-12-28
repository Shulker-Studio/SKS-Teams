#pragma once

#include "ll/api/io/Logger.h"

#include <filesystem>
#include <memory>
#include <shared_mutex>
#include <string>
#include <string_view>

namespace ll::i18n {
class I18n;
}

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
    TeamsConfigManager();
    ~TeamsConfigManager();

    TeamsConfigManager(TeamsConfigManager const&)            = delete;
    TeamsConfigManager(TeamsConfigManager&&)                 = delete;
    TeamsConfigManager& operator=(TeamsConfigManager const&) = delete;
    TeamsConfigManager& operator=(TeamsConfigManager&&)      = delete;

    bool load(std::filesystem::path const& configPath, ll::io::Logger& logger);
    bool reload(std::filesystem::path const& configPath, ll::io::Logger& logger);
    bool loadLang(std::filesystem::path const& langDir, ll::io::Logger& logger);

    [[nodiscard]] TeamsConfig get() const;
    [[nodiscard]] std::string translate(std::string_view key, std::string_view localeHint = {}) const;

private:
    mutable std::shared_mutex       mMutex;
    TeamsConfig                     mConfig;
    std::unique_ptr<ll::i18n::I18n> mI18n;
};

} // namespace sks::teams
