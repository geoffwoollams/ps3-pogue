// The players' names, without a game. Run by tests/run.sh with an empty folder, in a network of its own, where no other copy is.
#define _GNU_SOURCE
#include "names.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

enum { MOST = 40 };
typedef char Name[NAMES_LONGEST + 1];

extern const char names_list[];
static int s_failed;

static void Check(bool good, const char *what)
{
    if (!good) s_failed++, printf("FAILED: %s\n", what);
}

static const char *Folder(const char *work, const char *name)
{
    static char path[4][600];
    static int next;
    char *out = path[next++ % 4];
    snprintf(out, sizeof path[0], "%s/%s", work, name);
    mkdir(out, 0700);
    return out;
}

static void Write(const char *folder, const char *text)
{
    char path[700];
    snprintf(path, sizeof path, "%s/player_name", folder);
    FILE *file = fopen(path, "w");
    if (!file || fputs(text, file) < 0 || fclose(file)) perror(path), exit(1);
}

static void Start(const char *given, const char *folder, uint64_t id, unsigned players)
{
    const NamesSetup setup = {.given = given, .folder = folder, .id = id, .players = players};
    names_start(&setup);
}

static bool Is(int number, const char *expected)
{
    Name name;
    names_player(number, name);
    if (strcmp(name, expected)) printf("player %d is \"%s\", not \"%s\"\n", number, name, expected);
    return !strcmp(name, expected);
}

// ---- the list

static bool InList(const char *name)
{
    char line[NAMES_LONGEST + 3], first[NAMES_LONGEST + 3];
    snprintf(line, sizeof line, "\n%s\n", name);
    snprintf(first, sizeof first, "%s\n", name);
    return strstr(names_list, line) || !strncmp(names_list, first, strlen(first));
}

static void List(void)
{
    int count = 0;
    char before[16] = "";
    for (const char *at = names_list; *at; count++) {
        const size_t length = strcspn(at, "\n");
        char name[16] = "";
        bool good = length >= 3 && length <= 10 && at[length] == '\n' && at[0] >= 'A' && at[0] <= 'Z';
        for (size_t i = 1; good && i < length; i++) good = at[i] >= 'a' && at[i] <= 'z';
        if (!good) {
            printf("FAILED: line %d of the list\n", count + 1), s_failed++;
            return;
        }
        memcpy(name, at, length);
        if (strcmp(before, name) >= 0 || !names_valid(name)) printf("FAILED: %s isn't in its place\n", name), s_failed++;
        memcpy(before, name, sizeof name);
        at += length + 1;
    }
    Check(count >= 1900, "fewer than 1900 names");
}

// ---- numbers

static void Numbers(void)
{
    const struct {
        const char *given, *second, *fourth;
    } names[] = {
        {"Ann", "Ann 2", "Ann 4"},
        {"Abcdefghijklm", "Abcdefghijklm 2", "Abcdefghijklm 4"},
        {"Abcdefghijklmno", "Abcdefghijklm 2", "Abcdefghijklm 4"},
        {"Abcdefghijkl no", "Abcdefghijkl 2", "Abcdefghijkl 4"},
        {"Abcdefghijk mno", "Abcdefghijk m 2", "Abcdefghijk m 4"},
    };
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        Start(names[i].given, "", 1, 1 | 2 | 8);
        Check(Is(1, names[i].given) && Is(2, names[i].second) && Is(3, "") && Is(4, names[i].fourth), names[i].given);
    }
    Check(names_valid("A") && names_valid("Player 2") && names_valid("Abcdefghijklmno"), "names that can be");
    const char *not[] = {"", " ", " A", "A ", "A  B", "2A", "Abcdefghijklmnop", "Zo\xC3\xAB", "A-B", "A\nB", "A\tB"};
    for (size_t i = 0; i < sizeof not / sizeof *not; i++) Check(!names_valid(not[i]), not[i]);
}

// ---- drawn ones

// What copies with these folders draw when they start at once and all run at the same time
static void Together(const char *const *folders, int count, Name *drawn)
{
    int start[2], said[2], end[2];
    if (pipe(start) || pipe(said) || pipe(end)) perror("pipe"), exit(1);
    fflush(stdout);
    for (int i = 0; i < count; i++) {
        if (fork()) continue;
        struct { int i; Name name; } mine = {.i = i};
        char c;
        close(start[1]), close(end[1]);
        if (read(start[0], &c, 1)) _exit(1);
        Start(NULL, folders[i], (uint64_t)i, 1);
        names_player(1, mine.name);
        if (write(said[1], &mine, sizeof mine) != sizeof mine || read(end[0], &c, 1)) _exit(1);
        _exit(0);
    }
    close(start[0]), close(start[1]), close(said[1]), close(end[0]);
    for (int i = 0; i < count; i++) {
        struct { int i; Name name; } one;
        if (read(said[0], &one, sizeof one) != sizeof one) break;
        memcpy(drawn[one.i], one.name, sizeof(Name));
    }
    close(end[1]), close(said[0]);
    while (wait(NULL) > 0) {}
}

static bool Differ(Name *names, int count)
{
    for (int i = 0; i < count; i++) {
        if (!InList(names[i])) return false;
        for (int k = 0; k < i; k++)
            if (!strcmp(names[i], names[k])) return false;
    }
    return true;
}

static void Drawn(const char *work)
{
    static char paths[MOST][600];
    const char *folders[MOST];
    Name first[MOST] = {0}, again[MOST] = {0}, one[3] = {0}, more[3] = {0};
    for (int i = 0; i < MOST; i++) {
        snprintf(paths[i], sizeof paths[i], "%s/%d", work, i);
        mkdir(paths[i], 0700);
        folders[i] = paths[i];
    }
    Together(folders, MOST, first);
    Check(Differ(first, MOST), "copies that start at once draw the same name");
    Together(folders, MOST, again);
    Check(!memcmp(first, again, sizeof first), "a name isn't kept");
    Together(folders + 3, 1, one);
    Check(!strcmp(one[0], first[3]), "a name isn't kept by one alone");

    for (int i = 0; i < MOST; i++) Write(folders[i], "Otter\n");
    Together(folders, MOST, again);
    int otters = 0;
    for (int i = 0; i < MOST; i++) otters += !strcmp(again[i], "Otter");
    Check(Differ(again, MOST) && otters == 1, "copies that had drawn the same name");

    const char *shared = Folder(work, "shared"), *three[] = {shared, shared, shared};
    memset(one, 0, sizeof one);
    Together(three, 3, one);
    Check(Differ(one, 3), "copies that share a folder have the same name");
    Together(three, 3, more);
    for (int i = 0; i < 3; i++)
        Check(!strcmp(more[0], one[i]) || !strcmp(more[1], one[i]) || !strcmp(more[2], one[i]), "a shared folder's names aren't kept");

    Write(shared, "Nothing like it\n\n\xFF\xFE\nxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\n");
    Together(three, 1, one);
    Check(Differ(one, 1), "a file with something else in it");
    const char *missing[] = {"/nonexistent"};
    Together(missing, 1, one);
    Check(Differ(one, 1), "a folder that isn't there");
}

// ---- others

typedef struct Other {
    uint8_t message[NAMES_MESSAGE];
    size_t size;
} Other;

static Other Says(const char *given, unsigned players, int stage)
{
    Other other;
    Start(given, "", 99, players);
    other.size = names_say(other.message);
    other.message[2] = (uint8_t)stage;
    return other;
}

static void Hear(uint64_t id, const Other *other)
{
    names_hear(id, other->message, other->size);
}

static void Others(void)
{
    const Other ann = Says("Ann", 1, 0), told = Says("aNN", 1, 1), playing = Says("Ann", 1, 2), two = Says("Ann", 3, 1),
                second = Says("Ann 2", 1, 1), long_one = Says("Abcdefghijklmno", 1, 1), three = Says("Ann", 7, 0);
    Start("Ann", "", 5, 1);
    Hear(9, &ann);
    Check(Is(1, "Ann"), "the lower number keeps its name");
    Hear(4, &ann);
    Check(Is(1, "Ann 2"), "the higher one doesn't");
    Hear(4, &second);
    Check(Is(1, "Ann 3"), "and goes on when that is taken too");

    Start("Ann", "", 5, 1);
    Hear(9, &told);
    Check(Is(1, "Ann 2"), "one that is only starting makes way, whatever its number and the letters' case");
    Start("Ann", "", 5, 1);
    names_told();
    Hear(4, &ann);
    Check(Is(1, "Ann"), "one whose game knows the name keeps it");
    Hear(4, &told);
    Check(Is(1, "Ann 2"), "unless both do");
    Start("Ann", "", 5, 1);
    names_playing(true);
    Hear(4, &told), Hear(3, &playing);
    Check(Is(1, "Ann"), "nothing changes during a match");
    names_playing(false);
    Check(Is(1, "Ann 2"), "but after it");

    Start("Ann", "", 5, 3);
    Hear(9, &two);
    Check(Is(1, "Ann 3") && Is(2, "Ann 4"), "two and two");
    Start("Ann", "", 5, 2 | 1);
    Hear(9, &second);
    Check(Is(1, "Ann") && Is(2, "Ann 3"), "only the one that is taken changes");
    Start("Ann", "", 5, 15);
    Hear(1, &three);
    Check(Is(1, "Ann 5") && Is(2, "Ann 6") && Is(3, "Ann 7") && Is(4, "Ann 4"), "four and three");
    Start("Abcdefghijklmno", "", 5, 1);
    Hear(9, &long_one);
    Check(Is(1, "Abcdefghijklm 2"), "a long one");
    Start("Ann", "", 5, 1);
    Hear(5, &told);
    Check(Is(1, "Ann"), "its own message");

    // Both sides of every pair and every order of what they hear end with names that differ
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++) {
            const unsigned players[] = {1, 3, 15};
            Other mine = Says("Ann", players[a], 0), theirs = Says("Ann", players[b], 0);
            for (int round = 0; round < 4; round++) {
                Start("Ann", "", 1, players[a]);
                Hear(2, &theirs);
                mine.size = names_say(mine.message);
                Start("Ann", "", 2, players[b]);
                Hear(1, &mine);
                theirs.size = names_say(theirs.message);
            }
            Start("Ann", "", 1, players[a]);
            Hear(2, &theirs);
            Name one, other;
            bool differ = true;
            Name first[4];
            for (int i = 0; i < 4; i++) names_player(i + 1, first[i]);
            Start("Ann", "", 2, players[b]);
            Hear(1, &mine);
            for (int i = 0; i < 4; i++)
                for (int k = 0; k < 4; k++) {
                    memcpy(one, first[i], sizeof one);
                    names_player(k + 1, other);
                    differ &= !*one || strcmp(one, other);
                }
            Check(differ, "a pair with the same name");
        }

    // What isn't a message
    Start("Ann", "", 5, 1);
    const struct {
        const char *bytes;
        size_t size;
    } bad[] = {
        {"", 0}, {"N1", 2}, {"N1\1\1", 4}, {"N1\1\1\3", 5}, {"N1\1\1\3An", 7}, {"N1\1\1\3Ann!", 9}, {"N1\1\0\3Ann", 8}, {"N1\1\5\3Ann", 8},
        {"N1\3\1\3Ann", 8}, {"N2\1\1\3Ann", 8}, {"N1\1\2\3Ann", 8}, {"N1\1\2\3Ann\0", 9}, {"N1\1\2\3Ann\3A\0n", 12},
        {"N1\1\2\3Ann\20Abcdefghijklmnop", 25}, {"N1\1\2\3Ann\377An", 11}, {"N1\1\2\3Ann\3 An", 12}, {"N1\1\2\3Ann\3A\nB", 12},
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) names_hear(1 + i, (const uint8_t *)bad[i].bytes, bad[i].size);
    Check(Is(1, "Ann"), "nonsense changes nothing");
    srand(1);
    for (int i = 0; i < 200000; i++) {
        Other other = two;
        for (int k = rand() % 3 + 1; k; k--) other.message[(size_t)rand() % other.size] = (uint8_t)rand();
        other.size -= (size_t)rand() % 3 ? 0 : (size_t)rand() % other.size;
        // (a copy that ends exactly there, for what reads too far)
        uint8_t *exact = malloc(other.size ? other.size : 1);
        memcpy(exact, other.message, other.size);
        names_hear((uint64_t)rand(), exact, other.size);
        free(exact);
        if (i % 1000) continue;
        Name name;
        names_player(1, name);
        if (!names_valid(name)) Check(false, "a name after nonsense");
    }
    // Many others, each with a number of the name
    Start("Ann", "", 100000, 15);
    for (uint64_t i = 1; i <= 2000; i++) {
        char given[16];
        snprintf(given, sizeof given, "Ann %d", (int)i);
        Other other = {.size = 5 + strlen(given)};
        memcpy(other.message, "N1\1\1", 4);
        other.message[4] = (uint8_t)strlen(given);
        memcpy(other.message + 5, given, strlen(given));
        Hear(i, &other);
    }
    Name names[4];
    for (int i = 0; i < 4; i++) names_player(i + 1, names[i]), Check(names_valid(names[i]), "a name among many");
}

int main(int argc, char **argv)
{
    List();
    Numbers();
    Others();
    Drawn(argc > 1 ? argv[1] : ".");
    return s_failed != 0;
}
