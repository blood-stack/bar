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
// Bluetooth wins while it plays or is chosen, then the hardware jack, then the default.
static int audio_sink_score(const char *name,int running,int is_default) {
    if (!name || !*name) return -1;
    if (g_str_has_prefix(name,"bluez_output.")) {
        if (running) return 6;
        if (is_default) return 5;
        return 1;
    }
    if (g_strcmp0(name,AUDIO_HW_SINK)==0) return 4;
    if (is_default) return 3;
    return 2;
}
static bool issued(pa_operation *op) {
    if (!op) return false;
    pa_operation_unref(op);
    return true;
}
static void refresh(void);
static char default_sink[512];

// Best sink seen so far in one listing, so a single query yields name and level.
static int best_score;
static char best_sink[512];
static int best_gain, best_muted, best_channels;

static void pick(pa_context *ctx,const pa_sink_info *info,int end,void *unused) {
    if (!end && info) {
        int score=audio_sink_score(info->name,info->state==PA_SINK_RUNNING,
                                   g_strcmp0(info->name,default_sink)==0);
        if (score>best_score) {
            best_score=score;
            g_strlcpy(best_sink,info->name,sizeof best_sink);
            best_gain=audio_cvolume_percent(&info->volume);
            best_muted=!!info->mute;
            best_channels=info->volume.channels;
        }
        return;
    }
    int percent=-1, now_muted=0;
    if (end>0 && best_score>=0) {
        g_strlcpy(sink,best_sink,sizeof sink);
        percent=best_gain;
        now_muted=best_muted;
        channels=(uint8_t)best_channels;
    } else {
        sink[0]=0;
    }
    if (percent!=gain || now_muted!=muted) {
        gain=percent;
        muted=now_muted;
        bar_dirty();
    }
    pending=false;
    if (again) { again=false; refresh(); }
}
static void server(pa_context *ctx,const pa_server_info *info,void *unused) {
    g_strlcpy(default_sink,info && info->default_sink_name?info->default_sink_name:"",
              sizeof default_sink);
    best_score=-1;
    best_sink[0]=0;
    if (!issued(pa_context_get_sink_info_list(ctx,pick,NULL))) { gain=-1; sink[0]=0; pending=false; }
}
static void refresh(void) {
    if (!context || pa_context_get_state(context)!=PA_CONTEXT_READY) return;
    if (pending) { again=true; return; }
    requested=g_get_monotonic_time();
    pending=issued(pa_context_get_server_info(context,server,NULL));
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
