// Test only. Observe changed X pixels after sending real input to the isolated fixture.
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XTest.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include <string.h>

static int64_t now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return ts.tv_sec*1000000LL+ts.tv_nsec/1000;
}
static int compare(const void *a,const void *b) { return *(int*)a-*(int*)b; }
int main(int argc,char **argv) {
    if (argc!=5 || !getenv("BAR_FIXTURE") || !getenv("BAR_TEST_DISPLAY") ||
        strcmp(getenv("BAR_TEST_DISPLAY"),getenv("DISPLAY"))) return 2;
    Display *d=XOpenDisplay(NULL);
    if (!d) return 3;
    Window win=strtoul(argv[1],NULL,0);
    int left=atoi(argv[2]),width=atoi(argv[3]),button=atoi(argv[4]);
    XWarpPointer(d,None,win,0,0,0,0,left+width/2,50);
    XSync(d,False);
    int times[100];
    for (int i=0;i<100;i++) {
        XImage *before=XGetImage(d,win,left,0,width,110,AllPlanes,ZPixmap);
        int64_t start=now();
        XTestFakeButtonEvent(d,button+i%2,True,0);
        XTestFakeButtonEvent(d,button+i%2,False,0);
        XFlush(d);
        for (;;) {
            usleep(1000);
            XImage *after=XGetImage(d,win,left,0,width,110,AllPlanes,ZPixmap);
            int changed=memcmp(before->data,after->data,before->bytes_per_line*110);
            XDestroyImage(after);
            times[i]=now()-start;
            if (times[i]>500000) { fprintf(stderr,"Missing response for click %d\n",i); return 1; }
            if (changed) break;
        }
        XDestroyImage(before);
        usleep(8000);
    }
    XCloseDisplay(d);
    qsort(times,100,sizeof *times,compare);
    printf("100 pixel responses: p95 %d us, max %d us\n",times[94],times[99]);
    return times[94]>50000;
}
