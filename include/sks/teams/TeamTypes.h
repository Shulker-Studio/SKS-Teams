#pragma once

#include <cstdint>
#include <string>

namespace sks::teams {

enum class TeamType : int32_t {
    Player = 0,
    Party  = 1,
    Server = 2,
};

enum class TeamRole : int32_t {
    Invited = 0,
    Member  = 1,
    Officer = 2,
    Owner   = 3,
};

enum class TeamPropType : uint8_t {
    Bool   = 0,
    Int    = 1,
    String = 2,
    Color  = 3,
};

struct TeamPropertyDef {
    std::string  key;
    TeamPropType type = TeamPropType::String;
    std::string  defaultValue;
    std::string  displayNameKey;
    std::string  descriptionKey;
    std::string  ownerMod;
};

enum class TeamChangeAction : uint8_t {
    Created = 0,
    Disbanded,
    MemberJoined,
    MemberLeft,
    RoleChanged,
    AllyAdded,
    AllyRemoved,
    PropertyChanged,
};

} // namespace sks::teams
