/*
 * clock_port_games_config.h - choose which games are built into the firmware.
 *
 * Set a line to 0 to leave that game out (the file compiles to nothing and the
 * menu entry disappears). Rough flash cost with -Os, Cortex-M33: see the table
 * in the notes that came with the games; the engine itself is always built.
 * You can also override any of these from the compiler command line, e.g.
 *   -DGAME_ENABLE_DINO=0
 */
#ifndef CLOCK_PORT_GAMES_CONFIG_H
#define CLOCK_PORT_GAMES_CONFIG_H

#ifndef GAME_ENABLE_BREAKOUT
#define GAME_ENABLE_BREAKOUT    1
#endif
#ifndef GAME_ENABLE_COPTER
#define GAME_ENABLE_COPTER      1
#endif
#ifndef GAME_ENABLE_TETRIS
#define GAME_ENABLE_TETRIS      1
#endif
#ifndef GAME_ENABLE_SNAKE
#define GAME_ENABLE_SNAKE       1
#endif
#ifndef GAME_ENABLE_ASTEROIDS
#define GAME_ENABLE_ASTEROIDS   1
#endif
#ifndef GAME_ENABLE_LANDER
#define GAME_ENABLE_LANDER      1
#endif
#ifndef GAME_ENABLE_PONG
#define GAME_ENABLE_PONG        1
#endif
#ifndef GAME_ENABLE_QIX
#define GAME_ENABLE_QIX         1
#endif
#ifndef GAME_ENABLE_INVADERS
#define GAME_ENABLE_INVADERS    1
#endif
#ifndef GAME_ENABLE_HOPPER
#define GAME_ENABLE_HOPPER      1
#endif
#ifndef GAME_ENABLE_DINO
#define GAME_ENABLE_DINO        1       /* needs the assets folder from t-rex-duino next to game_dino.c */
#endif

#endif
