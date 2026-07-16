/*
 * gfxdemo - simple touchscreen vending machine UI.
 *
 * core-image-base has no X11/Wayland/Qt, so this talks straight to the
 * kernel DRM/KMS driver (stm32-ltdc + DSI panel) and takes over the whole
 * display: two dumb buffers, sized to the panel's native mode, are flipped
 * with drmModePageFlip so the panel is never scanning out a buffer while
 * it's being redrawn (a single shared buffer would tear/sweep visibly).
 * Touch input comes straight from the kernel touchscreen's evdev node (no
 * libinput/Xorg in the way either).
 *
 * The UI is a grid of product buttons. Tapping one "dispenses" that item
 * (a short animation + stock decrement) or shows "SOLD OUT" if empty.
 * All drawing is done with plain filled rectangles and a hand-rolled 5x7
 * bitmap font - there's no text/graphics library available in this image.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#include <xf86drm.h>
#include <xf86drmMode.h>

/* ------------------------------------------------------------------ */
/* DRM/KMS state                                                        */
/* ------------------------------------------------------------------ */

struct fb_buffer {
    uint32_t handle;
    uint32_t fb_id;
    uint32_t *map;
    uint64_t size;
};

static int fd = -1;
static uint32_t *fb_map; /* the buffer currently being drawn into */
static struct fb_buffer buffers[2];
static uint32_t crtc_id;
static uint32_t connector_id;
static drmModeCrtc *saved_crtc;
static uint32_t fb_width, fb_height, fb_stride;
static volatile sig_atomic_t running = 1;

static void handle_signal(int sig)
{
    (void)sig;
    running = 0;
}

static void destroy_fb_buffer(struct fb_buffer *buf)
{
    struct drm_mode_destroy_dumb dreq;

    if (buf->map && buf->map != MAP_FAILED)
        munmap(buf->map, buf->size);
    if (buf->fb_id)
        drmModeRmFB(fd, buf->fb_id);
    if (buf->handle) {
        memset(&dreq, 0, sizeof(dreq));
        dreq.handle = buf->handle;
        ioctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dreq);
    }
}

static void cleanup_drm(void)
{
    if (saved_crtc) {
        drmModeSetCrtc(fd, saved_crtc->crtc_id, saved_crtc->buffer_id,
                       saved_crtc->x, saved_crtc->y, &connector_id, 1,
                       &saved_crtc->mode);
        drmModeFreeCrtc(saved_crtc);
    }
    destroy_fb_buffer(&buffers[0]);
    destroy_fb_buffer(&buffers[1]);
    if (fd >= 0)
        close(fd);
}

static uint32_t pack_color(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint32_t)r << 16 | (uint32_t)g << 8 | b;
}

/* ------------------------------------------------------------------ */
/* Drawing primitives                                                   */
/* ------------------------------------------------------------------ */

static void fill_rect(int x, int y, int w, int h, uint32_t color)
{
    uint32_t stride = fb_stride / 4;

    if (w <= 0 || h <= 0)
        return;

    for (int row = y; row < y + h; row++) {
        if (row < 0 || (uint32_t)row >= fb_height)
            continue;
        uint32_t *line = fb_map + (uint32_t)row * stride;
        for (int col = x; col < x + w; col++) {
            if (col < 0 || (uint32_t)col >= fb_width)
                continue;
            line[col] = color;
        }
    }
}

static void draw_border(int x, int y, int w, int h, int thickness, uint32_t color)
{
    fill_rect(x, y, w, thickness, color);
    fill_rect(x, y + h - thickness, w, thickness, color);
    fill_rect(x, y, thickness, h, color);
    fill_rect(x + w - thickness, y, thickness, h, color);
}

/* ------------------------------------------------------------------ */
/* 5x7 bitmap font - only the glyphs the UI actually uses              */
/* ------------------------------------------------------------------ */

struct glyph {
    char c;
    const char *rows[7]; /* 5 chars per row, '#' = pixel on */
};

static const struct glyph font[] = {
    {' ', {".....", ".....", ".....", ".....", ".....", ".....", "....."}},
    {'$', {"..#..", ".####", "#.#..", ".###.", "..#.#", "####.", "..#.."}},
    {'.', {".....", ".....", ".....", ".....", ".....", ".##..", ".##.."}},
    {'-', {".....", ".....", ".....", "#####", ".....", ".....", "....."}},
    {':', {".....", ".##..", ".##..", ".....", ".##..", ".##..", "....."}},
    {'0', {".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."}},
    {'1', {"..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."}},
    {'2', {".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"}},
    {'3', {".###.", "#...#", "....#", "..##.", "....#", "#...#", ".###."}},
    {'4', {"...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."}},
    {'5', {"#####", "#....", "####.", "....#", "....#", "#...#", ".###."}},
    {'6', {"..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###."}},
    {'7', {"#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."}},
    {'8', {".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."}},
    {'9', {".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.."}},
    {'A', {"..#..", ".#.#.", "#...#", "#...#", "#####", "#...#", "#...#"}},
    {'B', {"####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."}},
    {'C', {".###.", "#...#", "#....", "#....", "#....", "#...#", ".###."}},
    {'D', {"###..", "#..#.", "#...#", "#...#", "#...#", "#..#.", "###.."}},
    {'E', {"#####", "#....", "#....", "####.", "#....", "#....", "#####"}},
    {'F', {"#####", "#....", "#....", "####.", "#....", "#....", "#...."}},
    {'G', {".###.", "#...#", "#....", "#.###", "#...#", "#...#", ".###."}},
    {'H', {"#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"}},
    {'I', {".###.", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."}},
    {'J', {"....#", "....#", "....#", "....#", "#...#", "#...#", ".###."}},
    {'K', {"#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"}},
    {'L', {"#....", "#....", "#....", "#....", "#....", "#....", "#####"}},
    {'M', {"#...#", "##.##", "#.#.#", "#...#", "#...#", "#...#", "#...#"}},
    {'N', {"#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#", "#...#"}},
    {'O', {".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."}},
    {'P', {"####.", "#...#", "#...#", "####.", "#....", "#....", "#...."}},
    {'Q', {".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"}},
    {'R', {"####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"}},
    {'S', {".####", "#....", "#....", ".###.", "....#", "....#", "####."}},
    {'T', {"#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."}},
    {'U', {"#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."}},
    {'V', {"#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."}},
    {'W', {"#...#", "#...#", "#...#", "#.#.#", "#.#.#", "##.##", "#...#"}},
    {'X', {"#...#", ".#.#.", "..#..", "..#..", "..#..", ".#.#.", "#...#"}},
    {'Y', {"#...#", ".#.#.", "..#..", "..#..", "..#..", "..#..", "..#.."}},
    {'Z', {"#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"}},
};

static const struct glyph *find_glyph(char c)
{
    for (size_t i = 0; i < sizeof(font) / sizeof(font[0]); i++)
        if (font[i].c == c)
            return &font[i];
    return &font[0]; /* fall back to space */
}

static void draw_char(int x, int y, char c, uint32_t color, int scale)
{
    const struct glyph *g = find_glyph(c);

    for (int row = 0; row < 7; row++) {
        for (int col = 0; col < 5; col++) {
            if (g->rows[row][col] == '#')
                fill_rect(x + col * scale, y + row * scale, scale, scale, color);
        }
    }
}

static int text_width(const char *s, int scale)
{
    return (int)strlen(s) * 6 * scale - scale;
}

static void draw_text(int x, int y, const char *s, uint32_t color, int scale)
{
    int cx = x;

    for (; *s; s++) {
        draw_char(cx, y, *s, color, scale);
        cx += 6 * scale;
    }
}

static void draw_text_centered(int cx, int cy, const char *s, uint32_t color, int scale)
{
    draw_text(cx - text_width(s, scale) / 2, cy - 7 * scale / 2, s, color, scale);
}

/* ------------------------------------------------------------------ */
/* Vending machine model                                               */
/* ------------------------------------------------------------------ */

#define GRID_COLS 3
#define GRID_ROWS 2
#define NUM_PRODUCTS (GRID_COLS * GRID_ROWS)

struct product {
    const char *id;
    const char *price;
    int stock;
    uint32_t color;
};

static struct product products[NUM_PRODUCTS] = {
    {"A1", "$1.50", 5, 0xC02020},
    {"A2", "$2.00", 3, 0x20A020},
    {"A3", "$1.25", 0, 0x2040C0},
    {"B1", "$2.50", 4, 0xC0A020},
    {"B2", "$1.75", 2, 0xA020A0},
    {"B3", "$3.00", 6, 0x20A0A0},
};

enum state { STATE_IDLE, STATE_DISPENSING, STATE_TAKE_ITEM, STATE_SOLD_OUT };

static enum state state = STATE_IDLE;
static int active_slot = -1;
static int state_timer = 0;

#define DISPENSE_FRAMES 75  /* ~1.2s */
#define MESSAGE_FRAMES 60   /* ~1.0s */

/* Layout, computed once the panel's mode is known. */
static int margin, header_h, footer_h, cell_w, cell_h, gap;
static int grid_x, grid_y;
static int font_scale;

static void compute_layout(void)
{
    margin = (int)(fb_width < fb_height ? fb_width : fb_height) / 20;
    if (margin < 4)
        margin = 4;
    header_h = fb_height / 8;
    footer_h = fb_height / 8;
    gap = margin / 2;
    if (gap < 2)
        gap = 2;

    grid_x = margin;
    grid_y = header_h;
    int grid_w = (int)fb_width - 2 * margin;
    int grid_h = (int)fb_height - header_h - footer_h;

    cell_w = (grid_w - (GRID_COLS - 1) * gap) / GRID_COLS;
    cell_h = (grid_h - (GRID_ROWS - 1) * gap) / GRID_ROWS;

    font_scale = (int)fb_width / 240;
    if (font_scale < 2)
        font_scale = 2;
    if (font_scale > 6)
        font_scale = 6;
}

static void cell_rect(int slot, int *x, int *y, int *w, int *h)
{
    int col = slot % GRID_COLS;
    int row = slot / GRID_COLS;

    *x = grid_x + col * (cell_w + gap);
    *y = grid_y + row * (cell_h + gap);
    *w = cell_w;
    *h = cell_h;
}

static int hit_test(int px, int py)
{
    for (int i = 0; i < NUM_PRODUCTS; i++) {
        int x, y, w, h;
        cell_rect(i, &x, &y, &w, &h);
        if (px >= x && px < x + w && py >= y && py < y + h)
            return i;
    }
    return -1;
}

static void draw_ui(int touch_x, int touch_y, int touching)
{
    fill_rect(0, 0, (int)fb_width, (int)fb_height, pack_color(0x10, 0x10, 0x20));

    draw_text_centered((int)fb_width / 2, header_h / 2, "VENDING MACHINE",
                        pack_color(0xff, 0xff, 0xff), font_scale);

    for (int i = 0; i < NUM_PRODUCTS; i++) {
        int x, y, w, h;
        cell_rect(i, &x, &y, &w, &h);

        int sold_out = products[i].stock <= 0;
        int highlighted = (state != STATE_IDLE && active_slot == i);

        uint32_t fill = sold_out ? pack_color(0x30, 0x30, 0x30) : products[i].color;
        fill_rect(x, y, w, h, fill);

        if (highlighted) {
            uint32_t border = (state == STATE_SOLD_OUT)
                                   ? pack_color(0xff, 0x30, 0x30)
                                   : pack_color(0xff, 0xff, 0xff);
            draw_border(x, y, w, h, font_scale, border);
        }

        char stock_str[16];
        draw_text(x + gap, y + gap, products[i].id, pack_color(0xff, 0xff, 0xff), font_scale);
        draw_text(x + gap, y + h - 7 * font_scale - gap, products[i].price,
                   pack_color(0xff, 0xff, 0xff), font_scale);

        if (sold_out) {
            draw_text_centered(x + w / 2, y + h / 2, "SOLD OUT",
                                pack_color(0xff, 0xa0, 0xa0), font_scale);
        } else {
            snprintf(stock_str, sizeof(stock_str), "X%d", products[i].stock);
            draw_text(x + w - text_width(stock_str, font_scale) - gap,
                       y + h - 7 * font_scale - gap, stock_str,
                       pack_color(0xe0, 0xe0, 0xe0), font_scale);
        }
    }

    const char *msg;
    uint32_t msg_color = pack_color(0xff, 0xff, 0xff);
    char buf[32];

    switch (state) {
    case STATE_DISPENSING:
        snprintf(buf, sizeof(buf), "DISPENSING %s", products[active_slot].id);
        msg = buf;
        break;
    case STATE_TAKE_ITEM:
        msg = "TAKE YOUR ITEM";
        msg_color = pack_color(0x30, 0xff, 0x30);
        break;
    case STATE_SOLD_OUT:
        msg = "SOLD OUT";
        msg_color = pack_color(0xff, 0x30, 0x30);
        break;
    default:
        msg = "TOUCH AN ITEM TO SELECT";
        break;
    }
    fill_rect(0, (int)fb_height - footer_h, (int)fb_width, footer_h, pack_color(0x10, 0x10, 0x20));
    draw_text_centered((int)fb_width / 2, (int)fb_height - footer_h / 2, msg, msg_color, font_scale);

    if (touching) {
        fill_rect(touch_x - 4, touch_y - 4, 8, 8, pack_color(0xff, 0xff, 0x00));
    }
}

static void handle_tap(int x, int y)
{
    if (state != STATE_IDLE)
        return;

    int slot = hit_test(x, y);
    if (slot < 0)
        return;

    active_slot = slot;
    if (products[slot].stock > 0) {
        state = STATE_DISPENSING;
        state_timer = DISPENSE_FRAMES;
    } else {
        state = STATE_SOLD_OUT;
        state_timer = MESSAGE_FRAMES;
    }
}

static void update_state(void)
{
    if (state == STATE_IDLE)
        return;

    if (state_timer > 0) {
        state_timer--;
        return;
    }

    switch (state) {
    case STATE_DISPENSING:
        products[active_slot].stock--;
        state = STATE_TAKE_ITEM;
        state_timer = MESSAGE_FRAMES;
        break;
    case STATE_TAKE_ITEM:
    case STATE_SOLD_OUT:
        state = STATE_IDLE;
        active_slot = -1;
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------------ */
/* Touchscreen input (raw evdev, no libinput/X needed)                 */
/* ------------------------------------------------------------------ */

static int touch_fd = -1;
static int touch_min_x, touch_max_x, touch_min_y, touch_max_y;
static int touch_has_range;

static int bit_is_set(const unsigned long *bits, int bit)
{
    return (bits[bit / (8 * sizeof(long))] >> (bit % (8 * sizeof(long)))) & 1;
}

static int open_touch_device(void)
{
    DIR *dir = opendir("/dev/input");
    if (!dir)
        return -1;

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strncmp(entry->d_name, "event", 5) != 0)
            continue;

        char path[300];
        snprintf(path, sizeof(path), "/dev/input/%s", entry->d_name);

        int f = open(path, O_RDONLY | O_NONBLOCK);
        if (f < 0)
            continue;

        unsigned long abs_bits[(ABS_MAX / (8 * sizeof(long))) + 1];
        memset(abs_bits, 0, sizeof(abs_bits));
        if (ioctl(f, EVIOCGBIT(EV_ABS, sizeof(abs_bits)), abs_bits) < 0) {
            close(f);
            continue;
        }

        int has_x = bit_is_set(abs_bits, ABS_MT_POSITION_X) || bit_is_set(abs_bits, ABS_X);
        int has_y = bit_is_set(abs_bits, ABS_MT_POSITION_Y) || bit_is_set(abs_bits, ABS_Y);

        if (has_x && has_y) {
            struct input_absinfo info;
            int axis_x = bit_is_set(abs_bits, ABS_MT_POSITION_X) ? ABS_MT_POSITION_X : ABS_X;
            int axis_y = bit_is_set(abs_bits, ABS_MT_POSITION_Y) ? ABS_MT_POSITION_Y : ABS_Y;

            touch_has_range = 0;
            if (ioctl(f, EVIOCGABS(axis_x), &info) == 0) {
                touch_min_x = info.minimum;
                touch_max_x = info.maximum;
                touch_has_range = 1;
            }
            if (ioctl(f, EVIOCGABS(axis_y), &info) == 0) {
                touch_min_y = info.minimum;
                touch_max_y = info.maximum;
            } else {
                touch_has_range = 0;
            }

            closedir(dir);
            return f;
        }

        close(f);
    }

    closedir(dir);
    return -1;
}

static int map_x(int raw)
{
    if (!touch_has_range || touch_max_x <= touch_min_x)
        return raw;
    return (raw - touch_min_x) * (int)fb_width / (touch_max_x - touch_min_x);
}

static int map_y(int raw)
{
    if (!touch_has_range || touch_max_y <= touch_min_y)
        return raw;
    return (raw - touch_min_y) * (int)fb_height / (touch_max_y - touch_min_y);
}

/* Poll pending touch events; returns 1 and fills (x, y, *touching) with the
 * latest known touch state, or leaves them untouched if no device is open. */
static void poll_touch(int *x, int *y, int *touching)
{
    static int raw_x, raw_y;
    static int was_touching;

    if (touch_fd < 0)
        return;

    struct input_event ev;
    int got_frame = 0;

    while (read(touch_fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
        if (ev.type == EV_ABS) {
            if (ev.code == ABS_MT_POSITION_X || ev.code == ABS_X)
                raw_x = ev.value;
            else if (ev.code == ABS_MT_POSITION_Y || ev.code == ABS_Y)
                raw_y = ev.value;
            else if (ev.code == ABS_MT_TRACKING_ID)
                *touching = (ev.value != -1);
        } else if (ev.type == EV_KEY && ev.code == BTN_TOUCH) {
            *touching = ev.value;
        } else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
            got_frame = 1;
        }
    }

    if (got_frame) {
        *x = map_x(raw_x);
        *y = map_y(raw_y);

        if (*touching && !was_touching)
            handle_tap(*x, *y);
        was_touching = *touching;
    }
}

/* ------------------------------------------------------------------ */
/* DRM/KMS setup (mode & buffer) - same approach as the original demo  */
/* ------------------------------------------------------------------ */

/* This SoC exposes more than one DRM device under /dev/dri/ - e.g. the
 * etnaviv GPU (no display output of its own) alongside the LTDC/DSI display
 * controller - and their card numbering isn't guaranteed. Scan every
 * /dev/dri/cardN and use the first one that reports a connected connector,
 * rather than assuming /dev/dri/card0 is the display. */
static int find_display_card(drmModeRes **out_resources, drmModeConnector **out_connector)
{
    DIR *dir = opendir("/dev/dri");
    if (!dir) {
        perror("opendir /dev/dri");
        return -1;
    }

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strncmp(entry->d_name, "card", 4) != 0)
            continue;

        char path[300];
        snprintf(path, sizeof(path), "/dev/dri/%s", entry->d_name);

        int f = open(path, O_RDWR | O_CLOEXEC);
        if (f < 0)
            continue;

        drmModeRes *res = drmModeGetResources(f);
        if (!res) {
            close(f);
            continue;
        }

        for (int i = 0; i < res->count_connectors; i++) {
            drmModeConnector *c = drmModeGetConnector(f, res->connectors[i]);
            if (c && c->connection == DRM_MODE_CONNECTED && c->count_modes > 0) {
                closedir(dir);
                *out_resources = res;
                *out_connector = c;
                return f;
            }
            if (c)
                drmModeFreeConnector(c);
        }

        drmModeFreeResources(res);
        close(f);
    }

    closedir(dir);
    return -1;
}

static int create_fb_buffer(uint32_t width, uint32_t height, struct fb_buffer *buf, uint32_t *pitch)
{
    struct drm_mode_create_dumb creq;
    struct drm_mode_map_dumb mreq;

    memset(&creq, 0, sizeof(creq));
    creq.width = width;
    creq.height = height;
    creq.bpp = 32;
    if (ioctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &creq) < 0) {
        perror("DRM_IOCTL_MODE_CREATE_DUMB");
        return -1;
    }
    buf->handle = creq.handle;

    if (drmModeAddFB(fd, creq.width, creq.height, 24, 32, creq.pitch, creq.handle, &buf->fb_id)) {
        perror("drmModeAddFB");
        return -1;
    }

    memset(&mreq, 0, sizeof(mreq));
    mreq.handle = creq.handle;
    if (ioctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &mreq) < 0) {
        perror("DRM_IOCTL_MODE_MAP_DUMB");
        return -1;
    }

    buf->size = creq.size;
    buf->map = mmap(0, buf->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, mreq.offset);
    if (buf->map == MAP_FAILED) {
        perror("mmap");
        return -1;
    }

    *pitch = creq.pitch;
    return 0;
}

static void page_flip_handler(int flip_fd, unsigned int frame, unsigned int sec,
                                unsigned int usec, void *data)
{
    (void)flip_fd;
    (void)frame;
    (void)sec;
    (void)usec;
    *(int *)data = 0;
}

int main(void)
{
    drmModeRes *resources;
    drmModeConnector *connector = NULL;
    drmModeEncoder *encoder;
    drmModeModeInfo mode;
    uint32_t pitch = 0;

    fd = find_display_card(&resources, &connector);
    if (fd < 0) {
        fprintf(stderr, "gfxdemo: no connected display found on any /dev/dri/cardN\n");
        return 1;
    }

    connector_id = connector->connector_id;
    mode = connector->modes[0];

    encoder = connector->encoder_id ? drmModeGetEncoder(fd, connector->encoder_id) : NULL;
    if (encoder && encoder->crtc_id) {
        crtc_id = encoder->crtc_id;
    } else {
        crtc_id = 0;
        for (int i = 0; i < connector->count_encoders && !crtc_id; i++) {
            drmModeEncoder *e = drmModeGetEncoder(fd, connector->encoders[i]);
            if (!e)
                continue;
            for (int j = 0; j < resources->count_crtcs; j++) {
                if (e->possible_crtcs & (1 << j)) {
                    crtc_id = resources->crtcs[j];
                    break;
                }
            }
            drmModeFreeEncoder(e);
        }
    }
    if (encoder)
        drmModeFreeEncoder(encoder);

    if (!crtc_id) {
        fprintf(stderr, "gfxdemo: could not find a usable CRTC\n");
        drmModeFreeConnector(connector);
        drmModeFreeResources(resources);
        close(fd);
        return 1;
    }

    if (create_fb_buffer(mode.hdisplay, mode.vdisplay, &buffers[0], &pitch) < 0 ||
        create_fb_buffer(mode.hdisplay, mode.vdisplay, &buffers[1], &pitch) < 0) {
        drmModeFreeConnector(connector);
        drmModeFreeResources(resources);
        cleanup_drm();
        return 1;
    }

    fb_width = mode.hdisplay;
    fb_height = mode.vdisplay;
    fb_stride = pitch;
    compute_layout();

    /* Draw the first frame before the modeset so the panel never shows a
     * garbage buffer, then flip between buffers[0]/[1] from then on. */
    fb_map = buffers[0].map;
    draw_ui(0, 0, 0);

    saved_crtc = drmModeGetCrtc(fd, crtc_id);

    if (drmModeSetCrtc(fd, crtc_id, buffers[0].fb_id, 0, 0, &connector_id, 1, &mode)) {
        perror("drmModeSetCrtc");
        drmModeFreeConnector(connector);
        drmModeFreeResources(resources);
        cleanup_drm();
        return 1;
    }

    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    touch_fd = open_touch_device();
    if (touch_fd < 0)
        fprintf(stderr, "gfxdemo: no touchscreen input device found, UI will not be interactive\n");

    int touch_x = 0, touch_y = 0, touching = 0;
    int back = 1; /* buffers[0] is already on screen from the SetCrtc above */
    drmEventContext evctx;

    memset(&evctx, 0, sizeof(evctx));
    evctx.version = DRM_EVENT_CONTEXT_VERSION;
    evctx.page_flip_handler = page_flip_handler;

    while (running) {
        poll_touch(&touch_x, &touch_y, &touching);
        update_state();

        fb_map = buffers[back].map;
        draw_ui(touch_x, touch_y, touching);

        int flip_pending = 1;
        if (drmModePageFlip(fd, crtc_id, buffers[back].fb_id, DRM_MODE_PAGE_FLIP_EVENT,
                             &flip_pending)) {
            perror("drmModePageFlip");
            break;
        }

        /* Block until the flip has actually happened at vblank, so we never
         * start redrawing a buffer that's still on screen (that's what was
         * causing the visible tearing/sweep with a single shared buffer). */
        while (flip_pending && running) {
            struct pollfd pfd = { .fd = fd, .events = POLLIN };
            int ret = poll(&pfd, 1, 1000);
            if (ret > 0 && (pfd.revents & POLLIN))
                drmHandleEvent(fd, &evctx);
            else if (ret < 0 && errno != EINTR)
                break;
        }

        back ^= 1;
    }

    if (touch_fd >= 0)
        close(touch_fd);

    drmModeFreeConnector(connector);
    drmModeFreeResources(resources);
    cleanup_drm();

    return 0;
}
