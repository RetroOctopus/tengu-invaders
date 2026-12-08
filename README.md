# TENGU INVADERS

A Space-Invaders-style game for the TenguCon 3.0 badge (ESP32-S3): sixty waves,
a bomb, an energy shield, and every tenth wave a giant tengu mask on a flying
saucer.

## Ways to play it

**From the SD card:** copy `tengu_invaders.elf` to the root of the SD card, then
on the badge go to Files -> `tengu_invaders.elf` -> A. No firmware flashing.

**On the badge's main menu:** Tengu Invaders and Tengu Crawler are built into
the Tengu Badge Games firmware, under **Games**. No SD card needed, and it saves
inside the badge. Get it, with the flashing steps (backup first), here:
[github.com/RetroOctopus/tengu-badge-games](https://github.com/RetroOctopus/tengu-badge-games)

**In your browser:** [invaders.retrooctopus.com](https://invaders.retrooctopus.com/),
no badge needed (arrows move, Z or Space fires, Up bombs, hold X for the shield,
Esc pauses).

## Getting started

The first time, BUTTON SETUP asks once for Up (bomb), Down, Left, Right,
Fire/Select, Shield (B) and Menu (Menu can be ESC or any key). Coming from an
older version, it asks only for what's new and keeps your scores.

Main menu (Up/Down to move, Fire to choose): PLAY, HIGH SCORES, BUTTONS, EXIT
GAME. Stuck with wrong buttons? Tap any unassigned key 3 times on the menu to
reach BUTTONS. Menu pauses a game: RESUME, or END GAME (a top-5 score still goes
on the board).

## How it plays

- **Fire:** tap for one shot, or hold for autofire. Holding builds HEAT (the bar
  at the bottom right); about 6 seconds of it overheats the ship, and for 10
  seconds it fires one shot per press.
- **Bomb (Up):** you start with one and get another every second wave (three at
  most). It bursts on the first thing it touches: two hits on everything in its
  blast, about five invaders.
- **Shield (B):** hold B to raise an energy shield over your ship. It stops enemy
  shots, but each one adds heat; overheat and the shield drops. The bottom bar
  shows "B: SHIELD" while it's ready and OVERHEAT while it isn't.
- **Bonus mask:** now and then a little tengu mask flies across the top. Shoot it
  for 50 to 300 points.
- **Mothership:** every tenth wave, a giant saucer with a tengu mask fills the
  top of the screen. Only the mask and its long nose can be hurt. It sends its
  invaders down a group at a time, and once they're spent it fires spreads from
  its nose.
- **Sixty waves:** waves 31-60 replay 1-30 with faster fire and a faster march.
  Clear wave 60 and you've beaten the game.

You lose when an invader touches your ship, reaches your line, or your lives
run out.

| Enemy | Points | |
|---|---|---|
| Green grunt | 10 | |
| Yellow sniper | 20 | fast shot from the sniper nearest you (wave 2+) |
| Purple tank | 30 | two hits, turns red when damaged (wave 3+) |
| Orange diver | 40 | dives at you, 80 if shot mid-dive (wave 4+) |

## Saving

Buttons and the top 5 scores are saved:

- **SD card version:** in `INVADER.SAV` on the SD card. It runs on the official
  firmware build 69d9791; on other firmware it still runs but doesn't save.
  Delete `INVADER.SAV` to reset.
- **Main-menu version (Tengu Badge Games):** inside the badge, separate from
  `INVADER.SAV`.

## Related

- [Tengu Badge Games](https://github.com/RetroOctopus/tengu-badge-games): the
  badge firmware with this game and Tengu Crawler on a Games menu.
- [Tengu Crawler](https://github.com/RetroOctopus/tengu-crawler), a side-view
  dungeon crawl for the same badge.

## Credits and license

Game, code and pixel art by RetroOctopus ("Will"):
[RetroOctopus.com](https://retrooctopus.com), [github.com/RetroOctopus](https://github.com/RetroOctopus).
MIT licensed. Original code and pixel art; no assets from other games.
