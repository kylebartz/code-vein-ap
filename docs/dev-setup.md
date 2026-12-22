# Development setup

What testing in the game needs beyond building (README, "Development"): talking to the running
mod, and saves at known points. Everything here works the same on Windows and Linux, with the
tools in [`tools/`](../tools/README.md).

## Talking to the running mod

A development build's hot-reload host takes commands on `127.0.0.1:27050`, on the machine running
the game:

```sh
task host -- status     # the loaded mod, its generation, hooks, last error (JSON)
task host -- reload     # reload the mod now
task host -- log 20     # the last 20 log lines
```

`HOST_PORT=<host>:<port>` points it elsewhere, for example at a port forwarded from the game's
machine (`ssh -L 27050:127.0.0.1:27050 <game machine>`): the host only listens on localhost. Mod
commands will go through the same port (#28).

## Test saves

Tests start from saves at known points, kept as named **save sets** in `local/saves/` (never in
git: they are the game's data, and personal). A set is a copy of the whole `SaveGames` folder,
every account's slots and the mod's `archipelago` folder with them, so a restore brings back the
Archipelago state that belongs to those saves too.

```sh
task saves                                                # list the sets and their notes
task save-backup SAVE_SET=new-game NOTE="after character creation"
task save-restore SAVE_SET=new-game                       # game closed
task save-restore SAVE_SET=_previous                      # undo the last restore
```

- **Where saves are.** On Windows `%LOCALAPPDATA%\CodeVein\Saved\SaveGames`, found
  automatically. Elsewhere give it with `SAVE_DIR=`: under Proton it is
  `<Steam library>/steamapps/compatdata/678960/pfx/drive_c/users/steamuser/AppData/Local/CodeVein/Saved/SaveGames`.
- **Close the game before restoring.** It keeps the loaded save in memory and writes it back.
  Backing up is safe at the title screen.
- **Restoring replaces everything** in `SaveGames` with the set. What was there is kept first as
  the set `_previous` (only the last one).
- **Play offline** (title screen) on test saves, and keep a backup of your own saves as a set
  before testing anything that writes to one (README, "Running a development build").

### Standard sets

The sets the project's tests and research refer to, by name. Make your own from the description:
the note should say the story point, and the character if it matters. A test that needs a set
names it; a new standard set is added here with the change that first needs it.

| Set | Story point | Used for |
|---|---|---|
| `empty` | no saves at all (move or back up the `SaveGames` contents, start the game once, quit at the title screen) | first start, new game, binding a fresh save |
| `new-game` | the first save after character creation, before leaving the starting area | starting from scratch quickly; the first pickups and Mistle |

Story-stage sets come with the story-order study (R1: #11–#13). They are named after the story
symbol the save has just reached, lower-case (`reached_st05`, `boss_st02`, as
`UAppSaveManager::SetGameProgress` names them, docs/scope.md), with `before-` for a save at the
Mistle in front of that point (`before-boss_st02`). Each is added to the table when a study or
test first uses it, with the area and Mistle it starts at.
