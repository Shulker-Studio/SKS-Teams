# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Changed
- Upgraded `ITeamService` to `ll::service::ServiceImpl<ITeamService, 2>` with `getTeamOwner` and `getMemberRole` (noting `getMemberRole` can return `TeamRole::Invited`).
- Moved canonical `TeamRole` enum into public header `include/sks/teams/TeamTypes.h`.
- Populated `TeamChangedEvent::xuid()` with `removed.ownerXuid` on `TeamChangeAction::Disbanded` (former owner for `Party`, empty for `Server`).

## [0.1.0] - 2026-12-29

### Added
- **Three-State Team Model**: Unified `Player`, `Party`, and `Server` teams persisted via `SKS-Core` with invite, kick, promote, demote, ownership transfer, leave, and auto-disband flows.
- **Mutual Alliance System**: Two-way ally request, accept, deny, and removal with symmetric persistence.
- **Dynamic Properties & Forms**: Extensible team property registry (`display_name`, `description`, `color`, `free_to_join`, `max_msg_history_size`) integrated with `SKS-Core` UI hub and forms.
- **Team Chat & Commands**: Added `/tc [message]` private team chat/toggle and enum-folded `/team` commands (`create`, `info`, `list`, `join`, `leave`, `invite/kick/promote/demote/transfer`, `settings`, `ally add/accept/deny/del/list`, `server create/del/settings`, `disband`) with `zh_CN` and `en_US` language files.
- **Public Contract & Soft Integration**: Header-only `ITeamService` / `TeamChangedEvent` (`sks-teams-api`), optional `SKS-Ranks` IoC integration (`in_team`, `team_type`), and `sks_team_*` PAPI placeholders.

### Changed
- Initialize `SKS-Teams` repository from `Shulker-Studio/levilamina-mod-template` (AGPL-3.0).
