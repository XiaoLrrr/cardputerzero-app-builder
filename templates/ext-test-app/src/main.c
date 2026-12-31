/*
 * CardputerZero Hardware Peripheral Test Harness (Template)
 *
 * Zero-dependency C11 diagnostic app for testing CardputerZero
 * expansions (Cap / Grove / EXT.HAT):
 *   - Auto-detects ST7789V LCD framebuffer (/proc/fb -> fb_st7789v, 320x170)
 *   - Non-grabbing Linux evdev keyboard reader (4-8 nav bar, F/Z/X/C arrows, ESC)
 *   - Tab [4] I2C : enumerates /dev/i2c-* and scans 0x08..0x77 active addresses
 *   - Tab [5] SPI : enumerates /dev/spidev* and runs a quick loopback/read probe
 *   - Tab [6] UART: enumerates /dev/ttyS0, ttyAMA*, ttyUSB*, ttyACM* & sniffs RX
 *   - Tab [7] PWR : inspects ext_5v_out, Grove 5V/mode sysfs, fbdev, battery
 *   - Key [8] / ESC: clean exit back to APPLaunch
 *
 * Copy this folder into your own repo, add your custom register/protocol tests
 * under the tab handlers, and build via XiaoLrrr/cardputerzero-app-builder!
 */

#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/i2c-dev.h>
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

/* RGB565 helpers */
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

/* Official CP0_keys.md bottom nav button center X coordinates for keys 4..8 */
static const int NAV_CENTER_X[5] = {49, 105, 161, 217, 273};

static volatile sig_atomic_t g_quit = 0;

static void on_signal(int sig) {
    (void)sig;
    g_quit = 1;
}

/* -------------------------------------------------------------------------
 * Compact 5x7 ASCII font (chars 32..126), stored as 5 column bytes (LSB=top)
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
 * Framebuffer backend (320x170 software canvas -> /dev/fbN)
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
    FILE *fp = fopen("/proc/fb", "r");
    if (fp) {
        char line[128];
        while (fgets(line, sizeof(line), fp)) {
            int idx = -1;
            char name[64] = {0};
            if (sscanf(line, "%d %63s", &idx, name) == 2 && strstr(name, "st7789v")) {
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
 * Linux evdev keyboard input (non-grabbing)
 * ------------------------------------------------------------------------- */
static int open_keyboard_fd(void) {
    const char *preferred = getenv("CP0_KEYBOARD_DEVICE");
    if (preferred && preferred[0]) {
        int fd = open(preferred, O_RDONLY | O_NONBLOCK);
        if (fd >= 0) return fd;
    }
    int fd = open("/dev/input/by-path/platform-3f804000.i2c-event", O_RDONLY | O_NONBLOCK);
    if (fd >= 0) return fd;

    for (int i = 0; i < 16; ++i) {
        char path[64];
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        unsigned long evbits[2] = {0};
        if (ioctl(fd, EVIOCGBIT(0, sizeof(evbits)), evbits) >= 0 && (evbits[0] & (1UL << EV_KEY))) {
            unsigned long keybits[16] = {0};
            if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybits)), keybits) >= 0) {
                /* Require KEY_ENTER or KEY_ESC to skip power/headset buttons */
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
 * Hardware Extension Probes (I2C / SPI / UART / Power & Sysfs)
 * ------------------------------------------------------------------------- */
#define MAX_LOG_LINES 32
typedef struct {
    char lines[MAX_LOG_LINES][64];
    uint16_t colors[MAX_LOG_LINES];
    int count;
    int scroll;
} ReportBuf;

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

static void probe_i2c(ReportBuf *r) {
    report_clear(r);
    report_add(r, COL_ACCENT, "I2C Bus Scan (0x08..0x77) [Enter=Rescan]");

    DIR *dir = opendir("/dev");
    if (!dir) {
        report_add(r, COL_ERR, "Cannot open /dev: %s", strerror(errno));
        return;
    }

    int buses_found = 0;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strncmp(ent->d_name, "i2c-", 4) != 0) continue;
        buses_found++;
        char devpath[300];
        snprintf(devpath, sizeof(devpath), "/dev/%s", ent->d_name);
        int fd = open(devpath, O_RDWR);
        if (fd < 0) {
            report_add(r, COL_WARN, "%s: open err (%s)", devpath, strerror(errno));
            continue;
        }
        char found_list[48] = {0};
        int hits = 0;
        for (int addr = 0x08; addr <= 0x77; ++addr) {
            if (ioctl(fd, I2C_SLAVE, addr) < 0) continue;
            uint8_t dummy = 0;
            if (read(fd, &dummy, 1) >= 0) {
                hits++;
                char hex[8];
                snprintf(hex, sizeof(hex), "%s%02X", hits > 1 ? " " : "", addr);
                if (strlen(found_list) + strlen(hex) < sizeof(found_list) - 1) {
                    strcat(found_list, hex);
                }
            }
        }
        close(fd);
        if (hits == 0) {
            report_add(r, COL_MUTED, "%s: no ACK devices", ent->d_name);
        } else {
            report_add(r, COL_OK, "%s (%d): %s", ent->d_name, hits, found_list);
        }
    }
    closedir(dir);

    if (buses_found == 0) {
        report_add(r, COL_WARN, "No /dev/i2c-* nodes found.");
    }
    report_add(r, COL_MUTED, "Tip: Grove I2C mode uses i2c-1.");
}

static void probe_spi(ReportBuf *r) {
    report_clear(r);
    report_add(r, COL_ACCENT, "SPI Devices & Probe [Enter=Re-probe]");

    DIR *dir = opendir("/dev");
    if (!dir) {
        report_add(r, COL_ERR, "Cannot open /dev");
        return;
    }

    int found = 0;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strncmp(ent->d_name, "spidev", 6) != 0) continue;
        found++;
        char devpath[300];
        snprintf(devpath, sizeof(devpath), "/dev/%s", ent->d_name);
        int fd = open(devpath, O_RDWR);
        if (fd < 0) {
            report_add(r, COL_WARN, "%s: open err (%s)", ent->d_name, strerror(errno));
            continue;
        }
        uint8_t mode = 0, bits = 8;
        uint32_t speed = 1000000;
        ioctl(fd, SPI_IOC_RD_MODE, &mode);
        ioctl(fd, SPI_IOC_RD_BITS_PER_WORD, &bits);
        ioctl(fd, SPI_IOC_RD_MAX_SPEED_HZ, &speed);

        uint8_t tx[4] = {0x9F, 0x00, 0x00, 0x00};
        uint8_t rx[4] = {0};
        struct spi_ioc_transfer xfer = {
            .tx_buf = (uintptr_t)tx,
            .rx_buf = (uintptr_t)rx,
            .len = sizeof(tx),
            .speed_hz = 1000000,
            .bits_per_word = 8,
        };
        int ret = ioctl(fd, SPI_IOC_MESSAGE(1), &xfer);
        close(fd);

        if (ret < 0) {
            report_add(r, COL_WARN, "%s: xfer err (%s)", ent->d_name, strerror(errno));
        } else {
            report_add(r, COL_OK, "%s M%u RX:%02X %02X %02X %02X",
                       ent->d_name, mode, rx[0], rx[1], rx[2], rx[3]);
        }
    }
    closedir(dir);

    if (found == 0) {
        report_add(r, COL_WARN, "No /dev/spidev* nodes found.");
    }
    report_add(r, COL_MUTED, "Tip: Short MOSI-MISO for loopback check.");
}

static void probe_uart(ReportBuf *r) {
    report_clear(r);
    report_add(r, COL_ACCENT, "UART Ports & /dev/ttyS0 RX [Enter=Sniff]");

    static const char *CANDS[] = {
        "/dev/ttyS0", "/dev/ttyAMA0", "/dev/ttyUSB0", "/dev/ttyACM0", NULL
    };
    int present = 0;
    for (int i = 0; CANDS[i]; ++i) {
        if (access(CANDS[i], F_OK) == 0) {
            present++;
            bool rw = (access(CANDS[i], R_OK | W_OK) == 0);
            report_add(r, rw ? COL_OK : COL_WARN, "%s: %s",
                       CANDS[i], rw ? "RW OK" : "exists (no RW perm)");
        }
    }
    if (present == 0) {
        report_add(r, COL_WARN, "No common UART nodes detected.");
        return;
    }

    int fd = open("/dev/ttyS0", O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        report_add(r, COL_MUTED, "ttyS0 sniff skipped: %s", strerror(errno));
        return;
    }
    struct termios tio;
    if (tcgetattr(fd, &tio) == 0) {
        cfmakeraw(&tio);
        cfsetispeed(&tio, B115200);
        cfsetospeed(&tio, B115200);
        tcsetattr(fd, TCSANOW, &tio);
    }

    uint8_t buf[64] = {0};
    int total = 0;
    struct pollfd pfd = {.fd = fd, .events = POLLIN};
    if (poll(&pfd, 1, 300) > 0 && (pfd.revents & POLLIN)) {
        ssize_t n = read(fd, buf, sizeof(buf) - 1);
        if (n > 0) total = (int)n;
    }
    close(fd);

    if (total == 0) {
        report_add(r, COL_MUTED, "ttyS0 @115200 (300ms): 0 bytes RX");
    } else {
        char preview[36] = {0};
        int lim = total < 32 ? total : 32;
        for (int i = 0; i < lim; ++i) {
            preview[i] = (buf[i] >= 32 && buf[i] <= 126) ? (char)buf[i] : '.';
        }
        report_add(r, COL_OK, "ttyS0 RX %dB: %s", total, preview);
    }
}

static void probe_power_sys(ReportBuf *r, const FbDisplay *fb) {
    report_clear(r);
    report_add(r, COL_ACCENT, "Power / Sysfs / Display [Enter=Refresh]");
    report_add(r, COL_TEXT, "FB: %s (%dx%d %dbpp)", fb->dev_path, fb->width, fb->height, fb->bpp);

    char val[64];
    if (read_small_file("/sys/class/leds/ext_5v_out/brightness", val, sizeof(val))) {
        report_add(r, strcmp(val, "0") != 0 ? COL_OK : COL_WARN, "Cap ext_5v_out: %s", val);
    } else {
        report_add(r, COL_MUTED, "Cap ext_5v_out: N/A");
    }

    if (read_small_file("/sys/class/power_supply/bq27220-0/capacity", val, sizeof(val)) ||
        read_small_file("/sys/class/power_supply/BAT0/capacity", val, sizeof(val))) {
        report_add(r, COL_OK, "Battery SOC: %s%%", val);
    } else {
        report_add(r, COL_MUTED, "Battery SOC: N/A");
    }

    /* Inspect /proc/fb summary */
    FILE *fp = fopen("/proc/fb", "r");
    if (fp) {
        char line[64];
        while (fgets(line, sizeof(line), fp)) {
            size_t len = strlen(line);
            while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
            report_add(r, COL_MUTED, "/proc/fb: %s", line);
        }
        fclose(fp);
    }
}

/* -------------------------------------------------------------------------
 * UI Rendering (320x170)
 * ------------------------------------------------------------------------- */
static void render_ui(FbDisplay *fb, int active_tab, const ReportBuf *rep) {
    gfx_fill_rect(fb, 0, 0, SCREEN_W, SCREEN_H, COL_BG);

    /* Top header */
    gfx_fill_rect(fb, 0, 0, SCREEN_W, 20, COL_HEADER);
    gfx_draw_text(fb, 6, 6, "CP0 EXT TEST HARNESS", COL_ACCENT, 1);
    const char *tab_names[4] = {"[I2C]", "[SPI]", "[UART]", "[PWR]"};
    gfx_draw_text(fb, SCREEN_W - 46, 6, tab_names[active_tab], COL_OK, 1);

    /* Main report panel */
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

    /* Bottom nav bar aligned to physical keys 4..8 (CP0_keys.md) */
    gfx_fill_rect(fb, 0, 142, SCREEN_W, 28, COL_HEADER);
    const char *labels[5] = {"4:I2C", "5:SPI", "6:UART", "7:PWR", "8:EXIT"};
    for (int i = 0; i < 5; ++i) {
        bool sel = (i == active_tab);
        uint16_t fg = sel ? COL_ACCENT : (i == 4 ? COL_WARN : COL_TEXT);
        if (sel) {
            gfx_fill_rect(fb, NAV_CENTER_X[i] - 24, 145, 48, 16, COL_PANEL);
            gfx_draw_rect(fb, NAV_CENTER_X[i] - 24, 145, 48, 16, COL_ACCENT);
        }
        gfx_draw_text_centered(fb, NAV_CENTER_X[i], 150, labels[i], fg, 1);
        /* Vertical pointer line down toward physical key */
        gfx_fill_rect(fb, NAV_CENTER_X[i], 163, 2, 6, sel ? COL_ACCENT : COL_MUTED);
    }

    fb_flush(fb);
}

static void run_tab_probe(int tab, ReportBuf *rep, const FbDisplay *fb) {
    switch (tab) {
        case 0: probe_i2c(rep); break;
        case 1: probe_spi(rep); break;
        case 2: probe_uart(rep); break;
        case 3: probe_power_sys(rep, fb); break;
        default: break;
    }
}

int main(void) {
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    FbDisplay fb;
    if (!fb_open(&fb)) {
        return 1;
    }

    int kbd_fd = open_keyboard_fd();
    int active_tab = 0;
    ReportBuf rep;
    run_tab_probe(active_tab, &rep, &fb);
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
            if (ev.type != EV_KEY || ev.value == 0) continue; /* press or repeat */
            bool need_probe = false;
            bool need_redraw = false;

            switch (ev.code) {
                case KEY_ESC:
                case KEY_8:
                    g_quit = 1;
                    break;
                case KEY_4:
                    active_tab = 0; need_probe = true;
                    break;
                case KEY_5:
                    active_tab = 1; need_probe = true;
                    break;
                case KEY_6:
                    active_tab = 2; need_probe = true;
                    break;
                case KEY_7:
                    active_tab = 3; need_probe = true;
                    break;
                case KEY_LEFT:
                case KEY_Z:
                    active_tab = (active_tab + 3) % 4; need_probe = true;
                    break;
                case KEY_RIGHT:
                case KEY_C:
                    active_tab = (active_tab + 1) % 4; need_probe = true;
                    break;
                case KEY_UP:
                case KEY_F:
                    if (rep.scroll > 0) { rep.scroll--; need_redraw = true; }
                    break;
                case KEY_DOWN:
                case KEY_X:
                    if (rep.scroll + 9 < rep.count) { rep.scroll++; need_redraw = true; }
                    break;
                case KEY_ENTER:
                case KEY_SPACE:
                    need_probe = true;
                    break;
                default:
                    break;
            }

            if (g_quit) break;
            if (need_probe) {
                run_tab_probe(active_tab, &rep, &fb);
                render_ui(&fb, active_tab, &rep);
            } else if (need_redraw) {
                render_ui(&fb, active_tab, &rep);
            }
        }
    }

    /* Clear screen nicely on exit */
    gfx_fill_rect(&fb, 0, 0, SCREEN_W, SCREEN_H, 0);
    fb_flush(&fb);
    if (kbd_fd >= 0) close(kbd_fd);
    fb_close(&fb);
    return 0;
}
