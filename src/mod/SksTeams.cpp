#include "mod/SksTeams.h"

#include "ll/api/mod/RegisterHelper.h"

namespace sks::teams {

SksTeams& SksTeams::getInstance() {
    static SksTeams instance;
    return instance;
}

bool SksTeams::load() {
    getSelf().getLogger().debug("Loading...");
    // Code for loading the mod goes here.
    return true;
}

bool SksTeams::enable() {
    getSelf().getLogger().debug("Enabling...");
    // Code for enabling the mod goes here.
    return true;
}

bool SksTeams::disable() {
    getSelf().getLogger().debug("Disabling...");
    // Code for disabling the mod goes here.
    return true;
}

} // namespace sks::teams

LL_REGISTER_MOD(sks::teams::SksTeams, sks::teams::SksTeams::getInstance());
