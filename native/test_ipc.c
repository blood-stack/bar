#include <assert.h>
#include "ipc.c"
void bar_dirty(void) {}
void bar_dock_set(int s, int x, int y, int w, int h) {
    assert(s >= 0 && s < 3);
    if (s == 2) assert(x == 2048 && y == 2048 && w == 3840 && h == 112);
}
int main(void) {
    receive_message(3, "[{\"name\":\"DP-2\",\"active\":true,\"rect\":{\"x\":2048,\"y\":0,\"width\":3840,\"height\":2160}}]");
    receive_message(1, "[{\"output\":\"DP-2\",\"name\":\"3:<b>test</b>\",\"focused\":true},{\"output\":\"DVI-D-0\",\"name\":\"9\",\"urgent\":true}]");
    assert(bar_workspace_count(2)==1 && bar_workspace_count(0)==0);
    assert(bar_workspace_state(2,0)==1 && bar_workspace_state(1,0)==4);
    assert(!strcmp(bar_workspace_name(2,0),"<b>test</b>"));
    assert(!strcmp(bar_workspace_name(1,0),"9"));
    receive_message(0x80000002,"{\"change\":\"resize\"}");
    assert(!strcmp(bar_mode(),"resize"));
    receive_message(1,"broken");
    assert(bar_workspace_count(2)==1);
    receive_message(1,"[]");
    assert(bar_workspace_count(2)==0);
}
