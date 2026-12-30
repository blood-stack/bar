#include "bar.h"
#include <X11/Xlib.h>
#include <X11/Xresource.h>
#include <glib-unix.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <sys/file.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

#define DUNST "org.dunstproject.cmd0"
#define DEST "org.freedesktop.Notifications"
#define OBJECT "/org/freedesktop/Notifications"
#define PROPS "org.freedesktop.DBus.Properties"

static bool demo, readonly, trace, timing, dirty, stopping;
static int kelvin=4500, demo_gain=100, dnd=-1;
static char day[128], clock_time[32], wal[8]="#cbe4ff";
static char *temperature_path, *mute_path, *wal_path;
static char *foreground[]={wal,"#ffffff","#ffffff","#f0f0f0","#ffffff","#ff6b6b","#a0a0a0","#666666"};
static char *background[]={NULL,"#34548D","#34548D","#444c52","#900000",NULL,NULL,NULL};
static gint64 input_start;
static GDBusConnection *bus;
static bool dnd_pending, heat_pending;
static int queued_heat;
static GFileMonitor *heat_watch,*mute_watch;

void bar_dirty(void) { dirty=true; }
uint64_t bar_now(void) { return g_get_monotonic_time(); }

static bool valid_color(const char *p) {
    return p && *p=='#' && strspn(p+1,"0123456789abcdefABCDEF")==6;
}
static void theme(void) {
    Display *d=XOpenDisplay(NULL);
    if (!d) return;
    const char *roles[]={"focus","active","inactive"};
    for (int i=1;i<=3;i++) {
        char key[80];
        snprintf(key,sizeof key,"%s_bg",roles[i-1]);
        const char *bg=XGetDefault(d,"i3wm.ui",key);
        if (valid_color(bg)) background[i]=g_strndup(bg,7);
        snprintf(key,sizeof key,"%s_text",roles[i-1]);
        const char *fg=XGetDefault(d,"i3wm.ui",key);
        if (valid_color(fg)) foreground[i]=g_strndup(fg,7);
    }
    XCloseDisplay(d);
}
static int parse_temperature(const char *p) {
    char *end;
    gint64 value=g_ascii_strtoll(p,&end,10);
    while (g_ascii_isspace(*end)) end++;
    return *end || value<1000 || value>6500 ? -1 : (int)value;
}
static void read_local(void) {
    if (demo) return;
    char *data=NULL;
    if (!heat_pending) {
        if (g_file_get_contents(temperature_path,&data,NULL,NULL)) {
            kelvin=parse_temperature(data);
            g_clear_pointer(&data,g_free);
        } else kelvin=g_file_test(temperature_path,G_FILE_TEST_EXISTS)?-1:6500;
    }
    g_strlcpy(wal,"#cbe4ff",sizeof wal);
    if (g_file_get_contents(wal_path,&data,NULL,NULL)) {
        for (char *p=data;p && *p;p=strchr(p,'\n')) {
            if (*p=='\n') p++;
            if (!strncmp(p,"color7=",7) && (p[7]=='\'' || p[7]=='"') &&
                valid_color(p+8) && p[15]==p[7]) {
                g_strlcpy(wal,p+8,sizeof wal);
                break;
            }
        }
        g_free(data);
    }
}
static void local_changed(GFileMonitor *m,GFile *file,GFile *other,GFileMonitorEvent event,gpointer user) {
    read_local();
    if (dnd<0 && dnd!=-3) dnd=g_file_test(mute_path,G_FILE_TEST_EXISTS)?-2:-1;
    bar_dirty();
}
static GFileMonitor *watch(const char *path) {
    GFile *file=g_file_new_for_path(path);
    GFileMonitor *m=g_file_monitor_file(file,G_FILE_MONITOR_NONE,NULL,NULL);
    g_object_unref(file);
    if (m) g_signal_connect(m,"changed",G_CALLBACK(local_changed),NULL);
    return m;
}
static void dnd_result(GObject *source,GAsyncResult *result,gpointer user) {
    GVariant *reply=g_dbus_connection_call_finish(G_DBUS_CONNECTION(source),result,NULL);
    dnd_pending=false;
    int next=-3;
    if (reply) {
        GVariant *props=g_variant_get_child_value(reply,0);
        gboolean paused=FALSE;
        guint waiting=0;
        if (g_variant_lookup(props,"paused","b",&paused)) {
            g_variant_lookup(props,"waitingLength","u",&waiting);
            next=paused?(int)MIN(waiting,G_MAXINT):(g_file_test(mute_path,G_FILE_TEST_EXISTS)?-2:-1);
        }
        g_variant_unref(props);
        g_variant_unref(reply);
    }
    if (next!=dnd) { dnd=next; bar_dirty(); }
}
static void refresh_dnd(void) {
    if (!bus || dnd_pending) return;
    dnd_pending=true;
    g_dbus_connection_call(bus,DEST,OBJECT,PROPS,"GetAll",g_variant_new("(s)",DUNST),
        G_VARIANT_TYPE("(a{sv})"),G_DBUS_CALL_FLAGS_NO_AUTO_START,600,NULL,dnd_result,NULL);
}
static void dnd_changed(GDBusConnection *c,const char *sender,const char *path,const char *iface,
                        const char *signal,GVariant *args,gpointer data) { refresh_dnd(); }
static void change_dnd(int button) {
    if (!bus) return;
    if (button==1 && g_unlink(mute_path) && errno!=ENOENT) return;
    if (button==2) {
        char *dir=g_path_get_dirname(mute_path);
        int status=g_mkdir_with_parents(dir,0700);
        g_free(dir);
        if (status || !g_file_set_contents(mute_path,"",0,NULL)) return;
    }
    g_dbus_connection_call(bus,DEST,OBJECT,PROPS,"Set",
        g_variant_new("(ssv)",DUNST,"paused",g_variant_new_boolean(button==3)),
        NULL,G_DBUS_CALL_FLAGS_NO_AUTO_START,600,NULL,NULL,NULL);
    refresh_dnd();
}

static const char *track(void) {
    return demo?"An example 🎵 <live> & artist - a very long title for a small test window.mkv":bar_track();
}
static char *clip_track(const char *title,int length) {
    glong n=g_utf8_strlen(title,-1);
    if (length>=n) return g_markup_escape_text(title,-1);
    const char *ext=strrchr(title,'.');
    const char *types[]={"mp4","mkv","webm","mov","m4v","avi","mpg","mpeg","ts","mts","m2ts",
        "wmv","flv","3gp","mp3","m4a","flac","ogg","opus","wav","aac",NULL};
    bool suffix=false;
    if (ext) for (int i=0;types[i];i++) if (!g_ascii_strcasecmp(ext+1,types[i])) suffix=true;
    char *part=suffix?g_strdup(g_utf8_offset_to_pointer(title,n-length)):g_utf8_substring(title,0,length);
    char *escaped=g_markup_escape_text(suffix?g_strchug(part):g_strchomp(part),-1);
    char *label=g_strconcat(suffix?"…":"",escaped,suffix?"":"…",NULL);
    g_free(part);
    g_free(escaped);
    return label;
}
int bar_temperature(void) { return kelvin; }
int bar_volume(void) { return demo?demo_gain:bar_gain(); }
int bar_is_muted(void) { return demo?0:bar_muted(); }
int bar_output(void) { return demo?1:bar_jack(); }
int bar_dnd(void) { return dnd; }
int bar_is_playing(void) { return demo?1:bar_playing(); }
int bar_track_length(void) { return g_utf8_strlen(track(),-1); }

uint64_t bar_text(int field,int index,char *buf,size_t len) {
    char *owned=NULL;
    const char *text="";
    if (field==0) text=bar_mode();
    else if (field==4) text=owned=clip_track(track(),index);
    else if (field==5) text=index?clock_time:day;
    else if (field>=100) text=bar_workspace_name(field-100,index);
    size_t n=strlen(text);
    if (n>len) n=0;
    memcpy(buf,text,n);
    g_free(owned);
    return n;
}
int bar_width(int s,const char *text,size_t n) {
    char *label=g_strndup(text,n);
    int width=bar_measure(s,label);
    g_free(label);
    return width;
}
void bar_paint(int s,int x,int w,const char *text,size_t n,int style,int id) {
    char *label=g_strndup(text,n);
    if (trace && id) fprintf(stderr,"hit %d %d %d %d\n",s,id,x,w);
    bar_draw(s,x,w,label,foreground[style],background[style],id);
    if (id==4 && !demo) bar_media_displayed();
    g_free(label);
}
void bar_finish(int s) {
    bar_end(s);
    if (input_start && s==2) {
        if (trace) fprintf(stderr,"paint %ld\n",(long)(bar_now()-input_start));
        input_start=0;
    }
}

typedef struct { int id,button,x,y; } Click;
static Click clicks[1024];
static unsigned head,tail;
void bar_click(int s,int id,int button,int x,int y) {
    if (!id || readonly) return;
    if (tail-head>=G_N_ELEMENTS(clicks)) {
        g_warning("Input queue full");
        return;
    }
    if (!input_start) input_start=bar_now();
    clicks[tail++%G_N_ELEMENTS(clicks)]=(Click){id,button,x,y};
    bar_dirty();
}
int bar_pop(int *out,size_t n) {
    if (head==tail || n!=4) return 0;
    Click click=clicks[head++%G_N_ELEMENTS(clicks)];
    out[0]=click.id; out[1]=click.button; out[2]=click.x; out[3]=click.y;
    return 1;
}
void bar_spawn(const char *const argv[]) {
    GError *err=NULL;
    if (!g_spawn_async(NULL,(char**)argv,NULL,G_SPAWN_SEARCH_PATH|G_SPAWN_STDOUT_TO_DEV_NULL,NULL,NULL,NULL,&err)) {
        g_warning("%s",err->message);
        g_error_free(err);
    }
}
static void apply_heat(void);
static void applied(GObject *process,GAsyncResult *result,gpointer data) {
    heat_pending=false;
    if (!g_subprocess_wait_check_finish(G_SUBPROCESS(process),result,NULL)) {
        queued_heat=0;
        kelvin=-1;
    } else if (queued_heat) apply_heat();
    else read_local();
    bar_dirty();
}
static void apply_heat(void) {
    char step[32];
    snprintf(step,sizeof step,"%d",queued_heat);
    queued_heat=0;
    char *path=g_build_filename(g_get_home_dir(),"scripts/redshift-control",NULL);
    GSubprocess *p=g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_SILENCE,NULL,path,"adjust",step,"--no-notify",NULL);
    g_free(path);
    if (!p) { kelvin=-1; return; }
    heat_pending=true;
    g_subprocess_wait_check_async(p,NULL,applied,NULL);
    g_object_unref(p);
}
void bar_action(int id,int value,int x,int y) {
    if (trace) fprintf(stderr,"action %d %d\n",id,value);
    if (readonly) return;
    if (id==1) {
        kelvin+=value;
        if (trace) fprintf(stderr,"temperature %d\n",kelvin);
        if (!demo) {
            queued_heat+=value;
            if (!heat_pending) apply_heat();
        }
    } else if (demo) {
        if (id==2) demo_gain=value;
        if (id==3) dnd=value==3?0:-value;
    } else if (id==2) bar_set_gain(value);
    else if (id==3) change_dnd(value);
    else if (id==4) bar_media_click(value);
    else if (id==5) {
        char px[32],py[32];
        snprintf(px,sizeof px,"--posx=%d",x-100);
        snprintf(py,sizeof py,"--posy=%d",y-200);
        bar_spawn((const char *[]){"yad","--calendar","--width=200","--height=200",
                                      "--undecorated","--fixed","--no-buttons",px,py,NULL});
    } else if (id==6 && value==2) {
        char *path=g_build_filename(g_get_home_dir(),"scripts/set-dual-jack-audio",NULL);
        bar_spawn((const char *[]){path,"--toggle-output",NULL});
        g_free(path);
    } else if (id==6) bar_set_mute(value==3);
    else if (id>=100) bar_focus(id);
}

void bar_tick(uint64_t due) {
    if (timing) fprintf(stderr,"tick %lu %lu\n",(unsigned long)due,(unsigned long)(bar_now()-due));
    time_t t=time(NULL);
    struct tm local;
    localtime_r(&t,&local);
    strftime(day,sizeof day,"%a %-m/%-d %H:%M",&local);
    strftime(clock_time,sizeof clock_time,"%H:%M",&local);
    if (demo) return;
    read_local();
    bar_ipc_tick();
    bar_audio_tick();
    bar_media_tick();
    refresh_dnd();
}

static gboolean quit(gpointer unused) { stopping=true; return G_SOURCE_REMOVE; }
static gboolean wake(gpointer unused) { return G_SOURCE_REMOVE; }
int bar_wait(uint64_t due) {
    while (!stopping && !dirty && bar_now()<due) {
        GSource *timer=g_timeout_source_new(1000);
        g_source_set_ready_time(timer,due);
        g_source_set_callback(timer,wake,NULL,NULL);
        g_source_attach(timer,NULL);
        g_main_context_iteration(NULL,TRUE);
        g_source_destroy(timer);
        g_source_unref(timer);
    }
    // Bound event draining so continuous input cannot starve the clock.
    for (int i=0;i<16 && g_main_context_iteration(NULL,FALSE);i++) {}
    dirty=false;
    return !stopping;
}

int bar_start(void) {
    // i3blocks-era tools refresh bar processes with SIGRTMIN+1 and up
    // (hex-dictation, lock keys). A process named "bar" can receive those
    // by name; the default action would end it. Ignore the refresh range and
    // keep drawing on the normal one-second tick.
    for (int sig = SIGRTMIN + 1; sig <= SIGRTMIN + 11; sig++)
        signal(sig, SIG_IGN);
    demo=g_getenv("BAR_FIXTURE")!=NULL;
    trace=g_getenv("BAR_TRACE")!=NULL;
    timing=trace || g_getenv("BAR_TIMING")!=NULL;
    readonly=g_getenv("BAR_READ_ONLY")!=NULL;
    const char *display=g_getenv("DISPLAY");
    if (!display || !*display) { g_printerr("bar: DISPLAY required\n"); return 0; }
    char *lock=g_strdup_printf("%s/blood-bar-%u.lock",g_get_user_runtime_dir(),g_str_hash(display));
    int fd=open(lock,O_CREAT|O_CLOEXEC|O_NOFOLLOW|O_RDWR,0600);
    g_free(lock);
    if (fd<0 || flock(fd,LOCK_EX|LOCK_NB)!=0) {
        g_printerr("bar: cannot acquire display lock\n");
        return 0;
    }
    if (!bar_dock_init()) { g_printerr("bar: cannot initialize X11\n"); return 0; }
    g_unix_signal_add(SIGINT,quit,NULL);
    g_unix_signal_add(SIGTERM,quit,NULL);
    theme();
    if (demo) { bar_demo(); return 1; }
    temperature_path=g_build_filename(g_get_user_state_dir(),"redshift/temperature",NULL);
    mute_path=g_build_filename(g_get_user_config_dir(),"codex-notification-sound/audio-muted",NULL);
    wal_path=g_build_filename(g_get_user_cache_dir(),"wal/colors.sh",NULL);
    heat_watch=watch(temperature_path);
    mute_watch=watch(mute_path);
    bus=g_bus_get_sync(G_BUS_TYPE_SESSION,NULL,NULL);
    if (bus) {
        g_dbus_connection_set_exit_on_close(bus,FALSE);
        g_dbus_connection_signal_subscribe(bus,DEST,PROPS,"PropertiesChanged",OBJECT,DUNST,
            G_DBUS_SIGNAL_FLAGS_NONE,dnd_changed,NULL,NULL);
    } else dnd=-3;
    bar_audio_init();
    bar_media_init();
    return 1;
}
void bar_stop(void) {
    g_clear_object(&heat_watch);
    g_clear_object(&mute_watch);
    g_clear_object(&bus);
    bar_dock_stop();
}
