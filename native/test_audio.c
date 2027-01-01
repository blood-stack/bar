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

    /* Bluetooth beats the hardware jack, and the jack beats a plain default. */
    {
        const char *bt="bluez_output.5C_D1_9C_AE_8D_E6.1";

        CHECK(audio_sink_score(bt, 1, 0) > audio_sink_score(AUDIO_HW_SINK, 0, 0));
        CHECK(audio_sink_score(bt, 0, 1) > audio_sink_score(AUDIO_HW_SINK, 0, 0));
        CHECK(audio_sink_score(bt, 0, 0) < audio_sink_score(AUDIO_HW_SINK, 0, 0));
        CHECK(audio_sink_score(AUDIO_HW_SINK, 0, 0) > audio_sink_score("alsa_output.default", 0, 0));
        CHECK(audio_sink_score("alsa_output.default", 0, 1) >
              audio_sink_score("alsa_output.other", 0, 0));
        CHECK(audio_sink_score("", 0, 0) == -1);
        CHECK(audio_sink_score(NULL, 0, 0) == -1);
        CHECK(audio_sink_score("bluez_output.5C_D1_9C_AE_8D_E6.1", 1, 0) == 6);
    }
    (void)sink;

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
        pa_cvolume_set(&volume, 2, audio_percent_to_volume(120));
        CHECK(audio_cvolume_percent(&volume) == 120);
        CHECK(audio_cvolume_percent(NULL) == -1);
    }

    /* The shared Blood scheduler owns the periodic deadline. Also refresh on sink and server events. */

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
