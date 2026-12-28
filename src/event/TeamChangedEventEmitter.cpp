#include "event/TeamChangedEventEmitter.h"

#include "sks/teams/TeamChangedEvent.h"

#include "ll/api/event/Emitter.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/mod/NativeMod.h"

#include <memory>

namespace sks::teams {

namespace {

std::unique_ptr<ll::event::EmitterBase> teamChangedEmitterFactory();

class TeamChangedEventEmitter final : public ll::event::Emitter<teamChangedEmitterFactory, TeamChangedEvent> {};

std::unique_ptr<ll::event::EmitterBase> teamChangedEmitterFactory() {
    return std::make_unique<TeamChangedEventEmitter>();
}

} // namespace

void registerTeamChangedEventEmitter() {
    try {
        auto& bus = ll::event::EventBus::getInstance();
        if (!bus.hasEvent(ll::event::getEventId<TeamChangedEvent>)) {
            bus.setEventEmitter<TeamChangedEvent>(teamChangedEmitterFactory, ll::mod::NativeMod::current());
        }
    } catch (...) {}
}

} // namespace sks::teams
