#pragma once

#include <string>

class Player;

namespace sks::teams {

void openTeamMainMenu(Player& player);
void openMembersMenu(Player& player, std::string const& teamId);
void openCreatePartyForm(Player& player);
void openInviteForm(Player& player);
void openJoinMenu(Player& player);
void openAlliesMenu(Player& player, std::string const& teamId);
void openSettingsForm(Player& player, std::string const& teamId);
void openTeamListMenu(Player& player);
void openServerTeamsMenu(Player& player);

} // namespace sks::teams
