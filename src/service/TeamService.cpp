#include "service/TeamService.h"

#include "sks/core/Core.h"
#include "sks/core/IdentityService.h"
#include "sks/teams/TeamChangedEvent.h"

#include "ll/api/event/EventBus.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <mutex>
#include <random>
#include <utility>

namespace sks::teams {

namespace {

constexpr int kMaxPartyIdRetries = 64;

int64_t currentUnixSeconds() {
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

std::string normalizeServerSlug(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (char const c : raw) {
        auto const uch = static_cast<unsigned char>(c);
        if (std::isalnum(uch) != 0) {
            out.push_back(static_cast<char>(std::tolower(uch)));
        } else if (c == '_' || c == '-') {
            out.push_back(c);
        } else {
            return {};
        }
    }
    return out;
}

std::string randomHex8() {
    static constexpr std::array<char, 16> kHex = {
        '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'
    };
    std::random_device rd;
    uint32_t const     val = rd();
    std::string        out;
    out.reserve(8);
    for (int i = 7; i >= 0; --i) {
        out.push_back(kHex[(val >> (i * 4)) & 0xFU]);
    }
    return out;
}

bool isTruthy(std::string_view value) noexcept {
    return value == "true" || value == "1";
}

bool equalsIgnoreCaseAscii(std::string_view lhs, std::string_view rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (size_t i = 0; i < lhs.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(lhs[i])) != std::tolower(static_cast<unsigned char>(rhs[i]))) {
            return false;
        }
    }
    return true;
}

} // namespace

TeamService::TeamService(TeamsConfigManager const& config) : mConfig(config) {}

void TeamService::rebuildActiveIndexLocked() {
    mActiveTeamByXuid.clear();

    // First pass: personal teams (strictly role >= Member).
    for (auto const& [teamId, team] : mTeamsById) {
        if (team.type != TeamType::Player) {
            continue;
        }
        for (auto const& [xuid, member] : team.members) {
            if (!isActiveRole(member.role)) {
                continue;
            }
            mActiveTeamByXuid.insert_or_assign(xuid, teamId);
        }
    }

    // Second pass: party teams override personal teams (strictly role >= Member).
    // ServerTeam is intentionally excluded from active player team indexing.
    for (auto const& [teamId, team] : mTeamsById) {
        if (team.type != TeamType::Party) {
            continue;
        }
        for (auto const& [xuid, member] : team.members) {
            if (!isActiveRole(member.role)) {
                continue;
            }
            mActiveTeamByXuid.insert_or_assign(xuid, teamId);
        }
    }
}

std::string TeamService::resolveActiveTeamIdLocked(std::string_view xuid) const {
    if (xuid.empty()) {
        return {};
    }
    if (auto it = mActiveTeamByXuid.find(std::string{xuid}); it != mActiveTeamByXuid.end()) {
        return it->second;
    }
    return makePlayerTeamId(xuid);
}

size_t TeamService::countActiveMembersLocked(TeamRecord const& team) const {
    size_t count = 0;
    for (auto const& [xuid, member] : team.members) {
        static_cast<void>(xuid);
        if (isActiveRole(member.role)) {
            ++count;
        }
    }
    return count;
}

std::string TeamService::generatePartyIdLocked() const {
    for (int i = 0; i < kMaxPartyIdRetries; ++i) {
        std::string candidate = "t:" + randomHex8();
        if (!mTeamsById.contains(candidate)) {
            return candidate;
        }
    }
    return {};
}

void TeamService::erasePendingAllyForTeamLocked(std::string_view teamId) {
    std::string const idStr{teamId};
    mPendingAllyRequests.erase(idStr);

    for (auto it = mPendingAllyRequests.begin(); it != mPendingAllyRequests.end();) {
        it->second.erase(idStr);
        if (it->second.empty()) {
            it = mPendingAllyRequests.erase(it);
            continue;
        }
        ++it;
    }
}

void TeamService::clearPendingAllyPairLocked(std::string const& teamIdA, std::string const& teamIdB) {
    if (auto it = mPendingAllyRequests.find(teamIdA); it != mPendingAllyRequests.end()) {
        it->second.erase(teamIdB);
        if (it->second.empty()) {
            mPendingAllyRequests.erase(it);
        }
    }
    if (auto it = mPendingAllyRequests.find(teamIdB); it != mPendingAllyRequests.end()) {
        it->second.erase(teamIdA);
        if (it->second.empty()) {
            mPendingAllyRequests.erase(it);
        }
    }
}

std::vector<TeamService::PendingEvent> TeamService::removeTeamFromMemoryLocked(std::string const& teamId) {
    std::vector<PendingEvent> events;
    auto                      teamIt = mTeamsById.find(teamId);
    if (teamIt == mTeamsById.end()) {
        erasePendingAllyForTeamLocked(teamId);
        mInviteExpiresAt.erase(teamId);
        return events;
    }

    TeamRecord removed = std::move(teamIt->second);
    mTeamsById.erase(teamIt);

    // Fallback every active member back to their personal team and emit MemberLeft.
    for (auto const& [xuid, member] : removed.members) {
        if (!isActiveRole(member.role)) {
            continue;
        }
        if (auto activeIt = mActiveTeamByXuid.find(xuid);
            activeIt != mActiveTeamByXuid.end() && activeIt->second == teamId) {
            std::string const personalId = makePlayerTeamId(xuid);
            if (mTeamsById.contains(personalId)) {
                activeIt->second = personalId;
            } else {
                mActiveTeamByXuid.erase(activeIt);
            }
        }
        events.push_back({teamId, xuid, TeamChangeAction::MemberLeft});
    }

    // Remove bidirectional ally links and notify affected allies.
    for (auto const& allyId : removed.allies) {
        if (auto allyIt = mTeamsById.find(allyId); allyIt != mTeamsById.end()) {
            allyIt->second.allies.erase(teamId);
            events.push_back({allyId, {}, TeamChangeAction::AllyRemoved});
        }
    }

    erasePendingAllyForTeamLocked(teamId);
    mInviteExpiresAt.erase(teamId);

    events.push_back({teamId, removed.ownerXuid, TeamChangeAction::Disbanded});
    return events;
}

void TeamService::publishEvents(std::vector<PendingEvent> const& events) {
    auto& bus = ll::event::EventBus::getInstance();
    for (auto const& ev : events) {
        try {
            bus.publish(TeamChangedEvent{ev.teamId, ev.xuid, ev.action});
        } catch (...) {}
    }
}

ll::Expected<> TeamService::initialize() {
    try {
        if (auto migRes = mRepo.migrate(); !migRes) {
            return ll::forwardError(migRes.error());
        }

        auto loadedRes = mRepo.loadAll();
        if (!loadedRes) {
            return ll::forwardError(loadedRes.error());
        }

        auto const cfg = mConfig.get();
        int64_t const now = currentUnixSeconds();

        std::unique_lock lock{mMutex};
        mTeamsById = std::move(loadedRes.value().teams);
        mInviteExpiresAt.clear();
        mPendingAllyRequests.clear();
        rebuildActiveIndexLocked();

        for (auto const& [teamId, team] : mTeamsById) {
            if (team.type != TeamType::Party) {
                continue;
            }
            for (auto const& [xuid, member] : team.members) {
                if (member.role != TeamRole::Invited) {
                    continue;
                }
                int64_t const expiresAt = member.joinedAt + static_cast<int64_t>(cfg.inviteExpireSeconds);
                if (expiresAt > now) {
                    mInviteExpiresAt[teamId][xuid] = expiresAt;
                }
            }
        }
        return {};
    } catch (...) {
        return ll::makeExceptionError();
    }
}

void TeamService::shutdown() {
    try {
        std::unique_lock lock{mMutex};
        mTeamsById.clear();
        mActiveTeamByXuid.clear();
        mInviteExpiresAt.clear();
        mPendingAllyRequests.clear();
    } catch (...) {}
}

ll::Expected<std::string> TeamService::ensurePlayerTeam(std::string_view xuid, std::string_view playerName) {
    try {
        if (xuid.empty()) {
            return ll::makeStringError("Player xuid is empty");
        }

        std::string const personalId = makePlayerTeamId(xuid);
        std::string const xuidStr{xuid};
        std::string const resolvedName =
            !playerName.empty() ? std::string{playerName}
                                : sks::core::identity().resolveNameByXuid(xuid).value_or(std::string{});

        {
            std::shared_lock lock{mMutex};
            if (auto it = mTeamsById.find(personalId); it != mTeamsById.end()) {
                bool const needDisplayName =
                    !resolvedName.empty()
                    && (!it->second.properties.contains(std::string{kPropDisplayName})
                        || it->second.properties.at(std::string{kPropDisplayName}).empty());
                lock.unlock();

                if (needDisplayName) {
                    if (auto propRes = mRepo.setProperty(personalId, kPropDisplayName, resolvedName); propRes) {
                        std::unique_lock wlock{mMutex};
                        if (auto wit = mTeamsById.find(personalId); wit != mTeamsById.end()) {
                            wit->second.properties.insert_or_assign(std::string{kPropDisplayName}, resolvedName);
                        }
                    }
                }
                return personalId;
            }
        }

        int64_t const now = currentUnixSeconds();
        TeamRecord    team{};
        team.teamId    = personalId;
        team.type      = TeamType::Player;
        team.ownerXuid = xuidStr;
        team.createdAt = now;

        TeamMemberRecord owner{};
        owner.xuid     = xuidStr;
        owner.role     = TeamRole::Owner;
        owner.joinedAt = now;

        std::vector<std::pair<std::string, std::string>> initialProps;
        if (!resolvedName.empty()) {
            initialProps.emplace_back(std::string{kPropDisplayName}, resolvedName);
        }

        if (auto createRes = mRepo.createTeamWithOwner(team, owner, initialProps); !createRes) {
            // Re-check in case another call raced to create the same personal team.
            std::shared_lock lock{mMutex};
            if (mTeamsById.contains(personalId)) {
                return personalId;
            }
            return ll::forwardError(createRes.error());
        }

        bool created = false;
        {
            std::unique_lock lock{mMutex};
            if (!mTeamsById.contains(personalId)) {
                for (auto const& [k, v] : initialProps) {
                    team.properties.insert_or_assign(k, v);
                }
                team.members.insert_or_assign(xuidStr, owner);
                mTeamsById.emplace(personalId, std::move(team));
                created = true;
            }
            if (!mActiveTeamByXuid.contains(xuidStr)) {
                mActiveTeamByXuid.emplace(xuidStr, personalId);
            }
        }

        if (created) {
            publishEvents({{personalId, xuidStr, TeamChangeAction::Created}});
        }
        return personalId;
    } catch (...) {
        return ll::makeExceptionError();
    }
}

std::string TeamService::getPlayerTeamId(std::string_view xuid) const {
    try {
        if (xuid.empty()) {
            return {};
        }
        std::shared_lock lock{mMutex};
        return resolveActiveTeamIdLocked(xuid);
    } catch (...) {
        return {};
    }
}

TeamType TeamService::getTeamType(std::string_view teamId) const {
    try {
        if (teamId.empty()) {
            return TeamType::Player;
        }
        std::shared_lock lock{mMutex};
        if (auto it = mTeamsById.find(std::string{teamId}); it != mTeamsById.end()) {
            return it->second.type;
        }
        return inferTeamTypeFromId(teamId);
    } catch (...) {
        return inferTeamTypeFromId(teamId);
    }
}

std::string TeamService::getTeamDisplayName(std::string_view teamId) const {
    try {
        if (teamId.empty()) {
            return {};
        }

        std::string key{teamId};
        TeamType    type = inferTeamTypeFromId(teamId);
        {
            std::shared_lock lock{mMutex};
            if (auto it = mTeamsById.find(key); it != mTeamsById.end()) {
                type = it->second.type;
                if (auto propIt = it->second.properties.find(std::string{kPropDisplayName});
                    propIt != it->second.properties.end() && !propIt->second.empty()) {
                    return propIt->second;
                }
            }
        }

        if (type == TeamType::Player && teamId.starts_with("p:")) {
            if (auto name = sks::core::identity().resolveNameByXuid(teamId.substr(2));
                name.has_value() && !name->empty()) {
                return *name;
            }
        }
        return key;
    } catch (...) {
        return std::string{teamId};
    }
}

std::string TeamService::getTeamColor(std::string_view teamId) const {
    try {
        if (teamId.empty()) {
            return std::string{kDefaultTeamColor};
        }
        {
            std::shared_lock lock{mMutex};
            if (auto it = mTeamsById.find(std::string{teamId}); it != mTeamsById.end()) {
                if (auto propIt = it->second.properties.find(std::string{kPropColor});
                    propIt != it->second.properties.end() && !propIt->second.empty()) {
                    return propIt->second;
                }
            }
        }
        if (auto defaultVal = mPropertyRegistry.getDefaultValue(kPropColor);
            defaultVal.has_value() && !defaultVal->empty()) {
            return *defaultVal;
        }
        return std::string{kDefaultTeamColor};
    } catch (...) {
        return std::string{kDefaultTeamColor};
    }
}

bool TeamService::isSameTeam(std::string_view xuidA, std::string_view xuidB) const {
    try {
        if (xuidA.empty() || xuidB.empty()) {
            return false;
        }
        if (xuidA == xuidB) {
            return true;
        }
        std::shared_lock lock{mMutex};
        return resolveActiveTeamIdLocked(xuidA) == resolveActiveTeamIdLocked(xuidB);
    } catch (...) {
        return false;
    }
}

bool TeamService::isAlly(std::string_view teamIdA, std::string_view teamIdB) const {
    try {
        if (teamIdA.empty() || teamIdB.empty() || teamIdA == teamIdB) {
            return false;
        }
        std::shared_lock lock{mMutex};
        auto const       it = mTeamsById.find(std::string{teamIdA});
        if (it == mTeamsById.end()) {
            return false;
        }
        return it->second.allies.contains(std::string{teamIdB});
    } catch (...) {
        return false;
    }
}

std::optional<std::string> TeamService::getTeamOwner(std::string_view teamId) const {
    try {
        if (teamId.empty()) {
            return std::nullopt;
        }
        std::shared_lock lock{mMutex};
        auto const       it = mTeamsById.find(std::string{teamId});
        if (it == mTeamsById.end() || it->second.ownerXuid.empty()) {
            return std::nullopt;
        }
        return it->second.ownerXuid;
    } catch (...) {
        return std::nullopt;
    }
}

bool TeamService::registerProperty(TeamPropertyDef def) {
    try {
        return mPropertyRegistry.registerProperty(std::move(def));
    } catch (...) {
        return false;
    }
}

std::optional<std::string> TeamService::getProperty(std::string_view teamId, std::string_view key) const {
    try {
        if (teamId.empty() || key.empty()) {
            return std::nullopt;
        }
        std::string const keyStr{key};
        {
            std::shared_lock lock{mMutex};
            if (auto teamIt = mTeamsById.find(std::string{teamId}); teamIt != mTeamsById.end()) {
                if (auto propIt = teamIt->second.properties.find(keyStr); propIt != teamIt->second.properties.end()) {
                    return propIt->second;
                }
            }
        }
        return mPropertyRegistry.getDefaultValue(key);
    } catch (...) {
        return std::nullopt;
    }
}

bool TeamService::setProperty(std::string_view teamId, std::string_view key, std::string_view value) {
    try {
        if (teamId.empty() || key.empty()) {
            return false;
        }
        auto normalized = mPropertyRegistry.validateAndNormalize(key, value);
        if (!normalized) {
            return false;
        }

        std::string const teamIdStr{teamId};
        std::string const keyStr{key};
        std::string       valStr = std::move(normalized.value());

        {
            std::shared_lock lock{mMutex};
            if (!mTeamsById.contains(teamIdStr)) {
                return false;
            }
        }

        if (auto res = mRepo.setProperty(teamIdStr, keyStr, valStr); !res) {
            return false;
        }

        bool updated = false;
        {
            std::unique_lock lock{mMutex};
            if (auto it = mTeamsById.find(teamIdStr); it != mTeamsById.end()) {
                it->second.properties.insert_or_assign(keyStr, std::move(valStr));
                updated = true;
            }
        }

        if (updated) {
            publishEvents({{teamIdStr, {}, TeamChangeAction::PropertyChanged}});
        }
        return updated;
    } catch (...) {
        return false;
    }
}

ll::Expected<std::string> TeamService::createParty(
    std::string_view    creatorXuid,
    std::string_view    displayName,
    std::optional<bool> allowCreateOverride
) {
    try {
        if (creatorXuid.empty()) {
            return ll::makeStringError("Creator xuid is empty");
        }
        if (displayName.empty()) {
            return ll::makeStringError("Party display name cannot be empty");
        }

        auto const cfg         = mConfig.get();
        bool const allowCreate = allowCreateOverride.value_or(cfg.allowPartyCreate);
        if (!allowCreate) {
            return ll::makeStringError("Party creation is not allowed");
        }

        std::string const creatorStr{creatorXuid};
        std::string       partyId;
        {
            std::shared_lock lock{mMutex};
            auto const       activeId = resolveActiveTeamIdLocked(creatorStr);
            if (auto it = mTeamsById.find(activeId); it != mTeamsById.end() && it->second.type == TeamType::Party) {
                return ll::makeStringError("Player is already in a party team");
            }
            partyId = generatePartyIdLocked();
        }
        if (partyId.empty()) {
            return ll::makeStringError("Failed to generate unique party id");
        }

        int64_t const now = currentUnixSeconds();
        TeamRecord    team{};
        team.teamId    = partyId;
        team.type      = TeamType::Party;
        team.ownerXuid = creatorStr;
        team.createdAt = now;

        TeamMemberRecord owner{};
        owner.xuid     = creatorStr;
        owner.role     = TeamRole::Owner;
        owner.joinedAt = now;

        std::vector<std::pair<std::string, std::string>> initialProps{
            {std::string{kPropDisplayName}, std::string{displayName}},
            {std::string{kPropColor}, std::string{kDefaultTeamColor}},
            {std::string{kPropFreeToJoin}, "false"},
        };

        if (auto res = mRepo.createTeamWithOwner(team, owner, initialProps); !res) {
            return ll::forwardError(res.error());
        }

        {
            std::unique_lock lock{mMutex};
            auto const       activeId = resolveActiveTeamIdLocked(creatorStr);
            if (auto it = mTeamsById.find(activeId); it != mTeamsById.end() && it->second.type == TeamType::Party) {
                // Lost a race to another party creation; roll back the newly created DB row.
                lock.unlock();
                static_cast<void>(mRepo.deleteTeam(partyId));
                return ll::makeStringError("Player is already in a party team");
            }
            for (auto const& [k, v] : initialProps) {
                team.properties.insert_or_assign(k, v);
            }
            team.members.insert_or_assign(creatorStr, owner);
            mTeamsById.emplace(partyId, std::move(team));
            mActiveTeamByXuid.insert_or_assign(creatorStr, partyId);
        }

        publishEvents({{partyId, creatorStr, TeamChangeAction::Created}});
        return partyId;
    } catch (...) {
        return ll::makeExceptionError();
    }
}

ll::Expected<std::string> TeamService::createServerTeam(std::string_view slug, std::string_view displayName) {
    try {
        std::string const normalized = normalizeServerSlug(slug);
        if (normalized.empty()) {
            return ll::makeStringError("Invalid server team slug (use letters, digits, '_' or '-')");
        }
        std::string const teamId = makeServerTeamId(normalized);

        {
            std::shared_lock lock{mMutex};
            if (mTeamsById.contains(teamId)) {
                return ll::makeStringError("Server team already exists: " + teamId);
            }
        }

        TeamRecord team{};
        team.teamId    = teamId;
        team.type      = TeamType::Server;
        team.ownerXuid = "";
        team.createdAt = currentUnixSeconds();

        std::string const effectiveName = !displayName.empty() ? std::string{displayName} : normalized;
        std::vector<std::pair<std::string, std::string>> initialProps{
            {std::string{kPropDisplayName}, effectiveName},
            {std::string{kPropColor}, std::string{kDefaultTeamColor}},
            {std::string{kPropFreeToJoin}, "false"},
        };

        if (auto res = mRepo.createTeamWithOwner(team, std::nullopt, initialProps); !res) {
            return ll::forwardError(res.error());
        }

        {
            std::unique_lock lock{mMutex};
            if (mTeamsById.contains(teamId)) {
                return ll::makeStringError("Server team already exists: " + teamId);
            }
            for (auto const& [k, v] : initialProps) {
                team.properties.insert_or_assign(k, v);
            }
            mTeamsById.emplace(teamId, std::move(team));
        }

        publishEvents({{teamId, {}, TeamChangeAction::Created}});
        return teamId;
    } catch (...) {
        return ll::makeExceptionError();
    }
}

ll::Expected<> TeamService::inviteMember(std::string_view actorXuid, std::string_view targetXuid) {
    try {
        if (actorXuid.empty() || targetXuid.empty()) {
            return ll::makeStringError("Actor or target xuid is empty");
        }
        if (actorXuid == targetXuid) {
            return ll::makeStringError("Cannot invite yourself");
        }

        auto const        cfg = mConfig.get();
        std::string const actorStr{actorXuid};
        std::string const targetStr{targetXuid};
        std::string       teamId;
        {
            std::shared_lock lock{mMutex};
            teamId      = resolveActiveTeamIdLocked(actorStr);
            auto teamIt = mTeamsById.find(teamId);
            if (teamIt == mTeamsById.end() || teamIt->second.type != TeamType::Party) {
                return ll::makeStringError("Actor is not in a party team");
            }
            auto actorMemIt = teamIt->second.members.find(actorStr);
            if (actorMemIt == teamIt->second.members.end() || !canManageTeam(actorMemIt->second.role)) {
                return ll::makeStringError("Only party Owner or Officer can invite members");
            }
            if (auto targetMemIt = teamIt->second.members.find(targetStr);
                targetMemIt != teamIt->second.members.end() && isActiveRole(targetMemIt->second.role)) {
                return ll::makeStringError("Target player is already a member of this party");
            }
        }

        int64_t const    now = currentUnixSeconds();
        TeamMemberRecord invite{};
        invite.xuid     = targetStr;
        invite.role     = TeamRole::Invited;
        invite.joinedAt = now;

        if (auto res = mRepo.upsertMember(teamId, invite); !res) {
            return ll::forwardError(res.error());
        }

        {
            std::unique_lock lock{mMutex};
            auto             teamIt = mTeamsById.find(teamId);
            if (teamIt == mTeamsById.end() || teamIt->second.type != TeamType::Party) {
                return ll::makeStringError("Party no longer exists");
            }
            teamIt->second.members.insert_or_assign(targetStr, std::move(invite));
            mInviteExpiresAt[teamId][targetStr] = now + static_cast<int64_t>(cfg.inviteExpireSeconds);
        }
        return {};
    } catch (...) {
        return ll::makeExceptionError();
    }
}

ll::Expected<> TeamService::joinTeam(
    std::string_view   playerXuid,
    std::string_view   teamId,
    std::optional<int> maxMembersOverride
) {
    try {
        if (playerXuid.empty() || teamId.empty()) {
            return ll::makeStringError("Player xuid or team id is empty");
        }

        auto const        cfg        = mConfig.get();
        int const         maxMembers = std::max(1, maxMembersOverride.value_or(cfg.defaultMaxPartyMembers));
        std::string const xuidStr{playerXuid};
        std::string const teamIdStr{teamId};
        int64_t const     now = currentUnixSeconds();

        {
            std::unique_lock lock{mMutex};
            auto             teamIt = mTeamsById.find(teamIdStr);
            if (teamIt == mTeamsById.end()) {
                return ll::makeStringError("Target team does not exist");
            }
            // Strictly forbid joining ServerTeam even if free_to_join is set to true.
            if (teamIt->second.type == TeamType::Server) {
                return ll::makeStringError("Players cannot join server teams");
            }
            if (teamIt->second.type == TeamType::Player) {
                return ll::makeStringError("Players cannot join personal teams");
            }

            auto const activeId = resolveActiveTeamIdLocked(xuidStr);
            if (auto actIt = mTeamsById.find(activeId);
                actIt != mTeamsById.end() && actIt->second.type == TeamType::Party) {
                return ll::makeStringError("Player is already in a party team");
            }

            bool freeToJoin = false;
            if (auto propIt = teamIt->second.properties.find(std::string{kPropFreeToJoin});
                propIt != teamIt->second.properties.end()) {
                freeToJoin = isTruthy(propIt->second);
            }

            bool hasValidInvite = false;
            if (auto expMapIt = mInviteExpiresAt.find(teamIdStr); expMapIt != mInviteExpiresAt.end()) {
                if (auto expIt = expMapIt->second.find(xuidStr); expIt != expMapIt->second.end()) {
                    if (expIt->second > now) {
                        hasValidInvite = true;
                    } else {
                        expMapIt->second.erase(expIt);
                        if (expMapIt->second.empty()) {
                            mInviteExpiresAt.erase(expMapIt);
                        }
                    }
                }
            }

            if (!freeToJoin && !hasValidInvite) {
                return ll::makeStringError("No valid invitation and team is not free to join");
            }

            if (countActiveMembersLocked(teamIt->second) >= static_cast<size_t>(maxMembers)) {
                return ll::makeStringError("Party team is full");
            }
        }

        TeamMemberRecord member{};
        member.xuid     = xuidStr;
        member.role     = TeamRole::Member;
        member.joinedAt = now;

        if (auto res = mRepo.upsertMember(teamIdStr, member); !res) {
            return ll::forwardError(res.error());
        }

        {
            std::unique_lock lock{mMutex};
            auto             teamIt = mTeamsById.find(teamIdStr);
            if (teamIt == mTeamsById.end() || teamIt->second.type != TeamType::Party) {
                return ll::makeStringError("Party no longer exists");
            }
            teamIt->second.members.insert_or_assign(xuidStr, std::move(member));
            mActiveTeamByXuid.insert_or_assign(xuidStr, teamIdStr);
            if (auto expMapIt = mInviteExpiresAt.find(teamIdStr); expMapIt != mInviteExpiresAt.end()) {
                expMapIt->second.erase(xuidStr);
                if (expMapIt->second.empty()) {
                    mInviteExpiresAt.erase(expMapIt);
                }
            }
        }

        publishEvents({{teamIdStr, xuidStr, TeamChangeAction::MemberJoined}});
        return {};
    } catch (...) {
        return ll::makeExceptionError();
    }
}

ll::Expected<> TeamService::kickMember(std::string_view actorXuid, std::string_view targetXuid) {
    try {
        if (actorXuid.empty() || targetXuid.empty()) {
            return ll::makeStringError("Actor or target xuid is empty");
        }
        if (actorXuid == targetXuid) {
            return ll::makeStringError("Cannot kick yourself");
        }

        std::string const actorStr{actorXuid};
        std::string const targetStr{targetXuid};
        std::string       teamId;

        {
            std::shared_lock lock{mMutex};
            teamId      = resolveActiveTeamIdLocked(actorStr);
            auto teamIt = mTeamsById.find(teamId);
            if (teamIt == mTeamsById.end() || teamIt->second.type != TeamType::Party) {
                return ll::makeStringError("Actor is not in a party team");
            }
            auto actorMemIt  = teamIt->second.members.find(actorStr);
            auto targetMemIt = teamIt->second.members.find(targetStr);
            if (actorMemIt == teamIt->second.members.end() || !isActiveRole(actorMemIt->second.role)) {
                return ll::makeStringError("Actor is not an active member of this party");
            }
            if (targetMemIt == teamIt->second.members.end() || !isActiveRole(targetMemIt->second.role)) {
                return ll::makeStringError("Target player is not an active member of this party");
            }
            // Enforce strict hierarchy: actorRole > targetRole.
            if (static_cast<int32_t>(actorMemIt->second.role) <= static_cast<int32_t>(targetMemIt->second.role)) {
                return ll::makeStringError("Insufficient role to kick target member");
            }
        }

        if (auto res = mRepo.removeMember(teamId, targetStr); !res) {
            return ll::forwardError(res.error());
        }

        {
            std::unique_lock lock{mMutex};
            if (auto teamIt = mTeamsById.find(teamId); teamIt != mTeamsById.end()) {
                teamIt->second.members.erase(targetStr);
            }
            if (auto activeIt = mActiveTeamByXuid.find(targetStr);
                activeIt != mActiveTeamByXuid.end() && activeIt->second == teamId) {
                std::string const personalId = makePlayerTeamId(targetStr);
                if (mTeamsById.contains(personalId)) {
                    activeIt->second = personalId;
                } else {
                    mActiveTeamByXuid.erase(activeIt);
                }
            }
        }

        publishEvents({{teamId, targetStr, TeamChangeAction::MemberLeft}});
        return {};
    } catch (...) {
        return ll::makeExceptionError();
    }
}

ll::Expected<> TeamService::promoteMember(std::string_view actorXuid, std::string_view targetXuid) {
    try {
        if (actorXuid.empty() || targetXuid.empty()) {
            return ll::makeStringError("Actor or target xuid is empty");
        }
        if (actorXuid == targetXuid) {
            return ll::makeStringError("Cannot promote yourself");
        }

        std::string const actorStr{actorXuid};
        std::string const targetStr{targetXuid};
        std::string       teamId;

        {
            std::shared_lock lock{mMutex};
            teamId      = resolveActiveTeamIdLocked(actorStr);
            auto teamIt = mTeamsById.find(teamId);
            if (teamIt == mTeamsById.end() || teamIt->second.type != TeamType::Party) {
                return ll::makeStringError("Actor is not in a party team");
            }
            auto actorMemIt  = teamIt->second.members.find(actorStr);
            auto targetMemIt = teamIt->second.members.find(targetStr);
            if (actorMemIt == teamIt->second.members.end() || actorMemIt->second.role != TeamRole::Owner) {
                return ll::makeStringError("Only party Owner can promote members");
            }
            if (targetMemIt == teamIt->second.members.end() || targetMemIt->second.role != TeamRole::Member) {
                return ll::makeStringError("Target player must be a Member to be promoted");
            }
        }

        if (auto res = mRepo.updateMemberRole(teamId, targetStr, TeamRole::Officer); !res) {
            return ll::forwardError(res.error());
        }

        {
            std::unique_lock lock{mMutex};
            if (auto teamIt = mTeamsById.find(teamId); teamIt != mTeamsById.end()) {
                if (auto targetMemIt = teamIt->second.members.find(targetStr);
                    targetMemIt != teamIt->second.members.end()) {
                    targetMemIt->second.role = TeamRole::Officer;
                }
            }
        }

        publishEvents({{teamId, targetStr, TeamChangeAction::RoleChanged}});
        return {};
    } catch (...) {
        return ll::makeExceptionError();
    }
}

ll::Expected<> TeamService::demoteMember(std::string_view actorXuid, std::string_view targetXuid) {
    try {
        if (actorXuid.empty() || targetXuid.empty()) {
            return ll::makeStringError("Actor or target xuid is empty");
        }
        if (actorXuid == targetXuid) {
            return ll::makeStringError("Cannot demote yourself");
        }

        std::string const actorStr{actorXuid};
        std::string const targetStr{targetXuid};
        std::string       teamId;

        {
            std::shared_lock lock{mMutex};
            teamId      = resolveActiveTeamIdLocked(actorStr);
            auto teamIt = mTeamsById.find(teamId);
            if (teamIt == mTeamsById.end() || teamIt->second.type != TeamType::Party) {
                return ll::makeStringError("Actor is not in a party team");
            }
            auto actorMemIt  = teamIt->second.members.find(actorStr);
            auto targetMemIt = teamIt->second.members.find(targetStr);
            if (actorMemIt == teamIt->second.members.end() || actorMemIt->second.role != TeamRole::Owner) {
                return ll::makeStringError("Only party Owner can demote members");
            }
            if (targetMemIt == teamIt->second.members.end() || targetMemIt->second.role != TeamRole::Officer) {
                return ll::makeStringError("Target player must be an Officer to be demoted");
            }
        }

        if (auto res = mRepo.updateMemberRole(teamId, targetStr, TeamRole::Member); !res) {
            return ll::forwardError(res.error());
        }

        {
            std::unique_lock lock{mMutex};
            if (auto teamIt = mTeamsById.find(teamId); teamIt != mTeamsById.end()) {
                if (auto targetMemIt = teamIt->second.members.find(targetStr);
                    targetMemIt != teamIt->second.members.end()) {
                    targetMemIt->second.role = TeamRole::Member;
                }
            }
        }

        publishEvents({{teamId, targetStr, TeamChangeAction::RoleChanged}});
        return {};
    } catch (...) {
        return ll::makeExceptionError();
    }
}

ll::Expected<> TeamService::transferOwnership(std::string_view actorXuid, std::string_view targetXuid) {
    try {
        if (actorXuid.empty() || targetXuid.empty()) {
            return ll::makeStringError("Actor or target xuid is empty");
        }
        if (actorXuid == targetXuid) {
            return ll::makeStringError("Cannot transfer ownership to yourself");
        }

        std::string const actorStr{actorXuid};
        std::string const targetStr{targetXuid};
        std::string       teamId;

        {
            std::shared_lock lock{mMutex};
            teamId      = resolveActiveTeamIdLocked(actorStr);
            auto teamIt = mTeamsById.find(teamId);
            if (teamIt == mTeamsById.end() || teamIt->second.type != TeamType::Party) {
                return ll::makeStringError("Actor is not in a party team");
            }
            auto actorMemIt  = teamIt->second.members.find(actorStr);
            auto targetMemIt = teamIt->second.members.find(targetStr);
            if (actorMemIt == teamIt->second.members.end() || actorMemIt->second.role != TeamRole::Owner) {
                return ll::makeStringError("Only party Owner can transfer ownership");
            }
            if (targetMemIt == teamIt->second.members.end() || !isActiveRole(targetMemIt->second.role)) {
                return ll::makeStringError("Target player must be an active member of this party");
            }
        }

        if (auto res = mRepo.transferOwnership(teamId, actorStr, targetStr); !res) {
            return ll::forwardError(res.error());
        }

        {
            std::unique_lock lock{mMutex};
            if (auto teamIt = mTeamsById.find(teamId); teamIt != mTeamsById.end()) {
                teamIt->second.ownerXuid = targetStr;
                if (auto oldIt = teamIt->second.members.find(actorStr); oldIt != teamIt->second.members.end()) {
                    oldIt->second.role = TeamRole::Officer;
                }
                if (auto newIt = teamIt->second.members.find(targetStr); newIt != teamIt->second.members.end()) {
                    newIt->second.role = TeamRole::Owner;
                }
            }
        }

        publishEvents({
            {teamId, actorStr, TeamChangeAction::RoleChanged},
            {teamId, targetStr, TeamChangeAction::RoleChanged},
        });
        return {};
    } catch (...) {
        return ll::makeExceptionError();
    }
}

ll::Expected<> TeamService::leaveParty(std::string_view playerXuid) {
    try {
        if (playerXuid.empty()) {
            return ll::makeStringError("Player xuid is empty");
        }

        std::string const xuidStr{playerXuid};
        std::string       teamId;
        bool              isOwner = false;
        std::string       successorXuid;

        {
            std::shared_lock lock{mMutex};
            teamId      = resolveActiveTeamIdLocked(xuidStr);
            auto teamIt = mTeamsById.find(teamId);
            if (teamIt == mTeamsById.end() || teamIt->second.type != TeamType::Party) {
                return ll::makeStringError("Player is not in a party team");
            }
            auto memIt = teamIt->second.members.find(xuidStr);
            if (memIt == teamIt->second.members.end() || !isActiveRole(memIt->second.role)) {
                return ll::makeStringError("Player is not an active member of this party");
            }

            isOwner = (memIt->second.role == TeamRole::Owner);
            if (isOwner) {
                TeamMemberRecord const* best = nullptr;
                for (auto const& [candXuid, cand] : teamIt->second.members) {
                    if (candXuid == xuidStr || !isActiveRole(cand.role)) {
                        continue;
                    }
                    if (best == nullptr) {
                        best = &cand;
                        continue;
                    }
                    bool const candIsOfficer = (cand.role == TeamRole::Officer);
                    bool const bestIsOfficer = (best->role == TeamRole::Officer);
                    if (candIsOfficer != bestIsOfficer) {
                        if (candIsOfficer) {
                            best = &cand;
                        }
                    } else if (cand.joinedAt < best->joinedAt
                               || (cand.joinedAt == best->joinedAt && cand.xuid < best->xuid)) {
                        best = &cand;
                    }
                }
                if (best != nullptr) {
                    successorXuid = best->xuid;
                }
            }
        }

        std::vector<PendingEvent> events;
        if (!isOwner) {
            if (auto res = mRepo.removeMember(teamId, xuidStr); !res) {
                return ll::forwardError(res.error());
            }
            std::unique_lock lock{mMutex};
            if (auto teamIt = mTeamsById.find(teamId); teamIt != mTeamsById.end()) {
                teamIt->second.members.erase(xuidStr);
            }
            std::string const personalId = makePlayerTeamId(xuidStr);
            if (mTeamsById.contains(personalId)) {
                mActiveTeamByXuid.insert_or_assign(xuidStr, personalId);
            } else {
                mActiveTeamByXuid.erase(xuidStr);
            }
            events.push_back({teamId, xuidStr, TeamChangeAction::MemberLeft});
        } else if (!successorXuid.empty()) {
            if (auto res = mRepo.transferOwnerAndRemoveMember(teamId, xuidStr, successorXuid); !res) {
                return ll::forwardError(res.error());
            }
            std::unique_lock lock{mMutex};
            if (auto teamIt = mTeamsById.find(teamId); teamIt != mTeamsById.end()) {
                teamIt->second.ownerXuid = successorXuid;
                teamIt->second.members.erase(xuidStr);
                if (auto succIt = teamIt->second.members.find(successorXuid);
                    succIt != teamIt->second.members.end()) {
                    succIt->second.role = TeamRole::Owner;
                }
            }
            std::string const personalId = makePlayerTeamId(xuidStr);
            if (mTeamsById.contains(personalId)) {
                mActiveTeamByXuid.insert_or_assign(xuidStr, personalId);
            } else {
                mActiveTeamByXuid.erase(xuidStr);
            }
            events.push_back({teamId, xuidStr, TeamChangeAction::MemberLeft});
            events.push_back({teamId, successorXuid, TeamChangeAction::RoleChanged});
        } else {
            // Last active member (Owner) leaving: disband the party and clean allies atomically via CASCADE.
            if (auto res = mRepo.deleteTeam(teamId); !res) {
                return ll::forwardError(res.error());
            }
            std::unique_lock lock{mMutex};
            events = removeTeamFromMemoryLocked(teamId);
        }

        publishEvents(events);
        return {};
    } catch (...) {
        return ll::makeExceptionError();
    }
}

ll::Expected<> TeamService::forceDisband(std::string_view teamId) {
    try {
        if (teamId.empty()) {
            return ll::makeStringError("Team id is empty");
        }
        std::string const teamIdStr{teamId};

        {
            std::shared_lock lock{mMutex};
            auto             teamIt = mTeamsById.find(teamIdStr);
            if (teamIt == mTeamsById.end()) {
                return ll::makeStringError("Team does not exist");
            }
            if (teamIt->second.type == TeamType::Player) {
                return ll::makeStringError("Cannot disband personal player teams");
            }
        }

        if (auto res = mRepo.deleteTeam(teamIdStr); !res) {
            return ll::forwardError(res.error());
        }

        std::vector<PendingEvent> events;
        {
            std::unique_lock lock{mMutex};
            events = removeTeamFromMemoryLocked(teamIdStr);
        }

        publishEvents(events);
        return {};
    } catch (...) {
        return ll::makeExceptionError();
    }
}

ll::Expected<> TeamService::requestAlly(std::string_view actorXuid, std::string_view targetTeamId) {
    try {
        if (actorXuid.empty() || targetTeamId.empty()) {
            return ll::makeStringError("Actor xuid or target team id is empty");
        }

        std::string const actorStr{actorXuid};
        std::string const targetStr{targetTeamId};

        std::unique_lock lock{mMutex};
        std::string const fromTeamId = resolveActiveTeamIdLocked(actorStr);
        if (fromTeamId == targetStr) {
            return ll::makeStringError("Cannot ally a team with itself");
        }

        auto fromIt = mTeamsById.find(fromTeamId);
        if (fromIt == mTeamsById.end()) {
            return ll::makeStringError("Actor team does not exist");
        }
        auto actorMemIt = fromIt->second.members.find(actorStr);
        if (actorMemIt == fromIt->second.members.end() || !canManageTeam(actorMemIt->second.role)) {
            return ll::makeStringError("Only Owner or Officer can manage allies");
        }

        auto const targetIt = mTeamsById.find(targetStr);
        if (targetIt == mTeamsById.end()) {
            return ll::makeStringError("Target team does not exist");
        }
        if (targetIt->second.type == TeamType::Server) {
            return ll::makeStringError("Cannot send ally request to a server team");
        }
        if (fromIt->second.allies.contains(targetStr)) {
            return ll::makeStringError("Teams are already allies");
        }

        if (auto toMapIt = mPendingAllyRequests.find(targetStr);
            toMapIt != mPendingAllyRequests.end() && toMapIt->second.contains(fromTeamId)) {
            return ll::makeStringError("Ally request already sent");
        }
        if (auto revMapIt = mPendingAllyRequests.find(fromTeamId);
            revMapIt != mPendingAllyRequests.end() && revMapIt->second.contains(targetStr)) {
            return ll::makeStringError("Target team already sent an ally request; use accept instead");
        }

        PendingAllyRequest req{};
        req.fromTeamId    = fromTeamId;
        req.toTeamId      = targetStr;
        req.requesterXuid = actorStr;
        req.createdAt     = currentUnixSeconds();
        mPendingAllyRequests[targetStr].insert_or_assign(fromTeamId, std::move(req));
        return {};
    } catch (...) {
        return ll::makeExceptionError();
    }
}

ll::Expected<> TeamService::acceptAlly(std::string_view actorXuid, std::string_view requesterTeamId) {
    try {
        if (actorXuid.empty() || requesterTeamId.empty()) {
            return ll::makeStringError("Actor xuid or requester team id is empty");
        }

        std::string const actorStr{actorXuid};
        std::string const reqTeamStr{requesterTeamId};
        std::string       toTeamId;

        {
            std::unique_lock lock{mMutex};
            toTeamId = resolveActiveTeamIdLocked(actorStr);
            if (toTeamId == reqTeamStr) {
                return ll::makeStringError("Cannot ally a team with itself");
            }

            auto toIt = mTeamsById.find(toTeamId);
            if (toIt == mTeamsById.end()) {
                return ll::makeStringError("Actor team does not exist");
            }
            auto actorMemIt = toIt->second.members.find(actorStr);
            if (actorMemIt == toIt->second.members.end() || !canManageTeam(actorMemIt->second.role)) {
                return ll::makeStringError("Only Owner or Officer can manage allies");
            }

            auto reqMapIt = mPendingAllyRequests.find(toTeamId);
            if (reqMapIt == mPendingAllyRequests.end() || !reqMapIt->second.contains(reqTeamStr)) {
                return ll::makeStringError("No pending ally request from this team");
            }

            // Re-verify both teams still exist before accepting.
            if (!mTeamsById.contains(reqTeamStr)) {
                reqMapIt->second.erase(reqTeamStr);
                if (reqMapIt->second.empty()) {
                    mPendingAllyRequests.erase(reqMapIt);
                }
                return ll::makeStringError("Requester team no longer exists");
            }

            if (toIt->second.allies.contains(reqTeamStr)) {
                clearPendingAllyPairLocked(toTeamId, reqTeamStr);
                return ll::makeStringError("Teams are already allies");
            }
        }

        int64_t const now = currentUnixSeconds();
        if (auto res = mRepo.addAllyPair(reqTeamStr, toTeamId, now); !res) {
            return ll::forwardError(res.error());
        }

        {
            std::unique_lock lock{mMutex};
            auto             toIt  = mTeamsById.find(toTeamId);
            auto             reqIt = mTeamsById.find(reqTeamStr);
            clearPendingAllyPairLocked(toTeamId, reqTeamStr);
            if (toIt == mTeamsById.end() || reqIt == mTeamsById.end()) {
                lock.unlock();
                static_cast<void>(mRepo.removeAllyPair(reqTeamStr, toTeamId));
                return ll::makeStringError("One of the teams no longer exists");
            }
            toIt->second.allies.insert(reqTeamStr);
            reqIt->second.allies.insert(toTeamId);
        }

        publishEvents({
            {toTeamId, {}, TeamChangeAction::AllyAdded},
            {reqTeamStr, {}, TeamChangeAction::AllyAdded},
        });
        return {};
    } catch (...) {
        return ll::makeExceptionError();
    }
}

ll::Expected<> TeamService::denyAlly(std::string_view actorXuid, std::string_view requesterTeamId) {
    try {
        if (actorXuid.empty() || requesterTeamId.empty()) {
            return ll::makeStringError("Actor xuid or requester team id is empty");
        }

        std::string const actorStr{actorXuid};
        std::string const reqTeamStr{requesterTeamId};

        std::unique_lock  lock{mMutex};
        std::string const toTeamId = resolveActiveTeamIdLocked(actorStr);
        auto              toIt     = mTeamsById.find(toTeamId);
        if (toIt == mTeamsById.end()) {
            return ll::makeStringError("Actor team does not exist");
        }
        auto actorMemIt = toIt->second.members.find(actorStr);
        if (actorMemIt == toIt->second.members.end() || !canManageTeam(actorMemIt->second.role)) {
            return ll::makeStringError("Only Owner or Officer can manage allies");
        }

        auto reqMapIt = mPendingAllyRequests.find(toTeamId);
        if (reqMapIt == mPendingAllyRequests.end()) {
            return ll::makeStringError("No pending ally request from this team");
        }
        auto reqIt = reqMapIt->second.find(reqTeamStr);
        if (reqIt == reqMapIt->second.end()) {
            return ll::makeStringError("No pending ally request from this team");
        }
        reqMapIt->second.erase(reqIt);
        if (reqMapIt->second.empty()) {
            mPendingAllyRequests.erase(reqMapIt);
        }
        return {};
    } catch (...) {
        return ll::makeExceptionError();
    }
}

ll::Expected<> TeamService::removeAlly(std::string_view actorXuid, std::string_view allyTeamId) {
    try {
        if (actorXuid.empty() || allyTeamId.empty()) {
            return ll::makeStringError("Actor xuid or ally team id is empty");
        }

        std::string const actorStr{actorXuid};
        std::string const allyStr{allyTeamId};
        std::string       teamId;

        {
            std::shared_lock lock{mMutex};
            teamId = resolveActiveTeamIdLocked(actorStr);
            if (teamId == allyStr) {
                return ll::makeStringError("Invalid ally team id");
            }
            auto teamIt = mTeamsById.find(teamId);
            if (teamIt == mTeamsById.end()) {
                return ll::makeStringError("Actor team does not exist");
            }
            auto actorMemIt = teamIt->second.members.find(actorStr);
            if (actorMemIt == teamIt->second.members.end() || !canManageTeam(actorMemIt->second.role)) {
                return ll::makeStringError("Only Owner or Officer can manage allies");
            }
            if (!teamIt->second.allies.contains(allyStr)) {
                return ll::makeStringError("Teams are not allies");
            }
        }

        if (auto res = mRepo.removeAllyPair(teamId, allyStr); !res) {
            return ll::forwardError(res.error());
        }

        {
            std::unique_lock lock{mMutex};
            if (auto teamIt = mTeamsById.find(teamId); teamIt != mTeamsById.end()) {
                teamIt->second.allies.erase(allyStr);
            }
            if (auto allyIt = mTeamsById.find(allyStr); allyIt != mTeamsById.end()) {
                allyIt->second.allies.erase(teamId);
            }
            clearPendingAllyPairLocked(teamId, allyStr);
        }

        publishEvents({
            {teamId, {}, TeamChangeAction::AllyRemoved},
            {allyStr, {}, TeamChangeAction::AllyRemoved},
        });
        return {};
    } catch (...) {
        return ll::makeExceptionError();
    }
}

std::optional<TeamRecord> TeamService::getTeamSnapshot(std::string_view teamId) const {
    try {
        std::shared_lock lock{mMutex};
        if (auto it = mTeamsById.find(std::string{teamId}); it != mTeamsById.end()) {
            return it->second;
        }
        return std::nullopt;
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<TeamRole> TeamService::getMemberRole(std::string_view teamId, std::string_view xuid) const {
    try {
        if (teamId.empty() || xuid.empty()) {
            return std::nullopt;
        }
        std::shared_lock lock{mMutex};
        auto const       teamIt = mTeamsById.find(std::string{teamId});
        if (teamIt == mTeamsById.end()) {
            return std::nullopt;
        }
        auto const memIt = teamIt->second.members.find(std::string{xuid});
        if (memIt == teamIt->second.members.end()) {
            return std::nullopt;
        }
        return memIt->second.role;
    } catch (...) {
        return std::nullopt;
    }
}

std::vector<PendingAllyRequest> TeamService::getIncomingAllyRequests(std::string_view teamId) const {
    try {
        std::vector<PendingAllyRequest> out;
        std::shared_lock                lock{mMutex};
        auto const                      it = mPendingAllyRequests.find(std::string{teamId});
        if (it == mPendingAllyRequests.end()) {
            return out;
        }
        out.reserve(it->second.size());
        for (auto const& [fromId, req] : it->second) {
            static_cast<void>(fromId);
            out.push_back(req);
        }
        return out;
    } catch (...) {
        return {};
    }
}

size_t TeamService::getActiveMemberCount(std::string_view teamId) const {
    try {
        std::shared_lock lock{mMutex};
        auto const       it = mTeamsById.find(std::string{teamId});
        if (it == mTeamsById.end()) {
            return 0;
        }
        return countActiveMembersLocked(it->second);
    } catch (...) {
        return 0;
    }
}

std::vector<TeamRecord> TeamService::listTeams(std::optional<TeamType> typeFilter) const {
    try {
        std::vector<TeamRecord> out;
        std::shared_lock        lock{mMutex};
        for (auto const& [id, team] : mTeamsById) {
            static_cast<void>(id);
            if (typeFilter.has_value() && team.type != *typeFilter) {
                continue;
            }
            out.push_back(team);
        }
        std::ranges::sort(out, [](TeamRecord const& a, TeamRecord const& b) {
            if (a.type != b.type) {
                return static_cast<int32_t>(a.type) < static_cast<int32_t>(b.type);
            }
            return a.teamId < b.teamId;
        });
        return out;
    } catch (...) {
        return {};
    }
}

std::vector<std::string> TeamService::getPendingInvitesForPlayer(std::string_view xuid) {
    try {
        if (xuid.empty()) {
            return {};
        }
        std::string const        xuidStr{xuid};
        int64_t const            now = currentUnixSeconds();
        std::vector<std::string> out;

        std::unique_lock lock{mMutex};
        for (auto mapIt = mInviteExpiresAt.begin(); mapIt != mInviteExpiresAt.end();) {
            auto expIt = mapIt->second.find(xuidStr);
            if (expIt != mapIt->second.end()) {
                if (expIt->second <= now || !mTeamsById.contains(mapIt->first)) {
                    mapIt->second.erase(expIt);
                } else {
                    out.push_back(mapIt->first);
                }
            }
            if (mapIt->second.empty()) {
                mapIt = mInviteExpiresAt.erase(mapIt);
                continue;
            }
            ++mapIt;
        }
        std::ranges::sort(out);
        return out;
    } catch (...) {
        return {};
    }
}

std::optional<std::string> TeamService::resolveTeamId(std::string_view teamIdOrName) const {
    try {
        if (teamIdOrName.empty()) {
            return std::nullopt;
        }
        std::string const query{teamIdOrName};
        std::shared_lock  lock{mMutex};
        if (mTeamsById.contains(query)) {
            return query;
        }
        for (auto const& [id, team] : mTeamsById) {
            if (auto propIt = team.properties.find(std::string{kPropDisplayName});
                propIt != team.properties.end() && equalsIgnoreCaseAscii(propIt->second, query)) {
                return id;
            }
        }
        return std::nullopt;
    } catch (...) {
        return std::nullopt;
    }
}

int TeamService::getTeamMaxMsgHistory(std::string_view teamId) const {
    int const fallback = mConfig.get().maxMsgHistory;
    auto const prop    = getProperty(teamId, kPropMaxMsgHistorySize);
    if (!prop.has_value() || prop->empty()) {
        return fallback;
    }
    int         parsed = fallback;
    char const* begin  = prop->data();
    char const* end    = begin + prop->size();
    auto const [ptr, ec] = std::from_chars(begin, end, parsed);
    if (ec != std::errc{} || ptr != end || parsed < 1) {
        return fallback;
    }
    return parsed;
}

} // namespace sks::teams
