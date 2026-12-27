/* Standalone media card test. Includes media.c for static seams; stubs bar.h. */
#include "media.c"

#include <stdio.h>
#include <glib/gstdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

static int checks;
static int failures;

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { failures++; fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
} while (0)

#define CHECK_STR(got, want) do { \
    checks++; \
    if (strcmp((got), (want)) != 0) { failures++; \
        fprintf(stderr, "FAIL %s:%d: got \"%s\" want \"%s\"\n", __FILE__, __LINE__, (got), (want)); } \
} while (0)

void bar_dirty(void) { }
void bar_spawn(const char *const argv[]) { (void)argv; }

static GVariant *make_metadata(const char *title, GVariant *artists, const char *track, gboolean track_string)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    if (title) g_variant_builder_add(&b, "{sv}", "xesam:title", g_variant_new_string(title));
    if (artists) g_variant_builder_add(&b, "{sv}", "xesam:artist", artists);
    if (track) {
        g_variant_builder_add(&b, "{sv}", "mpris:trackid", track_string
                              ? g_variant_new_string(track)
                              : g_variant_new_object_path(track));
    }
    return g_variant_builder_end(&b);
}

static GVariant *make_props_full(const char *status, GVariant *metadata,
                                 gboolean can_control, gboolean can_pause,
                                 gboolean can_play, gboolean can_prev, gboolean can_next)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    if (status) g_variant_builder_add(&b, "{sv}", "PlaybackStatus", g_variant_new_string(status));
    if (metadata) g_variant_builder_add(&b, "{sv}", "Metadata", metadata);
    g_variant_builder_add(&b, "{sv}", "CanControl", g_variant_new_boolean(can_control));
    g_variant_builder_add(&b, "{sv}", "CanPause", g_variant_new_boolean(can_pause));
    g_variant_builder_add(&b, "{sv}", "CanPlay", g_variant_new_boolean(can_play));
    g_variant_builder_add(&b, "{sv}", "CanGoPrevious", g_variant_new_boolean(can_prev));
    g_variant_builder_add(&b, "{sv}", "CanGoNext", g_variant_new_boolean(can_next));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

static GVariant *make_props(const char *title, const char *artist, const char *status, const char *track)
{
    GVariant *artists = NULL;
    if (artist) {
        const char *items[2] = { artist, NULL };
        artists = g_variant_new_strv(items, 1);
    }
    return make_props_full(status, make_metadata(title, artists, track, FALSE),
                           TRUE, TRUE, TRUE, TRUE, TRUE);
}

static MediaPlayer mk_player(const char *name, const char *owner, const char *title,
                             const char *artist, const char *status, int rank)
{
    MediaPlayer p;
    memset(&p, 0, sizeof p);
    g_strlcpy(p.name, name, sizeof p.name);
    g_strlcpy(p.owner, owner, sizeof p.owner);
    g_strlcpy(p.title, title, sizeof p.title);
    g_strlcpy(p.artist, artist, sizeof p.artist);
    g_strlcpy(p.track, "t1", sizeof p.track);
    g_strlcpy(p.status, status, sizeof p.status);
    p.rank = rank;
    p.caps = CAP_CONTROL | CAP_PAUSE | CAP_PLAY | CAP_PREVIOUS | CAP_NEXT;
    return p;
}

static void test_rank_and_owner(void)
{
    CHECK(media_rank("org.mpris.MediaPlayer2.mpv") == -1);
    CHECK(media_rank("org.mpris.MediaPlayer2.mpv.instance2449138") == -1);
    CHECK(media_rank("org.mpris.MediaPlayer2.mpvOther") == MEDIA_RANK_NONE);
    CHECK(media_rank("org.mpris.MediaPlayer2.chromium") == 0);
    CHECK(media_rank("org.mpris.MediaPlayer2.chromium.instance4159") == 0);
    CHECK(media_rank("org.mpris.MediaPlayer2.chrome") == 0);
    CHECK(media_rank("org.mpris.MediaPlayer2.chrome.instance1") == 0);
    CHECK(media_rank("org.mpris.MediaPlayer2.spotify") == 1);
    CHECK(media_rank("org.mpris.MediaPlayer2.vlc") == MEDIA_RANK_NONE);
    CHECK(media_rank("org.mpris.MediaPlayer2.mpv-other") == MEDIA_RANK_NONE);
    CHECK(media_rank(NULL) == MEDIA_RANK_NONE);

    CHECK(media_owner_valid(":1.50"));
    CHECK(media_owner_valid(":1.649"));
    CHECK(!media_owner_valid("org.mpris.MediaPlayer2.spotify"));
    CHECK(!media_owner_valid(":1"));
    CHECK(!media_owner_valid(":x.1"));
    CHECK(!media_owner_valid(""));
}

static void test_text(void)
{
    char out[128];

    media_text(out, sizeof out, "L’été <II> & \"one\"\nnext\\end");
    CHECK_STR(out, "L’été <II> & \"one\" next\\end");

    media_text(out, sizeof out, "Song\x01name");
    CHECK_STR(out, "Songname");

    media_text(out, sizeof out, "  a\t\tb  \n c  ");
    CHECK_STR(out, "a b c");

    media_text(out, sizeof out, "bad\xff\xfeutf8");
    CHECK_STR(out, "badutf8");

    media_text(out, sizeof out, "");
    CHECK_STR(out, "");
}

static void test_parse(void)
{
    MediaPlayer p;
    GVariant *props;

    props = make_props("Janice STFU", "Drake", "Playing", "/track/1");
    CHECK(media_parse(SPOTIFY_NAME, ":1.649", props, &p));
    CHECK_STR(p.title, "Janice STFU");
    CHECK_STR(p.artist, "Drake");
    CHECK_STR(p.track, "/track/1");
    CHECK_STR(p.status, "Playing");
    CHECK(p.rank == 1);
    CHECK(p.caps == (CAP_CONTROL | CAP_PAUSE | CAP_PLAY | CAP_PREVIOUS | CAP_NEXT));
    g_variant_unref(props);

    /* spotify accepts a string track id too */
    props = make_props_full("Paused", make_metadata("Solo", NULL, "string-track", TRUE),
                            TRUE, TRUE, TRUE, TRUE, TRUE);
    CHECK(media_parse(SPOTIFY_NAME, ":1.2", props, &p));
    CHECK_STR(p.track, "string-track");
    CHECK_STR(p.artist, "");
    g_variant_unref(props);

    /* only Playing/Paused and non-empty titles count */
    props = make_props("Video", "", "Stopped", "/t");
    CHECK(!media_parse(MPV_NAME, ":1.3", props, &p));
    g_variant_unref(props);
    props = make_props("", "", "Playing", "/t");
    CHECK(!media_parse(MPV_NAME, ":1.3", props, &p));
    g_variant_unref(props);
    props = make_props("Video", "", "unknown", "/t");
    CHECK(!media_parse(MPV_NAME, ":1.3", props, &p));
    g_variant_unref(props);

    /* the FlaviBot page placeholder must never be displayed */
    props = make_props("FlaviBot - Music Player", "", "Playing", "/t");
    CHECK(!media_parse(CHROMIUM_NAME, ":1.4", props, &p));
    g_variant_unref(props);
    props = make_props("Music Player", "FlaviBot", "Playing", "/t");
    CHECK(!media_parse(CHROMIUM_NAME, ":1.4", props, &p));
    g_variant_unref(props);

    /* non-eligible names are filtered before parsing */
    props = make_props("Song", "Artist", "Playing", "/t");
    CHECK(!media_parse("org.mpris.MediaPlayer2.vlc", ":1.5", props, &p));
    g_variant_unref(props);

    /* sanitized fields survive parsing */
    props = make_props("A&B, C<D>", "L’été", "Playing", "/t");
    CHECK(media_parse(SPOTIFY_NAME, ":1.6", props, &p));
    CHECK_STR(p.title, "A&B, C<D>");
    CHECK_STR(p.artist, "L’été");
    g_variant_unref(props);
}

static void test_parse_bad_types(void)
{
    MediaPlayer p;
    GVariantBuilder b;
    GVariantBuilder m;
    GVariant *props;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_init(&m, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&m, "{sv}", "xesam:title", g_variant_new_strv((const char *[]){ "bad" }, 1));
    g_variant_builder_add(&b, "{sv}", "Metadata", g_variant_builder_end(&m));
    g_variant_builder_add(&b, "{sv}", "PlaybackStatus", g_variant_new_string("Playing"));
    g_variant_builder_add(&b, "{sv}", "CanControl", g_variant_new_boolean(TRUE));
    props = g_variant_ref_sink(g_variant_builder_end(&b));
    CHECK(!media_parse(SPOTIFY_NAME, ":1.1", props, &p));
    g_variant_unref(props);
}

static void test_pick(void)
{
    MediaPlayer p[4];

    p[0] = mk_player(CHROMIUM_NAME ".instance4159", ":1.50", "Soul Food", "Logic", "Playing", 0);
    p[1] = mk_player(SPOTIFY_NAME, ":1.649", "Janice STFU", "Drake", "Playing", 1);
    CHECK(media_pick(p, 2) == 1); /* playing spotify beats playing chrome */

    g_strlcpy(p[1].status, "Paused", sizeof p[1].status);
    CHECK(media_pick(p, 2) == 0);
    g_strlcpy(p[1].status, "Playing", sizeof p[1].status);

    p[2] = mk_player(MPV_NAME, ":1.700", "Local file", "", "Playing", -1);
    CHECK(media_pick(p, 3) == 1); /* spotify wins mpv ties */
    CHECK(media_pick(p, 2) == 1);

    g_strlcpy(p[2].status, "Paused", sizeof p[2].status);
    g_strlcpy(p[1].status, "Paused", sizeof p[1].status);
    g_strlcpy(p[0].status, "Paused", sizeof p[0].status);
    CHECK(media_pick(p, 3) == 1); /* paused spotify beats paused mpv */

    g_strlcpy(p[2].status, "Playing", sizeof p[2].status);
    CHECK(media_pick(p, 3) == 2); /* playing mpv beats paused spotify */

    p[0] = mk_player(CHROMIUM_NAME, ":1.50", "Soul Food", "Logic", "Playing", 0);
    p[1] = mk_player(CHROMIUM_NAME ".instance41592", ":1.51", "Second", "Other", "Playing", 0);
    CHECK(media_pick(p, 2) == 0); /* deterministic name ordering */

    CHECK(media_pick(p, 0) == -1);
}

static void test_display_and_click(void)
{
    MediaPlayer fresh;
    MediaDisplay d;
    gint64 now = 1000000000LL;

    fresh = mk_player(SPOTIFY_NAME, ":1.649", "Janice STFU", "Drake", "Playing", 1);
    memset(&d, 0, sizeof d);
    d.valid = TRUE;
    g_strlcpy(d.name, fresh.name, sizeof d.name);
    g_strlcpy(d.owner, fresh.owner, sizeof d.owner);
    g_strlcpy(d.title, fresh.title, sizeof d.title);
    g_strlcpy(d.artist, fresh.artist, sizeof d.artist);
    g_strlcpy(d.track, fresh.track, sizeof d.track);
    d.at = now;

    CHECK(media_click_action(&d, &fresh, 1, now) == MEDIA_ACTION_PLAY_PAUSE);
    CHECK(media_click_action(&d, &fresh, 2, now) == MEDIA_ACTION_PREVIOUS);
    CHECK(media_click_action(&d, &fresh, 3, now) == MEDIA_ACTION_NEXT);

    /* stale target */
    CHECK(media_click_action(&d, &fresh, 1, now + CLICK_MAX_AGE_US + 1) == MEDIA_ACTION_NONE);
    CHECK(media_click_action(&d, &fresh, 1, now + CLICK_MAX_AGE_US) == MEDIA_ACTION_PLAY_PAUSE);

    /* changed identity or owner is refused, never a fallback target */
    g_strlcpy(fresh.title, "New song", sizeof fresh.title);
    CHECK(media_click_action(&d, &fresh, 1, now) == MEDIA_ACTION_NONE);
    g_strlcpy(fresh.title, d.title, sizeof fresh.title);
    g_strlcpy(fresh.owner, ":1.999", sizeof fresh.owner);
    CHECK(media_click_action(&d, &fresh, 1, now) == MEDIA_ACTION_NONE);
    g_strlcpy(fresh.owner, d.owner, sizeof fresh.owner);

    /* capabilities */
    fresh.caps = CAP_CONTROL;
    CHECK(media_click_action(&d, &fresh, 1, now) == MEDIA_ACTION_NONE);
    fresh.caps = CAP_PAUSE | CAP_PLAY | CAP_PREVIOUS | CAP_NEXT;
    CHECK(media_click_action(&d, &fresh, 1, now) == MEDIA_ACTION_NONE);
    fresh.caps = CAP_CONTROL | CAP_PAUSE | CAP_PLAY | CAP_PREVIOUS | CAP_NEXT;

    g_strlcpy(fresh.status, "Paused", sizeof fresh.status);
    CHECK(media_click_action(&d, &fresh, 1, now) == MEDIA_ACTION_PLAY_PAUSE);
    fresh.caps = CAP_CONTROL | CAP_PAUSE | CAP_PREVIOUS | CAP_NEXT;
    CHECK(media_click_action(&d, &fresh, 1, now) == MEDIA_ACTION_NONE);

    /* buttons outside 1..3 never act */
    CHECK(media_click_action(&d, &fresh, 0, now) == MEDIA_ACTION_NONE);
    CHECK(media_click_action(&d, &fresh, 4, now) == MEDIA_ACTION_NONE);
    /* invalid display record */
    d.valid = FALSE;
    CHECK(media_click_action(&d, &fresh, 1, now) == MEDIA_ACTION_NONE);
}

static void test_shortcut_parsing(void)
{
    const char *expected = "/fixture/.local/share/flavibot-chrome";
    char raw[512];
    size_t raw_len = 0;

    memset(raw, 120, sizeof raw);
    strcpy(raw+320," --user-data-dir=/fixture/.local/share/flavibot-chrome");
    CHECK(media_flavibot_cmdline(raw, strlen(raw), expected));
#define RAW_NUL(parts) do { \
        size_t off = 0; \
        raw[0] = 0; \
        for (size_t i = 0; i < G_N_ELEMENTS(parts); i++) { \
            size_t len = strlen(parts[i]); \
            memcpy(raw + off, parts[i], len); \
            raw[off + len] = 0; \
            off += len + 1; \
        } \
        raw_len = off; \
    } while (0)

    {
        const char *parts[] = { "/opt/google/chrome/chrome", "--user-data-dir="
                                "/fixture/.local/share/flavibot-chrome", "--new-window" };
        RAW_NUL(parts);
    }
    CHECK(media_flavibot_cmdline(raw, raw_len, expected));

    g_strlcpy(raw, "/opt/google/chrome/chrome --user-data-dir=/fixture/.local/share/flavibot-chrome --new-window", sizeof raw);
    CHECK(media_flavibot_cmdline(raw, strlen(raw), expected));

    g_strlcpy(raw, "/opt/google/chrome/chrome --user-data-dir /fixture/.local/share/flavibot-chrome", sizeof raw);
    CHECK(media_flavibot_cmdline(raw, strlen(raw), expected));

    g_strlcpy(raw, "/opt/google/chrome/chrome --user-data-dir=/fixture/.local/share/flavibot-chrome/ --new-window", sizeof raw);
    CHECK(media_flavibot_cmdline(raw, strlen(raw), expected));

    g_strlcpy(raw, "/opt/google/chrome/chrome --profile-directory=Profile28", sizeof raw);
    CHECK(!media_flavibot_cmdline(raw, strlen(raw), expected));

    g_strlcpy(raw, "/opt/google/chrome/chrome --user-data-dir=/fixture/.local/share/flavibot-chrome-other", sizeof raw);
    CHECK(!media_flavibot_cmdline(raw, strlen(raw), expected));

    g_strlcpy(raw, "/opt/google/chrome/chrome --user-data-dir=/fixture/.local/share/flavibot-chrome --user-data-dir=/other", sizeof raw);
    CHECK(!media_flavibot_cmdline(raw, strlen(raw), expected));

    g_strlcpy(raw, "/opt/google/chrome/chrome --app=https://example.test--user-data-dir=/fixture/.local/share/flavibot-chrome", sizeof raw);
    CHECK(!media_flavibot_cmdline(raw, strlen(raw), expected));

    g_strlcpy(raw, "/opt/google/chrome/chrome --user-data-dir='/fixture/.local/share/flavibot-chrome'", sizeof raw);
    CHECK(media_flavibot_cmdline(raw, strlen(raw), expected));

    g_strlcpy(raw, "chrome --user-data-dir=\"/fixture/.local/share/flavibot-chrome\"", sizeof raw);
    CHECK(media_flavibot_cmdline(raw, strlen(raw), expected));

    g_strlcpy(raw, "chrome --user-data-dir=\"/fixture/.local/share/flavibot-chrome", sizeof raw);
    CHECK(!media_flavibot_cmdline(raw, strlen(raw), expected));

    g_strlcpy(raw, "chrome --user-data-dir=\"/fixture/.local/share/flavibot-chrome\"/", sizeof raw);
    CHECK(media_flavibot_cmdline(raw, strlen(raw), expected));
#undef RAW_NUL
}

static void test_proc_parsing(void)
{
    const char *expected = "/fixture/.local/share/flavibot-chrome";
    gchar *dir = g_dir_make_tmp("bar-media-XXXXXX", NULL);
    gchar *proc = NULL, *pid_dir = NULL, *cmd = NULL;
    const char data[] = "chrome\0--user-data-dir=/fixture/.local/share/flavibot-chrome\0";

    CHECK(dir != NULL);
    if (!dir) return;
    proc = g_build_filename(dir, "proc", NULL);
    pid_dir = g_build_filename(proc, "123", NULL);
    cmd = g_build_filename(pid_dir, "cmdline", NULL);
    CHECK(g_mkdir(proc, 0700) == 0);
    CHECK(g_mkdir(pid_dir, 0700) == 0);
    CHECK(g_file_set_contents(cmd, data, (gssize)sizeof data, NULL));
    CHECK(media_flavibot_pid(123, proc, expected));
    CHECK(!media_flavibot_pid(999, proc, expected));

    unlink(cmd);
    rmdir(pid_dir);
    rmdir(proc);
    rmdir(dir);
    g_free(cmd);
    g_free(pid_dir);
    g_free(proc);
    g_free(dir);

    /* invalid pid never reads anything */
    CHECK(!media_flavibot_pid(0, "/proc", expected));
}

int main(void)
{
    test_rank_and_owner();
    test_text();
    test_parse();
    test_parse_bad_types();
    test_pick();
    test_display_and_click();
    test_shortcut_parsing();
    test_proc_parsing();

    fprintf(stderr, "%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
