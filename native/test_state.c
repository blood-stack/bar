#include <assert.h>
#include "state.c"
int main(void) {
    assert(parse_temperature("6500\n")==6500);
    assert(parse_temperature("900")==-1 && parse_temperature("4500oops")==-1);
    assert(parse_temperature("65536")==-1);
    char *shortened=clip_track("Rock <&> music",7);
    assert(!strcmp(shortened,"Rock &lt;&amp;…"));
    g_free(shortened);
    shortened=clip_track("clip🎵.mkv",5);
    assert(!strcmp(shortened,"…🎵.mkv"));
    g_free(shortened);
}
