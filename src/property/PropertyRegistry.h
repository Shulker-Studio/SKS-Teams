#pragma once

#include "sks/teams/TeamTypes.h"

#include "ll/api/Expected.h"

#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace sks::teams {

struct TeamColorOption {
    std::string_view code;
    std::string_view labelKey;
};

class PropertyRegistry {
public:
    PropertyRegistry();
    ~PropertyRegistry() = default;

    PropertyRegistry(PropertyRegistry const&)            = delete;
    PropertyRegistry(PropertyRegistry&&)                 = delete;
    PropertyRegistry& operator=(PropertyRegistry const&) = delete;
    PropertyRegistry& operator=(PropertyRegistry&&)      = delete;

    void resetBuiltins();
    bool registerProperty(TeamPropertyDef def);
    void unregisterByOwner(std::string_view ownerMod);

    [[nodiscard]] std::optional<TeamPropertyDef> getDefinition(std::string_view key) const;
    [[nodiscard]] std::optional<std::string>     getDefaultValue(std::string_view key) const;
    [[nodiscard]] std::vector<TeamPropertyDef>   listAll() const;

    [[nodiscard]] ll::Expected<std::string> validateAndNormalize(std::string_view key, std::string_view rawValue) const;

    [[nodiscard]] static std::vector<TeamColorOption> const& colorPalette();

private:
    void registerBuiltinLocked(TeamPropertyDef def);

    mutable std::shared_mutex                        mMutex;
    std::vector<std::string>                         mOrder;
    std::unordered_map<std::string, TeamPropertyDef> mDefs;
};

} // namespace sks::teams
