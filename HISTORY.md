# History of changes

## v0.1.1

- Fix: in v0.1 the game did not start. The board found the game's files but still showed "No complete ROM set found".

## v0.1

- First release: *RoboCop*, from MAME's ROM set, with music, sound effects and voices.
- Two players take turns, each with a controller.
- The DIP switches can be changed in the settings menu. Saving a change restarts the game.
- Boards without PSRAM, such as the Raspberry Pi Pico 2, run the game from flash. The first time the game starts, its data is copied into the board's flash, with a progress screen, and the board restarts into the game. Later starts take a fraction of a second.
- The game also runs from [pico-bootLoader](https://github.com/PicoPlus-devel/pico-bootLoader), including its attract mode.
