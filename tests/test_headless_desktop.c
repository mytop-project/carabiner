// A real compositor process on a virtual backend, not the registry harness.
// Its trusted display connection is an inherited socketpair endpoint. An
// ordinary application paints a fullscreen XDG surface and receives input.
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>
#include "xdg-shell-client.h"
#include "wlr-layer-shell-client.h"
#include "wlr-screencopy-client.h"
#include "wlr-virtual-pointer-client.h"
#include "virtual-keyboard-client.h"
#include "wlr-foreign-toplevel-client.h"
#include "ext-data-control-client.h"
#include "mytop-host-outputs-client.h"

#define WIDTH 1280
#define HEIGHT 720
#define COLOR 0x0060b040u
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static pid_t child;
static char runtime[] = "/tmp/mytop-desktop-test.XXXXXX";
static void cleanup(void) {
    if (child > 0) { kill(child, SIGTERM); waitpid(child, NULL, 0); }
    char path[sizeof(runtime) + 32];
    snprintf(path, sizeof(path), "%s/wayland-0", runtime); unlink(path);
    snprintf(path, sizeof(path), "%s/wayland-0.lock", runtime); unlink(path);
    snprintf(path, sizeof(path), "%s/broker", runtime); unlink(path);
    rmdir(runtime);
}
struct test_output {
    struct wl_output *object;
    uint32_t global;
    bool removed;
    int32_t width,height,transform;
    char name[64];
};
struct client {
    struct wl_display *display;
    struct wl_compositor *compositor;
    struct wl_shm *shm;
    struct wl_seat *seat;
    struct wl_output *output;
    struct test_output outputs[16];
    size_t output_count;
    struct mytop_host_outputs_v1 *host_outputs;
    uint32_t result_serial;
    bool result_success;
    char result_name[64], result_reason[160];
    struct xdg_wm_base *shell;
    struct zwlr_layer_shell_v1 *layer_shell;
    struct zwlr_screencopy_manager_v1 *copy;
    struct zwlr_virtual_pointer_manager_v1 *pointer;
    struct zwp_virtual_keyboard_manager_v1 *keyboard;
    struct zwlr_foreign_toplevel_manager_v1 *taskbar;
    struct ext_data_control_manager_v1 *clipboard;
    struct wl_data_device_manager *data_manager;
    uint32_t capabilities;
};
static void cap(void *data, struct wl_seat *seat, uint32_t caps) {
    (void)seat; ((struct client *)data)->capabilities = caps;
}
static void seat_name(void *data, struct wl_seat *seat, const char *name) { (void)data; (void)seat; (void)name; }
static const struct wl_seat_listener seat_listener = {.capabilities=cap,.name=seat_name};
static void output_geometry(void *d,struct wl_output *o,int32_t x,int32_t y,int32_t pw,int32_t ph,int32_t sp,
    const char *make,const char *model,int32_t transform) {
    (void)o;(void)x;(void)y;(void)pw;(void)ph;(void)sp;(void)make;(void)model;
    ((struct test_output *)d)->transform=transform;
}
static void output_mode(void *d,struct wl_output *o,uint32_t flags,int32_t w,int32_t h,int32_t hz) {
    (void)o;(void)hz;
    struct test_output *output=d;
    if(flags & WL_OUTPUT_MODE_CURRENT) {output->width=w;output->height=h;}
}
static void output_done(void *d,struct wl_output *o) {(void)d;(void)o;}
static void output_scale(void *d,struct wl_output *o,int32_t s) {(void)d;(void)o;(void)s;}
static void output_name(void *d,struct wl_output *o,const char *name) {
    (void)o; snprintf(((struct test_output *)d)->name,64,"%s",name);
}
static void output_description(void *d,struct wl_output *o,const char *s) {(void)d;(void)o;(void)s;}
static const struct wl_output_listener out_listener={.geometry=output_geometry,.mode=output_mode,
    .done=output_done,.scale=output_scale,.name=output_name,.description=output_description};
static void host_output_result(void *d,struct mytop_host_outputs_v1 *manager,
    uint32_t serial,uint32_t success,const char *name,const char *reason) {
    (void)manager;
    struct client *c=d; c->result_serial=serial; c->result_success=success!=0;
    snprintf(c->result_name,sizeof(c->result_name),"%s",name);
    snprintf(c->result_reason,sizeof(c->result_reason),"%s",reason);
}
static const struct mytop_host_outputs_v1_listener host_output_listener={.result=host_output_result};
static void shm_format(void *d,struct wl_shm *shm,uint32_t format) {(void)d;(void)shm;(void)format;}
static const struct wl_shm_listener shm_listener={.format=shm_format};
static void global(void *data, struct wl_registry *r, uint32_t name, const char *interface, uint32_t version) {
    struct client *c = data;
    (void)version;
#define BIND(field, proto, ver) if (!strcmp(interface, proto##_interface.name)) c->field = wl_registry_bind(r,name,&proto##_interface,ver)
    BIND(compositor, wl_compositor, 4);
    else if (!strcmp(interface,wl_shm_interface.name)) {
        c->shm=wl_registry_bind(r,name,&wl_shm_interface,1);
        wl_shm_add_listener(c->shm,&shm_listener,c);
    } else if (!strcmp(interface,wl_output_interface.name)) {
        CHECK(c->output_count < 16 && version >= 4);
        struct test_output *output=&c->outputs[c->output_count++];
        output->global=name;
        output->object=wl_registry_bind(r,name,&wl_output_interface,4);
        wl_output_add_listener(output->object,&out_listener,output);
        if(!c->output) c->output=output->object;
    }
    else BIND(shell, xdg_wm_base, 1);
    else BIND(layer_shell, zwlr_layer_shell_v1, 1);
    else BIND(copy, zwlr_screencopy_manager_v1, 1);
    else BIND(pointer, zwlr_virtual_pointer_manager_v1, 1);
    else BIND(keyboard, zwp_virtual_keyboard_manager_v1, 1);
    else BIND(taskbar, zwlr_foreign_toplevel_manager_v1, 1);
    else BIND(clipboard, ext_data_control_manager_v1, 1);
    else BIND(data_manager, wl_data_device_manager, 1);
    else if (!strcmp(interface,mytop_host_outputs_v1_interface.name)) {
        c->host_outputs=wl_registry_bind(r,name,&mytop_host_outputs_v1_interface,1);
        mytop_host_outputs_v1_add_listener(c->host_outputs,&host_output_listener,c);
    }
    else if (!strcmp(interface,wl_seat_interface.name)) {
        c->seat=wl_registry_bind(r,name,&wl_seat_interface,1);
        wl_seat_add_listener(c->seat,&seat_listener,c);
    }
#undef BIND
}
static void removed(void *data, struct wl_registry *r, uint32_t name) {
    (void)r;
    struct client *c=data;
    for(size_t i=0;i<c->output_count;i++) if(c->outputs[i].global==name) c->outputs[i].removed=true;
}
static const struct wl_registry_listener registry_listener = {global,removed};
static void roundtrip(struct client *c) { CHECK(wl_display_roundtrip(c->display)>=0); }
static void registry(struct client *c) {
    CHECK(c->display);
    struct wl_registry *r = wl_display_get_registry(c->display);
    wl_registry_add_listener(r,&registry_listener,c);
    roundtrip(c); roundtrip(c);
    CHECK(c->compositor && c->shm && c->seat && c->output);
}
static int backing(size_t size) {
    int fd=memfd_create("mytop-test",MFD_CLOEXEC);
    CHECK(fd>=0 && ftruncate(fd,(off_t)size)==0); return fd;
}
static struct wl_buffer *buffer(struct client *c, uint32_t format, int width, int height, int stride, void **pixels) {
    size_t n=(size_t)stride * height; int fd=backing(n);
    *pixels=mmap(NULL,n,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0); CHECK(*pixels!=MAP_FAILED);
    struct wl_shm_pool *pool=wl_shm_create_pool(c->shm,fd,(int)n);
    struct wl_buffer *buf=wl_shm_pool_create_buffer(pool,0,width,height,stride,format);
    wl_shm_pool_destroy(pool); close(fd); CHECK(buf); return buf;
}
static void ping(void *data, struct xdg_wm_base *shell, uint32_t serial) {
    (void)data; xdg_wm_base_pong(shell,serial);
}
static const struct xdg_wm_base_listener shell_listener={.ping=ping};
static bool configured;
static int32_t configured_width,configured_height;
static void configured_cb(void *data, struct xdg_surface *surface, uint32_t serial) {
    (void)data; xdg_surface_ack_configure(surface,serial); configured=true;
}
static const struct xdg_surface_listener surface_listener={.configure=configured_cb};
static void top_config(void *data, struct xdg_toplevel *top, int32_t w, int32_t h, struct wl_array *states) {
    (void)data;(void)top;(void)states;
    configured_width=w; configured_height=h;
}
static void top_close(void *data, struct xdg_toplevel *top) {(void)data;(void)top;}
static const struct xdg_toplevel_listener top_listener={.configure=top_config,.close=top_close};
static unsigned presses,releases,clicks,pointer_releases,held_motion,right_presses,right_releases;
static bool pointer_held,right_held;
static struct wl_surface *left_release_surface,*right_release_surface;
static struct wl_surface *pointer_surface,*keyboard_surface;
static double pointer_x,pointer_y;
static uint32_t last_button_serial;
static void keymap(void *data, struct wl_keyboard *k, uint32_t format,int32_t fd,uint32_t size) {
    (void)data;(void)k;(void)format;(void)size;close(fd);
}
static void key_enter(void *d,struct wl_keyboard *k,uint32_t s,struct wl_surface *sf,struct wl_array *keys)
{(void)d;(void)k;(void)s;(void)keys; keyboard_surface=sf;}
static void key_leave(void *d,struct wl_keyboard *k,uint32_t s,struct wl_surface *sf)
{(void)d;(void)k;(void)s;if(keyboard_surface==sf) keyboard_surface=NULL;}
static void key(void *d,struct wl_keyboard *k,uint32_t s,uint32_t t,uint32_t code,uint32_t state) {
    (void)d;(void)k;(void)s;(void)t;
    if(code==KEY_A) { if(state==WL_KEYBOARD_KEY_STATE_PRESSED) presses++; else releases++; }
}
static void mods(void *d,struct wl_keyboard *k,uint32_t s,uint32_t dep,uint32_t lat,uint32_t lock,uint32_t group)
{(void)d;(void)k;(void)s;(void)dep;(void)lat;(void)lock;(void)group;}
static const struct wl_keyboard_listener key_listener={.keymap=keymap,.enter=key_enter,.leave=key_leave,.key=key,.modifiers=mods};
static void p_enter(void *d,struct wl_pointer *p,uint32_t s,struct wl_surface *sf,wl_fixed_t x,wl_fixed_t y)
{(void)d;(void)p;(void)s;pointer_surface=sf;pointer_x=wl_fixed_to_double(x);pointer_y=wl_fixed_to_double(y);}
static void p_leave(void *d,struct wl_pointer *p,uint32_t s,struct wl_surface *sf)
{(void)d;(void)p;(void)s;if(pointer_surface==sf) pointer_surface=NULL;}
static void p_motion(void *d,struct wl_pointer *p,uint32_t t,wl_fixed_t x,wl_fixed_t y)
{(void)d;(void)p;(void)t;pointer_x=wl_fixed_to_double(x);pointer_y=wl_fixed_to_double(y);if(pointer_held || right_held)held_motion++;}
static void p_button(void *d,struct wl_pointer *p,uint32_t s,uint32_t t,uint32_t b,uint32_t state)
{(void)d;(void)p;(void)t;last_button_serial=s;if(b==BTN_LEFT){
    pointer_held=state==WL_POINTER_BUTTON_STATE_PRESSED;
    if(pointer_held)clicks++;else {pointer_releases++;left_release_surface=pointer_surface;}
}else if(b==BTN_RIGHT){
    right_held=state==WL_POINTER_BUTTON_STATE_PRESSED;
    if(right_held)right_presses++;else {right_releases++;right_release_surface=pointer_surface;}
}}
static void p_axis(void *d,struct wl_pointer *p,uint32_t t,uint32_t a,wl_fixed_t v)
{(void)d;(void)p;(void)t;(void)a;(void)v;}
static const struct wl_pointer_listener p_listener={.enter=p_enter,.leave=p_leave,.motion=p_motion,.button=p_button,.axis=p_axis};
static bool task_title_seen, task_app_seen;
static void task_title(void *d,struct zwlr_foreign_toplevel_handle_v1 *h,const char *title)
{(void)d;(void)h;if(!strcmp(title,"Carabiner review fixture"))task_title_seen=true;}
static void task_app(void *d,struct zwlr_foreign_toplevel_handle_v1 *h,const char *id)
{(void)d;(void)h;if(!strcmp(id,"review.fixture"))task_app_seen=true;}
static void task_output(void *d,struct zwlr_foreign_toplevel_handle_v1 *h,struct wl_output *o)
{(void)d;(void)h;(void)o;}
static void task_state(void *d,struct zwlr_foreign_toplevel_handle_v1 *h,struct wl_array *a)
{(void)d;(void)h;(void)a;}
static void task_done(void *d,struct zwlr_foreign_toplevel_handle_v1 *h){(void)d;(void)h;}
static void task_closed(void *d,struct zwlr_foreign_toplevel_handle_v1 *h)
{(void)d;zwlr_foreign_toplevel_handle_v1_destroy(h);}
static const struct zwlr_foreign_toplevel_handle_v1_listener task_listener={
    .title=task_title,.app_id=task_app,.output_enter=task_output,.output_leave=task_output,
    .state=task_state,.done=task_done,.closed=task_closed};
static void task_created(void *d,struct zwlr_foreign_toplevel_manager_v1 *m,struct zwlr_foreign_toplevel_handle_v1 *h)
{(void)d;(void)m;zwlr_foreign_toplevel_handle_v1_add_listener(h,&task_listener,NULL);}
static void task_finished(void *d,struct zwlr_foreign_toplevel_manager_v1 *m){(void)d;(void)m;}
static const struct zwlr_foreign_toplevel_manager_v1_listener task_manager_listener={.toplevel=task_created,.finished=task_finished};
static void ext_offer_mime(void *d,struct ext_data_control_offer_v1 *o,const char *mime)
{(void)d;(void)o;(void)mime;}
static const struct ext_data_control_offer_v1_listener ext_offer_listener={.offer=ext_offer_mime};
static void ext_offer(void *d,struct ext_data_control_device_v1 *v,struct ext_data_control_offer_v1 *o)
{(void)d;(void)v;ext_data_control_offer_v1_add_listener(o,&ext_offer_listener,NULL);}
static void ext_selection(void *d,struct ext_data_control_device_v1 *v,struct ext_data_control_offer_v1 *o)
{(void)d;(void)v;(void)o;}
static void ext_finished(void *d,struct ext_data_control_device_v1 *v){(void)d;(void)v;}
static const struct ext_data_control_device_v1_listener ext_listener={
    .data_offer=ext_offer,.selection=ext_selection,.finished=ext_finished,.primary_selection=ext_selection};
static const char clipboard_text[]="Carabiner private host clipboard";
static void ext_send(void *d,struct ext_data_control_source_v1 *s,const char *mime,int32_t fd)
{(void)d;(void)s;CHECK(!strcmp(mime,"text/plain"));CHECK(write(fd,clipboard_text,sizeof(clipboard_text)-1)==(ssize_t)(sizeof(clipboard_text)-1));close(fd);}
static void ext_cancelled(void *d,struct ext_data_control_source_v1 *s){(void)d;ext_data_control_source_v1_destroy(s);}
static const struct ext_data_control_source_v1_listener ext_source_listener={.send=ext_send,.cancelled=ext_cancelled};
static struct wl_data_offer *selection;
static void data_mime(void *d,struct wl_data_offer *o,const char *mime){(void)d;(void)o;(void)mime;}
static const struct wl_data_offer_listener data_offer_listener={.offer=data_mime};
static void data_offer(void *d,struct wl_data_device *v,struct wl_data_offer *o)
{(void)d;(void)v;wl_data_offer_add_listener(o,&data_offer_listener,NULL);}
static void data_enter(void *d,struct wl_data_device *v,uint32_t s,struct wl_surface *sf,wl_fixed_t x,wl_fixed_t y,struct wl_data_offer *o)
{(void)d;(void)v;(void)s;(void)sf;(void)x;(void)y;(void)o;}
static void data_leave(void *d,struct wl_data_device *v){(void)d;(void)v;}
static void data_motion(void *d,struct wl_data_device *v,uint32_t t,wl_fixed_t x,wl_fixed_t y)
{(void)d;(void)v;(void)t;(void)x;(void)y;}
static void data_drop(void *d,struct wl_data_device *v){(void)d;(void)v;}
static void data_selection(void *d,struct wl_data_device *v,struct wl_data_offer *o)
{(void)d;(void)v;selection=o;}
static const struct wl_data_device_listener data_listener={.data_offer=data_offer,.enter=data_enter,
    .leave=data_leave,.motion=data_motion,.drop=data_drop,.selection=data_selection};
struct frame {
    struct client *host;
    uint32_t expected_width,expected_height,width,height,stride,format;
    struct wl_buffer *buffer;
    void *pixels;
    bool ready,failed;
};
static void frame_buffer(void *d,struct zwlr_screencopy_frame_v1 *f,uint32_t format,uint32_t w,uint32_t h,uint32_t stride) {
    struct frame *s=d; s->width=w;s->height=h;s->stride=stride;s->format=format;
    if(w!=s->expected_width || h!=s->expected_height)
        fprintf(stderr,"capture dimensions %ux%u expected %ux%u\n",w,h,s->expected_width,s->expected_height);
    CHECK(w==s->expected_width && h==s->expected_height && stride>=w*4);
    CHECK(format==WL_SHM_FORMAT_XRGB8888 || format==WL_SHM_FORMAT_ARGB8888);
    s->buffer=buffer(s->host,format,w,h,stride,&s->pixels);
    zwlr_screencopy_frame_v1_copy(f,s->buffer);
}
static void frame_flags(void *d,struct zwlr_screencopy_frame_v1 *f,uint32_t flags){(void)d;(void)f;(void)flags;}
static void frame_ready(void *d,struct zwlr_screencopy_frame_v1 *f,uint32_t hi,uint32_t lo,uint32_t ns)
{(void)f;(void)hi;(void)lo;(void)ns;((struct frame *)d)->ready=true;}
static void frame_failed(void *d,struct zwlr_screencopy_frame_v1 *f){(void)f;((struct frame *)d)->failed=true;}
static const struct zwlr_screencopy_frame_v1_listener frame_listener={.buffer=frame_buffer,.flags=frame_flags,.ready=frame_ready,.failed=frame_failed};
// Expected dimensions are specified by the test, rather than accepted from
// the capture server. Verify every output's own pixel content, not geometry alone.
static void expect_capture(struct client *host,struct wl_output *output,uint32_t width,uint32_t height,uint32_t color) {
    bool painted=false;
    for(int tries=0;tries<20 && !painted;tries++) {
        struct frame capture={.host=host,.expected_width=width,.expected_height=height};
        struct zwlr_screencopy_frame_v1 *frame=zwlr_screencopy_manager_v1_capture_output(host->copy,0,output);
        zwlr_screencopy_frame_v1_add_listener(frame,&frame_listener,&capture);
        while(!capture.ready&&!capture.failed) roundtrip(host);
        CHECK(capture.ready && capture.pixels && capture.buffer);
        painted=true;
        // Interior points avoid cursor and border artifacts, and distinguish
        // a real fullscreen image from a single correct center pixel.
        for(uint32_t y=1;y<=3;y++) for(uint32_t x=1;x<=3;x++) {
            uint32_t *row=(uint32_t *)((char *)capture.pixels+(capture.height*y/4)*capture.stride);
            if((row[capture.width*x/4]&0xffffff)!=color) painted=false;
        }
        if(!painted) {
            uint32_t *row=(uint32_t *)((char *)capture.pixels+(capture.height/2)*capture.stride);
            fprintf(stderr,"capture center %#x expected %#x\n",row[capture.width/2]&0xffffff,color);
        }
        wl_buffer_destroy(capture.buffer);
        munmap(capture.pixels,(size_t)capture.stride*capture.height);
        zwlr_screencopy_frame_v1_destroy(frame);
        if(!painted) usleep(50000);
    }
    CHECK(painted);
}

struct painted_output {
    struct wl_surface *surface;
    struct xdg_surface *xdg;
    struct xdg_toplevel *top;
    struct wl_buffer *content;
    void *pixels;
    size_t bytes;
};

static struct painted_output paint_output(struct client *guest,struct wl_output *output,
    int32_t width,int32_t height,uint32_t color) {
    struct painted_output p={.bytes=(size_t)width*height*4};
    configured=false; configured_width=configured_height=0;
    p.surface=wl_compositor_create_surface(guest->compositor);
    p.xdg=xdg_wm_base_get_xdg_surface(guest->shell,p.surface);
    xdg_surface_add_listener(p.xdg,&surface_listener,NULL);
    p.top=xdg_surface_get_toplevel(p.xdg);
    xdg_toplevel_add_listener(p.top,&top_listener,NULL);
    xdg_toplevel_set_fullscreen(p.top,output);
    wl_surface_commit(p.surface);
    while(!configured) roundtrip(guest);
    CHECK(configured_width==width && configured_height==height);
    p.content=buffer(guest,WL_SHM_FORMAT_XRGB8888,width,height,width*4,&p.pixels);
    for(size_t i=0;i<p.bytes/4;i++) ((uint32_t *)p.pixels)[i]=color;
    wl_surface_attach(p.surface,p.content,0,0);
    wl_surface_damage_buffer(p.surface,0,0,width,height); wl_surface_commit(p.surface);
    roundtrip(guest);
    return p;
}

static void unpaint_output(struct client *guest,struct painted_output *p) {
    xdg_toplevel_destroy(p->top); xdg_surface_destroy(p->xdg); wl_surface_destroy(p->surface);
    wl_buffer_destroy(p->content); munmap(p->pixels,p->bytes);
    roundtrip(guest);
}

static void expect_output_input(struct client *host,struct client *guest,struct zwlr_virtual_pointer_v1 *pointer,
    struct zwp_virtual_keyboard_v1 *keyboard,struct wl_surface *target,
    uint32_t x,uint32_t y,uint32_t layout_width,uint32_t layout_height,
    int32_t local_x,int32_t local_y,uint32_t time) {
    const unsigned before_clicks=clicks,before_presses=presses,before_releases=releases;
    zwlr_virtual_pointer_v1_motion_absolute(pointer,time,x,y,layout_width,layout_height);
    zwlr_virtual_pointer_v1_frame(pointer);
    zwlr_virtual_pointer_v1_button(pointer,time+1,BTN_LEFT,WL_POINTER_BUTTON_STATE_PRESSED);
    zwlr_virtual_pointer_v1_button(pointer,time+2,BTN_LEFT,WL_POINTER_BUTTON_STATE_RELEASED);
    zwlr_virtual_pointer_v1_frame(pointer);
    roundtrip(host); roundtrip(guest);
    if(pointer_surface!=target || keyboard_surface!=target || clicks!=before_clicks+1)
        fprintf(stderr,"input at %u,%u of %ux%u: pointer target=%d, keyboard target=%d, clicks=%u expected=%u, local=%g,%g expected=%d,%d\n",
            x,y,layout_width,layout_height,pointer_surface==target,keyboard_surface==target,clicks,before_clicks+1,
            pointer_x,pointer_y,local_x,local_y);
    CHECK(pointer_surface==target && keyboard_surface==target && clicks==before_clicks+1);
    CHECK(pointer_x>=local_x-2 && pointer_x<=local_x+2 && pointer_y>=local_y-2 && pointer_y<=local_y+2);
    zwp_virtual_keyboard_v1_key(keyboard,time+3,KEY_A,WL_KEYBOARD_KEY_STATE_PRESSED);
    zwp_virtual_keyboard_v1_key(keyboard,time+4,KEY_A,WL_KEYBOARD_KEY_STATE_RELEASED);
    roundtrip(host); roundtrip(guest);
    CHECK(keyboard_surface==target && presses==before_presses+1 && releases==before_releases+1);
}

// A held pointer belongs to the original client surface, even beyond its
// geometry. The target of a normal unpressed pointer still changes with motion.
static void expect_held_drag(struct client *host,struct client *guest,
    struct zwlr_virtual_pointer_v1 *pointer,struct wl_surface *start,struct wl_surface *end) {
    const unsigned before_clicks=clicks,before_releases=pointer_releases,before_motion=held_motion;
    zwlr_virtual_pointer_v1_motion_absolute(pointer,24,800,200,1760,600);
    zwlr_virtual_pointer_v1_frame(pointer);
    roundtrip(host); roundtrip(guest);
    CHECK(pointer_surface==start);
    zwlr_virtual_pointer_v1_button(pointer,25,BTN_LEFT,WL_POINTER_BUTTON_STATE_PRESSED);
    zwlr_virtual_pointer_v1_frame(pointer);
    roundtrip(host); roundtrip(guest);
    CHECK(clicks==before_clicks+1 && pointer_held && pointer_releases==before_releases);
    // In-surface slider-like drag: motion must arrive before releasing.
    zwlr_virtual_pointer_v1_motion_absolute(pointer,26,850,200,1760,600);
    zwlr_virtual_pointer_v1_frame(pointer);
    roundtrip(host); roundtrip(guest);
    CHECK(pointer_surface==start && pointer_held && held_motion>before_motion);
    CHECK(pointer_x>=848 && pointer_x<=852);
    const unsigned inside_motion=held_motion;
    // Drag beyond the original surface into the neighbouring output's app.
    zwlr_virtual_pointer_v1_motion_absolute(pointer,27,1000,200,1760,600);
    zwlr_virtual_pointer_v1_frame(pointer);
    roundtrip(host); roundtrip(guest);
    fprintf(stderr,"held crossing: focus retained=%d, held=%d, motion=%u, coordinates=%g,%g\n",
        pointer_surface==start,pointer_held,held_motion,pointer_x,pointer_y);
    CHECK(pointer_surface==start && pointer_held && held_motion>inside_motion);
    CHECK(pointer_x>=998 && pointer_x<=1002);
    // An additional pressed button and the first release must not end the
    // implicit grab; only the final release returns to the hovered surface.
    const unsigned before_right_presses=right_presses,before_right_releases=right_releases;
    zwlr_virtual_pointer_v1_button(pointer,28,BTN_RIGHT,WL_POINTER_BUTTON_STATE_PRESSED);
    zwlr_virtual_pointer_v1_frame(pointer);
    roundtrip(host); roundtrip(guest);
    CHECK(right_held && right_presses==before_right_presses+1 && pointer_surface==start);
    zwlr_virtual_pointer_v1_button(pointer,29,BTN_LEFT,WL_POINTER_BUTTON_STATE_RELEASED);
    zwlr_virtual_pointer_v1_frame(pointer);
    roundtrip(host); roundtrip(guest);
    CHECK(pointer_releases==before_releases+1 && !pointer_held && left_release_surface==start);
    CHECK(pointer_surface==start && right_held);
    const unsigned before_right_motion=held_motion;
    zwlr_virtual_pointer_v1_motion_absolute(pointer,30,1040,210,1760,600);
    zwlr_virtual_pointer_v1_frame(pointer);
    roundtrip(host); roundtrip(guest);
    CHECK(pointer_surface==start && right_held && held_motion>before_right_motion);
    CHECK(pointer_x>=1038 && pointer_x<=1042);
    zwlr_virtual_pointer_v1_button(pointer,31,BTN_RIGHT,WL_POINTER_BUTTON_STATE_RELEASED);
    zwlr_virtual_pointer_v1_frame(pointer);
    roundtrip(host); roundtrip(guest);
    CHECK(!right_held && right_releases==before_right_releases+1 && right_release_surface==start);
    CHECK(pointer_surface==end);
    puts("held pointer motion and both releases retained the originating surface; then ordinary hover switched");
}

// A grabbed xdg_popup (a slider, combo list or tray applet) must keep a held
// drag on the popup surface, both while the pointer is over the popup and once
// it leaves it, including over the parent toplevel of the same client.
static bool popup_done_seen,layer_configured;
static int32_t popup_cfg_x,popup_cfg_y;
static uint32_t layer_cfg_width,layer_cfg_height;
static void popup_configure(void *d,struct xdg_popup *p,int32_t x,int32_t y,int32_t w,int32_t h)
{(void)d;(void)p;(void)w;(void)h;popup_cfg_x=x;popup_cfg_y=y;}
static void popup_done(void *d,struct xdg_popup *p){(void)d;(void)p;popup_done_seen=true;}
static void popup_repositioned(void *d,struct xdg_popup *p,uint32_t token){(void)d;(void)p;(void)token;}
static const struct xdg_popup_listener popup_listener={
    .configure=popup_configure,.popup_done=popup_done,.repositioned=popup_repositioned};
static void layer_configure(void *d,struct zwlr_layer_surface_v1 *l,uint32_t serial,uint32_t w,uint32_t h) {
    (void)d; layer_cfg_width=w; layer_cfg_height=h;
    zwlr_layer_surface_v1_ack_configure(l,serial); layer_configured=true;
}
static void layer_closed(void *d,struct zwlr_layer_surface_v1 *l){(void)d;(void)l;}
static const struct zwlr_layer_surface_v1_listener layer_listener={.configure=layer_configure,.closed=layer_closed};

#define POPUP_X 100
#define POPUP_Y 100
#define POPUP_W 200
#define POPUP_H 60
struct popup_fixture {
    struct wl_surface *surface;
    struct xdg_surface *xdg;
    struct xdg_popup *popup;
    struct wl_buffer *content;
    void *pixels;
};

// Moves the held pointer and requires the popup to keep receiving it, with
// coordinates relative to the popup (negative or beyond its size when outside).
static void held_popup_move(struct client *host,struct client *guest,struct zwlr_virtual_pointer_v1 *pointer,
    uint32_t time,uint32_t x,uint32_t y,const struct popup_fixture *popup,const char *label) {
    const unsigned before=held_motion;
    const double expect_x=(double)x-POPUP_X,expect_y=(double)y-POPUP_Y;
    zwlr_virtual_pointer_v1_motion_absolute(pointer,time,x,y,WIDTH,HEIGHT);
    zwlr_virtual_pointer_v1_frame(pointer);
    roundtrip(host); roundtrip(guest);
    if(pointer_surface!=popup->surface || !pointer_held || held_motion<=before ||
            pointer_x<expect_x-2 || pointer_x>expect_x+2 || pointer_y<expect_y-2 || pointer_y>expect_y+2)
        fprintf(stderr,"%s: held move to %u,%u: popup focus=%d held=%d motion=%u->%u local=%g,%g expected=%g,%g\n",
            label,x,y,pointer_surface==popup->surface,pointer_held,before,held_motion,
            pointer_x,pointer_y,expect_x,expect_y);
    CHECK(pointer_surface==popup->surface && pointer_held && held_motion>before);
    CHECK(pointer_x>=expect_x-2 && pointer_x<=expect_x+2 && pointer_y>=expect_y-2 && pointer_y<=expect_y+2);
}

// Parent is either the fullscreen toplevel's xdg_surface or a layer surface's
// wl_surface (then layer is set and the popup is attached with get_popup).
static void expect_popup_slider_drag(struct client *host,struct client *guest,
    struct zwlr_virtual_pointer_v1 *pointer,struct wl_surface *parent,struct xdg_surface *parent_xdg,
    struct zwlr_layer_surface_v1 *layer,uint32_t click_x,uint32_t click_y,uint32_t time,const char *label) {
    // A real button press supplies the serial for xdg_popup.grab.
    zwlr_virtual_pointer_v1_motion_absolute(pointer,time,click_x,click_y,WIDTH,HEIGHT);
    zwlr_virtual_pointer_v1_frame(pointer);
    zwlr_virtual_pointer_v1_button(pointer,time+1,BTN_LEFT,WL_POINTER_BUTTON_STATE_PRESSED);
    zwlr_virtual_pointer_v1_button(pointer,time+2,BTN_LEFT,WL_POINTER_BUTTON_STATE_RELEASED);
    zwlr_virtual_pointer_v1_frame(pointer);
    roundtrip(host); roundtrip(guest);
    CHECK(pointer_surface==parent && !pointer_held && last_button_serial);

    struct popup_fixture popup={0};
    struct xdg_positioner *positioner=xdg_wm_base_create_positioner(guest->shell);
    xdg_positioner_set_size(positioner,POPUP_W,POPUP_H);
    xdg_positioner_set_anchor_rect(positioner,POPUP_X,POPUP_Y,1,1);
    xdg_positioner_set_anchor(positioner,XDG_POSITIONER_ANCHOR_TOP_LEFT);
    xdg_positioner_set_gravity(positioner,XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
    popup.surface=wl_compositor_create_surface(guest->compositor);
    popup.xdg=xdg_wm_base_get_xdg_surface(guest->shell,popup.surface);
    xdg_surface_add_listener(popup.xdg,&surface_listener,NULL);
    popup.popup=xdg_surface_get_popup(popup.xdg,layer?NULL:parent_xdg,positioner);
    xdg_popup_add_listener(popup.popup,&popup_listener,NULL);
    if(layer) zwlr_layer_surface_v1_get_popup(layer,popup.popup);
    xdg_popup_grab(popup.popup,guest->seat,last_button_serial);
    xdg_positioner_destroy(positioner);
    configured=false; popup_done_seen=false; popup_cfg_x=popup_cfg_y=-1;
    wl_surface_commit(popup.surface);
    while(!configured) roundtrip(guest);
    popup.content=buffer(guest,WL_SHM_FORMAT_XRGB8888,POPUP_W,POPUP_H,POPUP_W*4,&popup.pixels);
    for(size_t i=0;i<POPUP_W*POPUP_H;i++) ((uint32_t *)popup.pixels)[i]=0x00c0c0c0u;
    wl_surface_attach(popup.surface,popup.content,0,0);
    wl_surface_damage_buffer(popup.surface,0,0,POPUP_W,POPUP_H); wl_surface_commit(popup.surface);
    roundtrip(guest); roundtrip(host); roundtrip(guest);
    if(popup_done_seen || popup_cfg_x!=POPUP_X || popup_cfg_y!=POPUP_Y)
        fprintf(stderr,"%s: popup setup: dismissed=%d configured position=%d,%d expected=%d,%d\n",
            label,popup_done_seen,popup_cfg_x,popup_cfg_y,POPUP_X,POPUP_Y);
    CHECK(!popup_done_seen && popup_cfg_x==POPUP_X && popup_cfg_y==POPUP_Y);

    // Hover inside the popup, press on its slider, then drag.
    const unsigned before_clicks=clicks,before_releases=pointer_releases;
    zwlr_virtual_pointer_v1_motion_absolute(pointer,time+10,150,130,WIDTH,HEIGHT);
    zwlr_virtual_pointer_v1_frame(pointer);
    roundtrip(host); roundtrip(guest);
    if(pointer_surface!=popup.surface)
        fprintf(stderr,"%s: hover over the grabbed popup did not reach it\n",label);
    CHECK(pointer_surface==popup.surface && pointer_x>=48 && pointer_x<=52 && pointer_y>=28 && pointer_y<=32);
    zwlr_virtual_pointer_v1_button(pointer,time+11,BTN_LEFT,WL_POINTER_BUTTON_STATE_PRESSED);
    zwlr_virtual_pointer_v1_frame(pointer);
    roundtrip(host); roundtrip(guest);
    CHECK(clicks==before_clicks+1 && pointer_held && pointer_surface==popup.surface);
    held_popup_move(host,guest,pointer,time+12,250,130,&popup,label);   // inside the popup
    held_popup_move(host,guest,pointer,time+13,600,400,&popup,label);   // outside, over the parent
    held_popup_move(host,guest,pointer,time+14,20,130,&popup,label);    // outside, left of the popup
    held_popup_move(host,guest,pointer,time+15,250,130,&popup,label);   // back inside
    zwlr_virtual_pointer_v1_button(pointer,time+16,BTN_LEFT,WL_POINTER_BUTTON_STATE_RELEASED);
    zwlr_virtual_pointer_v1_frame(pointer);
    roundtrip(host); roundtrip(guest);
    CHECK(pointer_releases==before_releases+1 && !pointer_held && left_release_surface==popup.surface);
    CHECK(!popup_done_seen);
    fprintf(stderr,"%s: held slider drag stayed on the grabbed popup inside and outside its geometry\n",label);

    xdg_popup_destroy(popup.popup); xdg_surface_destroy(popup.xdg); wl_surface_destroy(popup.surface);
    wl_buffer_destroy(popup.content); munmap(popup.pixels,(size_t)POPUP_W*POPUP_H*4);
    roundtrip(guest); roundtrip(host);
}

static void expect_popup_grab_drags(struct client *host,struct client *guest,
    struct zwlr_virtual_pointer_v1 *pointer,struct wl_surface *toplevel,struct xdg_surface *toplevel_xdg) {
    CHECK(guest->layer_shell);
    expect_popup_slider_drag(host,guest,pointer,toplevel,toplevel_xdg,NULL,640,500,100,"xdg_popup");

    struct wl_surface *surface=wl_compositor_create_surface(guest->compositor);
    struct zwlr_layer_surface_v1 *layer=zwlr_layer_shell_v1_get_layer_surface(guest->layer_shell,
        surface,NULL,ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,"carabiner-popup-drag");
    zwlr_layer_surface_v1_add_listener(layer,&layer_listener,NULL);
    zwlr_layer_surface_v1_set_anchor(layer,ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP|ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
    zwlr_layer_surface_v1_set_size(layer,400,40);
    zwlr_layer_surface_v1_set_keyboard_interactivity(layer,ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND);
    layer_configured=false;
    wl_surface_commit(surface);
    while(!layer_configured) roundtrip(guest);
    CHECK(layer_cfg_width==400 && layer_cfg_height==40);
    void *pixels; struct wl_buffer *content=buffer(guest,WL_SHM_FORMAT_XRGB8888,400,40,400*4,&pixels);
    for(size_t i=0;i<400*40;i++) ((uint32_t *)pixels)[i]=0x00404080u;
    wl_surface_attach(surface,content,0,0); wl_surface_damage_buffer(surface,0,0,400,40); wl_surface_commit(surface);
    roundtrip(guest); roundtrip(host); roundtrip(guest);
    expect_popup_slider_drag(host,guest,pointer,surface,NULL,layer,200,20,200,"layer-shell popup");
    zwlr_layer_surface_v1_destroy(layer); wl_surface_destroy(surface);
    wl_buffer_destroy(content); munmap(pixels,400*40*4);
    roundtrip(guest); roundtrip(host);
}

int main(int argc,char **argv) {
    CHECK((argc==2 || argc==3) && mkdtemp(runtime)); atexit(cleanup); alarm(45);
    CHECK(setenv("XDG_RUNTIME_DIR",runtime,1)==0 && setenv("HOME",runtime,1)==0 &&
        setenv("XDG_CONFIG_HOME",runtime,1)==0);
    unsetenv("WAYLAND_DISPLAY"); unsetenv("WAYLAND_SOCKET"); unsetenv("DISPLAY"); unsetenv("DBUS_SESSION_BUS_ADDRESS");
    int fd[2]; CHECK(socketpair(AF_UNIX,SOCK_STREAM,0,fd)==0);
    struct sockaddr_un broker_address={.sun_family=AF_UNIX};
    int broker=-1;
    if(argc==3) {
        snprintf(broker_address.sun_path,sizeof(broker_address.sun_path),"%s/broker",runtime);
        broker=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0);
        CHECK(broker>=0 && bind(broker,(struct sockaddr *)&broker_address,sizeof(broker_address))==0 &&
            listen(broker,1)==0 && chmod(broker_address.sun_path,0600)==0);
    }
    child=fork(); CHECK(child>=0);
    if(child==0) {
        close(fd[0]); prctl(PR_SET_PDEATHSIG,SIGTERM);
        if(argc==3) {
            close(fd[1]); close(broker);
            char uid[32],pid[32];
            snprintf(uid,sizeof(uid),"%u",(unsigned)getuid());
            snprintf(pid,sizeof(pid),"%ld",(long)getppid());
            execl(argv[2],argv[2],broker_address.sun_path,uid,pid,(char *)NULL); _exit(127);
        }
        char arg[32]; snprintf(arg,sizeof(arg),"%d",fd[1]);
        execl(argv[1],argv[1],"--headless-host-fd",arg,(char *)NULL); _exit(127);
    }
    if(broker>=0) {
        int accepted=accept4(broker,NULL,NULL,SOCK_CLOEXEC); CHECK(accepted>=0);
        struct ucred cred; socklen_t len=sizeof(cred);
        CHECK(getsockopt(accepted,SOL_SOCKET,SO_PEERCRED,&cred,&len)==0 &&
            cred.pid==child && cred.uid==getuid());
        char byte='W'; struct iovec iov={.iov_base=&byte,.iov_len=1};
        union { struct cmsghdr align; char bytes[CMSG_SPACE(sizeof(int))]; } control;
        memset(&control,0,sizeof(control));
        struct msghdr message={.msg_iov=&iov,.msg_iovlen=1,
            .msg_control=control.bytes,.msg_controllen=sizeof(control.bytes)};
        struct cmsghdr *c=CMSG_FIRSTHDR(&message);
        c->cmsg_level=SOL_SOCKET; c->cmsg_type=SCM_RIGHTS; c->cmsg_len=CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(c),&fd[1],sizeof(int));
        CHECK(sendmsg(accepted,&message,0)==1);
        close(accepted); close(broker); unlink(broker_address.sun_path);
    }
    close(fd[1]);
    struct client host={.display=wl_display_connect_to_fd(fd[0])}; registry(&host);
    CHECK(host.copy && host.pointer && host.keyboard && host.taskbar && host.clipboard && host.host_outputs && !host.shell);
    zwlr_foreign_toplevel_manager_v1_add_listener(host.taskbar,&task_manager_listener,NULL);
    struct ext_data_control_device_v1 *host_clipboard=ext_data_control_manager_v1_get_data_device(host.clipboard,host.seat);
    ext_data_control_device_v1_add_listener(host_clipboard,&ext_listener,NULL);
    struct client guest={.display=wl_display_connect("wayland-0")}; registry(&guest);
    CHECK(guest.shell && guest.data_manager && !guest.copy && !guest.pointer && !guest.keyboard && !guest.taskbar && !guest.clipboard && !guest.host_outputs);
    wl_data_device_add_listener(wl_data_device_manager_get_data_device(guest.data_manager,guest.seat),&data_listener,NULL);
    struct zwlr_virtual_pointer_v1 *pointer=zwlr_virtual_pointer_manager_v1_create_virtual_pointer(host.pointer,host.seat);
    struct zwp_virtual_keyboard_v1 *keyboard=zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(host.keyboard,host.seat);
    struct xkb_context *ctx=xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    struct xkb_rule_names names={.layout="us"};
    struct xkb_keymap *map=xkb_keymap_new_from_names(ctx,&names,XKB_KEYMAP_COMPILE_NO_FLAGS);
    CHECK(map); char *keymap_text=xkb_keymap_get_as_string(map,XKB_KEYMAP_FORMAT_TEXT_V1);
    CHECK(keymap_text); size_t n=strlen(keymap_text)+1; int keyfd=backing(n);
    CHECK(write(keyfd,keymap_text,n)==(ssize_t)n);
    zwp_virtual_keyboard_v1_keymap(keyboard,WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1,keyfd,(uint32_t)n);
    close(keyfd); free(keymap_text); xkb_keymap_unref(map); xkb_context_unref(ctx);
    roundtrip(&host); roundtrip(&guest);
    CHECK((guest.capabilities & (WL_SEAT_CAPABILITY_POINTER|WL_SEAT_CAPABILITY_KEYBOARD)) ==
          (WL_SEAT_CAPABILITY_POINTER|WL_SEAT_CAPABILITY_KEYBOARD));
    wl_keyboard_add_listener(wl_seat_get_keyboard(guest.seat),&key_listener,NULL);
    wl_pointer_add_listener(wl_seat_get_pointer(guest.seat),&p_listener,NULL);
    xdg_wm_base_add_listener(guest.shell,&shell_listener,NULL);
    struct wl_surface *surface=wl_compositor_create_surface(guest.compositor);
    struct xdg_surface *xdg=xdg_wm_base_get_xdg_surface(guest.shell,surface);
    xdg_surface_add_listener(xdg,&surface_listener,NULL);
    struct xdg_toplevel *top=xdg_surface_get_toplevel(xdg);
    xdg_toplevel_add_listener(top,&top_listener,NULL); xdg_toplevel_set_fullscreen(top,guest.output);
    xdg_toplevel_set_title(top,"Carabiner review fixture"); xdg_toplevel_set_app_id(top,"review.fixture");
    wl_surface_commit(surface);
    while(!configured) roundtrip(&guest);
    void *paint; struct wl_buffer *content=buffer(&guest,WL_SHM_FORMAT_XRGB8888,WIDTH,HEIGHT,WIDTH*4,&paint);
    for(size_t i=0;i<WIDTH*HEIGHT;i++) ((uint32_t *)paint)[i]=COLOR;
    wl_surface_attach(surface,content,0,0); wl_surface_damage_buffer(surface,0,0,WIDTH,HEIGHT); wl_surface_commit(surface);
    roundtrip(&guest);
    expect_capture(&host,host.output,WIDTH,HEIGHT,COLOR);
    expect_output_input(&host,&guest,pointer,keyboard,surface,WIDTH/2,HEIGHT/2,WIDTH,HEIGHT,WIDTH/2,HEIGHT/2,1);
    CHECK(clicks==1 && presses==1 && releases==1);
    CHECK(task_title_seen && task_app_seen);
    struct ext_data_control_source_v1 *source=ext_data_control_manager_v1_create_data_source(host.clipboard);
    ext_data_control_source_v1_add_listener(source,&ext_source_listener,NULL);
    ext_data_control_source_v1_offer(source,"text/plain");
    ext_data_control_device_v1_set_selection(host_clipboard,source);
    roundtrip(&host); roundtrip(&guest);
    CHECK(selection);
    int clipboard_pipe[2]; CHECK(pipe(clipboard_pipe)==0);
    wl_data_offer_receive(selection,"text/plain",clipboard_pipe[1]); close(clipboard_pipe[1]);
    roundtrip(&guest); roundtrip(&host);
    char received[sizeof(clipboard_text)]={0};
    CHECK(read(clipboard_pipe[0],received,sizeof(received))==(ssize_t)(sizeof(clipboard_text)-1));
    CHECK(!strcmp(received,clipboard_text)); close(clipboard_pipe[0]);
    expect_popup_grab_drags(&host,&guest,pointer,surface,xdg);
    // Normal applications disconnect before the host withdraws its display.
    xdg_toplevel_destroy(top); xdg_surface_destroy(xdg); wl_surface_destroy(surface);
    wl_buffer_destroy(content); munmap(paint,(size_t)WIDTH*HEIGHT*4);
    roundtrip(&guest);

    // Dynamic outputs are real registry connectors, not a fake second view of
    // the original framebuffer. Test refusal and lifecycle over the same FD.
    CHECK(host.output_count==1 && guest.output_count==1);
    struct test_output *primary=&host.outputs[0];
    CHECK(primary->name[0] && primary->width==WIDTH && primary->height==HEIGHT);
    mytop_host_outputs_v1_remove(host.host_outputs,10,primary->object);
    roundtrip(&host); roundtrip(&guest);
    CHECK(host.result_serial==10 && !host.result_success && !primary->removed);
    CHECK(guest.output_count==1 && !guest.outputs[0].removed);
    mytop_host_outputs_v1_create(host.host_outputs,11,0,600,1280,0,120,0);
    roundtrip(&host); roundtrip(&guest);
    CHECK(host.result_serial==11 && !host.result_success && host.output_count==1 && guest.output_count==1);
    mytop_host_outputs_v1_configure(host.host_outputs,12,primary->object,960,540,0,0,120,0);
    roundtrip(&host); roundtrip(&host); roundtrip(&guest);
    CHECK(host.result_serial==12 && host.result_success && !strcmp(host.result_name,primary->name));
    CHECK(primary->width==960 && primary->height==540);
    CHECK(guest.outputs[0].width==960 && guest.outputs[0].height==540);
    mytop_host_outputs_v1_configure(host.host_outputs,13,primary->object,50000,540,0,0,120,0);
    roundtrip(&host); roundtrip(&guest);
    CHECK(host.result_serial==13 && !host.result_success && primary->width==960);
    const uint32_t primary_color=0x00ae4125u,secondary_color=0x003354c2u,rotated_color=0x00b353abu;
    struct painted_output primary_paint=paint_output(&guest,guest.outputs[0].object,960,540,primary_color);
    expect_capture(&host,primary->object,960,540,primary_color);
    expect_output_input(&host,&guest,pointer,keyboard,primary_paint.surface,480,270,960,540,480,270,10);
    mytop_host_outputs_v1_create(host.host_outputs,14,800,600,960,0,120,0);
    roundtrip(&host); roundtrip(&host); roundtrip(&guest); roundtrip(&guest);
    CHECK(host.result_serial==14 && host.result_success && host.output_count==2 && guest.output_count==2);
    struct test_output *secondary=&host.outputs[1];
    CHECK(secondary->name[0] && strcmp(primary->name,secondary->name));
    CHECK(!strcmp(host.result_name,secondary->name) && !strcmp(guest.outputs[1].name,secondary->name));
    CHECK(secondary->width==800 && secondary->height==600);
    struct painted_output secondary_paint=paint_output(&guest,guest.outputs[1].object,800,600,secondary_color);
    expect_capture(&host,primary->object,960,540,primary_color);
    expect_capture(&host,secondary->object,800,600,secondary_color);
    expect_output_input(&host,&guest,pointer,keyboard,secondary_paint.surface,1360,300,1760,600,400,300,20);
    expect_held_drag(&host,&guest,pointer,primary_paint.surface,secondary_paint.surface);
    unpaint_output(&guest,&secondary_paint);
    mytop_host_outputs_v1_configure(host.host_outputs,15,secondary->object,640,480,960,0,120,WL_OUTPUT_TRANSFORM_90);
    roundtrip(&host); roundtrip(&host); roundtrip(&guest);
    CHECK(host.result_serial==15 && host.result_success && secondary->width==640 && secondary->height==480);
    CHECK(secondary->transform==WL_OUTPUT_TRANSFORM_90 && guest.outputs[1].transform==WL_OUTPUT_TRANSFORM_90);
    // Rotated wl_output reports raw mode 640x480, while the fullscreen
    // surface has a 480x640 logical size. Full-output screencopy exposes
    // raw output-buffer coordinates, not the logical desktop dimensions.
    struct painted_output rotated_paint=paint_output(&guest,guest.outputs[1].object,480,640,rotated_color);
    expect_capture(&host,secondary->object,640,480,rotated_color);
    expect_capture(&host,primary->object,960,540,primary_color);
    expect_output_input(&host,&guest,pointer,keyboard,rotated_paint.surface,1200,320,1440,640,240,320,35);
    unpaint_output(&guest,&rotated_paint);

    // Fractional resolution preferences must retain their actual physical
    // mode and exact logical geometry, rather than being silently clamped.
    mytop_host_outputs_v1_configure(host.host_outputs,18,secondary->object,320,240,960,0,60,0);
    roundtrip(&host); roundtrip(&host); roundtrip(&guest);
    CHECK(host.result_serial==18 && host.result_success && secondary->width==320 && secondary->height==240);
    struct painted_output half_paint=paint_output(&guest,guest.outputs[1].object,640,480,0x008f7831u);
    expect_capture(&host,secondary->object,320,240,0x008f7831u);
    expect_capture(&host,primary->object,960,540,primary_color);
    expect_output_input(&host,&guest,pointer,keyboard,half_paint.surface,1280,240,1600,540,320,240,40);
    unpaint_output(&guest,&half_paint);
    mytop_host_outputs_v1_configure(host.host_outputs,19,secondary->object,320,240,960,0,30,0);
    roundtrip(&host); roundtrip(&host); roundtrip(&guest);
    CHECK(host.result_serial==19 && host.result_success && secondary->width==320 && secondary->height==240);
    struct painted_output quarter_paint=paint_output(&guest,guest.outputs[1].object,1280,960,0x006b8a4du);
    expect_capture(&host,secondary->object,320,240,0x006b8a4du);
    expect_output_input(&host,&guest,pointer,keyboard,quarter_paint.surface,1600,480,2240,960,640,480,50);
    unpaint_output(&guest,&quarter_paint);
    mytop_host_outputs_v1_remove(host.host_outputs,16,secondary->object);
    roundtrip(&host); roundtrip(&guest);
    CHECK(host.result_serial==16 && host.result_success && secondary->removed && guest.outputs[1].removed);
    CHECK(!primary->removed && primary->width==960);
    // A stale wl_output must not target a different output or crash the host.
    mytop_host_outputs_v1_remove(host.host_outputs,17,secondary->object);
    roundtrip(&host);
    CHECK(host.result_serial==17 && !host.result_success && !primary->removed);
    expect_capture(&host,primary->object,960,540,primary_color);
    expect_output_input(&host,&guest,pointer,keyboard,primary_paint.surface,480,270,960,540,480,270,60);
    unpaint_output(&guest,&primary_paint);
    wl_display_disconnect(guest.display); roundtrip(&host);
    wl_display_disconnect(host.display);
    int status; CHECK(waitpid(child,&status,0)==child); child=0;
    if (!WIFEXITED(status) || WEXITSTATUS(status)==0) {
        fprintf(stderr, "host disconnect: compositor wait status=%d exited=%d exit=%d signaled=%d signal=%d\n",
            status, WIFEXITED(status), WIFEXITED(status) ? WEXITSTATUS(status) : -1,
            WIFSIGNALED(status), WIFSIGNALED(status) ? WTERMSIG(status) : -1);
    }
    CHECK(WIFEXITED(status) && WEXITSTATUS(status)!=0);
    puts("headless compositor rendered the guest and delivered real pointer + keyboard input; guest cannot bind host globals; private taskbar, clipboard and dynamic virtual outputs passed");
}
