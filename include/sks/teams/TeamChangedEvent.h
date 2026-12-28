#pragma once

#include "sks/teams/TeamTypes.h"

#include "ll/api/event/Event.h"
#include "ll/api/event/EventId.h"

#include <string>
#include <utility>

namespace sks::teams {

class TeamChangedEvent final : public ll::event::Event {
public:
    TeamChangedEvent(std::string teamId, std::string xuid, TeamChangeAction action)
    : mTeamId(std::move(teamId)),
      mXuid(std::move(xuid)),
      mAction(action) {}

    [[nodiscard]] std::string const& teamId() const noexcept { return mTeamId; }
    [[nodiscard]] std::string const& xuid() const noexcept { return mXuid; }
    [[nodiscard]] TeamChangeAction   action() const noexcept { return mAction; }

    [[nodiscard]] ll::event::EventId getId() const override { return ll::event::getEventId<TeamChangedEvent>; }

private:
    std::string      mTeamId;
    std::string      mXuid;
    TeamChangeAction mAction;
};

} // namespace sks::teams
