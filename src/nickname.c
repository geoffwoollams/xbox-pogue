#include "nickname.h"
#include "names.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

_Static_assert(NICKNAME_MESSAGE == 1 + 8 + NAMES_MESSAGE, "room for the message");

/* UDATA/NICKNAME.XBN on the console's first partition: 50 of these, the newest first, and not a byte more or less */
#define FILE_NAME "NICKNAME.XBN"
typedef struct Nickname {
    uint8_t title[4];               /* the game that wrote it, lowest byte first */
    uint8_t name[64];               /* UTF-16, up to a zero */
} Nickname;
enum { NICKNAMES = 50, MARK_AT = 48 };
static const char MARK[] = "xbox-pogue"; /* behind the zero, where no game looks: this one is ours */

static NicknameSetup s_setup;
static char s_path[PATH_MAX], s_draft[PATH_MAX];
static char s_written[NAMES_LONGEST + 1];
static uint64_t s_id;
static int s_watch = -1;
static bool s_told, s_failed;

/* Whether the game opened the list since the last time */
static bool opened(void)
{
    _Alignas(struct inotify_event) char events[4096];
    bool found = false;
    ssize_t size;
    while (s_watch >= 0 && (size = read(s_watch, events, sizeof(events))) > 0) {
        for (ssize_t at = 0; at < size;) {
            const struct inotify_event *event = (const struct inotify_event *)(events + at);
            found |= event->len && !strcmp(event->name, FILE_NAME);
            at += (ssize_t)sizeof(*event) + event->len;
        }
    }
    return found;
}

static bool ours(const Nickname *n)
{
    return !memcmp(n->name + MARK_AT, MARK, sizeof(MARK));
}

static size_t read_all(Nickname all[NICKNAMES + 1])
{
    const int file = open(s_path, O_RDONLY | O_CLOEXEC);
    const ssize_t size = file < 0 ? 0 : read(file, all, (NICKNAMES + 1) * sizeof(*all));
    if (file >= 0) {
        close(file);
    }
    return size == NICKNAMES * sizeof(*all) ? NICKNAMES : 0; /* (games don't take another size either) */
}

static bool write_all(const Nickname all[NICKNAMES])
{
    /* never half a list: it takes the old one's place when it is whole */
    const int file = open(s_draft, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (file < 0) {
        return false;
    }
    const size_t size = NICKNAMES * sizeof(*all);
    const bool good = write(file, all, size) == (ssize_t)size;
    if (close(file) || !good || rename(s_draft, s_path)) {
        const int why = errno;
        unlink(s_draft);
        errno = why;
        return false;
    }
    return true;
}

static void put(const char *name)
{
    Nickname before[NICKNAMES + 1], all[NICKNAMES] = { 0 };
    s_told |= opened();
    const size_t count = read_all(before);
    (void)opened();                 /* (that was this) */
    for (unsigned i = 0; i < 4; i++) {
        all[0].title[i] = (uint8_t)(s_setup.title >> 8 * i);
    }
    for (unsigned i = 0; name[i]; i++) {
        all[0].name[2 * i] = (uint8_t)name[i];
    }
    memcpy(all[0].name + MARK_AT, MARK, sizeof(MARK));
    size_t to = 1;
    for (size_t i = 0; i < count && to < NICKNAMES; i++) {
        if (!ours(&before[i]) && (before[i].name[0] || before[i].name[1])) {
            all[to++] = before[i];
        }
    }
    snprintf(s_written, sizeof(s_written), "%s", name);
    char line[160];
    if ((count && !memcmp(all, before, sizeof(all))) || write_all(all)) {
        snprintf(line, sizeof(line), "name: %s", name);
    } else if (!s_failed) {
        s_failed = true;
        snprintf(line, sizeof(line), "error name: the list can't be written: %s", strerror(errno));
    } else {
        return;
    }
    s_setup.log(line);
}

void nickname_start(const NicknameSetup *setup)
{
    s_setup = *setup;
    char folder[PATH_MAX - 32];
    snprintf(folder, sizeof(folder), "%s/Partition1/UDATA", setup->hard_disk);
    mkdir(folder, 0755);
    snprintf(s_path, sizeof(s_path), "%s/" FILE_NAME, folder);
    snprintf(s_draft, sizeof(s_draft), "%s/nickname.new", setup->folder);
    if (getrandom(&s_id, sizeof(s_id), 0) != sizeof(s_id)) {
        s_id = (uint64_t)getpid() << 32 ^ (uint64_t)time(NULL);
    }
    const NamesSetup names = { .given = setup->given, .folder = setup->folder, .id = s_id, .players = 1, .log = setup->log };
    names_start(&names);
    s_watch = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (s_watch >= 0) {
        inotify_add_watch(s_watch, folder, IN_OPEN);
    }
    nickname_update(false);
}

void nickname_update(bool linked)
{
    if (opened() || s_told) {
        s_told = true;
        names_told();
    }
    names_playing(linked && s_told);
    char name[NAMES_LONGEST + 1];
    names_player(1, name);
    if (name[0] && strcmp(name, s_written)) {
        put(name);
    }
}

/* How long the rest is, this copy's number, and names.h's message */
size_t nickname_say(uint8_t message[NICKNAME_MESSAGE])
{
    const size_t size = names_say(message + 9);
    if (!size) {
        return 0;
    }
    message[0] = (uint8_t)size;
    for (unsigned i = 0; i < 8; i++) {
        message[1 + i] = (uint8_t)(s_id >> 8 * i);
    }
    return 9 + size;
}

void nickname_hear(const uint8_t *message, size_t size)
{
    if (size < 9 || !message[0] || message[0] > size - 9) {
        return;
    }
    uint64_t id = 0;
    for (unsigned i = 0; i < 8; i++) {
        id |= (uint64_t)message[1 + i] << 8 * i;
    }
    names_hear(id, message + 9, message[0]);
}
