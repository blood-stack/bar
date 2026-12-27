/* MPRIS media provider. Policy here; parent owns glyphs, layout and drawing. */
#include "bar.h"

#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>

#define OBJECT "/org/mpris/MediaPlayer2"
#define PLAYER_IFACE "org.mpris.MediaPlayer2.Player"
#define PROPS_IFACE "org.freedesktop.DBus.Properties"
#define DBUS_NAME "org.freedesktop.DBus"
#define DBUS_PATH "/org/freedesktop/DBus"

#define SPOTIFY_NAME "org.mpris.MediaPlayer2.spotify"
#define MPV_NAME "org.mpris.MediaPlayer2.mpv"
#define CHROMIUM_NAME "org.mpris.MediaPlayer2.chromium"
#define CHROME_NAME "org.mpris.MediaPlayer2.chrome"

#define FLAVIBOT_SUFFIX ".local/share/flavibot-chrome"
#define FLAVIBOT_TITLE "FlaviBot - Music Player"
#define FLAVIBOT_ARTIST "FlaviBot"
#define FLAVIBOT_PAGE_TITLE "Music Player"

#define MEDIA_MAX_PLAYERS 24
#define MEDIA_NAME_MAX 128
#define MEDIA_OWNER_MAX 64
#define MEDIA_TITLE_MAX 256
#define MEDIA_ARTIST_MAX 256
#define MEDIA_TRACK_MAX 192
#define MEDIA_TEXT_MAX 640
#define MEDIA_ARGS_MAX 64
#define MEDIA_ARG_MAX 256

#define MEDIA_CALL_TIMEOUT_MS 1200
#define MEDIA_REFRESH_STALL_US (3500LL * 1000)
#define CLICK_MAX_AGE_US (15LL * 1000 * 1000)
#define MEDIA_COALESCE_US (150LL * 1000)

#define MEDIA_RANK_NONE (-1000)

#define CAP_CONTROL (1u << 0)
#define CAP_PAUSE (1u << 1)
#define CAP_PLAY (1u << 2)
#define CAP_PREVIOUS (1u << 3)
#define CAP_NEXT (1u << 4)

typedef struct {
    char name[MEDIA_NAME_MAX];
    char owner[MEDIA_OWNER_MAX];
    char title[MEDIA_TITLE_MAX];
    char artist[MEDIA_ARTIST_MAX];
    char track[MEDIA_TRACK_MAX];
    char status[16];
    unsigned caps;
    int rank;
} MediaPlayer;

typedef struct {
    gboolean valid;
    char name[MEDIA_NAME_MAX];
    char owner[MEDIA_OWNER_MAX];
    char title[MEDIA_TITLE_MAX];
    char artist[MEDIA_ARTIST_MAX];
    char track[MEDIA_TRACK_MAX];
    gint64 at;
} MediaDisplay;

enum {
    MEDIA_ACTION_NONE = 0,
    MEDIA_ACTION_PLAY_PAUSE = 1,
    MEDIA_ACTION_PREVIOUS = 2,
    MEDIA_ACTION_NEXT = 3,
};

typedef struct {
    guint gen;
    gint64 start;
    GCancellable *cancel;
    MediaPlayer players[MEDIA_MAX_PLAYERS];
    int count;
    int pending;
    gboolean list_done;
} MediaRefresh;

typedef struct {
    MediaRefresh *refresh;
    char name[MEDIA_NAME_MAX];
    char owner[MEDIA_OWNER_MAX];
} MediaCall;

typedef struct {
    MediaDisplay display;
    int button;
} MediaClick;

static GDBusConnection *media_conn;
static guint media_name_sub;
static guint media_prop_ids[MEDIA_MAX_PLAYERS];
static char media_prop_owners[MEDIA_MAX_PLAYERS][MEDIA_OWNER_MAX];

static guint media_gen;
static gboolean media_refreshing;
static gboolean media_refresh_pending;
static gint64 media_refresh_start;
static GCancellable *media_refresh_cancel;

static MediaPlayer media_players[MEDIA_MAX_PLAYERS];
static int media_count;
static int media_selected = -1;
static int media_now;
static char media_label[MEDIA_TEXT_MAX];
static MediaDisplay media_displayed;

static void media_request_refresh(void);
static void media_properties_changed(GDBusConnection *connection, const char *sender,
                                     const char *path, const char *iface,
                                     const char *signal, GVariant *parameters,
                                     gpointer user);

/* ---------- pure policy seams ---------- */

static int media_rank(const char *name)
{
    size_t len;

    if (!name)
        return MEDIA_RANK_NONE;
    len = strlen(MPV_NAME);
    if (strcmp(name, MPV_NAME) == 0 || (strncmp(name, MPV_NAME, len) == 0 && name[len] == '.'))
        return -1;
    len = strlen(CHROMIUM_NAME);
    if (strcmp(name, CHROMIUM_NAME) == 0 || (strncmp(name, CHROMIUM_NAME, len) == 0 && name[len] == '.'))
        return 0;
    len = strlen(CHROME_NAME);
    if (strcmp(name, CHROME_NAME) == 0 || (strncmp(name, CHROME_NAME, len) == 0 && name[len] == '.'))
        return 0;
    if (strcmp(name, SPOTIFY_NAME) == 0)
        return 1;
    return MEDIA_RANK_NONE;
}

static gboolean media_owner_valid(const char *owner)
{
    const char *p;

    if (!owner || owner[0] != ':')
        return FALSE;
    p = owner + 1;
    if (!g_ascii_isdigit(*p))
        return FALSE;
    while (g_ascii_isdigit(*p))
        p++;
    if (*p == 0)
        return FALSE;
    p++; /* the reference pattern admits one arbitrary separator */
    if (!g_ascii_isdigit(*p))
        return FALSE;
    while (g_ascii_isdigit(*p))
        p++;
    return *p == 0;
}

static gboolean media_char_allowed(gunichar c)
{
    return (c >= 0x20 && c <= 0xd7ff) || (c >= 0xe000 && c <= 0xfffd)
        || (c >= 0x10000 && c <= 0x10ffff);
}

/* Collapse whitespace, drop invalid UTF-8 and non-Pango controls. Plain text,
 * never markup: escaping belongs to the parent. */
static void media_text(char *dst, size_t cap, const char *src)
{
    size_t out = 0;
    gboolean space = FALSE;
    const char *p = src;

    if (!dst || cap == 0)
        return;
    if (!src) {
        dst[0] = 0;
        return;
    }
    while (*p) {
        gunichar c = g_utf8_get_char_validated(p, -1);
        const char *next = g_utf8_next_char(p);
        int width;
        char utf8[8];

        if (c == (gunichar)-1 || c == (gunichar)-2) {
            p++; /* invalid byte: skip, keep output valid UTF-8 */
            continue;
        }
        if (g_unichar_isspace(c)) {
            if (out)
                space = TRUE;
            p = next;
            continue;
        }
        if (!media_char_allowed(c)) {
            p = next;
            continue;
        }
        if (space) {
            if (out + 1 >= cap)
                break;
            dst[out++] = ' ';
            space = FALSE;
        }
        width = (int)(next - p);
        if (width <= 0 || width > (int)sizeof utf8)
            break;
        memcpy(utf8, p, (size_t)width);
        if (out + (size_t)width >= cap)
            break;
        memcpy(dst + out, utf8, (size_t)width);
        out += (size_t)width;
        p = next;
    }
    dst[out] = 0;
}

static gboolean media_parse(const char *name, const char *owner, GVariant *props, MediaPlayer *out)
{
    const gchar *status = NULL;
    const gchar *title = NULL;
    const gchar *item;
    GVariant *meta = NULL;
    GVariant *artists = NULL;
    GVariant *trackv = NULL;
    GVariantIter iter;
    char artists_joined[MEDIA_ARTIST_MAX];
    size_t used = 0;
    gboolean flag;
    int rank;

    if (!props || !out || !name || !owner)
        return FALSE;
    rank = media_rank(name);
    if (rank == MEDIA_RANK_NONE)
        return FALSE;
    if (!media_owner_valid(owner))
        return FALSE;
    if (!g_variant_is_of_type(props, G_VARIANT_TYPE("a{sv}")))
        return FALSE;
    if (!g_variant_lookup(props, "PlaybackStatus", "&s", &status))
        return FALSE;
    if (!status || (strcmp(status, "Playing") != 0 && strcmp(status, "Paused") != 0))
        return FALSE;

    meta = g_variant_lookup_value(props, "Metadata", G_VARIANT_TYPE("a{sv}"));
    if (!meta)
        return FALSE;
    if (!g_variant_lookup(meta, "xesam:title", "&s", &title)) {
        g_variant_unref(meta);
        return FALSE;
    }

    memset(out, 0, sizeof *out);
    media_text(out->title, sizeof out->title, title);
    if (!out->title[0]) {
        g_variant_unref(meta);
        return FALSE;
    }

    artists = g_variant_lookup_value(meta, "xesam:artist", G_VARIANT_TYPE("as"));
    if (artists) {
        g_variant_iter_init(&iter, artists);
        while (g_variant_iter_next(&iter, "&s", &item)) {
            char clean[MEDIA_ARTIST_MAX];
            size_t need;

            media_text(clean, sizeof clean, item);
            if (!clean[0])
                continue;
            need = strlen(clean);
            if (used + need + 3 >= sizeof artists_joined)
                break;
            if (used) {
                artists_joined[used++] = ',';
                artists_joined[used++] = ' ';
            }
            memcpy(artists_joined + used, clean, need);
            used += need;
        }
        g_variant_unref(artists);
    }
    artists_joined[used] = 0;
    g_strlcpy(out->artist, artists_joined, sizeof out->artist);

    trackv = g_variant_lookup_value(meta, "mpris:trackid", G_VARIANT_TYPE_OBJECT_PATH);
    if (!trackv)
        trackv = g_variant_lookup_value(meta, "mpris:trackid", G_VARIANT_TYPE_STRING);
    if (trackv) {
        media_text(out->track, sizeof out->track, g_variant_get_string(trackv, NULL));
        g_variant_unref(trackv);
    }
    g_variant_unref(meta);

    if (rank == 0) {
        if (strcmp(out->title, FLAVIBOT_TITLE) == 0
            || (strcmp(out->title, FLAVIBOT_PAGE_TITLE) == 0
                && strcmp(out->artist, FLAVIBOT_ARTIST) == 0))
            return FALSE;
    }

    g_strlcpy(out->name, name, sizeof out->name);
    g_strlcpy(out->owner, owner, sizeof out->owner);
    g_strlcpy(out->status, status, sizeof out->status);
    out->rank = rank;

    flag = FALSE;
    if (g_variant_lookup(props, "CanControl", "b", &flag) && flag)
        out->caps |= CAP_CONTROL;
    flag = FALSE;
    if (g_variant_lookup(props, "CanPause", "b", &flag) && flag)
        out->caps |= CAP_PAUSE;
    flag = FALSE;
    if (g_variant_lookup(props, "CanPlay", "b", &flag) && flag)
        out->caps |= CAP_PLAY;
    flag = FALSE;
    if (g_variant_lookup(props, "CanGoPrevious", "b", &flag) && flag)
        out->caps |= CAP_PREVIOUS;
    flag = FALSE;
    if (g_variant_lookup(props, "CanGoNext", "b", &flag) && flag)
        out->caps |= CAP_NEXT;
    return TRUE;
}

/* Playing first, then Spotify, then rank, then bus name: the reference order. */
static gboolean media_precedes(const MediaPlayer *a, const MediaPlayer *b)
{
    gboolean a_idle = strcmp(a->status, "Playing") != 0;
    gboolean b_idle = strcmp(b->status, "Playing") != 0;
    gboolean a_other = strcmp(a->name, SPOTIFY_NAME) != 0;
    gboolean b_other = strcmp(b->name, SPOTIFY_NAME) != 0;

    if (a_idle != b_idle)
        return a_idle < b_idle;
    if (a_other != b_other)
        return a_other < b_other;
    if (a->rank != b->rank)
        return a->rank < b->rank;
    return strcmp(a->name, b->name) < 0;
}

static int media_pick(const MediaPlayer *players, int count)
{
    int best = -1;
    int i;

    for (i = 0; i < count; i++) {
        if (best < 0 || media_precedes(&players[i], &players[best]))
            best = i;
    }
    return best;
}

static void media_format(char *dst, size_t cap, const MediaPlayer *player)
{
    if (!player || !player->title[0]) {
        if (cap)
            dst[0] = 0;
        return;
    }
    if (player->artist[0])
        g_snprintf(dst, (gulong)cap, "%s - %s", player->title, player->artist);
    else
        g_strlcpy(dst, player->title, cap);
}

static gboolean media_identity_equal(const MediaDisplay *display, const MediaPlayer *fresh)
{
    return strcmp(display->track, fresh->track) == 0
        && strcmp(display->title, fresh->title) == 0
        && strcmp(display->artist, fresh->artist) == 0;
}

/* Verify the displayed owner and identity against fresh properties. Never
 * control a fallback: every mismatch refuses the action. */
static int media_click_action(const MediaDisplay *display, const MediaPlayer *fresh,
                              int button, gint64 now)
{
    unsigned need;

    if (!display || !display->valid || !fresh)
        return MEDIA_ACTION_NONE;
    if (button < 1 || button > 3)
        return MEDIA_ACTION_NONE;
    if (now < display->at || now - display->at > CLICK_MAX_AGE_US)
        return MEDIA_ACTION_NONE;
    if (!media_owner_valid(display->owner) || !media_owner_valid(fresh->owner))
        return MEDIA_ACTION_NONE;
    if (fresh->rank == MEDIA_RANK_NONE || !fresh->title[0])
        return MEDIA_ACTION_NONE;
    if (strcmp(fresh->owner, display->owner) != 0 || strcmp(fresh->name, display->name) != 0)
        return MEDIA_ACTION_NONE;
    if (!media_identity_equal(display, fresh))
        return MEDIA_ACTION_NONE;
    if (strcmp(fresh->status, "Playing") != 0 && strcmp(fresh->status, "Paused") != 0)
        return MEDIA_ACTION_NONE;
    if (!(fresh->caps & CAP_CONTROL))
        return MEDIA_ACTION_NONE;

    if (button == 1)
        need = strcmp(fresh->status, "Playing") == 0 ? CAP_PAUSE : CAP_PLAY;
    else if (button == 2)
        need = CAP_PREVIOUS;
    else
        need = CAP_NEXT;
    if (!(fresh->caps & need))
        return MEDIA_ACTION_NONE;
    if (button == 1)
        return MEDIA_ACTION_PLAY_PAUSE;
    return button == 2 ? MEDIA_ACTION_PREVIOUS : MEDIA_ACTION_NEXT;
}

/* Chrome may flatten argv into a single space-separated process title. */
static int media_shlex(const char *line, char *out, int max, size_t *count)
{
    int n = 0;
    size_t pos = 0;
    gboolean in_token = FALSE;
    char quote = 0;
    const char *p = line;

    while (*p) {
        char c = *p++;

        if (quote) {
            if (c == quote) {
                quote = 0;
            } else if (c == '\\' && quote == '"' && *p) {
                c = *p++;
                if (pos + 1 < MEDIA_ARG_MAX)
                    out[(size_t)n * MEDIA_ARG_MAX + pos++] = c;
            } else if (pos + 1 < MEDIA_ARG_MAX) {
                out[(size_t)n * MEDIA_ARG_MAX + pos++] = c;
            }
            in_token = TRUE;
            continue;
        }
        if (c == '\'' || c == '"') {
            quote = c;
            in_token = TRUE;
            continue;
        }
        if (c == '\\' && *p) {
            c = *p++;
            if (pos + 1 < MEDIA_ARG_MAX)
                out[(size_t)n * MEDIA_ARG_MAX + pos++] = c;
            in_token = TRUE;
            continue;
        }
        if (g_ascii_isspace(c)) {
            if (in_token) {
                if (pos >= MEDIA_ARG_MAX)
                    return -1;
                out[(size_t)n * MEDIA_ARG_MAX + pos] = 0;
                n++;
                if (n >= max)
                    return -1;
                pos = 0;
                in_token = FALSE;
            }
            continue;
        }
        if (pos + 1 >= MEDIA_ARG_MAX)
            return -1;
        out[(size_t)n * MEDIA_ARG_MAX + pos++] = c;
        in_token = TRUE;
    }
    if (quote)
        return -1;
    if (in_token) {
        out[(size_t)n * MEDIA_ARG_MAX + pos] = 0;
        n++;
    }
    *count = (size_t)n;
    return 0;
}

static void media_path_normalize(const char *in, char *out, size_t cap)
{
    size_t n = 0;
    gboolean slash = FALSE;

    if (!out || cap == 0)
        return;
    for (; in && *in; in++) {
        if (*in == '/') {
            if (slash)
                continue;
            slash = TRUE;
        } else {
            slash = FALSE;
        }
        if (n + 1 >= cap)
            break;
        out[n++] = *in;
    }
    while (n > 1 && out[n - 1] == '/')
        n--;
    out[n] = 0;
}

static gboolean media_flavibot_cmdline(const char *raw, size_t len, const char *expected)
{
    char args[MEDIA_ARGS_MAX][MEDIA_ARG_MAX];
    char flat[MEDIA_ARGS_MAX][MEDIA_ARG_MAX];
    const char *tokens[MEDIA_ARGS_MAX];
    char normalized[2][MEDIA_ARG_MAX];
    int count = 0;
    size_t off = 0, i;
    int dirs = 0;
    gboolean success = FALSE;

    if (!raw || !expected)
        return FALSE;
    while (off < len) {
        const char *token = raw + off;
        size_t tlen = strnlen(token, len - off);

        if (tlen > 0) {
            if (count >= MEDIA_ARGS_MAX)
                return FALSE;
            if (tlen >= MEDIA_ARG_MAX)
                return FALSE;
            memcpy(args[count], token, tlen);
            args[count][tlen] = 0;
            tokens[count] = args[count];
            count++;
        }
        off += tlen + 1;
    }
    if (count == 0)
        return FALSE;
    if (count == 1) {
        size_t shlexed = 0;

        if (media_shlex(tokens[0], &flat[0][0], MEDIA_ARGS_MAX, &shlexed) != 0 || shlexed == 0)
            return FALSE;
        count = (int)shlexed;
        for (i = 0; i < shlexed; i++)
            tokens[i] = flat[i];
    }

    for (i = 0; i < (size_t)count; i++) {
        const char *arg = tokens[i];
        const char *value = NULL;

        if (strncmp(arg, "--user-data-dir=", 16) == 0)
            value = arg + 16;
        else if (strcmp(arg, "--user-data-dir") == 0) {
            if (i + 1 >= (size_t)count)
                return FALSE;
            value = tokens[++i];
        }
        if (!value)
            continue;
        if (dirs >= 2)
            return FALSE;
        media_path_normalize(value, normalized[dirs], sizeof normalized[dirs]);
        dirs++;
    }
    if (dirs == 1) {
        media_path_normalize(expected, normalized[1], sizeof normalized[1]);
        success = strcmp(normalized[0], normalized[1]) == 0;
    }
    return success;
}

static gboolean media_flavibot_pid(guint32 pid, const char *proc_root, const char *expected)
{
    char *path;
    char *contents = NULL;
    gsize length = 0;
    gboolean ok = FALSE;

    if (pid == 0 || !expected)
        return FALSE;
    path = g_strdup_printf("%s/%u/cmdline", proc_root ? proc_root : "/proc", pid);
    if (g_file_get_contents(path, &contents, &length, NULL))
        ok = media_flavibot_cmdline(contents, length, expected);
    g_free(contents);
    g_free(path);
    return ok;
}

static char *media_flavibot_expected(void)
{
    return g_build_filename(g_get_home_dir(), FLAVIBOT_SUFFIX, NULL);
}

/* ---------- GDBus async discovery ---------- */

static void media_refresh_now(void);
static void media_refresh_maybe_finish(MediaRefresh *refresh);

static void media_subscriptions_sync(void)
{
    int i, j;
    gboolean found;

    for (i = 0; i < MEDIA_MAX_PLAYERS; i++) {
        if (!media_prop_owners[i][0])
            continue;
        found = FALSE;
        for (j = 0; j < media_count; j++) {
            if (strcmp(media_prop_owners[i], media_players[j].owner) == 0) {
                found = TRUE;
                break;
            }
        }
        if (!found) {
            if (media_prop_ids[i])
                g_dbus_connection_signal_unsubscribe(media_conn, media_prop_ids[i]);
            media_prop_ids[i] = 0;
            media_prop_owners[i][0] = 0;
        }
    }
    for (j = 0; j < media_count; j++) {
        found = FALSE;
        for (i = 0; i < MEDIA_MAX_PLAYERS; i++) {
            if (strcmp(media_prop_owners[i], media_players[j].owner) == 0) {
                found = TRUE;
                break;
            }
        }
        if (found)
            continue;
        for (i = 0; i < MEDIA_MAX_PLAYERS; i++) {
            if (media_prop_owners[i][0])
                continue;
            media_prop_ids[i] = g_dbus_connection_signal_subscribe(
                media_conn, media_players[j].owner, PROPS_IFACE, "PropertiesChanged",
                OBJECT, PLAYER_IFACE, G_DBUS_SIGNAL_FLAGS_NONE,
                media_properties_changed, NULL, NULL);
            g_strlcpy(media_prop_owners[i], media_players[j].owner, MEDIA_OWNER_MAX);
            break;
        }
    }
}

static void media_apply(MediaRefresh *refresh)
{
    MediaDisplay *display = &media_displayed;

    memcpy(media_players, refresh->players, sizeof media_players);
    media_count = refresh->count;
    media_selected = media_pick(media_players, media_count);
    media_now = media_selected >= 0
        && strcmp(media_players[media_selected].status, "Playing") == 0;
    if (media_selected >= 0)
        media_format(media_label, sizeof media_label, &media_players[media_selected]);
    else
        media_label[0] = 0;

    if (media_selected < 0)
        display->valid = FALSE;
    else if (!display->valid
             || strcmp(display->owner, media_players[media_selected].owner) != 0
             || strcmp(display->name, media_players[media_selected].name) != 0
             || !media_identity_equal(display, &media_players[media_selected]))
        display->valid = FALSE;

    media_subscriptions_sync();
    bar_dirty();
}

static void media_refresh_finish(MediaRefresh *refresh)
{
    gboolean current = refresh->gen == media_gen;

    if (current)
        media_apply(refresh);
    if (current) {
        media_refreshing = FALSE;
        media_refresh_cancel = NULL;
    }
    if (refresh->cancel)
        g_object_unref(refresh->cancel);
    g_free(refresh);
    if (current && media_refresh_pending) {
        media_refresh_pending = FALSE;
        media_refresh_now();
    }
}

static void media_refresh_maybe_finish(MediaRefresh *refresh)
{
    if (refresh->list_done && refresh->pending == 0)
        media_refresh_finish(refresh);
}

static void media_refresh_abandon(void)
{
    if (media_refresh_cancel)
        g_cancellable_cancel(media_refresh_cancel);
    media_refresh_cancel = NULL;
    media_refreshing = FALSE;
    media_gen++;
}

static void media_props_cb(GObject *source, GAsyncResult *res, gpointer user)
{
    MediaCall *call = user;
    GVariant *reply;

    reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, NULL);
    if (reply) {
        MediaPlayer player;
        GVariant *dict = g_variant_get_child_value(reply, 0);

        if (media_parse(call->name, call->owner, dict, &player)
            && call->refresh->count < MEDIA_MAX_PLAYERS)
            call->refresh->players[call->refresh->count++] = player;
        g_variant_unref(dict);
        g_variant_unref(reply);
    }
    {
        MediaRefresh *refresh = call->refresh;

        refresh->pending--;
        g_free(call);
        media_refresh_maybe_finish(refresh);
    }
}

static void media_pid_cb(GObject *source, GAsyncResult *res, gpointer user)
{
    MediaCall *call = user;
    MediaRefresh *refresh = call->refresh;
    GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, NULL);
    gboolean dedicated = FALSE;

    if (reply) {
        guint32 pid = 0;
        char *expected;

        g_variant_get(reply, "(u)", &pid);
        expected = media_flavibot_expected();
        dedicated = media_flavibot_pid(pid, NULL, expected);
        g_free(expected);
        g_variant_unref(reply);
    }
    if (dedicated) {
        refresh->pending++;
        g_dbus_connection_call(media_conn, call->owner, OBJECT, PROPS_IFACE, "GetAll",
                               g_variant_new("(s)", PLAYER_IFACE), NULL,
                               G_DBUS_CALL_FLAGS_NO_AUTO_START, MEDIA_CALL_TIMEOUT_MS,
                               refresh->cancel, media_props_cb, call);
        refresh->pending--;
        media_refresh_maybe_finish(refresh);
        return; /* the properties callback owns the call context */
    }
    refresh->pending--;
    g_free(call);
    media_refresh_maybe_finish(refresh);
}

static void media_owner_cb(GObject *source, GAsyncResult *res, gpointer user)
{
    MediaCall *call = user;
    MediaRefresh *refresh = call->refresh;
    GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, NULL);

    if (reply) {
        char *owner = NULL;

        g_variant_get(reply, "(s)", &owner);
        if (owner && media_owner_valid(owner)) {
            g_strlcpy(call->owner, owner, sizeof call->owner);
            if (media_rank(call->name) == 0) {
                refresh->pending++;
                g_dbus_connection_call(media_conn, DBUS_NAME, DBUS_PATH, DBUS_NAME,
                                       "GetConnectionUnixProcessID",
                                       g_variant_new("(s)", call->name), NULL,
                                       G_DBUS_CALL_FLAGS_NONE, MEDIA_CALL_TIMEOUT_MS,
                                       refresh->cancel, media_pid_cb, call);
            } else {
                refresh->pending++;
                g_dbus_connection_call(media_conn, call->owner, OBJECT, PROPS_IFACE, "GetAll",
                                       g_variant_new("(s)", PLAYER_IFACE), NULL,
                                       G_DBUS_CALL_FLAGS_NO_AUTO_START, MEDIA_CALL_TIMEOUT_MS,
                                       refresh->cancel, media_props_cb, call);
            }
            g_free(owner);
            g_variant_unref(reply);
            refresh->pending--;
            media_refresh_maybe_finish(refresh);
            return; /* the next stage callback owns the call context */
        }
        g_free(owner);
        g_variant_unref(reply);
    }
    refresh->pending--;
    g_free(call);
    media_refresh_maybe_finish(refresh);
}

static void media_list_cb(GObject *source, GAsyncResult *res, gpointer user)
{
    MediaRefresh *refresh = user;
    GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, NULL);

    if (reply) {
        GVariant *names = g_variant_get_child_value(reply, 0);
        GVariantIter iter;
        const char *name;

        g_variant_iter_init(&iter, names);
        while (g_variant_iter_next(&iter, "&s", &name)) {
            MediaCall *call;

            if (media_rank(name) == MEDIA_RANK_NONE)
                continue;
            call = g_new0(MediaCall, 1);
            call->refresh = refresh;
            g_strlcpy(call->name, name, sizeof call->name);
            refresh->pending++;
            g_dbus_connection_call(media_conn, DBUS_NAME, DBUS_PATH, DBUS_NAME,
                                   "GetNameOwner", g_variant_new("(s)", name), NULL,
                                   G_DBUS_CALL_FLAGS_NONE, MEDIA_CALL_TIMEOUT_MS,
                                   refresh->cancel, media_owner_cb, call);
        }
        g_variant_unref(names);
        g_variant_unref(reply);
    }
    refresh->list_done = TRUE;
    refresh->pending--;
    media_refresh_maybe_finish(refresh);
}

static void media_refresh_now(void)
{
    MediaRefresh *refresh;

    if (!media_conn)
        return;
    media_refresh_abandon();
    refresh = g_new0(MediaRefresh, 1);
    refresh->gen = media_gen;
    refresh->start = g_get_monotonic_time();
    refresh->cancel = g_cancellable_new();
    media_refreshing = TRUE;
    media_refresh_start = refresh->start;
    media_refresh_cancel = refresh->cancel;
    refresh->pending = 1;
    g_dbus_connection_call(media_conn, DBUS_NAME, DBUS_PATH, DBUS_NAME, "ListNames",
                           NULL, NULL, G_DBUS_CALL_FLAGS_NONE, MEDIA_CALL_TIMEOUT_MS,
                           refresh->cancel, media_list_cb, refresh);
}

static void media_request_refresh(void)
{
    if (!media_conn)
        return;
    if (media_refreshing
        && g_get_monotonic_time() - media_refresh_start < MEDIA_COALESCE_US) {
        media_refresh_pending = TRUE;
        return;
    }
    media_refresh_pending = FALSE;
    media_refresh_now();
}

static void media_name_owner_changed(GDBusConnection *connection, const char *sender,
                                     const char *path, const char *iface,
                                     const char *signal, GVariant *parameters,
                                     gpointer user)
{
    const char *name = NULL, *old_owner = NULL, *new_owner = NULL;
    int i;
    gboolean tracked = FALSE;

    (void)connection; (void)sender; (void)path; (void)iface; (void)signal; (void)user;
    g_variant_get(parameters, "(&s&s&s)", &name, &old_owner, &new_owner);
    if (!name)
        return;
    if (media_rank(name) != MEDIA_RANK_NONE)
        tracked = TRUE;
    for (i = 0; i < media_count && !tracked; i++) {
        if (strcmp(media_players[i].name, name) == 0)
            tracked = TRUE;
    }
    if (tracked)
        media_request_refresh();
}

static void media_properties_changed(GDBusConnection *connection, const char *sender,
                                     const char *path, const char *iface,
                                     const char *signal, GVariant *parameters,
                                     gpointer user)
{
    (void)connection; (void)sender; (void)path; (void)iface; (void)signal;
    (void)parameters; (void)user;
    media_request_refresh();
}

/* ---------- click control ---------- */

static void media_action_cb(GObject *source, GAsyncResult *res, gpointer user)
{
    GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, NULL);

    (void)user;
    if (reply)
        g_variant_unref(reply);
}

static void media_click_props_cb(GObject *source, GAsyncResult *res, gpointer user)
{
    MediaClick *click = user;
    GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), res, NULL);

    if (reply) {
        MediaPlayer fresh;
        GVariant *dict = g_variant_get_child_value(reply, 0);
        int action;

        if (media_parse(click->display.name, click->display.owner, dict, &fresh)) {
            action = media_click_action(&click->display, &fresh, click->button,
                                        g_get_monotonic_time());
            if (action != MEDIA_ACTION_NONE) {
                const char *method = action == MEDIA_ACTION_PLAY_PAUSE ? "PlayPause"
                    : action == MEDIA_ACTION_PREVIOUS ? "Previous" : "Next";

                g_dbus_connection_call(media_conn, click->display.owner, OBJECT, PLAYER_IFACE,
                                       method, NULL, NULL, G_DBUS_CALL_FLAGS_NO_AUTO_START,
                                       1000, NULL, media_action_cb, NULL);
            }
        }
        g_variant_unref(dict);
        g_variant_unref(reply);
    }
    g_free(click);
}

/* ---------- public contract ---------- */

void bar_media_init(void)
{
    GError *error = NULL;

    if (media_conn)
        return;
    media_conn = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &error);
    if (!media_conn) {
        if (error)
            g_error_free(error);
        return;
    }
    media_name_sub = g_dbus_connection_signal_subscribe(
        media_conn, DBUS_NAME, DBUS_NAME, "NameOwnerChanged", DBUS_PATH, NULL,
        G_DBUS_SIGNAL_FLAGS_NONE, media_name_owner_changed, NULL, NULL);
    media_refresh_now();
}

void bar_media_tick(void)
{
    gint64 now;

    if (!media_conn)
        return;
    now = g_get_monotonic_time();
    /* A healthy refresh finishes in milliseconds. Anything still in flight on
     * the next tick is stalled: abandon it and ask every source again. */
    if (media_refreshing && now - media_refresh_start < 750LL * 1000)
        return;
    media_refresh_pending = FALSE;
    media_refresh_now();
}

const char *bar_track(void)
{
    return media_label;
}

int bar_playing(void)
{
    return media_now;
}

void bar_media_displayed(void)
{
    MediaDisplay *display = &media_displayed;

    memset(display, 0, sizeof *display);
    if (media_selected < 0)
        return;
    g_strlcpy(display->name, media_players[media_selected].name, sizeof display->name);
    g_strlcpy(display->owner, media_players[media_selected].owner, sizeof display->owner);
    g_strlcpy(display->title, media_players[media_selected].title, sizeof display->title);
    g_strlcpy(display->artist, media_players[media_selected].artist, sizeof display->artist);
    g_strlcpy(display->track, media_players[media_selected].track, sizeof display->track);
    display->at = g_get_monotonic_time();
    display->valid = TRUE;
}

void bar_media_click(int button)
{
    MediaDisplay display = media_displayed;
    MediaClick *click;

    if (button < 1 || button > 3)
        return;
    memset(&media_displayed, 0, sizeof media_displayed); /* consumed before control */
    if (!display.valid || !media_conn)
        return;
    if (g_get_monotonic_time() - display.at > CLICK_MAX_AGE_US)
        return;
    if (!media_owner_valid(display.owner) || media_rank(display.name) == MEDIA_RANK_NONE
        || !display.title[0])
        return;
    click = g_new0(MediaClick, 1);
    click->display = display;
    click->button = button;
    g_dbus_connection_call(media_conn, display.owner, OBJECT, PROPS_IFACE, "GetAll",
                           g_variant_new("(s)", PLAYER_IFACE), NULL,
                           G_DBUS_CALL_FLAGS_NO_AUTO_START, MEDIA_CALL_TIMEOUT_MS,
                           NULL, media_click_props_cb, click);
}
