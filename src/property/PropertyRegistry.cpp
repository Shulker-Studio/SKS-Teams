#include "property/PropertyRegistry.h"

#include "model/TeamModels.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <mutex>
#include <utility>

namespace sks::teams {

namespace {

constexpr int    kMinMsgHistoryLimit = 1;
constexpr int    kMaxMsgHistoryLimit = 500;
constexpr size_t kMaxStringPropBytes = 256;

std::string toLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char const c : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

bool isValidColorHex(char c) noexcept {
    auto const lower = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return (lower >= '0' && lower <= '9') || (lower >= 'a' && lower <= 'f');
}

} // namespace

PropertyRegistry::PropertyRegistry() { resetBuiltins(); }

void PropertyRegistry::registerBuiltinLocked(TeamPropertyDef def) {
    auto key = def.key;
    if (!mDefs.contains(key)) {
        mOrder.push_back(key);
    }
    mDefs.insert_or_assign(std::move(key), std::move(def));
}

void PropertyRegistry::resetBuiltins() {
    std::unique_lock lock{mMutex};
    mOrder.clear();
    mDefs.clear();

    registerBuiltinLocked(
        TeamPropertyDef{
            std::string{kPropDisplayName},
            TeamPropType::String,
            "",
            "teams.prop.display_name",
            "teams.prop.display_name.desc",
            "SKS-Teams",
        }
    );
    registerBuiltinLocked(
        TeamPropertyDef{
            std::string{kPropDescription},
            TeamPropType::String,
            "",
            "teams.prop.description",
            "teams.prop.description.desc",
            "SKS-Teams",
        }
    );
    registerBuiltinLocked(
        TeamPropertyDef{
            std::string{kPropColor},
            TeamPropType::Color,
            std::string{kDefaultTeamColor},
            "teams.prop.color",
            "teams.prop.color.desc",
            "SKS-Teams",
        }
    );
    registerBuiltinLocked(
        TeamPropertyDef{
            std::string{kPropFreeToJoin},
            TeamPropType::Bool,
            "false",
            "teams.prop.free_to_join",
            "teams.prop.free_to_join.desc",
            "SKS-Teams",
        }
    );
    registerBuiltinLocked(
        TeamPropertyDef{
            std::string{kPropMaxMsgHistorySize},
            TeamPropType::Int,
            "50",
            "teams.prop.max_msg_history_size",
            "teams.prop.max_msg_history_size.desc",
            "SKS-Teams",
        }
    );
}

bool PropertyRegistry::registerProperty(TeamPropertyDef def) {
    if (def.key.empty()) {
        return false;
    }
    std::unique_lock lock{mMutex};
    auto             key = def.key;
    if (!mDefs.contains(key)) {
        mOrder.push_back(key);
    }
    mDefs.insert_or_assign(std::move(key), std::move(def));
    return true;
}

void PropertyRegistry::unregisterByOwner(std::string_view ownerMod) {
    if (ownerMod.empty() || ownerMod == "SKS-Teams") {
        return;
    }
    std::unique_lock lock{mMutex};
    for (auto it = mDefs.begin(); it != mDefs.end();) {
        if (it->second.ownerMod == ownerMod) {
            std::string const key = it->first;
            it                    = mDefs.erase(it);
            std::erase(mOrder, key);
            continue;
        }
        ++it;
    }
}

std::optional<TeamPropertyDef> PropertyRegistry::getDefinition(std::string_view key) const {
    if (key.empty()) {
        return std::nullopt;
    }
    std::shared_lock lock{mMutex};
    if (auto const it = mDefs.find(std::string{key}); it != mDefs.end()) {
        return it->second;
    }
    return std::nullopt;
}

std::optional<std::string> PropertyRegistry::getDefaultValue(std::string_view key) const {
    if (key.empty()) {
        return std::nullopt;
    }
    std::shared_lock lock{mMutex};
    if (auto const it = mDefs.find(std::string{key}); it != mDefs.end()) {
        return it->second.defaultValue;
    }
    return std::nullopt;
}

std::vector<TeamPropertyDef> PropertyRegistry::listAll() const {
    std::shared_lock             lock{mMutex};
    std::vector<TeamPropertyDef> out;
    out.reserve(mOrder.size());
    for (auto const& key : mOrder) {
        if (auto const it = mDefs.find(key); it != mDefs.end()) {
            out.push_back(it->second);
        }
    }
    return out;
}

ll::Expected<std::string> PropertyRegistry::validateAndNormalize(
    std::string_view key,
    std::string_view rawValue
) const {
    auto const defOpt = getDefinition(key);
    if (!defOpt.has_value()) {
        if (rawValue.size() > kMaxStringPropBytes) {
            return ll::makeStringError("Property value exceeds maximum length");
        }
        return std::string{rawValue};
    }

    switch (defOpt->type) {
    case TeamPropType::Bool: {
        auto const lower = toLowerAscii(rawValue);
        if (lower == "true" || lower == "1" || lower == "yes" || lower == "on") {
            return std::string{"true"};
        }
        if (lower == "false" || lower == "0" || lower == "no" || lower == "off") {
            return std::string{"false"};
        }
        return ll::makeStringError("Expected boolean value (true/false)");
    }
    case TeamPropType::Int: {
        int         parsed = 0;
        char const* begin  = rawValue.data();
        char const* end    = begin + rawValue.size();
        auto const [ptr, ec] = std::from_chars(begin, end, parsed);
        if (ec != std::errc{} || ptr != end) {
            return ll::makeStringError("Expected integer value");
        }
        if (key == kPropMaxMsgHistorySize) {
            if (parsed < kMinMsgHistoryLimit || parsed > kMaxMsgHistoryLimit) {
                return ll::makeStringError("Message history limit must be between 1 and 500");
            }
        }
        return std::to_string(parsed);
    }
    case TeamPropType::Color: {
        std::string normalized{rawValue};
        if (normalized.size() == 2 && normalized[0] == '&' && isValidColorHex(normalized[1])) {
            normalized = "§" + std::string{static_cast<char>(std::tolower(static_cast<unsigned char>(normalized[1])))};
            return normalized;
        }
        // UTF-8 encoding of '§' (U+00A7) is 0xC2 0xA7.
        if (normalized.size() == 3 && static_cast<unsigned char>(normalized[0]) == 0xC2
            && static_cast<unsigned char>(normalized[1]) == 0xA7 && isValidColorHex(normalized[2])) {
            normalized[2] = static_cast<char>(std::tolower(static_cast<unsigned char>(normalized[2])));
            return normalized;
        }
        if (normalized.size() == 1 && isValidColorHex(normalized[0])) {
            return "§" + std::string{static_cast<char>(std::tolower(static_cast<unsigned char>(normalized[0])))};
        }
        return ll::makeStringError("Expected valid Minecraft color code (§0-§f)");
    }
    case TeamPropType::String:
    default: {
        if (rawValue.size() > kMaxStringPropBytes) {
            return ll::makeStringError("String value exceeds maximum length (256 bytes)");
        }
        return std::string{rawValue};
    }
    }
}

std::vector<TeamColorOption> const& PropertyRegistry::colorPalette() {
    static std::vector<TeamColorOption> const kPalette = {
        {"§0", "teams.color.0"},
        {"§1", "teams.color.1"},
        {"§2", "teams.color.2"},
        {"§3", "teams.color.3"},
        {"§4", "teams.color.4"},
        {"§5", "teams.color.5"},
        {"§6", "teams.color.6"},
        {"§7", "teams.color.7"},
        {"§8", "teams.color.8"},
        {"§9", "teams.color.9"},
        {"§a", "teams.color.a"},
        {"§b", "teams.color.b"},
        {"§c", "teams.color.c"},
        {"§d", "teams.color.d"},
        {"§e", "teams.color.e"},
        {"§f", "teams.color.f"},
    };
    return kPalette;
}

} // namespace sks::teams
