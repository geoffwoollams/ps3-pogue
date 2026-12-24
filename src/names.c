// See names.h. NAMES_LIST is the path of player_names.txt, which becomes part of the program: one name a line, 10 letters at most.
#define _GNU_SOURCE
#include "names.h"

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

enum {
    DRAWN = 10,       // letters of a drawn name
    COPIES = 256,     // others that are remembered
    FORGET = 60,      // seconds after which one that says nothing is gone
};

__asm__(".pushsection .rodata,\"a\"\n"
        ".globl names_list\n"
        ".hidden names_list\n"
        "names_list:\n"
        ".incbin \"" NAMES_LIST "\"\n"
        ".byte 0\n"
        ".popsection\n");
extern const char names_list[];

typedef char Name[NAMES_LONGEST + 1];

// Who keeps its name: one that plays, then one whose game knows it, then the lower id
typedef enum Stage { CHOOSING, TOLD, PLAYING } Stage;

typedef struct Copy {
    uint64_t id;
    double heard;
    Stage stage;
    int count;
    Name names[NAMES_PLAYERS];
} Copy;

static pthread_mutex_t s_mutex = PTHREAD_MUTEX_INITIALIZER;
static NamesSetup s_setup;
static Name s_base, s_names[NAMES_PLAYERS];
static bool s_told, s_playing;
static Copy s_copies[COPIES];
static int s_count;

static double Seconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

__attribute__((format(printf, 1, 2))) static void Log(const char *format, ...)
{
    if (!s_setup.log) return;
    char line[256];
    va_list values;
    va_start(values, format);
    vsnprintf(line, sizeof line, format, values);
    va_end(values);
    s_setup.log(line);
}

// ---- names

// (not strcasecmp and isalpha, for which the language matters)
static char Lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 'a' - 'A') : c;
}

static bool Same(const char *a, const char *b)
{
    while (*a && Lower(*a) == Lower(*b)) a++, b++;
    return Lower(*a) == Lower(*b);
}

bool names_valid(const char *name)
{
    size_t length = 0;
    char before = ' ';
    for (; name[length]; length++) {
        const char c = Lower(name[length]);
        if (length >= NAMES_LONGEST) return false;
        if (!(c >= 'a' && c <= 'z') && !(length && ((c >= '0' && c <= '9') || (c == ' ' && before != ' ')))) return false;
        before = c;
    }
    return length && before != ' ';
}

// "Otter 2": the name is cut where there is no room for the number
static void Number(Name out, const char *base, int number)
{
    char end[16];
    const int size = number > 1 ? snprintf(end, sizeof end, " %d", number) : (end[0] = 0, 0);
    int length = (int)strnlen(base, NAMES_LONGEST);
    if (length > NAMES_LONGEST - size) length = NAMES_LONGEST - size;
    while (length && base[length - 1] == ' ') length--;
    memcpy(out, base, (size_t)length);
    memcpy(out + length, end, (size_t)size + 1);
}

// ---- one from the list

// A socket's name without a file: one program on this computer can have it at a time, whatever folders it uses, and it is free
// again however that program ends
static bool Claim(const char *name)
{
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    const int length = snprintf(address.sun_path + 1, sizeof address.sun_path - 1, "pogue-player-%s", name);
    const int held = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (held < 0) return true;
    if (bind(held, (const struct sockaddr *)&address, (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + (size_t)length)) &&
        errno == EADDRINUSE) {
        close(held);
        return false;
    }
    return true; // open until the program ends
}

static size_t Line(const char *at)
{
    return strcspn(at, "\n");
}

static bool Listed(const char *name)
{
    const size_t length = strlen(name);
    for (const char *at = names_list; length && *at; at += Line(at) + (at[Line(at)] == '\n'))
        if (Line(at) == length && !memcmp(at, name, length)) return true;
    return false;
}

static void Pick(Name out, size_t count)
{
    uint32_t number = 0;
    if (getrandom(&number, sizeof number, 0) != sizeof number) number = (uint32_t)getpid() * 2654435761u ^ (uint32_t)time(NULL);
    const char *at = names_list;
    for (size_t skip = number % count; skip; skip--) at += Line(at) + 1;
    snprintf(out, sizeof(Name), "%.*s", (int)(Line(at) < DRAWN ? Line(at) : DRAWN), at);
}

static void Draw(Name out, const char *folder)
{
    char path[4096], line[64];
    snprintf(path, sizeof path, "%s/player_name", folder);
    // One a line. There are more when copies that ran at the same time share the folder, or had drawn the same one before
    FILE *file = fopen(path, "re");
    bool found = false;
    while (file && !found && fgets(line, sizeof line, file)) {
        line[Line(line)] = 0;
        found = Listed(line) && Claim(line);
    }
    if (file) fclose(file);
    if (found) {
        snprintf(out, sizeof(Name), "%.*s", DRAWN, line);
        return;
    }
    size_t count = 0;
    for (const char *at = names_list; *at; at += Line(at) + (at[Line(at)] == '\n')) count++;
    for (int tries = 0; tries < 1000; tries++) {
        Pick(out, count);
        if (Claim(out)) break;
    }
    file = fopen(path, "ae");
    if (file) {
        fprintf(file, "%s\n", out);
        fclose(file);
    }
}

// ---- the others

static Stage Now(void)
{
    return s_playing ? PLAYING : s_told ? TOLD : CHOOSING;
}

static bool Before(const Copy *other) // it keeps its name rather than this one
{
    const Stage mine = Now();
    return other->stage != mine ? other->stage > mine : other->id < s_setup.id;
}

static bool Theirs(const char *name, bool any)
{
    for (int i = 0; i < s_count; i++)
        for (int k = 0; k < s_copies[i].count; k++)
            if ((any || Before(&s_copies[i])) && Same(name, s_copies[i].names[k])) return true;
    return false;
}

static bool Ours(const char *name, int but)
{
    for (int i = 0; i < NAMES_PLAYERS; i++)
        if (i != but && Same(name, s_names[i])) return true;
    return false;
}

static void Settle(void)
{
    if (s_playing) return;
    const double now = Seconds();
    for (int i = 0; i < s_count;) {
        if (now - s_copies[i].heard > FORGET) s_copies[i] = s_copies[--s_count];
        else i++;
    }
    for (int i = 0; i < NAMES_PLAYERS; i++) {
        if (!s_names[i][0] || !Theirs(s_names[i], false)) continue;
        Name name;
        int number = i + 1;
        do Number(name, s_base, ++number);
        while (Theirs(name, true) || Ours(name, i));
        Log("%s is another player's name, so player %d is %s", s_names[i], i + 1, name);
        memcpy(s_names[i], name, sizeof name);
    }
}

void names_start(const NamesSetup *setup)
{
    pthread_mutex_lock(&s_mutex);
    s_setup = *setup;
    s_setup.given = s_setup.folder = NULL;
    s_told = s_playing = false;
    s_count = 0;
    memset(s_names, 0, sizeof s_names);
    if (setup->given && names_valid(setup->given)) snprintf(s_base, sizeof s_base, "%s", setup->given);
    else Draw(s_base, setup->folder);
    for (int i = 0; i < NAMES_PLAYERS; i++)
        if (setup->players >> i & 1) Number(s_names[i], s_base, i + 1);
    pthread_mutex_unlock(&s_mutex);
}

void names_player(int number, char name[NAMES_LONGEST + 1])
{
    pthread_mutex_lock(&s_mutex);
    name[0] = 0;
    if (number >= 1 && number <= NAMES_PLAYERS) memcpy(name, s_names[number - 1], sizeof(Name));
    pthread_mutex_unlock(&s_mutex);
}

void names_told(void)
{
    pthread_mutex_lock(&s_mutex);
    s_told = true;
    pthread_mutex_unlock(&s_mutex);
}

void names_playing(bool playing)
{
    pthread_mutex_lock(&s_mutex);
    if (s_playing && !playing) {
        s_playing = false;
        Settle();
    }
    s_playing = playing;
    pthread_mutex_unlock(&s_mutex);
}

// "N1", the stage, how many names, and each with its length before it
size_t names_say(uint8_t message[NAMES_MESSAGE])
{
    size_t size = 0;
    int count = 0;
    pthread_mutex_lock(&s_mutex);
    for (int i = 0; i < NAMES_PLAYERS; i++) {
        const size_t length = strlen(s_names[i]);
        if (!length) continue;
        if (!count++) memcpy(message, "N1", 2), message[2] = (uint8_t)Now(), size = 4;
        message[size++] = (uint8_t)length;
        memcpy(message + size, s_names[i], length);
        size += length;
        message[3] = (uint8_t)count;
    }
    pthread_mutex_unlock(&s_mutex);
    return size;
}

void names_hear(uint64_t id, const uint8_t *message, size_t size)
{
    if (size < 4 || memcmp(message, "N1", 2) || message[2] > PLAYING || !message[3] || message[3] > NAMES_PLAYERS) return;
    Copy copy = {.id = id, .heard = Seconds(), .stage = (Stage)message[2], .count = message[3]};
    size_t at = 4;
    for (int i = 0; i < copy.count; i++) {
        const size_t length = at < size ? message[at++] : 0;
        if (!length || length > NAMES_LONGEST || length > size - at) return;
        memcpy(copy.names[i], message + at, length);
        at += length;
        // (a zero within makes it shorter than it says)
        if (strlen(copy.names[i]) != length || !names_valid(copy.names[i])) return;
    }
    if (at != size) return;
    pthread_mutex_lock(&s_mutex);
    if (id != s_setup.id) {
        int place = 0, oldest = 0;
        for (; place < s_count && s_copies[place].id != id; place++)
            if (s_copies[place].heard < s_copies[oldest].heard) oldest = place;
        if (place == COPIES) place = oldest;
        else if (place == s_count) s_count++;
        s_copies[place] = copy;
        Settle();
    }
    pthread_mutex_unlock(&s_mutex);
}
