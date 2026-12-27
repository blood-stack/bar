#include "bar.h"
#include <X11/Xlib.h>
#include <glib-unix.h>
#include <json-c/json.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <errno.h>

static const char *outputs[] = {"HDMI-0","DVI-D-0","DP-2"};
typedef struct { char *name, *label; int state; } Workspace;
static Workspace spaces[3][100];
static int count[3], fd = -1;
static char *mode;
static unsigned char buffer[1024 * 1024];
static size_t used;
static bool pending[13];
static gint64 last_reply;

int bar_workspace_count(int s) { return count[s]; }
int bar_workspace_state(int s, int i) { return spaces[s][i].state; }
const char *bar_workspace_name(int s, int i) { return spaces[s][i].label; }
const char *bar_mode(void) { return mode ? mode : ""; }

static void request(uint32_t type, const char *payload) {
    if (fd < 0 || (type && pending[type])) return;
    uint32_t len = strlen(payload);
    struct iovec parts[] = {{"i3-ipc",6},{&len,4},{&type,4},{(void*)payload,len}};
    struct msghdr msg = {.msg_iov=parts,.msg_iovlen=4};
    if (sendmsg(fd,&msg,MSG_NOSIGNAL) != 14 + len) {
        shutdown(fd,SHUT_RDWR);
        return;
    }
    if (type) pending[type] = true;
}

void bar_focus(int id) {
    int s = (id-100)/100, i = (id-100)%100;
    if (id < 100 || s >= 3 || i >= count[s]) return;
    const char *name = spaces[s][i].name;
    if (strpbrk(name,"\r\n")) return;
    GString *cmd = g_string_new("workspace --no-auto-back-and-forth \"");
    for (; *name; ++name) {
        if (*name=='"' || *name=='\\') g_string_append_c(cmd,'\\');
        g_string_append_c(cmd,*name);
    }
    g_string_append_c(cmd,'"');
    request(0,cmd->str);
    g_string_free(cmd,TRUE);
}

static void clear_spaces(void) {
    for (int s=0;s<3;s++) {
        for (int i=0;i<count[s];i++) {
            g_free(spaces[s][i].name);
            g_free(spaces[s][i].label);
        }
        count[s]=0;
    }
}
static void receive_message(uint32_t type, const char *body) {
    if (type < G_N_ELEMENTS(pending)) pending[type]=false;
    json_object *data=json_tokener_parse(body);
    if (!data) return;
    last_reply=g_get_monotonic_time();
    if ((type==1 || type==3) && json_object_is_type(data,json_type_array)) {
        if (type==1) clear_spaces();
        bool active[3]={0};
        for (size_t i=0;i<json_object_array_length(data);i++) {
            json_object *obj=json_object_array_get_idx(data,i);
            const char *output=json_object_get_string(json_object_object_get(obj,type==1?"output":"name"));
            int s=0;
            while (s<3 && g_strcmp0(output,outputs[s])) s++;
            if (s==3) continue;
            if (type==3) {
                if (!json_object_get_boolean(json_object_object_get(obj,"active"))) continue;
                json_object *r=json_object_object_get(obj,"rect");
                #define POS(key) json_object_get_int(json_object_object_get(r,key))
                if (POS("width")>0 && POS("height")>0) {
                    const int heights[]={88,77,112};
                    int h=MIN(heights[s],POS("height"));
                    bar_dock_set(s,POS("x"),POS("y")+POS("height")-h,POS("width"),h);
                    active[s]=true;
                }
                #undef POS
            } else if (count[s]<100) {
                const char *name=json_object_get_string(json_object_object_get(obj,"name"));
                if (!name || strlen(name)>4096) continue;
                Workspace *w=&spaces[s][count[s]++];
                w->name=g_strdup(name);
                const char *p=name;
                while (g_ascii_isdigit(*p)) p++;
                w->label=g_strdup(p!=name && *p==':' && p[1]?p+1:name);
                w->state=json_object_get_boolean(json_object_object_get(obj,"urgent"))?4:
                    json_object_get_boolean(json_object_object_get(obj,"focused"))?1:
                    json_object_get_boolean(json_object_object_get(obj,"visible"))?2:3;
            }
        }
        if (type==3) for (int s=0;s<3;s++) if (!active[s]) bar_dock_set(s,0,0,0,0);
        bar_dirty();
    } else if (type==0x80000002 || type==12) {
        const char *name=json_object_get_string(json_object_object_get(data,type==12?"name":"change"));
        g_free(mode);
        mode=name && strcmp(name,"default") ? g_markup_escape_text(name,-1) : NULL;
        bar_dirty();
    } else if (type==0x80000000 || type==0x80000001) {
        if (type==0x80000001) request(3,"");
        request(1,"");
    }
    json_object_put(data);
}

static gboolean readable(int socket, GIOCondition flags, gpointer unused) {
    ssize_t n=recv(socket,buffer+used,sizeof buffer-used-1,0);
    if (n<0 && (errno==EINTR || errno==EAGAIN)) return G_SOURCE_CONTINUE;
    if (n<=0) goto disconnected;
    used+=n;
    while (used>=14) {
        uint32_t size,type;
        memcpy(&size,buffer+6,4);
        memcpy(&type,buffer+10,4);
        if (memcmp(buffer,"i3-ipc",6) || size>sizeof buffer-15) goto disconnected;
        if (used<14+size) break;
        char end=buffer[14+size];
        buffer[14+size]=0;
        receive_message(type,(char*)buffer+14);
        buffer[14+size]=end;
        used-=14+size;
        memmove(buffer,buffer+14+size,used);
    }
    return G_SOURCE_CONTINUE;
disconnected:
    close(socket);
    fd=-1;
    used=0;
    return G_SOURCE_REMOVE;
}

void bar_ipc_start(void) {
    struct sockaddr_un sa={.sun_family=AF_UNIX};
    const char *path=g_getenv("I3SOCK");
    if (path) g_strlcpy(sa.sun_path,path,sizeof sa.sun_path);
    else {
        Display *d=XOpenDisplay(NULL);
        if (!d) return;
        Atom atom=XInternAtom(d,"I3_SOCKET_PATH",False), actual;
        int fmt;
        unsigned long len,left;
        unsigned char *value=NULL;
        if (!XGetWindowProperty(d,DefaultRootWindow(d),atom,0,128,False,AnyPropertyType,
                                &actual,&fmt,&len,&left,&value) && value && fmt==8)
            g_strlcpy(sa.sun_path,(char*)value,sizeof sa.sun_path);
        if (value) XFree(value);
        XCloseDisplay(d);
    }
    if (!sa.sun_path[0]) return;
    fd=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC|SOCK_NONBLOCK,0);
    if (fd<0) return;
    if (connect(fd,(struct sockaddr*)&sa,sizeof sa)<0) {
        close(fd);
        fd=-1;
        return;
    }
    memset(pending,0,sizeof pending);
    last_reply=g_get_monotonic_time();
    g_unix_fd_add(fd,G_IO_IN|G_IO_HUP|G_IO_ERR,readable,NULL);
    request(2,"[\"workspace\",\"output\",\"mode\"]");
    request(3,"");
    request(1,"");
    request(12,"");
}
void bar_ipc_tick(void) {
    if (fd<0) bar_ipc_start();
    else if (g_get_monotonic_time()-last_reply>3000000) shutdown(fd,SHUT_RDWR);
    else {
        request(3,"");
        request(1,"");
        request(12,"");
    }
}

void bar_demo(void) {
    receive_message(3,"[{ \"name\":\"HDMI-0\",\"active\":true,\"rect\":{\"x\":5888,\"y\":540,\"width\":1920,\"height\":1080}},"
                      "{\"name\":\"DVI-D-0\",\"active\":true,\"rect\":{\"x\":0,\"y\":504,\"width\":2048,\"height\":1152}},"
                      "{\"name\":\"DP-2\",\"active\":true,\"rect\":{\"x\":2048,\"y\":0,\"width\":3840,\"height\":2160}}]");
    receive_message(1,"[{\"output\":\"HDMI-0\",\"name\":\"1:one\",\"visible\":true},"
                      "{\"output\":\"DVI-D-0\",\"name\":\"2:two\",\"visible\":true},"
                      "{\"output\":\"DP-2\",\"name\":\"3:<b>three</b>\",\"focused\":true}]");
}
