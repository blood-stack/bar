/* Standalone card test: includes audio.c for static helpers and stubs bar IO. */
#include "audio.c"

#include <stdio.h>
#include <string.h>

static int dirty_count;

void bar_dirty(void) { dirty_count++; }
void bar_spawn(const char *const argv[]) { (void)argv; }

static int failures;

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                    \
        }                                                                  \
    } while (0)

int main(void)
{
    char sink[256];

    /* Public getters report unavailable before any live source is opened. */
    CHECK(bar_gain() == -1);
    CHECK(bar_muted() == 0);
    CHECK(bar_jack() == 0);

    /* Pulse hardware sink wins; the default sink is the fallback. */
    CHECK(audio_select_sink(AUDIO_HW_SINK, "alsa_output.default", sink, sizeof sink) == 0);
    CHECK(strcmp(sink, AUDIO_HW_SINK) == 0);
    CHECK(audio_select_sink("", "alsa_output.default", sink, sizeof sink) == 0);
    CHECK(strcmp(sink, "alsa_output.default") == 0);
    CHECK(audio_select_sink("", "", sink, sizeof sink) != 0);

    /* ALSA Front/Surround switches map to generic, headphones, speakers. */
    CHECK(audio_jack_from_switches(1, 1) == 0);
    CHECK(audio_jack_from_switches(1, 0) == 1);
    CHECK(audio_jack_from_switches(0, 1) == 2);
    CHECK(audio_jack_from_switches(0, 0) == 2);

    /* Gain is clamped to the 0-300% sink range; parent owns the slider math. */
    CHECK(audio_clamp_gain(-5) == 0);
    CHECK(audio_clamp_gain(0) == 0);
    CHECK(audio_clamp_gain(150) == 150);
    CHECK(audio_clamp_gain(300) == 300);
    CHECK(audio_clamp_gain(301) == 300);
    CHECK(audio_clamp_gain(1000) == 300);

    CHECK(audio_percent_to_volume(0) == 0);
    CHECK(audio_percent_to_volume(50) == PA_VOLUME_NORM / 2);
    CHECK(audio_percent_to_volume(300) == (pa_volume_t)PA_VOLUME_NORM * 3);
    CHECK(audio_percent_to_volume(500) == (pa_volume_t)PA_VOLUME_NORM * 3);

    /* bar_gain reads the first channel, as pactl's first percentage does. */
    {
        pa_cvolume volume;

        pa_cvolume_init(&volume);
        pa_cvolume_set(&volume, 2, PA_VOLUME_NORM);
        CHECK(audio_cvolume_percent(&volume) == 100);
        pa_cvolume_set(&volume, 2, (pa_volume_t)((uint64_t)PA_VOLUME_NORM * 3));
        CHECK(audio_cvolume_percent(&volume) == 300);
        pa_cvolume_set(&volume, 2, 0);
        CHECK(audio_cvolume_percent(&volume) == 0);
        CHECK(audio_cvolume_percent(NULL) == -1);
    }

    /* Refresh once per second without drift, and only for sink/server events. */
    CHECK(audio_refresh_due(0, -1) == 1);
    CHECK(audio_refresh_due(500000, 0) == 0);
    CHECK(audio_refresh_due(1000000, 0) == 1);
    CHECK(audio_refresh_due(1500000, 1000000) == 0);
    CHECK(audio_refresh_due(2000000, 1000000) == 1);

    CHECK(audio_event_refreshes(PA_SUBSCRIPTION_EVENT_SINK | PA_SUBSCRIPTION_EVENT_CHANGE) == 1);
    CHECK(audio_event_refreshes(PA_SUBSCRIPTION_EVENT_SERVER | PA_SUBSCRIPTION_EVENT_CHANGE) == 1);
    CHECK(audio_event_refreshes(PA_SUBSCRIPTION_EVENT_SINK_INPUT | PA_SUBSCRIPTION_EVENT_CHANGE) == 0);
    CHECK(audio_event_refreshes(PA_SUBSCRIPTION_EVENT_SOURCE | PA_SUBSCRIPTION_EVENT_CHANGE) == 0);

    if (failures != 0) {
        fprintf(stderr, "%d audio check(s) failed\n", failures);
        return 1;
    }

    printf("PASS audio: fallback, jack switches, 0-300 gain, 1s refresh\n");
    return 0;
}
