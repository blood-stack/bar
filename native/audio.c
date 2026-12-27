#include "bar.h"
#include <alsa/asoundlib.h>
#include <pulse/glib-mainloop.h>
#include <pulse/pulseaudio.h>

#define AUDIO_HW_SINK "alsa_output.pci-0000_30_00.6.pro-output-0"

static pa_glib_mainloop *loop;
static pa_context *context;
static char sink[512];
static int gain=-1, muted, jack;
static uint8_t channels;
static bool pending, again;
static gint64 requested;
static snd_ctl_t *ctl;

static int audio_clamp_gain(int p) { return CLAMP(p,0,300); }
static int audio_jack_from_switches(int front,int surround) {
    return front ? (surround ? 0 : 1) : 2;
}
static pa_volume_t audio_percent_to_volume(int percent) {
    return (PA_VOLUME_NORM*audio_clamp_gain(percent)+50)/100;
}
static int audio_cvolume_percent(const pa_cvolume *v) {
    if (!v || !v->channels) return -1;
    return ((uint64_t)v->values[0]*100+PA_VOLUME_NORM/2)/PA_VOLUME_NORM;
}
static bool audio_event_refreshes(pa_subscription_event_type_t event) {
    int f=event & PA_SUBSCRIPTION_EVENT_FACILITY_MASK;
    return f==PA_SUBSCRIPTION_EVENT_SINK || f==PA_SUBSCRIPTION_EVENT_SERVER;
}
static int audio_select_sink(const char *hardware,const char *fallback,char *out,size_t size) {
    const char *selected=hardware && *hardware?hardware:fallback;
    return selected && *selected && g_strlcpy(out,selected,size)<size?0:-1;
}
static bool issued(pa_operation *op) {
    if (!op) return false;
    pa_operation_unref(op);
    return true;
}
static void refresh(void);
static void accept(pa_context *ctx,const pa_sink_info *info,int end,void *hardware) {
    if (!end && info) {
        int percent=audio_cvolume_percent(&info->volume);
        channels=info->volume.channels;
        if (audio_select_sink(hardware?info->name:NULL,info->name,sink,sizeof sink)) percent=-1;
        if (percent!=gain || muted!=!!info->mute) {
            gain=percent;
            muted=!!info->mute;
            bar_dirty();
        }
        return;
    }
    // NULL name queries the server's default sink.
    if (end<0 && hardware && issued(pa_context_get_sink_info_by_name(ctx,NULL,accept,NULL))) return;
    if (end<0) { gain=-1; sink[0]=0; bar_dirty(); }
    pending=false;
    if (again) { again=false; refresh(); }
}
static void refresh(void) {
    if (!context || pa_context_get_state(context)!=PA_CONTEXT_READY) return;
    if (pending) { again=true; return; }
    requested=g_get_monotonic_time();
    pending=issued(pa_context_get_sink_info_by_name(context,AUDIO_HW_SINK,accept,GINT_TO_POINTER(1)));
}
static void changed(pa_context *ctx,pa_subscription_event_type_t type,uint32_t index,void *unused) {
    if (audio_event_refreshes(type)) refresh();
}
static void ready(pa_context *ctx,void *unused) {
    if (pa_context_get_state(ctx)==PA_CONTEXT_READY) {
        pa_context_set_subscribe_callback(ctx,changed,NULL);
        issued(pa_context_subscribe(ctx,PA_SUBSCRIPTION_MASK_SINK|PA_SUBSCRIPTION_MASK_SERVER,NULL,NULL));
        refresh();
    }
}

static bool read_switch(const char *name,int *on) {
    snd_ctl_elem_value_t *v;
    snd_ctl_elem_value_alloca(&v);
    snd_ctl_elem_value_set_interface(v,SND_CTL_ELEM_IFACE_MIXER);
    snd_ctl_elem_value_set_name(v,name);
    if (snd_ctl_elem_read(ctl,v)<0) return false;
    *on=snd_ctl_elem_value_get_boolean(v,0) || snd_ctl_elem_value_get_boolean(v,1);
    return true;
}
static void read_jack(void) {
    if (!ctl) {
        char *devices=NULL;
        if (g_file_get_contents("/proc/asound/pcm",&devices,NULL,NULL)) {
            for (char *p=devices;p && *p;) {
                char *e=strchr(p,'\n');
                if (e) *e++=0;
                int card;
                if (strstr(p,"ALC897 Analog") && sscanf(p,"%d-",&card)==1) {
                    char hw[24];
                    snprintf(hw,sizeof hw,"hw:%d",card);
                    if (snd_ctl_open(&ctl,hw,SND_CTL_NONBLOCK)<0) ctl=NULL;
                    break;
                }
                p=e;
            }
            g_free(devices);
        }
    }
    int front,surround;
    if (ctl && read_switch("Front Playback Switch",&front) && read_switch("Surround Playback Switch",&surround))
        jack=audio_jack_from_switches(front,surround);
    else if (ctl) { snd_ctl_close(ctl); ctl=NULL; jack=0; }
}

void bar_audio_init(void) {
    if (!loop) loop=pa_glib_mainloop_new(g_main_context_default());
    if (!loop) return;
    context=pa_context_new(pa_glib_mainloop_get_api(loop),"bar");
    if (!context) return;
    pa_context_set_state_callback(context,ready,NULL);
    pa_context_connect(context,NULL,PA_CONTEXT_NOAUTOSPAWN,NULL);
}
void bar_audio_tick(void) {
    if (!context || !PA_CONTEXT_IS_GOOD(pa_context_get_state(context)) ||
        (pending && g_get_monotonic_time()-requested>2000000)) {
        if (context) {
            pa_context_set_state_callback(context,NULL,NULL);
            pa_context_disconnect(context);
            pa_context_unref(context);
        }
        pending=again=false;
        gain=-1;
        sink[0]=0;
        bar_audio_init();
    }
    refresh();
    read_jack();
}
int bar_gain(void) { return gain; }
int bar_muted(void) { return muted; }
int bar_jack(void) { return jack; }
void bar_set_gain(int percent) {
    if (!context || !*sink || !channels) return;
    pa_cvolume v;
    pa_cvolume_set(&v,channels,audio_percent_to_volume(percent));
    if (issued(pa_context_set_sink_volume_by_name(context,sink,&v,NULL,NULL))) gain=percent;
}
void bar_set_mute(int value) {
    if (context && *sink && issued(pa_context_set_sink_mute_by_name(context,sink,value,NULL,NULL))) muted=value;
}
