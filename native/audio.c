/* PulseAudio and ALSA audio provider. Policy (slider math, jack toggle) lives
 * in Blood; this file only reads hardware state and applies requested values.
 * All IO is asynchronous or a short local read. The parent calls
 * bar_audio_tick once per second; libpulse events are handled immediately. */
#include "bar.h"

#include <alsa/asoundlib.h>
#include <pulse/glib-mainloop.h>
#include <pulse/pulseaudio.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define AUDIO_HW_SINK "alsa_output.pci-0000_30_00.6.pro-output-0"
#define AUDIO_MAX_GAIN 300
#define AUDIO_MAX_CARDS 32
#define AUDIO_SINK_MAX 256

enum audio_query {
    AUDIO_IDLE = 0,
    AUDIO_QUERY_HW,
    AUDIO_QUERY_SERVER,
    AUDIO_QUERY_DEFAULT
};

static pa_glib_mainloop *audio_ml;
static pa_context *audio_ctx;
static int audio_subscribed;
static char audio_sink[AUDIO_SINK_MAX];
static int audio_gain = -1;
static int audio_muted;
static int audio_jack;
static int audio_jack_valid;
static int audio_channels = 2;
static int audio_ready;
static int audio_query;
static int audio_got;
static int audio_need_refresh;
static gint64 audio_last_tick = -1;
static int audio_card = -1;

/* ---- Pure policy given to us by the parent; testable without hardware. ---- */

static int audio_clamp_gain(int percent)
{
    if (percent < 0) {
        return 0;
    }
    if (percent > AUDIO_MAX_GAIN) {
        return AUDIO_MAX_GAIN;
    }
    return percent;
}

static int audio_jack_from_switches(int front_on, int surround_on)
{
    if (front_on && surround_on) {
        return 0; /* generic: both jacks live */
    }
    if (front_on) {
        return 1; /* headphones */
    }
    return 2; /* speakers */
}

static pa_volume_t audio_percent_to_volume(int percent)
{
    percent = audio_clamp_gain(percent);
    return (pa_volume_t)((uint64_t)PA_VOLUME_NORM * (unsigned)percent / 100u);
}

static int audio_cvolume_percent(const pa_cvolume *volume)
{
    uint64_t percent;

    if (volume == NULL || volume->channels == 0) {
        return -1;
    }
    percent = (uint64_t)volume->values[0] * 100u / PA_VOLUME_NORM;
    if (percent > 1000u) {
        percent = 1000u;
    }
    return (int)percent;
}

static int audio_refresh_due(gint64 now, gint64 last)
{
    if (last < 0) {
        return 1;
    }
    return now - last >= G_USEC_PER_SEC;
}

static int audio_event_refreshes(pa_subscription_event_type_t event)
{
    unsigned facility = event & PA_SUBSCRIPTION_EVENT_FACILITY_MASK;

    return facility == PA_SUBSCRIPTION_EVENT_SINK ||
           facility == PA_SUBSCRIPTION_EVENT_SERVER;
}

static int audio_copy(char *out, size_t size, const char *value)
{
    size_t length;

    if (out == NULL || size == 0) {
        return -1;
    }
    if (value == NULL || value[0] == '\0') {
        out[0] = '\0';
        return -1;
    }
    length = strlen(value);
    if (length >= size) {
        length = size - 1;
    }
    memcpy(out, value, length);
    out[length] = '\0';
    return 0;
}

static int audio_select_sink(const char *hardware, const char *fallback,
                             char *out, size_t size)
{
    const char *pick = (hardware != NULL && hardware[0] != '\0')
                           ? hardware
                           : fallback;
    return audio_copy(out, size, pick);
}

/* ---- PulseAudio, driven by the main GLib context. ---- */

static void audio_sink_info_cb(pa_context *context, const pa_sink_info *info,
                               int eol, void *user_data);
static void audio_server_info_cb(pa_context *context,
                                 const pa_server_info *info, void *user_data);
static void audio_request_default(void);

static void audio_request(void)
{
    if (audio_ctx == NULL || !audio_ready) {
        return;
    }
    if (audio_query != AUDIO_IDLE) {
        audio_need_refresh = 1;
        return;
    }
    audio_got = 0;
    audio_query = AUDIO_QUERY_HW;
    if (pa_context_get_sink_info_by_name(audio_ctx, AUDIO_HW_SINK,
                                         audio_sink_info_cb,
                                         GINT_TO_POINTER(1)) == NULL) {
        audio_query = AUDIO_IDLE;
        audio_request_default();
    }
}

static void audio_finish_query(void)
{
    audio_query = AUDIO_IDLE;
    if (audio_need_refresh) {
        audio_need_refresh = 0;
        audio_request();
    }
}

static void audio_request_default(void)
{
    audio_query = AUDIO_QUERY_SERVER;
    if (pa_context_get_server_info(audio_ctx, audio_server_info_cb, NULL) == NULL) {
        audio_finish_query();
    }
}

static void audio_apply_sink(const pa_sink_info *info)
{
    int changed = 0;
    int gain;
    int muted;

    if (info == NULL) {
        return;
    }
    gain = audio_cvolume_percent(&info->volume);
    muted = info->mute ? 1 : 0;
    if (info->volume.channels > 0) {
        audio_channels = (int)info->volume.channels;
    }
    if (gain != audio_gain || muted != audio_muted) {
        audio_gain = gain;
        audio_muted = muted;
        changed = 1;
    }
    if (audio_sink[0] == '\0' || strcmp(audio_sink, info->name) != 0) {
        if (audio_copy(audio_sink, sizeof audio_sink, info->name) == 0) {
            changed = 1;
        }
    }
    if (changed) {
        bar_dirty();
    }
}

static void audio_sink_info_cb(pa_context *context, const pa_sink_info *info,
                               int eol, void *user_data)
{
    int hardware = GPOINTER_TO_INT(user_data);

    (void)context;
    if (eol < 0) {
        if (hardware) {
            audio_request_default();
        } else {
            audio_finish_query();
        }
        return;
    }
    if (eol > 0) {
        if (hardware && !audio_got) {
            audio_request_default();
        } else {
            audio_finish_query();
        }
        return;
    }
    audio_got = 1;
    audio_apply_sink(info);
}

static void audio_server_info_cb(pa_context *context,
                                 const pa_server_info *info, void *user_data)
{
    const char *name;

    (void)context;
    (void)user_data;
    name = (info != NULL) ? info->default_sink_name : NULL;
    if (name == NULL || name[0] == '\0') {
        audio_finish_query();
        return;
    }
    audio_got = 0;
    audio_query = AUDIO_QUERY_DEFAULT;
    if (pa_context_get_sink_info_by_name(audio_ctx, name, audio_sink_info_cb,
                                         NULL) == NULL) {
        audio_finish_query();
    }
}

static void audio_subscribe_cb(pa_context *context,
                               pa_subscription_event_type_t event,
                               uint32_t index, void *user_data)
{
    (void)context;
    (void)index;
    (void)user_data;
    if (audio_event_refreshes(event)) {
        audio_request();
    }
}

static void audio_state_cb(pa_context *context, void *user_data)
{
    pa_context_state_t state = pa_context_get_state(context);

    (void)user_data;
    switch (state) {
    case PA_CONTEXT_READY:
        audio_ready = 1;
        if (!audio_subscribed) {
            pa_operation *operation;

            pa_context_set_subscribe_callback(context, audio_subscribe_cb, NULL);
            operation = pa_context_subscribe(
                context,
                PA_SUBSCRIPTION_MASK_SINK | PA_SUBSCRIPTION_MASK_SERVER,
                NULL, NULL);
            if (operation != NULL) {
                audio_subscribed = 1;
                pa_operation_unref(operation);
            }
        }
        audio_request();
        break;
    case PA_CONTEXT_FAILED:
    case PA_CONTEXT_TERMINATED:
        audio_ready = 0;
        audio_subscribed = 0;
        audio_query = AUDIO_IDLE;
        break;
    default:
        break;
    }
}

/* ---- ALSA dual-jack switches, read through libasound. ---- */

static int audio_alsa_read(int card, int *front_on, int *surround_on)
{
    snd_mixer_t *mixer = NULL;
    snd_mixer_elem_t *elem;
    char device[16];
    int front = 0;
    int surround = 0;
    int have_front = 0;
    int have_surround = 0;
    int switch_on = 0;

    if (snd_mixer_open(&mixer, 0) < 0) {
        return -1;
    }
    snprintf(device, sizeof device, "hw:%d", card);
    if (snd_mixer_attach(mixer, device) < 0 ||
        snd_mixer_selem_register(mixer, NULL, NULL) < 0 ||
        snd_mixer_load(mixer) < 0) {
        snd_mixer_close(mixer);
        return -1;
    }
    for (elem = snd_mixer_first_elem(mixer); elem != NULL;
         elem = snd_mixer_elem_next(elem)) {
        const char *name = snd_mixer_selem_get_name(elem);

        if (name == NULL || !snd_mixer_selem_has_playback_switch(elem)) {
            continue;
        }
        switch_on = 0;
        if (snd_mixer_selem_get_playback_switch(
                elem, SND_MIXER_SCHN_FRONT_LEFT, &switch_on) < 0) {
            continue;
        }
        if (strcmp(name, "Front") == 0) {
            front = switch_on;
            have_front = 1;
        } else if (strcmp(name, "Surround") == 0) {
            surround = switch_on;
            have_surround = 1;
        }
    }
    snd_mixer_close(mixer);
    if (!have_front || !have_surround) {
        return -1;
    }
    *front_on = front;
    *surround_on = surround;
    return 0;
}

static int audio_alsa_find_card(void)
{
    int card = -1;
    int found = -1;

    while (snd_card_next(&card) == 0 && card >= 0 && card < AUDIO_MAX_CARDS) {
        int front;
        int surround;

        if (audio_alsa_read(card, &front, &surround) == 0) {
            found = card;
            break;
        }
    }
    return found;
}

static void audio_alsa_tick(void)
{
    int front = 0;
    int surround = 0;
    int jack;
    int changed = 0;

    if (audio_card < 0 || audio_alsa_read(audio_card, &front, &surround) < 0) {
        audio_card = audio_alsa_find_card();
        if (audio_card < 0) {
            if (audio_jack_valid) {
                audio_jack_valid = 0;
                audio_jack = 0;
                changed = 1;
            }
            if (changed) {
                bar_dirty();
            }
            return;
        }
        if (audio_alsa_read(audio_card, &front, &surround) < 0) {
            audio_card = -1;
            return;
        }
    }
    jack = audio_jack_from_switches(front, surround);
    if (!audio_jack_valid || jack != audio_jack) {
        audio_jack = jack;
        audio_jack_valid = 1;
        changed = 1;
    }
    if (changed) {
        bar_dirty();
    }
}

/* ---- Contract. ---- */

void bar_audio_init(void)
{
    if (audio_ctx != NULL) {
        return;
    }
    audio_ml = pa_glib_mainloop_new(g_main_context_default());
    if (audio_ml == NULL) {
        return;
    }
    audio_ctx = pa_context_new(pa_glib_mainloop_get_api(audio_ml), "bar");
    if (audio_ctx == NULL) {
        pa_glib_mainloop_free(audio_ml);
        audio_ml = NULL;
        return;
    }
    pa_context_set_state_callback(audio_ctx, audio_state_cb, NULL);
    if (pa_context_connect(audio_ctx, NULL, PA_CONTEXT_NOFLAGS, NULL) < 0) {
        pa_context_unref(audio_ctx);
        audio_ctx = NULL;
        pa_glib_mainloop_free(audio_ml);
        audio_ml = NULL;
    }
}

void bar_audio_tick(void)
{
    gint64 now = g_get_monotonic_time();

    if (!audio_refresh_due(now, audio_last_tick)) {
        return;
    }
    audio_last_tick = now;
    audio_request();
    audio_alsa_tick();
}

int bar_gain(void)
{
    return audio_gain;
}

int bar_muted(void)
{
    return audio_muted;
}

int bar_jack(void)
{
    return audio_jack;
}

void bar_set_gain(int percent)
{
    pa_cvolume volume;
    pa_operation *operation;

    percent = audio_clamp_gain(percent);
    if (audio_ctx == NULL || !audio_ready || audio_sink[0] == '\0') {
        return;
    }
    if (audio_channels < 1) {
        audio_channels = 1;
    }
    if (audio_channels > (int)PA_CHANNELS_MAX) {
        audio_channels = (int)PA_CHANNELS_MAX;
    }
    pa_cvolume_init(&volume);
    pa_cvolume_set(&volume, (unsigned)audio_channels,
                   audio_percent_to_volume(percent));
    operation = pa_context_set_sink_volume_by_name(audio_ctx, audio_sink,
                                                    &volume, NULL, NULL);
    if (operation != NULL) {
        pa_operation_unref(operation);
    }
}

void bar_set_mute(int muted)
{
    pa_operation *operation;

    if (audio_ctx == NULL || !audio_ready || audio_sink[0] == '\0') {
        return;
    }
    operation = pa_context_set_sink_mute_by_name(audio_ctx, audio_sink,
                                                 muted ? 1 : 0, NULL, NULL);
    if (operation != NULL) {
        pa_operation_unref(operation);
    }
}
