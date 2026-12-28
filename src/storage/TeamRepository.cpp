#include "storage/TeamRepository.h"

#include "sks/core/Core.h"
#include "sks/core/DbService.h"
#include "sks/core/Types.h"

#include <variant>

namespace sks::teams {

namespace {

constexpr std::string_view kSchemaV1Sql = R"sql(
CREATE TABLE IF NOT EXISTS sks_teams_teams (
    team_id    TEXT    PRIMARY KEY,
    type       INTEGER NOT NULL,
    owner_xuid TEXT    NOT NULL,
    created_at INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS sks_teams_members (
    team_id   TEXT    NOT NULL,
    xuid      TEXT    NOT NULL,
    role      INTEGER NOT NULL,
    joined_at INTEGER NOT NULL,
    PRIMARY KEY (team_id, xuid),
    FOREIGN KEY (team_id) REFERENCES sks_teams_teams(team_id) ON DELETE CASCADE
);
CREATE INDEX IF NOT EXISTS idx_sks_teams_members_xuid ON sks_teams_members(xuid);

CREATE TABLE IF NOT EXISTS sks_teams_allies (
    team_id      TEXT    NOT NULL,
    ally_team_id TEXT    NOT NULL,
    created_at   INTEGER NOT NULL,
    PRIMARY KEY (team_id, ally_team_id),
    FOREIGN KEY (team_id) REFERENCES sks_teams_teams(team_id) ON DELETE CASCADE,
    FOREIGN KEY (ally_team_id) REFERENCES sks_teams_teams(team_id) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS sks_teams_properties (
    team_id    TEXT NOT NULL,
    prop_key   TEXT NOT NULL,
    prop_value TEXT NOT NULL,
    PRIMARY KEY (team_id, prop_key),
    FOREIGN KEY (team_id) REFERENCES sks_teams_teams(team_id) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS sks_teams_messages (
    id          INTEGER PRIMARY KEY AUTOINCREMENT,
    team_id     TEXT    NOT NULL,
    sender_xuid TEXT    NOT NULL,
    sender_name TEXT    NOT NULL,
    content     TEXT    NOT NULL,
    sent_at     INTEGER NOT NULL,
    FOREIGN KEY (team_id) REFERENCES sks_teams_teams(team_id) ON DELETE CASCADE
);
CREATE INDEX IF NOT EXISTS idx_sks_teams_messages_team ON sks_teams_messages(team_id, id DESC);
)sql";

constexpr std::string_view kSelectTeamsSql =
    "SELECT team_id, type, owner_xuid, created_at FROM sks_teams_teams;";
constexpr std::string_view kSelectMembersSql =
    "SELECT team_id, xuid, role, joined_at FROM sks_teams_members;";
constexpr std::string_view kSelectAlliesSql =
    "SELECT team_id, ally_team_id FROM sks_teams_allies;";
constexpr std::string_view kSelectPropertiesSql =
    "SELECT team_id, prop_key, prop_value FROM sks_teams_properties;";

constexpr std::string_view kInsertTeamSql =
    "INSERT INTO sks_teams_teams (team_id, type, owner_xuid, created_at) VALUES (?1, ?2, ?3, ?4);";
constexpr std::string_view kUpsertMemberSql =
    "INSERT INTO sks_teams_members (team_id, xuid, role, joined_at) VALUES (?1, ?2, ?3, ?4) "
    "ON CONFLICT(team_id, xuid) DO UPDATE SET role = excluded.role, joined_at = excluded.joined_at;";
constexpr std::string_view kUpdateMemberRoleSql =
    "UPDATE sks_teams_members SET role = ?1 WHERE team_id = ?2 AND xuid = ?3;";
constexpr std::string_view kDeleteMemberSql =
    "DELETE FROM sks_teams_members WHERE team_id = ?1 AND xuid = ?2;";
constexpr std::string_view kUpdateOwnerSql =
    "UPDATE sks_teams_teams SET owner_xuid = ?1 WHERE team_id = ?2;";
constexpr std::string_view kDeleteTeamSql =
    "DELETE FROM sks_teams_teams WHERE team_id = ?1;";
constexpr std::string_view kInsertAllySql =
    "INSERT OR IGNORE INTO sks_teams_allies (team_id, ally_team_id, created_at) VALUES (?1, ?2, ?3);";
constexpr std::string_view kDeleteAllySql =
    "DELETE FROM sks_teams_allies WHERE team_id = ?1 AND ally_team_id = ?2;";
constexpr std::string_view kUpsertPropertySql =
    "INSERT INTO sks_teams_properties (team_id, prop_key, prop_value) VALUES (?1, ?2, ?3) "
    "ON CONFLICT(team_id, prop_key) DO UPDATE SET prop_value = excluded.prop_value;";
constexpr std::string_view kInsertMessageSql =
    "INSERT INTO sks_teams_messages (team_id, sender_xuid, sender_name, content, sent_at) "
    "VALUES (?1, ?2, ?3, ?4, ?5);";
constexpr std::string_view kPruneMessagesSql =
    "DELETE FROM sks_teams_messages WHERE team_id = ?1 AND id NOT IN "
    "(SELECT id FROM sks_teams_messages WHERE team_id = ?1 ORDER BY id DESC LIMIT ?2);";

std::string const* getText(sks::core::DbRow const& row, size_t idx) noexcept {
    if (idx >= row.size()) {
        return nullptr;
    }
    return std::get_if<std::string>(&row[idx]);
}

int64_t const* getInt(sks::core::DbRow const& row, size_t idx) noexcept {
    if (idx >= row.size()) {
        return nullptr;
    }
    return std::get_if<int64_t>(&row[idx]);
}

std::optional<TeamType> parseTeamType(int64_t raw) noexcept {
    switch (raw) {
    case 0:
        return TeamType::Player;
    case 1:
        return TeamType::Party;
    case 2:
        return TeamType::Server;
    default:
        return std::nullopt;
    }
}

std::optional<TeamRole> parseTeamRole(int64_t raw) noexcept {
    switch (raw) {
    case 0:
        return TeamRole::Invited;
    case 1:
        return TeamRole::Member;
    case 2:
        return TeamRole::Officer;
    case 3:
        return TeamRole::Owner;
    default:
        return std::nullopt;
    }
}

} // namespace

ll::Expected<> TeamRepository::migrate() {
    return sks::core::db().runMigration("sks-teams", 1, kSchemaV1Sql);
}

ll::Expected<LoadedTeamData> TeamRepository::loadAll() {
    auto&          database = sks::core::db();
    LoadedTeamData data{};

    auto teamsRes = database.query(kSelectTeamsSql);
    if (!teamsRes) {
        return ll::forwardError(teamsRes.error());
    }
    for (auto const& row : teamsRes.value()) {
        auto const* teamIdPtr    = getText(row, 0);
        auto const* typePtr      = getInt(row, 1);
        auto const* ownerXuidPtr = getText(row, 2);
        auto const* createdAtPtr = getInt(row, 3);
        if (teamIdPtr == nullptr || teamIdPtr->empty() || typePtr == nullptr) {
            continue;
        }
        auto const type = parseTeamType(*typePtr);
        if (!type.has_value()) {
            continue;
        }

        TeamRecord record{};
        record.teamId    = *teamIdPtr;
        record.type      = *type;
        record.ownerXuid = ownerXuidPtr != nullptr ? *ownerXuidPtr : std::string{};
        record.createdAt = createdAtPtr != nullptr ? *createdAtPtr : 0;
        data.teams.emplace(record.teamId, std::move(record));
    }

    auto membersRes = database.query(kSelectMembersSql);
    if (!membersRes) {
        return ll::forwardError(membersRes.error());
    }
    for (auto const& row : membersRes.value()) {
        auto const* teamIdPtr   = getText(row, 0);
        auto const* xuidPtr     = getText(row, 1);
        auto const* rolePtr     = getInt(row, 2);
        auto const* joinedAtPtr = getInt(row, 3);
        if (teamIdPtr == nullptr || xuidPtr == nullptr || xuidPtr->empty() || rolePtr == nullptr) {
            continue;
        }
        auto const role = parseTeamRole(*rolePtr);
        if (!role.has_value()) {
            continue;
        }
        auto teamIt = data.teams.find(*teamIdPtr);
        if (teamIt == data.teams.end()) {
            continue;
        }

        TeamMemberRecord member{};
        member.xuid     = *xuidPtr;
        member.role     = *role;
        member.joinedAt = joinedAtPtr != nullptr ? *joinedAtPtr : 0;
        teamIt->second.members.insert_or_assign(member.xuid, std::move(member));
    }

    auto alliesRes = database.query(kSelectAlliesSql);
    if (!alliesRes) {
        return ll::forwardError(alliesRes.error());
    }
    for (auto const& row : alliesRes.value()) {
        auto const* teamIdPtr = getText(row, 0);
        auto const* allyIdPtr = getText(row, 1);
        if (teamIdPtr == nullptr || allyIdPtr == nullptr || *teamIdPtr == *allyIdPtr) {
            continue;
        }
        auto teamIt = data.teams.find(*teamIdPtr);
        auto allyIt = data.teams.find(*allyIdPtr);
        if (teamIt == data.teams.end() || allyIt == data.teams.end()) {
            continue;
        }
        teamIt->second.allies.insert(*allyIdPtr);
        allyIt->second.allies.insert(*teamIdPtr);
    }

    auto propsRes = database.query(kSelectPropertiesSql);
    if (!propsRes) {
        return ll::forwardError(propsRes.error());
    }
    for (auto const& row : propsRes.value()) {
        auto const* teamIdPtr = getText(row, 0);
        auto const* keyPtr    = getText(row, 1);
        auto const* valPtr    = getText(row, 2);
        if (teamIdPtr == nullptr || keyPtr == nullptr || keyPtr->empty()) {
            continue;
        }
        auto teamIt = data.teams.find(*teamIdPtr);
        if (teamIt == data.teams.end()) {
            continue;
        }
        teamIt->second.properties.insert_or_assign(*keyPtr, valPtr != nullptr ? *valPtr : std::string{});
    }

    return data;
}

ll::Expected<> TeamRepository::createTeamWithOwner(
    TeamRecord const&                                       team,
    std::optional<TeamMemberRecord> const&                  ownerMember,
    std::vector<std::pair<std::string, std::string>> const& initialProps
) {
    std::vector<sks::core::DbStatement> stmts;
    stmts.reserve(1 + (ownerMember.has_value() ? 1 : 0) + initialProps.size());

    stmts.push_back(
        {std::string{kInsertTeamSql},
         {team.teamId, static_cast<int64_t>(team.type), team.ownerXuid, team.createdAt}}
    );

    if (ownerMember.has_value()) {
        stmts.push_back(
            {std::string{kUpsertMemberSql},
             {team.teamId,
              ownerMember->xuid,
              static_cast<int64_t>(ownerMember->role),
              ownerMember->joinedAt}}
        );
    }

    for (auto const& [key, value] : initialProps) {
        stmts.push_back({std::string{kUpsertPropertySql}, {team.teamId, key, value}});
    }

    auto res = sks::core::db().executeTransaction(stmts);
    if (!res) {
        return ll::forwardError(res.error());
    }
    return {};
}

ll::Expected<> TeamRepository::upsertMember(std::string_view teamId, TeamMemberRecord const& member) {
    auto res = sks::core::db().execute(
        kUpsertMemberSql,
        {std::string{teamId}, member.xuid, static_cast<int64_t>(member.role), member.joinedAt}
    );
    if (!res) {
        return ll::forwardError(res.error());
    }
    return {};
}

ll::Expected<> TeamRepository::updateMemberRole(std::string_view teamId, std::string_view xuid, TeamRole role) {
    auto res = sks::core::db().execute(
        kUpdateMemberRoleSql,
        {static_cast<int64_t>(role), std::string{teamId}, std::string{xuid}}
    );
    if (!res) {
        return ll::forwardError(res.error());
    }
    return {};
}

ll::Expected<> TeamRepository::removeMember(std::string_view teamId, std::string_view xuid) {
    auto res = sks::core::db().execute(kDeleteMemberSql, {std::string{teamId}, std::string{xuid}});
    if (!res) {
        return ll::forwardError(res.error());
    }
    return {};
}

ll::Expected<> TeamRepository::transferOwnerAndRemoveMember(
    std::string_view teamId,
    std::string_view leavingOwnerXuid,
    std::string_view newOwnerXuid
) {
    std::string const teamIdStr{teamId};
    std::vector<sks::core::DbStatement> stmts;
    stmts.reserve(3);
    stmts.push_back({std::string{kUpdateOwnerSql}, {std::string{newOwnerXuid}, teamIdStr}});
    stmts.push_back(
        {std::string{kUpdateMemberRoleSql},
         {static_cast<int64_t>(TeamRole::Owner), teamIdStr, std::string{newOwnerXuid}}}
    );
    stmts.push_back({std::string{kDeleteMemberSql}, {teamIdStr, std::string{leavingOwnerXuid}}});

    auto res = sks::core::db().executeTransaction(stmts);
    if (!res) {
        return ll::forwardError(res.error());
    }
    return {};
}

ll::Expected<> TeamRepository::transferOwnership(
    std::string_view teamId,
    std::string_view oldOwnerXuid,
    std::string_view newOwnerXuid
) {
    std::string const teamIdStr{teamId};
    std::vector<sks::core::DbStatement> stmts;
    stmts.reserve(3);
    stmts.push_back({std::string{kUpdateOwnerSql}, {std::string{newOwnerXuid}, teamIdStr}});
    stmts.push_back(
        {std::string{kUpdateMemberRoleSql},
         {static_cast<int64_t>(TeamRole::Officer), teamIdStr, std::string{oldOwnerXuid}}}
    );
    stmts.push_back(
        {std::string{kUpdateMemberRoleSql},
         {static_cast<int64_t>(TeamRole::Owner), teamIdStr, std::string{newOwnerXuid}}}
    );

    auto res = sks::core::db().executeTransaction(stmts);
    if (!res) {
        return ll::forwardError(res.error());
    }
    return {};
}

ll::Expected<> TeamRepository::deleteTeam(std::string_view teamId) {
    auto res = sks::core::db().execute(kDeleteTeamSql, {std::string{teamId}});
    if (!res) {
        return ll::forwardError(res.error());
    }
    return {};
}

ll::Expected<> TeamRepository::addAllyPair(std::string_view teamIdA, std::string_view teamIdB, int64_t createdAt) {
    if (teamIdA.empty() || teamIdB.empty() || teamIdA == teamIdB) {
        return ll::makeStringError("Cannot ally a team with itself or an empty team id");
    }
    std::string const a{teamIdA};
    std::string const b{teamIdB};
    std::vector<sks::core::DbStatement> stmts{
        {std::string{kInsertAllySql}, {a, b, createdAt}},
        {std::string{kInsertAllySql}, {b, a, createdAt}},
    };
    auto res = sks::core::db().executeTransaction(stmts);
    if (!res) {
        return ll::forwardError(res.error());
    }
    return {};
}

ll::Expected<> TeamRepository::removeAllyPair(std::string_view teamIdA, std::string_view teamIdB) {
    if (teamIdA.empty() || teamIdB.empty() || teamIdA == teamIdB) {
        return ll::makeStringError("Invalid ally team pair");
    }
    std::string const a{teamIdA};
    std::string const b{teamIdB};
    std::vector<sks::core::DbStatement> stmts{
        {std::string{kDeleteAllySql}, {a, b}},
        {std::string{kDeleteAllySql}, {b, a}},
    };
    auto res = sks::core::db().executeTransaction(stmts);
    if (!res) {
        return ll::forwardError(res.error());
    }
    return {};
}

ll::Expected<> TeamRepository::setProperty(std::string_view teamId, std::string_view key, std::string_view value) {
    auto res = sks::core::db().execute(
        kUpsertPropertySql,
        {std::string{teamId}, std::string{key}, std::string{value}}
    );
    if (!res) {
        return ll::forwardError(res.error());
    }
    return {};
}

void TeamRepository::appendMessageAsync(
    std::string_view teamId,
    std::string_view senderXuid,
    std::string_view senderName,
    std::string_view content,
    int64_t          sentAt,
    int              maxHistory
) {
    std::string const teamIdStr{teamId};
    int64_t const     limit = maxHistory < 1 ? 1 : static_cast<int64_t>(maxHistory);

    std::vector<sks::core::DbStatement> stmts;
    stmts.reserve(2);
    stmts.push_back(
        {std::string{kInsertMessageSql},
         {teamIdStr, std::string{senderXuid}, std::string{senderName}, std::string{content}, sentAt}}
    );
    stmts.push_back({std::string{kPruneMessagesSql}, {teamIdStr, limit}});

    sks::core::db().executeTransactionAsync("SKS-Teams", std::move(stmts), {});
}

} // namespace sks::teams
