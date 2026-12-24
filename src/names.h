// What a game is told its players are called, for programs that play with each other over a network.
// Copyright (C) 2026 Geoff Woollams. GNU General Public License, version 2 only.
//
// The name is the one that was given, or else one drawn from the list in player_names.txt, which is kept. The players after the
// first have their number behind it: "Otter", "Otter 2". Copies tell each other their names (how they get there is up to the
// program), and one whose name another has takes the next free number while it runs. What it keeps stays as it was.
//
// All functions can be called from any thread, and none waits. Without names_start there are no names.
#ifndef NAMES_H
#define NAMES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    NAMES_LONGEST = 15,   // letters of a name
    NAMES_PLAYERS = 4,
    NAMES_MESSAGE = 128,  // room for what names_say writes
};

typedef struct NamesSetup {
    const char *given;               // NULL or empty: one is drawn
    const char *folder;              // where the drawn one is kept, in a file called player_name
    uint64_t id;                     // this copy's, unlike any other's: the lower one keeps its name if two start at once
    unsigned players;                // bit 0 for player 1, and so on
    void (*log)(const char *line);   // may be NULL
} NamesSetup;

// Letters A to Z, digits and single spaces, a letter first, 15 at most.
bool names_valid(const char *name);

void names_start(const NamesSetup *setup);
// What player 1 to 4 is called now; empty if there is none.
void names_player(int number, char name[NAMES_LONGEST + 1]);
// The game has been told the names: from now on this copy keeps them against one that is only starting.
void names_told(void);
// While it plays with others nothing is changed.
void names_playing(bool playing);

// What to tell the other copies: whenever they are found, now and then after that, and when it isn't the same any more.
// The number of bytes, 0 if there is nothing to tell.
size_t names_say(uint8_t message[NAMES_MESSAGE]);
// What another copy told, whatever it is.
void names_hear(uint64_t id, const uint8_t *message, size_t size);

#ifdef __cplusplus
}
#endif

#endif
