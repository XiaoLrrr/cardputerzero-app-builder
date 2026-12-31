/*
 * CardputerZero HAT 14P Full-Function Hardware Test Harness (cp0-ext-test)
 *
 * Zero-dependency C11 diagnostic application covering all CardputerZero
 * HAT.PORT / EXT.HAT-USB (14-pin) interfaces per schematic V0.6.1:
 *   - Display : auto-detects /dev/fb_lcd -> panel-mipi-dbid -> fb_st7789v (320x170)
 *   - Input   : auto-detects tca8418c keypad via evdev (non-grabbing)
 *   - [4] PWR : toggle HAT 5V (ext_5v_out), toggle EXT.HAT-USB mux
 *               (ext_usb_gpio_fun), enumerate USB devices on Hub, battery/FB info
 *   - [5] GPIO: inspect & toggle HAT GPIO22 / GPIO23 / GPIO26 via /dev/gpiochip0
 *               (Linux GPIO v2 chardev ioctl), with USB-mux conflict awareness
 *   - [6] I2C1: scan /dev/i2c-1 (0x08..0x77), distinguish onboard vs HAT external
 *               chips and kernel-claimed (UU) addresses via SMBus probe
 *   - [7] SPI0: test /dev/spidev0.1 (CS1) with active MOSI-MISO loopback PASS/FAIL,
 *               JEDEC/ID probe, switchable SPI mode (0..3) and clock speed
 *   - [8] UART: test /dev/ttyS0 with active TX-RX loopback PASS/FAIL, selectable
 *               baud rate, and passive RX sniffer mode
 *   - [ESC]   : clean exit back to APPLaunch (releases GPIO lines & restores screen)
 */

#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/gpio.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <linux/input.h>
#include <linux/spi/spidev.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define SCREEN_W 320
#define SCREEN_H 170

#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | (((b) & 0xF8) >> 3)))

#define COL_BG       RGB565(12, 16, 24)
#define COL_HEADER   RGB565(22, 34, 52)
#define COL_PANEL    RGB565(18, 25, 38)
#define COL_BORDER   RGB565(48, 72, 102)
#define COL_TEXT     RGB565(232, 240, 248)
#define COL_MUTED    RGB565(132, 150, 172)
#define COL_ACCENT   RGB565(56, 189, 248)
#define COL_OK       RGB565(74, 222, 128)
#define COL_WARN     RGB565(250, 204, 21)
#define COL_ERR      RGB565(248, 113, 113)

/* Official CP0_keys.md bottom nav centers for physical keys 4..8 */
static const int NAV_CENTER_X[5] = {49, 105, 161, 217, 273};

/* CardputerZero HAT 14P GPIO pins on gpiochip0 */
static const unsigned int HAT_GPIO_PINS[3] = {22, 23, 26};

static volatile sig_atomic_t g_quit = 0;

static void on_signal(int sig) {
    (void)sig;
    g_quit = 1;
}

/* -------------------------------------------------------------------------
 * Compact 5x7 ASCII font (chars 32..126), 5 column bytes per glyph (LSB=top)
 * ------------------------------------------------------------------------- */
static const uint8_t FONT5X7[95][5] = {
    {0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x5F,0x00,0x00}, {0x00,0x07,0x00,0x07,0x00},
    {0x14,0x7F,0x14,0x7F,0x14}, {0x24,0x2A,0x7F,0x2A,0x12}, {0x23,0x13,0x08,0x64,0x62},
    {0x36,0x49,0x55,0x22,0x50}, {0x00,0x05,0x03,0x00,0x00}, {0x00,0x1C,0x22,0x41,0x00},
    {0x00,0x41,0x22,0x1C,0x00}, {0x14,0x08,0x3E,0x08,0x14}, {0x08,0x08,0x3E,0x08,0x08},
    {0x00,0x50,0x30,0x00,0x00}, {0x08,0x08,0x08,0x08,0x08}, {0x00,0x60,0x60,0x00,0x00},
    {0x20,0x10,0x08,0x04,0x02}, {0x3E,0x51,0x49,0x45,0x3E}, {0x00,0x42,0x7F,0x40,0x00},
    {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4B,0x31}, {0x18,0x14,0x12,0x7F,0x10},
    {0x27,0x45,0x45,0x45,0x39}, {0x3C,0x4A,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1E}, {0x00,0x36,0x36,0x00,0x00},
    {0x00,0x56,0x36,0x00,0x00}, {0x08,0x14,0x22,0x41,0x00}, {0x14,0x14,0x14,0x14,0x14},
    {0x00,0x41,0x22,0x14,0x08}, {0x02,0x01,0x51,0x09,0x06}, {0x32,0x49,0x79,0x41,0x3E},
    {0x7E,0x11,0x11,0x11,0x7E}, {0x7F,0x49,0x49,0x49,0x36}, {0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x22,0x1C}, {0x7F,0x49,0x49,0x49,0x41}, {0x7F,0x09,0x09,0x09,0x01},
    {0x3E,0x41,0x49,0x49,0x7A}, {0x7F,0x08,0x08,0x08,0x7F}, {0x00,0x41,0x7F,0x41,0x00},
    {0x20,0x40,0x41,0x3F,0x01}, {0x7F,0x08,0x14,0x22,0x41}, {0x7F,0x40,0x40,0x40,0x40},
    {0x7F,0x02,0x0C,0x02,0x7F}, {0x7F,0x04,0x08,0x10,0x7F}, {0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06}, {0x3E,0x41,0x51,0x21,0x5E}, {0x7F,0x09,0x19,0x29,0x46},
    {0x46,0x49,0x49,0x49,0x31}, {0x01,0x01,0x7F,0x01,0x01}, {0x3F,0x40,0x40,0x40,0x3F},
    {0x1F,0x20,0x40,0x20,0x1F}, {0x3F,0x40,0x38,0x40,0x3F}, {0x63,0x14,0x08,0x14,0x63},
    {0x07,0x08,0x70,0x08,0x07}, {0x61,0x51,0x49,0x45,0x43}, {0x00,0x7F,0x41,0x41,0x00},
    {0x02,0x04,0x08,0x10,0x20}, {0x00,0x41,0x41,0x7F,0x00}, {0x04,0x02,0x01,0x02,0x04},
    {0x40,0x40,0x40,0x40,0x40}, {0x00,0x01,0x02,0x04,0x00}, {0x20,0x54,0x54,0x54,0x78},
    {0x7F,0x48,0x44,0x44,0x38}, {0x38,0x44,0x44,0x44,0x20}, {0x38,0x44,0x44,0x48,0x7F},
    {0x38,0x54,0x54,0x54,0x18}, {0x08,0x7E,0x09,0x01,0x02}, {0x0C,0x52,0x52,0x52,0x3E},
    {0x7F,0x08,0x04,0x04,0x78}, {0x00,0x44,0x7D,0x40,0x00}, {0x20,0x40,0x44,0x3D,0x00},
    {0x7F,0x10,0x28,0x44,0x00}, {0x00,0x41,0x7F,0x40,0x00}, {0x7C,0x04,0x18,0x04,0x78},
    {0x7C,0x08,0x04,0x04,0x78}, {0x38,0x44,0x44,0x44,0x38}, {0x7C,0x14,0x14,0x14,0x08},
    {0x08,0x14,0x14,0x18,0x7C}, {0x7C,0x08,0x04,0x04,0x08}, {0x48,0x54,0x54,0x54,0x20},
    {0x04,0x3F,0x44,0x40,0x20}, {0x3C,0x40,0x40,0x20,0x7C}, {0x1C,0x20,0x40,0x20,0x1C},
    {0x3C,0x40,0x30,0x40,0x3C}, {0x44,0x28,0x10,0x28,0x44}, {0x0C,0x50,0x50,0x50,0x3C},
    {0x44,0x64,0x54,0x4C,0x44}, {0x00,0x08,0x36,0x41,0x00}, {0x00,0x00,0x7F,0x00,0x00},
    {0x00,0x41,0x36,0x08,0x00}, {0x10,0x08,0x08,0x10,0x08},
};

/* -------------------------------------------------------------------------
 * Small sysfs file helpers
 * ------------------------------------------------------------------------- */
static bool read_small_file(const char *path, char *out, size_t out_sz) {
    FILE *fp = fopen(path, "r");
    if (!fp) return false;
    size_t n = fread(out, 1, out_sz - 1, fp);
    fclose(fp);
    out[n] = '\0';
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r' || out[n - 1] == ' ')) {
        out[--n] = '\0';
    }
    return true;
}

static int write_small_file(const char *path, const char *val) {
    int fd = open(path, O_WRONLY);
    if (fd < 0) return -errno;
    ssize_t n = write(fd, val, strlen(val));
    int err = (n < 0) ? -errno : 0;
    close(fd);
    return err;
}

static int read_led_brightness(const char *led_name) {
    char path[128], buf[32];
    snprintf(path, sizeof(path), "/sys/class/leds/%s/brightness", led_name);
    if (!read_small_file(path, buf, sizeof(buf))) return -1;
    return atoi(buf);
}

static int toggle_led_brightness(const char *led_name, int *new_val_out) {
    int cur = read_led_brightness(led_name);
    if (cur < 0) return -ENOENT;
    int next = (cur == 0) ? 1 : 0;
    char path[128];
    snprintf(path, sizeof(path), "/sys/class/leds/%s/brightness", led_name);
    int rc = write_small_file(path, next ? "1" : "0");
    if (rc == 0 && new_val_out) *new_val_out = next;
    return rc;
}

/* -------------------------------------------------------------------------
 * Framebuffer backend (320x170 software canvas -> LCD fbdev)
 * ------------------------------------------------------------------------- */
typedef struct {
    int fd;
    char dev_path[64];
    uint8_t *map;
    size_t map_size;
    int width;
    int height;
    int bpp;
    int line_len;
    uint16_t canvas[SCREEN_W * SCREEN_H];
} FbDisplay;

static void detect_fb_device(char *out, size_t out_sz) {
    const char *env = getenv("LV_LINUX_FBDEV_DEVICE");
    if (!env || !env[0]) env = getenv("FBDEV");
    if (env && env[0]) {
        snprintf(out, out_sz, "%s", env);
        return;
    }
    /* New CardputerZero images provide a stable /dev/fb_lcd symlink */
    if (access("/dev/fb_lcd", R_OK | W_OK) == 0) {
        snprintf(out, out_sz, "/dev/fb_lcd");
        return;
    }
    FILE *fp = fopen("/proc/fb", "r");
    if (fp) {
        char line[128];
        while (fgets(line, sizeof(line), fp)) {
            int idx = -1;
            char name[64] = {0};
            if (sscanf(line, "%d %63s", &idx, name) == 2 &&
                (strstr(name, "panel-mipi") || strstr(name, "st7789v"))) {
                fclose(fp);
                snprintf(out, out_sz, "/dev/fb%d", idx);
                return;
            }
        }
        fclose(fp);
    }
    if (access("/dev/fb1", R_OK | W_OK) == 0) {
        snprintf(out, out_sz, "/dev/fb1");
    } else {
        snprintf(out, out_sz, "/dev/fb0");
    }
}

static bool fb_open(FbDisplay *fb) {
    memset(fb, 0, sizeof(*fb));
    fb->fd = -1;
    detect_fb_device(fb->dev_path, sizeof(fb->dev_path));

    fb->fd = open(fb->dev_path, O_RDWR);
    if (fb->fd < 0) {
        fprintf(stderr, "cp0-ext-test: open(%s) failed: %s\n", fb->dev_path, strerror(errno));
        return false;
    }

    struct fb_fix_screeninfo finfo;
    struct fb_var_screeninfo vinfo;
    if (ioctl(fb->fd, FBIOGET_FSCREENINFO, &finfo) < 0 ||
        ioctl(fb->fd, FBIOGET_VSCREENINFO, &vinfo) < 0) {
        fprintf(stderr, "cp0-ext-test: fb ioctl failed: %s\n", strerror(errno));
        close(fb->fd);
        fb->fd = -1;
        return false;
    }

    fb->width = (int)vinfo.xres;
    fb->height = (int)vinfo.yres;
    fb->bpp = (int)vinfo.bits_per_pixel;
    fb->line_len = (int)finfo.line_length;
    fb->map_size = finfo.smem_len;

    fb->map = mmap(NULL, fb->map_size, PROT_READ | PROT_WRITE, MAP_SHARED, fb->fd, 0);
    if (fb->map == MAP_FAILED) {
        fprintf(stderr, "cp0-ext-test: mmap failed: %s\n", strerror(errno));
        fb->map = NULL;
        close(fb->fd);
        fb->fd = -1;
        return false;
    }
    return true;
}

static void fb_close(FbDisplay *fb) {
    if (fb->map) munmap(fb->map, fb->map_size);
    if (fb->fd >= 0) close(fb->fd);
    fb->map = NULL;
    fb->fd = -1;
}

static void fb_flush(FbDisplay *fb) {
    if (!fb->map) return;
    int draw_w = fb->width < SCREEN_W ? fb->width : SCREEN_W;
    int draw_h = fb->height < SCREEN_H ? fb->height : SCREEN_H;

    if (fb->bpp == 16) {
        for (int y = 0; y < draw_h; ++y) {
            memcpy(fb->map + (size_t)y * (size_t)fb->line_len,
                   &fb->canvas[y * SCREEN_W],
                   (size_t)draw_w * 2);
        }
    } else if (fb->bpp == 32) {
        for (int y = 0; y < draw_h; ++y) {
            uint32_t *dst = (uint32_t *)(fb->map + (size_t)y * (size_t)fb->line_len);
            const uint16_t *src = &fb->canvas[y * SCREEN_W];
            for (int x = 0; x < draw_w; ++x) {
                uint16_t c = src[x];
                uint32_t r = ((c >> 11) & 0x1F) * 255 / 31;
                uint32_t g = ((c >> 5) & 0x3F) * 255 / 63;
                uint32_t b = (c & 0x1F) * 255 / 31;
                dst[x] = (r << 16) | (g << 8) | b;
            }
        }
    }
}

static void gfx_fill_rect(FbDisplay *fb, int x, int y, int w, int h, uint16_t col) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCREEN_W) w = SCREEN_W - x;
    if (y + h > SCREEN_H) h = SCREEN_H - y;
    if (w <= 0 || h <= 0) return;
    for (int row = y; row < y + h; ++row) {
        uint16_t *dst = &fb->canvas[row * SCREEN_W + x];
        for (int i = 0; i < w; ++i) dst[i] = col;
    }
}

static void gfx_draw_rect(FbDisplay *fb, int x, int y, int w, int h, uint16_t col) {
    gfx_fill_rect(fb, x, y, w, 1, col);
    gfx_fill_rect(fb, x, y + h - 1, w, 1, col);
    gfx_fill_rect(fb, x, y, 1, h, col);
    gfx_fill_rect(fb, x + w - 1, y, 1, h, col);
}

static void gfx_draw_char(FbDisplay *fb, int x, int y, char ch, uint16_t col, int scale) {
    if (ch < 32 || ch > 126) ch = '?';
    const uint8_t *glyph = FONT5X7[ch - 32];
    for (int cx = 0; cx < 5; ++cx) {
        uint8_t bits = glyph[cx];
        for (int cy = 0; cy < 7; ++cy) {
            if (bits & (1u << cy)) {
                gfx_fill_rect(fb, x + cx * scale, y + cy * scale, scale, scale, col);
            }
        }
    }
}

static void gfx_draw_text(FbDisplay *fb, int x, int y, const char *text, uint16_t col, int scale) {
    int cur_x = x;
    int step = 6 * scale;
    for (const char *p = text; *p; ++p) {
        if (cur_x + 5 * scale > SCREEN_W - 2) break;
        gfx_draw_char(fb, cur_x, y, *p, col, scale);
        cur_x += step;
    }
}

static void gfx_draw_text_centered(FbDisplay *fb, int cx, int y, const char *text, uint16_t col, int scale) {
    int len = (int)strlen(text);
    int w = len > 0 ? len * 6 * scale - scale : 0;
    gfx_draw_text(fb, cx - w / 2, y, text, col, scale);
}

/* -------------------------------------------------------------------------
 * Linux evdev keyboard input (non-grabbing, prefers tca8418c)
 * ------------------------------------------------------------------------- */
static int open_keyboard_fd(void) {
    const char *preferred = getenv("CP0_KEYBOARD_DEVICE");
    if (preferred && preferred[0]) {
        int fd = open(preferred, O_RDONLY | O_NONBLOCK);
        if (fd >= 0) return fd;
    }

    /* 1. Match CardputerZero onboard TCA8418 keypad by sysfs device name */
    for (int i = 0; i < 16; ++i) {
        char name_path[96], name[64];
        snprintf(name_path, sizeof(name_path), "/sys/class/input/event%d/device/name", i);
        if (read_small_file(name_path, name, sizeof(name)) && strstr(name, "tca8418")) {
            char dev[64];
            snprintf(dev, sizeof(dev), "/dev/input/event%d", i);
            int fd = open(dev, O_RDONLY | O_NONBLOCK);
            if (fd >= 0) return fd;
        }
    }

    /* 2. Legacy by-path link */
    int fd = open("/dev/input/by-path/platform-3f804000.i2c-event", O_RDONLY | O_NONBLOCK);
    if (fd >= 0) return fd;

    /* 3. Generic fallback: first event device advertising KEY_ENTER or KEY_ESC */
    for (int i = 0; i < 16; ++i) {
        char path[64];
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        unsigned long evbits[2] = {0};
        if (ioctl(fd, EVIOCGBIT(0, sizeof(evbits)), evbits) >= 0 && (evbits[0] & (1UL << EV_KEY))) {
            unsigned long keybits[16] = {0};
            if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybits)), keybits) >= 0) {
                if ((keybits[KEY_ENTER / (8 * sizeof(unsigned long))] &
                     (1UL << (KEY_ENTER % (8 * sizeof(unsigned long))))) ||
                    (keybits[KEY_ESC / (8 * sizeof(unsigned long))] &
                     (1UL << (KEY_ESC % (8 * sizeof(unsigned long)))))) {
                    return fd;
                }
            }
        }
        close(fd);
    }
    return -1;
}

/* -------------------------------------------------------------------------
 * Report buffer & shared interactive state
 * ------------------------------------------------------------------------- */
#define MAX_LOG_LINES 48
typedef struct {
    char lines[MAX_LOG_LINES][64];
    uint16_t colors[MAX_LOG_LINES];
    int count;
    int scroll;
} ReportBuf;

typedef struct {
    /* GPIO22, GPIO23, GPIO26 output handles (held open while driving output) */
    int gpio_fd[3];
    bool gpio_driving[3];
    int gpio_drive_val[3];

    /* I2C scan mode: 0 = read-byte safe, 1 = SMBus quick + read */
    int i2c_mode;

    /* SPI test parameters */
    int spi_mode;       /* 0..3 */
    int spi_speed_idx;  /* index into SPI_SPEEDS */

    /* UART test parameters */
    int uart_baud_idx;  /* index into UART_BAUDS */
    bool uart_passive_only;

    /* Last action status toast */
    char status_msg[64];
    uint16_t status_col;
} TestState;

static const uint32_t SPI_SPEEDS[] = {500000, 1000000, 4000000, 8000000};
static const char *SPI_SPEED_LABELS[] = {"500kHz", "1MHz", "4MHz", "8MHz"};
static const int SPI_SPEED_COUNT = 4;

static const speed_t UART_SPEEDS[] = {B115200, B9600, B38400, B57600, B230400};
static const char *UART_BAUD_LABELS[] = {"115200", "9600", "38400", "57600", "230400"};
static const int UART_BAUD_COUNT = 5;

static void report_clear(ReportBuf *r) {
    r->count = 0;
    r->scroll = 0;
}

static void report_add(ReportBuf *r, uint16_t col, const char *fmt, ...) {
    if (r->count >= MAX_LOG_LINES) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(r->lines[r->count], sizeof(r->lines[0]), fmt, ap);
    va_end(ap);
    r->colors[r->count] = col;
    r->count++;
}

static void set_status(TestState *st, uint16_t col, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(st->status_msg, sizeof(st->status_msg), fmt, ap);
    va_end(ap);
    st->status_col = col;
}

/* -------------------------------------------------------------------------
 * Tab 0 [4]: HAT 5V Power + EXT.HAT-USB Mux + USB Device Enumeration
 * ------------------------------------------------------------------------- */
static bool is_onboard_usb_id(const char *vid, const char *pid) {
    if (strcasecmp(vid, "1d6b") == 0) return true; /* Linux root hub */
    if (strcasecmp(vid, "05e3") == 0 && strcasecmp(pid, "0610") == 0) return true; /* Genesys Hub */
    if (strcasecmp(vid, "0fe6") == 0 && strcasecmp(pid, "9900") == 0) return true; /* Onboard 10/100 LAN */
    return false;
}

static void probe_power_usb(ReportBuf *r, const FbDisplay *fb, const TestState *st) {
    report_clear(r);
    report_add(r, COL_ACCENT, "[1]5V [2]USB/GPIO [Enter]Scan");

    int ext5v = read_led_brightness("ext_5v_out");
    int usb_mux = read_led_brightness("ext_usb_gpio_fun");
    int grove5v = read_led_brightness("grove_5v_out");

    report_add(r, ext5v > 0 ? COL_OK : (ext5v == 0 ? COL_WARN : COL_MUTED),
               "HAT 5V (ext_5v_out) : %s",
               ext5v > 0 ? "ON (5V)" : (ext5v == 0 ? "OFF" : "N/A"));

    report_add(r, usb_mux > 0 ? COL_ACCENT : (usb_mux == 0 ? COL_OK : COL_MUTED),
               "EXT.HAT-USB Mux     : %s",
               usb_mux > 0 ? "USB (D+/D-)" : (usb_mux == 0 ? "GPIO (23/26)" : "N/A"));

    char soc[32];
    if (read_small_file("/sys/class/power_supply/bq27220-0/capacity", soc, sizeof(soc)) ||
        read_small_file("/sys/class/power_supply/BAT0/capacity", soc, sizeof(soc))) {
        report_add(r, COL_TEXT, "Bat:%s%%  Grove5V:%s  FB:%s",
                   soc, grove5v > 0 ? "ON" : "OFF", fb->dev_path);
    } else {
        report_add(r, COL_MUTED, "Grove5V:%s  FB:%s (%dx%d)",
                   grove5v > 0 ? "ON" : "OFF", fb->dev_path, fb->width, fb->height);
    }

    /* Enumerate USB devices to verify EXT.HAT-USB enumeration */
    DIR *dir = opendir("/sys/bus/usb/devices");
    int ext_usb_cnt = 0;
    int total_usb_cnt = 0;
    if (dir) {
        struct dirent *ent;
        while ((ent = readdir(dir)) != NULL) {
            if (ent->d_name[0] == '.' || strchr(ent->d_name, ':') != NULL) continue;
            char vp[320], pp[320], prod_p[320];
            char vid[16], pid[16], prod[40] = {0};
            snprintf(vp, sizeof(vp), "/sys/bus/usb/devices/%s/idVendor", ent->d_name);
            snprintf(pp, sizeof(pp), "/sys/bus/usb/devices/%s/idProduct", ent->d_name);
            if (!read_small_file(vp, vid, sizeof(vid)) || !read_small_file(pp, pid, sizeof(pid))) {
                continue;
            }
            total_usb_cnt++;
            snprintf(prod_p, sizeof(prod_p), "/sys/bus/usb/devices/%s/product", ent->d_name);
            if (!read_small_file(prod_p, prod, sizeof(prod))) {
                snprintf(prod, sizeof(prod), "USB Device");
            }
            if (!is_onboard_usb_id(vid, pid)) {
                ext_usb_cnt++;
                report_add(r, COL_OK, "USB EXT %s %s:%s %.22s", ent->d_name, vid, pid, prod);
            }
        }
        closedir(dir);
    }
    if (ext_usb_cnt == 0) {
        report_add(r, COL_MUTED, "USB EXT: none (%d onboard dev)", total_usb_cnt);
    }
    if (st->status_msg[0]) {
        report_add(r, st->status_col, "-> %s", st->status_msg);
    }
}

/* -------------------------------------------------------------------------
 * Tab 1 [5]: HAT GPIO22 / GPIO23 / GPIO26 Input Read & Output Toggle
 * ------------------------------------------------------------------------- */
static void gpio_release_idx(TestState *st, int idx) {
    if (idx < 0 || idx >= 3) return;
    if (st->gpio_fd[idx] >= 0) {
        close(st->gpio_fd[idx]);
        st->gpio_fd[idx] = -1;
    }
    st->gpio_driving[idx] = false;
}

static void gpio_release_all(TestState *st) {
    for (int i = 0; i < 3; ++i) gpio_release_idx(st, i);
}

static int gpio_read_input_level(unsigned int offset, bool *used_out, char *consumer_out, size_t csz) {
    int chip = open("/dev/gpiochip0", O_RDONLY);
    if (chip < 0) return -errno;

    struct gpio_v2_line_info info;
    memset(&info, 0, sizeof(info));
    info.offset = offset;
    if (ioctl(chip, GPIO_V2_GET_LINEINFO_IOCTL, &info) == 0) {
        if (used_out) *used_out = (info.flags & GPIO_V2_LINE_FLAG_USED) != 0;
        if (consumer_out && csz > 0) snprintf(consumer_out, csz, "%s", info.consumer);
    }

    struct gpio_v2_line_request req;
    memset(&req, 0, sizeof(req));
    req.offsets[0] = offset;
    req.num_lines = 1;
    req.config.flags = GPIO_V2_LINE_FLAG_INPUT;
    snprintf(req.consumer, sizeof(req.consumer), "cp0-ext-test");

    int rc = ioctl(chip, GPIO_V2_GET_LINE_IOCTL, &req);
    close(chip);
    if (rc < 0) return -errno;

    struct gpio_v2_line_values vals;
    memset(&vals, 0, sizeof(vals));
    vals.mask = 1ULL;
    rc = ioctl(req.fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &vals);
    int err = (rc < 0) ? -errno : (int)(vals.bits & 1ULL);
    close(req.fd);
    return err;
}

static int gpio_toggle_output(TestState *st, int idx) {
    if (idx < 0 || idx >= 3) return -EINVAL;
    unsigned int offset = HAT_GPIO_PINS[idx];
    int next_val = st->gpio_driving[idx] ? (st->gpio_drive_val[idx] ? 0 : 1) : 1;

    if (!st->gpio_driving[idx]) {
        int chip = open("/dev/gpiochip0", O_RDONLY);
        if (chip < 0) return -errno;

        struct gpio_v2_line_request req;
        memset(&req, 0, sizeof(req));
        req.offsets[0] = offset;
        req.num_lines = 1;
        req.config.flags = GPIO_V2_LINE_FLAG_OUTPUT;
        req.config.num_attrs = 1;
        req.config.attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES;
        req.config.attrs[0].attr.values = (uint64_t)next_val;
        req.config.attrs[0].mask = 1ULL;
        snprintf(req.consumer, sizeof(req.consumer), "cp0-ext-test");

        int rc = ioctl(chip, GPIO_V2_GET_LINE_IOCTL, &req);
        close(chip);
        if (rc < 0) return -errno;

        st->gpio_fd[idx] = req.fd;
        st->gpio_driving[idx] = true;
        st->gpio_drive_val[idx] = next_val;
        return 0;
    }

    struct gpio_v2_line_values vals;
    memset(&vals, 0, sizeof(vals));
    vals.mask = 1ULL;
    vals.bits = (uint64_t)next_val;
    if (ioctl(st->gpio_fd[idx], GPIO_V2_LINE_SET_VALUES_IOCTL, &vals) < 0) {
        return -errno;
    }
    st->gpio_drive_val[idx] = next_val;
    return 0;
}

static void probe_gpio(ReportBuf *r, TestState *st) {
    report_clear(r);
    report_add(r, COL_ACCENT, "[1]G22 [2]G23 [3]G26 [Enter]All-IN");

    int usb_mux = read_led_brightness("ext_usb_gpio_fun");
    if (usb_mux > 0) {
        report_add(r, COL_WARN, "WARN: Mux=USB! G23/G26 are USB D+/D-");
    } else {
        report_add(r, COL_MUTED, "Mux=GPIO (G22, G23, G26 available)");
    }

    for (int i = 0; i < 3; ++i) {
        unsigned int pin = HAT_GPIO_PINS[i];
        if (st->gpio_driving[i]) {
            report_add(r, st->gpio_drive_val[i] ? COL_OK : COL_ACCENT,
                       "[%d] GPIO%u : OUT -> %s (held)",
                       i + 1, pin, st->gpio_drive_val[i] ? "HIGH (3.3V)" : "LOW  (0V)");
        } else {
            bool used = false;
            char cons[32] = {0};
            int lvl = gpio_read_input_level(pin, &used, cons, sizeof(cons));
            if (lvl >= 0) {
                report_add(r, lvl ? COL_OK : COL_TEXT,
                           "[%d] GPIO%u : IN  = %s",
                           i + 1, pin, lvl ? "HIGH (1)" : "LOW  (0)");
            } else if (used) {
                report_add(r, COL_WARN, "[%d] GPIO%u : BUSY (%s)",
                           i + 1, pin, cons[0] ? cons : "kernel");
            } else {
                report_add(r, COL_ERR, "[%d] GPIO%u : err (%s)",
                           i + 1, pin, strerror(-lvl));
            }
        }
    }

    report_add(r, COL_MUTED, "Tip: Short G22-G23, toggle [1], check [2]");
    if (st->status_msg[0]) {
        report_add(r, st->status_col, "-> %s", st->status_msg);
    }
}

/* -------------------------------------------------------------------------
 * Tab 2 [6]: HAT I2C1 Scan (Onboard vs External HAT devices + UU detection)
 * ------------------------------------------------------------------------- */
static const char *onboard_i2c1_name(int addr) {
    switch (addr) {
        case 0x10: return "ES8389";
        case 0x13: return "BMM150";
        case 0x32: return "RTC";
        case 0x34: return "KBD";
        case 0x4F: return "M5IOE1";
        case 0x55: return "BQ27220";
        case 0x68: return "BMI270";
        default:   return NULL;
    }
}

static bool smbus_probe_addr(int fd, int mode) {
    union i2c_smbus_data data;
    struct i2c_smbus_ioctl_data args;
    memset(&data, 0, sizeof(data));

    if (mode == 1) {
        /* SMBus Quick Write (skipped on known sensitive read-only ranges? safe on general scan) */
        args.read_write = I2C_SMBUS_WRITE;
        args.command = 0;
        args.size = I2C_SMBUS_QUICK;
        args.data = NULL;
        if (ioctl(fd, I2C_SMBUS, &args) >= 0) return true;
    }
    /* SMBus Receive Byte */
    args.read_write = I2C_SMBUS_READ;
    args.command = 0;
    args.size = I2C_SMBUS_BYTE;
    args.data = &data;
    if (ioctl(fd, I2C_SMBUS, &args) >= 0) return true;

    /* Fallback 1-byte raw read */
    uint8_t b = 0;
    return read(fd, &b, 1) >= 0;
}

static void probe_i2c(ReportBuf *r, const TestState *st) {
    report_clear(r);
    report_add(r, COL_ACCENT, "I2C1 HAT Scan [Enter]Scan [1]Mode:%s",
               st->i2c_mode ? "Q+R" : "Safe");

    int fd = open("/dev/i2c-1", O_RDWR);
    if (fd < 0) {
        report_add(r, COL_ERR, "open(/dev/i2c-1) err: %s", strerror(errno));
        return;
    }

    char ext_list[64] = {0};
    char drv_list[64] = {0};
    char ob_list[64] = {0};
    int ext_cnt = 0, drv_cnt = 0, ob_cnt = 0;

    for (int addr = 0x08; addr <= 0x77; ++addr) {
        const char *ob = onboard_i2c1_name(addr);
        if (ioctl(fd, I2C_SLAVE, addr) < 0) {
            if (errno == EBUSY) {
                if (ob) {
                    ob_cnt++;
                    char tok[16];
                    snprintf(tok, sizeof(tok), "%s%02X", ob_cnt > 1 ? " " : "", addr);
                    if (strlen(ob_list) + strlen(tok) < sizeof(ob_list) - 1) strcat(ob_list, tok);
                } else {
                    drv_cnt++;
                    char tok[16];
                    snprintf(tok, sizeof(tok), "%s%02X*", drv_cnt > 1 ? " " : "", addr);
                    if (strlen(drv_list) + strlen(tok) < sizeof(drv_list) - 1) strcat(drv_list, tok);
                }
            }
            continue;
        }
        if (smbus_probe_addr(fd, st->i2c_mode)) {
            if (ob) {
                ob_cnt++;
                char tok[16];
                snprintf(tok, sizeof(tok), "%s%02X", ob_cnt > 1 ? " " : "", addr);
                if (strlen(ob_list) + strlen(tok) < sizeof(ob_list) - 1) strcat(ob_list, tok);
            } else {
                ext_cnt++;
                char tok[16];
                snprintf(tok, sizeof(tok), "%s0x%02X", ext_cnt > 1 ? " " : "", addr);
                if (strlen(ext_list) + strlen(tok) < sizeof(ext_list) - 1) strcat(ext_list, tok);
            }
        }
    }
    close(fd);

    if (ext_cnt > 0) {
        report_add(r, COL_OK, "HAT EXT (%d): %s", ext_cnt, ext_list);
    } else {
        report_add(r, COL_WARN, "HAT EXT (0): none detected");
    }
    if (drv_cnt > 0) {
        report_add(r, COL_ACCENT, "Other UU(%d): %s", drv_cnt, drv_list);
    }
    report_add(r, COL_MUTED, "Onboard (%d): %s", ob_cnt, ob_cnt ? ob_list : "none");

    int ext5v = read_led_brightness("ext_5v_out");
    int grove_fun = read_led_brightness("grove_fun");
    report_add(r, COL_MUTED, "HAT5V:%s  GroveMux:%s",
               ext5v > 0 ? "ON" : "OFF", grove_fun > 0 ? "I2C1" : "UART");
    report_add(r, COL_MUTED, "Onboard: 10 32 34 4F 55 68 (UU=driver)");
}

/* -------------------------------------------------------------------------
 * Tab 3 [7]: HAT SPI0 CS1 (/dev/spidev0.1) Active Loopback & Probe
 * ------------------------------------------------------------------------- */
static void probe_spi(ReportBuf *r, const TestState *st) {
    report_clear(r);
    report_add(r, COL_ACCENT, "SPI0 [Enter]Test [1]M%d [2]%s",
               st->spi_mode, SPI_SPEED_LABELS[st->spi_speed_idx]);

    const char *target = "/dev/spidev0.1";
    if (access(target, F_OK) != 0) {
        report_add(r, COL_ERR, "%s not found (HAT CS1=GPIO7)", target);
        return;
    }

    int fd = open(target, O_RDWR);
    if (fd < 0) {
        report_add(r, COL_ERR, "open(%s) err: %s", target, strerror(errno));
        return;
    }

    uint8_t mode = (uint8_t)st->spi_mode;
    uint8_t bits = 8;
    uint32_t speed = SPI_SPEEDS[st->spi_speed_idx];
    ioctl(fd, SPI_IOC_WR_MODE, &mode);
    ioctl(fd, SPI_IOC_WR_BITS_PER_WORD, &bits);
    ioctl(fd, SPI_IOC_WR_MAX_SPEED_HZ, &speed);

    /* 1. Active 8-byte loopback pattern */
    static const uint8_t TX_PAT[8] = {0xA5, 0x5A, 0xDE, 0xAD, 0xBE, 0xEF, 0x12, 0x34};
    uint8_t rx_pat[8] = {0};
    struct spi_ioc_transfer xfer = {
        .tx_buf = (uintptr_t)TX_PAT,
        .rx_buf = (uintptr_t)rx_pat,
        .len = sizeof(TX_PAT),
        .speed_hz = speed,
        .bits_per_word = bits,
    };
    int ret = ioctl(fd, SPI_IOC_MESSAGE(1), &xfer);

    /* 2. JEDEC/ID 4-byte probe (0x9F 00 00 00) */
    uint8_t tx_id[4] = {0x9F, 0x00, 0x00, 0x00};
    uint8_t rx_id[4] = {0};
    struct spi_ioc_transfer xfer_id = {
        .tx_buf = (uintptr_t)tx_id,
        .rx_buf = (uintptr_t)rx_id,
        .len = sizeof(tx_id),
        .speed_hz = speed,
        .bits_per_word = bits,
    };
    int ret_id = ioctl(fd, SPI_IOC_MESSAGE(1), &xfer_id);
    close(fd);

    if (ret < 0) {
        report_add(r, COL_ERR, "SPI xfer failed: %s", strerror(errno));
        return;
    }

    bool lb_ok = (memcmp(TX_PAT, rx_pat, sizeof(TX_PAT)) == 0);
    bool all_zero = true, all_ff = true;
    for (int i = 0; i < 8; ++i) {
        if (rx_pat[i] != 0x00) all_zero = false;
        if (rx_pat[i] != 0xFF) all_ff = false;
    }

    report_add(r, COL_TEXT, "Dev: %s (CS1=GPIO7)", target);
    if (lb_ok) {
        report_add(r, COL_OK, "MOSI-MISO LOOPBACK: PASS!");
    } else if (all_zero) {
        report_add(r, COL_WARN, "LOOPBACK: NO (RX all 0x00 / low)");
    } else if (all_ff) {
        report_add(r, COL_WARN, "LOOPBACK: NO (RX all 0xFF / pullup)");
    } else {
        report_add(r, COL_ACCENT, "SLAVE DATA DETECTED (non-loopback)");
    }

    report_add(r, COL_MUTED, "TX: A5 5A DE AD BE EF 12 34");
    report_add(r, lb_ok ? COL_OK : COL_TEXT,
               "RX: %02X %02X %02X %02X %02X %02X %02X %02X",
               rx_pat[0], rx_pat[1], rx_pat[2], rx_pat[3],
               rx_pat[4], rx_pat[5], rx_pat[6], rx_pat[7]);

    if (ret_id >= 0) {
        report_add(r, COL_TEXT, "0x9F Probe RX: %02X %02X %02X %02X",
                   rx_id[0], rx_id[1], rx_id[2], rx_id[3]);
    }
    report_add(r, COL_MUTED, "Tip: Short HAT MOSI+MISO for PASS.");
}

/* -------------------------------------------------------------------------
 * Tab 4 [8]: HAT UART (/dev/ttyS0) Active TX-RX Loopback & Passive Sniff
 * ------------------------------------------------------------------------- */
static void probe_uart(ReportBuf *r, const TestState *st) {
    report_clear(r);
    report_add(r, COL_ACCENT, "UART ttyS0 [Enter]LB [1]%s [2]Sniff",
               UART_BAUD_LABELS[st->uart_baud_idx]);

    const char *dev = "/dev/ttyS0";
    if (access(dev, F_OK) != 0) {
        report_add(r, COL_ERR, "%s not found", dev);
        return;
    }

    int fd = open(dev, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        report_add(r, COL_ERR, "open(%s) err: %s", dev, strerror(errno));
        return;
    }

    struct termios tio;
    if (tcgetattr(fd, &tio) == 0) {
        cfmakeraw(&tio);
        cfsetispeed(&tio, UART_SPEEDS[st->uart_baud_idx]);
        cfsetospeed(&tio, UART_SPEEDS[st->uart_baud_idx]);
        tio.c_cflag |= (CLOCAL | CREAD);
        tio.c_cflag &= ~CRTSCTS;
        tcsetattr(fd, TCSANOW, &tio);
    }
    tcflush(fd, TCIOFLUSH);

    static const char TEST_FRAME[] = "CP0_HAT_UART_LB_OK\r\n";
    if (!st->uart_passive_only) {
        ssize_t wn = write(fd, TEST_FRAME, sizeof(TEST_FRAME) - 1);
        tcdrain(fd);
        if (wn < 0) {
            report_add(r, COL_ERR, "TX write err: %s", strerror(errno));
            close(fd);
            return;
        }
    }

    uint8_t buf[128] = {0};
    int total = 0;
    int wait_ms = st->uart_passive_only ? 450 : 250;
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);

    while (total < (int)sizeof(buf) - 1) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        long elapsed = (now.tv_sec - t0.tv_sec) * 1000L + (now.tv_nsec - t0.tv_nsec) / 1000000L;
        int remain = wait_ms - (int)elapsed;
        if (remain <= 0) break;

        struct pollfd pfd = {.fd = fd, .events = POLLIN};
        if (poll(&pfd, 1, remain) > 0 && (pfd.revents & POLLIN)) {
            ssize_t n = read(fd, buf + total, (size_t)((int)sizeof(buf) - 1 - total));
            if (n > 0) {
                total += (int)n;
                if (!st->uart_passive_only && strstr((const char *)buf, "CP0_HAT_UART_LB_OK")) {
                    break;
                }
            }
        }
    }
    close(fd);

    int grove_fun = read_led_brightness("grove_fun");
    report_add(r, COL_MUTED, "Port:%s @%s 8N1 (Grove:%s)",
               dev, UART_BAUD_LABELS[st->uart_baud_idx],
               grove_fun > 0 ? "I2C" : "UART");

    if (!st->uart_passive_only) {
        if (total > 0 && strstr((const char *)buf, "CP0_HAT_UART_LB_OK") != NULL) {
            report_add(r, COL_OK, "TX-RX LOOPBACK: PASS! (%d bytes)", total);
        } else if (total == 0) {
            report_add(r, COL_WARN, "LOOPBACK: NO RX (short TX-RX to test)");
        } else {
            report_add(r, COL_ACCENT, "RX %dB (mismatch / ext module data)", total);
        }
    } else {
        report_add(r, total > 0 ? COL_OK : COL_WARN,
                   "Passive Sniff (450ms): %d bytes RX", total);
    }

    if (total > 0) {
        char ascii[44] = {0};
        int lim = total < 40 ? total : 40;
        for (int i = 0; i < lim; ++i) {
            ascii[i] = (buf[i] >= 32 && buf[i] <= 126) ? (char)buf[i] : '.';
        }
        report_add(r, COL_TEXT, "ASCII: %s", ascii);

        char hex[48] = {0};
        int hlim = total < 10 ? total : 10;
        for (int i = 0; i < hlim; ++i) {
            char pair[4];
            snprintf(pair, sizeof(pair), "%02X ", buf[i]);
            strcat(hex, pair);
        }
        report_add(r, COL_MUTED, "HEX  : %s", hex);
    }
    report_add(r, COL_MUTED, "Tip: [ESC] exits cleanly to APPLaunch.");
}

/* -------------------------------------------------------------------------
 * UI Rendering (320x170)
 * ------------------------------------------------------------------------- */
static void render_ui(FbDisplay *fb, int active_tab, const ReportBuf *rep) {
    gfx_fill_rect(fb, 0, 0, SCREEN_W, SCREEN_H, COL_BG);

    /* Top header */
    gfx_fill_rect(fb, 0, 0, SCREEN_W, 20, COL_HEADER);
    gfx_draw_text(fb, 6, 6, "CP0 HAT 14P TESTER", COL_ACCENT, 1);
    const char *tab_tags[5] = {"PWR/USB", "GPIO", "I2C1", "SPI0", "UART"};
    gfx_draw_text(fb, SCREEN_W - 96, 6, tab_tags[active_tab], COL_OK, 1);
    gfx_draw_text(fb, SCREEN_W - 44, 6, "[ESC]", COL_WARN, 1);

    /* Report panel */
    gfx_fill_rect(fb, 4, 24, SCREEN_W - 8, 114, COL_PANEL);
    gfx_draw_rect(fb, 4, 24, SCREEN_W - 8, 114, COL_BORDER);

    int max_visible = 9;
    int start = rep->scroll;
    if (start > rep->count - max_visible) start = rep->count - max_visible;
    if (start < 0) start = 0;

    for (int i = 0; i < max_visible && (start + i) < rep->count; ++i) {
        int y = 30 + i * 12;
        gfx_draw_text(fb, 10, y, rep->lines[start + i], rep->colors[start + i], 1);
    }

    /* Bottom nav bar strictly aligned to physical keys 4..8 (CP0_keys.md) */
    gfx_fill_rect(fb, 0, 142, SCREEN_W, 28, COL_HEADER);
    const char *labels[5] = {"4:PWR", "5:GPIO", "6:I2C", "7:SPI", "8:UART"};
    for (int i = 0; i < 5; ++i) {
        bool sel = (i == active_tab);
        uint16_t fg = sel ? COL_ACCENT : COL_TEXT;
        if (sel) {
            gfx_fill_rect(fb, NAV_CENTER_X[i] - 25, 145, 50, 16, COL_PANEL);
            gfx_draw_rect(fb, NAV_CENTER_X[i] - 25, 145, 50, 16, COL_ACCENT);
        }
        gfx_draw_text_centered(fb, NAV_CENTER_X[i], 150, labels[i], fg, 1);
        gfx_fill_rect(fb, NAV_CENTER_X[i], 163, 2, 6, sel ? COL_ACCENT : COL_MUTED);
    }

    fb_flush(fb);
}

static void run_tab_probe(int tab, ReportBuf *rep, const FbDisplay *fb, TestState *st) {
    switch (tab) {
        case 0: probe_power_usb(rep, fb, st); break;
        case 1: probe_gpio(rep, st); break;
        case 2: probe_i2c(rep, st); break;
        case 3: probe_spi(rep, st); break;
        case 4: probe_uart(rep, st); break;
        default: break;
    }
}

static void handle_tab_action(int tab, uint16_t key, TestState *st) {
    st->status_msg[0] = '\0';

    if (tab == 0) {
        if (key == KEY_1) {
            int nv = 0;
            int rc = toggle_led_brightness("ext_5v_out", &nv);
            if (rc == 0) {
                set_status(st, nv ? COL_OK : COL_WARN, "ext_5v_out set -> %s", nv ? "ON" : "OFF");
            } else {
                set_status(st, COL_ERR, "ext_5v_out err: %s", strerror(-rc));
            }
        } else if (key == KEY_2) {
            /* Release GPIO23/26 before switching mux to USB */
            gpio_release_idx(st, 1);
            gpio_release_idx(st, 2);
            int nv = 0;
            int rc = toggle_led_brightness("ext_usb_gpio_fun", &nv);
            if (rc == 0) {
                set_status(st, COL_ACCENT, "Mux -> %s (wait USB enum)", nv ? "USB" : "GPIO");
                if (nv) usleep(350000);
            } else {
                set_status(st, COL_ERR, "ext_usb_gpio_fun err: %s", strerror(-rc));
            }
        }
    } else if (tab == 1) {
        if (key == KEY_1 || key == KEY_2 || key == KEY_3) {
            int idx = (key == KEY_1) ? 0 : ((key == KEY_2) ? 1 : 2);
            int rc = gpio_toggle_output(st, idx);
            if (rc == 0) {
                set_status(st, COL_OK, "GPIO%u OUT -> %s",
                           HAT_GPIO_PINS[idx], st->gpio_drive_val[idx] ? "HIGH" : "LOW");
            } else {
                set_status(st, COL_ERR, "GPIO%u err: %s", HAT_GPIO_PINS[idx], strerror(-rc));
            }
        } else if (key == KEY_ENTER || key == KEY_SPACE) {
            gpio_release_all(st);
            set_status(st, COL_TEXT, "Released G22/23/26 to INPUT");
        }
    } else if (tab == 2) {
        if (key == KEY_1) {
            st->i2c_mode = st->i2c_mode ? 0 : 1;
        }
    } else if (tab == 3) {
        if (key == KEY_1) {
            st->spi_mode = (st->spi_mode + 1) % 4;
        } else if (key == KEY_2) {
            st->spi_speed_idx = (st->spi_speed_idx + 1) % SPI_SPEED_COUNT;
        }
    } else if (tab == 4) {
        if (key == KEY_1) {
            st->uart_baud_idx = (st->uart_baud_idx + 1) % UART_BAUD_COUNT;
            st->uart_passive_only = false;
        } else if (key == KEY_2) {
            st->uart_passive_only = true;
        } else if (key == KEY_ENTER || key == KEY_SPACE) {
            st->uart_passive_only = false;
        }
    }
}

int main(void) {
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    FbDisplay fb;
    if (!fb_open(&fb)) {
        return 1;
    }

    TestState st;
    memset(&st, 0, sizeof(st));
    for (int i = 0; i < 3; ++i) st.gpio_fd[i] = -1;
    st.spi_speed_idx = 1; /* 1 MHz default */

    int kbd_fd = open_keyboard_fd();
    int active_tab = 0;
    ReportBuf rep;
    run_tab_probe(active_tab, &rep, &fb, &st);
    render_ui(&fb, active_tab, &rep);

    while (!g_quit) {
        if (kbd_fd < 0) {
            usleep(50000);
            continue;
        }
        struct pollfd pfd = {.fd = kbd_fd, .events = POLLIN};
        int pr = poll(&pfd, 1, 100);
        if (pr <= 0) continue;

        struct input_event ev;
        while (read(kbd_fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
            if (ev.type != EV_KEY || ev.value == 0) continue;
            bool need_probe = false;
            bool need_redraw = false;

            switch (ev.code) {
                case KEY_ESC:
                    g_quit = 1;
                    break;
                case KEY_4: active_tab = 0; st.status_msg[0] = '\0'; need_probe = true; break;
                case KEY_5: active_tab = 1; st.status_msg[0] = '\0'; need_probe = true; break;
                case KEY_6: active_tab = 2; st.status_msg[0] = '\0'; need_probe = true; break;
                case KEY_7: active_tab = 3; st.status_msg[0] = '\0'; need_probe = true; break;
                case KEY_8: active_tab = 4; st.status_msg[0] = '\0'; need_probe = true; break;
                case KEY_LEFT:
                case KEY_Z:
                    active_tab = (active_tab + 4) % 5;
                    st.status_msg[0] = '\0';
                    need_probe = true;
                    break;
                case KEY_RIGHT:
                case KEY_C:
                    active_tab = (active_tab + 1) % 5;
                    st.status_msg[0] = '\0';
                    need_probe = true;
                    break;
                case KEY_UP:
                case KEY_F:
                    if (rep.scroll > 0) { rep.scroll--; need_redraw = true; }
                    break;
                case KEY_DOWN:
                case KEY_X:
                    if (rep.scroll + 9 < rep.count) { rep.scroll++; need_redraw = true; }
                    break;
                case KEY_1:
                case KEY_2:
                case KEY_3:
                case KEY_ENTER:
                case KEY_SPACE:
                    handle_tab_action(active_tab, ev.code, &st);
                    need_probe = true;
                    break;
                default:
                    break;
            }

            if (g_quit) break;
            if (need_probe) {
                run_tab_probe(active_tab, &rep, &fb, &st);
                render_ui(&fb, active_tab, &rep);
            } else if (need_redraw) {
                render_ui(&fb, active_tab, &rep);
            }
        }
    }

    gpio_release_all(&st);
    gfx_fill_rect(&fb, 0, 0, SCREEN_W, SCREEN_H, 0);
    fb_flush(&fb);
    if (kbd_fd >= 0) close(kbd_fd);
    fb_close(&fb);
    return 0;
}
