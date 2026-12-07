TenguCon 3.0: TENGU INVADERS
==============
Ready to run: copy tengu_invaders.elf to the SD card root, then
Files -> tengu_invaders.elf -> A. No firmware flashing.

Or put it on the badge's main menu: Tengu Invaders and Tengu Crawler are built
into the Tengu Badge Games firmware, under Games:
https://github.com/RetroOctopus/tengu-badge-games

No badge? Play it in your browser: https://invaders.retrooctopus.com/
(arrows move, Z or Space fires, Up bombs, hold X for the shield, Esc pauses;
buttons and scores are kept in that browser).

First launch: BUTTON SETUP asks once for Up (bomb), Down, Left, Right, Fire/Select,
Shield (B) and Menu (Menu can be ESC or any key). The choice is saved to the SD
card. Coming from the first version, it asks only for Shield and Menu; your
scores and other buttons are kept. Coming from the version where Up was the
barrier and B the bomb, your buttons are kept and simply swap jobs: Up now
bombs and B holds the shield.

Main menu (Up/Down to move, Fire to choose)
  PLAY         the game; Menu pauses it
  HIGH SCORES  top 5 with names
  BUTTONS      redo the button setup
  EXIT GAME    back to the badge's Files menu
Stuck with wrong buttons? Tap any unassigned key 3 times on the menu to
reach BUTTONS.

Pause: press Menu during a game. RESUME carries on (Menu again does too);
END GAME stops there, and a top-5 score still goes on the board.

Name entry: after a top-5 score, type a name (up to 8 characters) on the
QWERTY keyboard. DEL erases, Fire or Enter saves. Without the keyboard,
Up/Down change the last letter, Right adds one, Left erases.

Fire: tap for one shot, or hold for autofire (up to 3 shots on screen).
Holding builds HEAT (bar at the bottom right; ship turns yellow, orange,
then red). About 6 seconds of holding overheats the ship: for 10 seconds
it fires one shot per press with only one shot on screen. Releasing FIRE
cools the ship twice as fast as it heats.

Bomb (Up): you start with one and get another at the start of every second
wave (three at most; the orange icons next to the arrow at the bottom left). It flies up and
bursts on the first thing it touches, or at the top: two hits on everything
within its blast, about five invaders.

Shield (B): hold B to raise an energy shield over your ship. It stops
enemy shots (yours go through), but every shot it stops adds a third of the
heat bar: three with no cooling in between and you overheat, the shield
drops, and you're on single shots until the ship cools. The bottom bar shows
"B: SHIELD" while it's available and OVERHEAT while it isn't.

You lose when an invader touches your ship, when the invaders get down to the
line through the middle of your ship, or when your lives run out.

Bonus mask: now and then a little tengu mask flies across the top. Shoot it
for 50, 100, 150 or 300 points.

Mothership: every tenth wave, a giant flying saucer with a giant tengu mask
fills the top third of the screen. Only the mask (and its long nose) can be
hurt; the saucer is armour. It takes 120 hits at wave 10, 180 at wave 20 and
240 at wave 30 (180, 240 and 320 in the second loop); a bomb on the mask does 8. It sends
its invaders down a group at a time, the next one as soon as you clear a
group, or every 15 seconds regardless (the thin blue bar counts down), until
its load is spent:
  wave 10  5 single rows, then 5 double rows
  wave 20  4 singles, 5 doubles, 3 triples
  wave 30  5 doubles, 5 triples, then a full block
Groups you leave alive get shoved down by the next one, so you can shoot the
saucer for free damage, but not for long. Its invaders drop half as far per
turn as a normal wave's. Once its load is spent it fires spreads from its
nose. When it goes down, its invaders go with it.

Sixty waves: waves 31-60 replay 1-30 with enemy fire 25% faster and the march
10% faster. Clear wave 60 and you've beaten the game.

Saving: buttons and scores live in INVADER.SAV on the SD card (92 bytes).
The firmware exports no file functions to apps, so the game calls the
firmware's own open/read/write at their addresses in firmware build 69d9791.
It first compares the firmware code at those addresses with that build; on
any other firmware it does not call them, and buttons and scores last only
until you exit. Nothing is written to flash. Delete INVADER.SAV to reset.

Enemies
  Green  grunt   10 pts
  Yellow sniper  20 pts  fast shot from whichever sniper is nearest you (wave 2+)
  Purple tank    30 pts  two hits, turns red when damaged (wave 3+)
  Orange diver   40 pts  leaves formation and dives at you, 80 if shot mid-dive (wave 4+)

Difficulty: each wave changes formation (block, pillars, chevron, diamond)
and movement (classic, shear, snake, bob). Enemies speed up as a wave thins
out and fire faster and more shots at once as the waves go, levelling off
from wave 9. Bonus life every 3 waves (max 5). Hits are exact: a shot has to
touch the drawn shape of the ship or invader, not its bounding box.

Drawing: like Tengu Crawler, each frame is composed off-screen in 2x2-pixel
cells and only the cells that changed are sent to the screen, so nothing
flickers.

Badge facts recovered from the firmware dump
  - Key codes are (row << 4) | column, rows and columns counted from 1.
    Keyboard rows 1-4, 14 columns: ESC=0x11, Q=0x22, A=0x33, Z=0x44.
  - badge_draw_text's y is the TOP of the letters (about 7x13 px each).
  - A single fill over roughly 10,000 pixels is partly dropped, so the game
    splits large fills into strips.

Rebuild (optional): build_windows.ps1 or build.sh with Espressif toolchain
esp-15.2.0_20251204. Keep source/text_pad.S last on the command line: ELF
loader 1.3.3 can crash with LoadStoreError if .text is not a multiple of
4 bytes, and the scripts refuse to output such a file.

Status: the first version was confirmed on badge hardware by the owner, including
saving across restarts. This version (bomb, shield, mothership, 60 waves) is
tested on the host only so far.
