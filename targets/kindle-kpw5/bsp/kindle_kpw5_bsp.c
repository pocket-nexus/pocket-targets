/* SPDX-License-Identifier: MIT */
/* Amazon Kindle Paperwhite 5 (11th Gen, MT8110 Bellatrix/Malbec) Linux BSP.
 *
 * Direct hardware interface over Linux fbdev (`hwtcon_v2`), evdev (`pt_mt` and
 * `bd71828-pwrkey`), sysfs (`bd71827_bat`, `fp9966-bl0/1`, `eink_hall`), and
 * `lipc` properties for factory-calibrated frontlight mixing. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "kindle_kpw5_bsp.h"

/* ---- MTK hwtcon_v2 / mxcfb ioctl ABI (Kindle 5.16.x, Linux 4.9.77-lab126) ---- */

#define KPW5_UPDATE_MODE_PARTIAL 0u
#define KPW5_UPDATE_MODE_FULL 1u
#define KPW5_TEMP_USE_AMBIENT 4096
#define KPW5_MTK_EPDC_FLAG_ENABLE_SWIPE 65536u

#define KPW5_MXCFB_SEND_UPDATE_MTK 1080051246u
#define KPW5_MXCFB_WAIT_FOR_UPDATE_COMPLETE 3221767727u
#define KPW5_MXCFB_WAIT_FOR_UPDATE_SUBMISSION 1074021943u
#define KPW5_MXCFB_WAIT_FOR_ANY_UPDATE_COMPLETE_MTK 3221505591u
#define KPW5_ANY_UPDATE_MARKERS 64u
#define KPW5_MXCFB_GET_PANEL_INFO_MTK 2154841904u

struct kpw5_mxcfb_rect {
  uint32_t top;
  uint32_t left;
  uint32_t width;
  uint32_t height;
};

struct kpw5_mxcfb_alt_buffer_data {
  uint32_t phys_addr;
  uint32_t width;
  uint32_t height;
  struct kpw5_mxcfb_rect alt_update_region;
};

struct kpw5_mxcfb_swipe_data {
  uint32_t direction;
  uint32_t steps;
};

struct kpw5_mxcfb_update_data_mtk {
  struct kpw5_mxcfb_rect update_region;
  uint32_t waveform_mode;
  uint32_t update_mode;
  uint32_t update_marker;
  int32_t temp;
  uint32_t flags;
  int32_t dither_mode;
  int32_t quant_bit;
  struct kpw5_mxcfb_alt_buffer_data alt_buffer_data;
  struct kpw5_mxcfb_swipe_data swipe_data;
  uint32_t hist_bw_waveform_mode;
  uint32_t hist_gray_waveform_mode;
  uint32_t ts_pxp;
  uint32_t ts_epdc;
};

struct kpw5_mxcfb_update_marker_data {
  uint32_t update_marker;
  uint32_t collision_test;
};

struct kpw5_mxcfb_panel_info {
  char wf_file_name[100];
  int32_t vcom_value;
  int32_t temp;
  int32_t temp_zone;
};

_Static_assert(sizeof(struct kpw5_mxcfb_update_data_mtk) == 96u,
               "mxcfb_update_data_mtk size must be 96 bytes");

#define MAX_MT_SLOTS 32u

typedef struct {
  int32_t tracking_id;
  int32_t x;
  int32_t y;
  int32_t pressure;
  int32_t major;
} mt_slot_state;

struct kindle_kpw5_bsp {
  int fb_fd;
  uint8_t *fb_map;
  size_t fb_map_len;
  uint32_t width;
  uint32_t height;
  uint32_t stride;
  uint32_t xoffset;
  uint32_t yoffset;
  uint32_t marker_seq;

  int touch_fd;
  bool touch_grabbed;
  int32_t touch_max_x;
  int32_t touch_max_y;
  int32_t cur_slot;
  mt_slot_state slots[MAX_MT_SLOTS];
  bool slots_dropped;

  int pwr_fd;
  bool pwr_down;
  bool pwr_clicked;
};

static int open_evdev_by_name(const char *wanted, bool grab) {
  for (int i = 0; i < 12; ++i) {
    char path[64];
    snprintf(path, sizeof(path), "/dev/input/event%d", i);
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
      continue;
    }
    char name[128];
    memset(name, 0, sizeof(name));
    if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1u), name) >= 0 && strstr(name, wanted) != NULL) {
      if (grab) {
        (void)ioctl(fd, EVIOCGRAB, (void *)(uintptr_t)1u);
      }
      return fd;
    }
    close(fd);
  }
  return -1;
}

kindle_kpw5_bsp *kindle_kpw5_bsp_open(void) {
  kindle_kpw5_bsp *bsp = (kindle_kpw5_bsp *)calloc(1u, sizeof(*bsp));
  if (bsp == NULL) {
    return NULL;
  }
  bsp->fb_fd = -1;
  bsp->touch_fd = -1;
  bsp->pwr_fd = -1;
  for (size_t i = 0u; i < MAX_MT_SLOTS; ++i) {
    bsp->slots[i].tracking_id = -1;
  }

  bsp->fb_fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
  if (bsp->fb_fd < 0) {
    perror("kindle_kpw5_bsp: open(/dev/fb0)");
    free(bsp);
    return NULL;
  }

  struct fb_fix_screeninfo fi;
  struct fb_var_screeninfo vi;
  memset(&fi, 0, sizeof(fi));
  memset(&vi, 0, sizeof(vi));
  if (ioctl(bsp->fb_fd, FBIOGET_FSCREENINFO, &fi) < 0 ||
      ioctl(bsp->fb_fd, FBIOGET_VSCREENINFO, &vi) < 0) {
    perror("kindle_kpw5_bsp: FBIOGET_*SCREENINFO");
    kindle_kpw5_bsp_close(bsp);
    return NULL;
  }

  bsp->width = vi.xres;
  bsp->height = vi.yres;
  bsp->stride = fi.line_length;
  bsp->xoffset = vi.xoffset;
  bsp->yoffset = vi.yoffset;
  bsp->fb_map_len = fi.smem_len;

  void *mapped = mmap(NULL, bsp->fb_map_len, PROT_READ | PROT_WRITE, MAP_SHARED, bsp->fb_fd, 0);
  if (mapped == MAP_FAILED) {
    perror("kindle_kpw5_bsp: mmap(/dev/fb0)");
    kindle_kpw5_bsp_close(bsp);
    return NULL;
  }
  bsp->fb_map = (uint8_t *)mapped;

  /* Open touchscreen (`pt_mt`) and grab exclusively so Kindle UI doesn't see touches. */
  bsp->touch_fd = open_evdev_by_name("pt_mt", true);
  if (bsp->touch_fd >= 0) {
    bsp->touch_grabbed = true;
    struct input_absinfo ai;
    memset(&ai, 0, sizeof(ai));
    if (ioctl(bsp->touch_fd, EVIOCGABS(ABS_MT_POSITION_X), &ai) == 0 && ai.maximum > 0) {
      bsp->touch_max_x = ai.maximum;
    } else {
      bsp->touch_max_x = (int32_t)bsp->width - 1;
    }
    memset(&ai, 0, sizeof(ai));
    if (ioctl(bsp->touch_fd, EVIOCGABS(ABS_MT_POSITION_Y), &ai) == 0 && ai.maximum > 0) {
      bsp->touch_max_y = ai.maximum;
    } else {
      bsp->touch_max_y = (int32_t)bsp->height - 1;
    }
  }

  /* The driver reports every process's markers; start where no other run did. */
  bsp->marker_seq = 0x40000000u | (((uint32_t)getpid() & 0x3FFFu) << 16);

  /* Open power button (`bd71828-pwrkey`) without grabbing so kernel sleep still works if needed. */
  bsp->pwr_fd = open_evdev_by_name("pwrkey", false);

  return bsp;
}

void kindle_kpw5_bsp_close(kindle_kpw5_bsp *bsp) {
  if (bsp == NULL) {
    return;
  }
  if (bsp->touch_fd >= 0) {
    if (bsp->touch_grabbed) {
      (void)ioctl(bsp->touch_fd, EVIOCGRAB, (void *)(uintptr_t)0u);
    }
    close(bsp->touch_fd);
  }
  if (bsp->pwr_fd >= 0) {
    close(bsp->pwr_fd);
  }
  if (bsp->fb_map != NULL && bsp->fb_map_len > 0u) {
    munmap(bsp->fb_map, bsp->fb_map_len);
  }
  if (bsp->fb_fd >= 0) {
    close(bsp->fb_fd);
  }
  free(bsp);
}

uint32_t kindle_kpw5_fb_width(const kindle_kpw5_bsp *bsp) { return bsp != NULL ? bsp->width : 0u; }
uint32_t kindle_kpw5_fb_height(const kindle_kpw5_bsp *bsp) {
  return bsp != NULL ? bsp->height : 0u;
}
uint32_t kindle_kpw5_fb_stride(const kindle_kpw5_bsp *bsp) {
  return bsp != NULL ? bsp->stride : 0u;
}

int32_t kindle_kpw5_fb_blit_y8(kindle_kpw5_bsp *bsp, uint32_t x, uint32_t y, uint32_t w,
                               uint32_t h, const uint8_t *src, size_t src_stride) {
  if (bsp == NULL || bsp->fb_map == NULL || src == NULL) {
    return -1;
  }
  if (x >= bsp->width || y >= bsp->height || w == 0u || h == 0u) {
    return 0;
  }
  if (x + w > bsp->width) {
    w = bsp->width - x;
  }
  if (y + h > bsp->height) {
    h = bsp->height - y;
  }
  for (uint32_t row = 0u; row < h; ++row) {
    size_t dst_off = (size_t)(bsp->yoffset + y + row) * bsp->stride + (size_t)(bsp->xoffset + x);
    if (dst_off + w > bsp->fb_map_len) {
      break;
    }
    memcpy(bsp->fb_map + dst_off, src + (size_t)row * src_stride, w);
  }
  return 0;
}

int32_t kindle_kpw5_fb_refresh(kindle_kpw5_bsp *bsp, uint32_t x, uint32_t y, uint32_t w,
                               uint32_t h, kindle_kpw5_waveform waveform, bool full,
                               kindle_kpw5_swipe swipe, uint32_t *out_marker) {
  if (bsp == NULL || bsp->fb_fd < 0) {
    return -1;
  }
  if (x >= bsp->width || y >= bsp->height || w <= 1u || h <= 1u) {
    return 0;
  }
  if (x + w > bsp->width) {
    w = bsp->width - x;
  }
  if (y + h > bsp->height) {
    h = bsp->height - y;
  }
  if (w <= 1u || h <= 1u) {
    return 0;
  }

  ++bsp->marker_seq;
  if (bsp->marker_seq == 0u) {
    bsp->marker_seq = 1u;
  }

  struct kpw5_mxcfb_update_data_mtk upd;
  memset(&upd, 0, sizeof(upd));
  upd.update_region.left = x;
  upd.update_region.top = y;
  upd.update_region.width = w;
  upd.update_region.height = h;
  upd.waveform_mode = (uint32_t)waveform;
  upd.update_mode = full ? KPW5_UPDATE_MODE_FULL : KPW5_UPDATE_MODE_PARTIAL;
  upd.update_marker = bsp->marker_seq;
  upd.temp = KPW5_TEMP_USE_AMBIENT;

  if (waveform == KPW5_WF_GLR16 || waveform == KPW5_WF_GLD16) {
    upd.hist_bw_waveform_mode = (uint32_t)waveform;
    upd.hist_gray_waveform_mode = (uint32_t)waveform;
  } else {
    upd.hist_bw_waveform_mode = KPW5_WF_DU;
    upd.hist_gray_waveform_mode = KPW5_WF_GC16;
  }

  upd.swipe_data.steps = 12u;
  if (swipe != KPW5_SWIPE_NONE && w >= 16u && h >= 16u) {
    upd.swipe_data.direction = (uint32_t)swipe;
    upd.flags |= KPW5_MTK_EPDC_FLAG_ENABLE_SWIPE;
  }

  int rc = ioctl(bsp->fb_fd, KPW5_MXCFB_SEND_UPDATE_MTK, &upd);
  if (rc < 0) {
    return -errno;
  }
  if (out_marker != NULL) {
    *out_marker = upd.update_marker;
  }
  return 0;
}

int32_t kindle_kpw5_fb_wait_submission(kindle_kpw5_bsp *bsp, uint32_t marker) {
  if (bsp == NULL || bsp->fb_fd < 0 || marker == 0u) {
    return 0;
  }
  uint32_t m = marker;
  return ioctl(bsp->fb_fd, KPW5_MXCFB_WAIT_FOR_UPDATE_SUBMISSION, &m) == 0 ? 0 : -errno;
}

int32_t kindle_kpw5_fb_wait_complete(kindle_kpw5_bsp *bsp, uint32_t marker) {
  if (bsp == NULL || bsp->fb_fd < 0 || marker == 0u) {
    return 0;
  }
  struct kpw5_mxcfb_update_marker_data md;
  md.update_marker = marker;
  md.collision_test = 0u;
  return ioctl(bsp->fb_fd, KPW5_MXCFB_WAIT_FOR_UPDATE_COMPLETE, &md) == 0 ? 0 : -errno;
}

int32_t kindle_kpw5_fb_wait_any(kindle_kpw5_bsp *bsp, uint32_t *out_markers, uint32_t capacity) {
  if (bsp == NULL || bsp->fb_fd < 0 || out_markers == NULL) {
    return -EINVAL;
  }
  /* The driver always writes a full array. */
  uint32_t markers[KPW5_ANY_UPDATE_MARKERS];
  memset(markers, 0, sizeof(markers));
  const int bytes = ioctl(bsp->fb_fd, KPW5_MXCFB_WAIT_FOR_ANY_UPDATE_COMPLETE_MTK, markers);
  if (bytes < 0) {
    return -errno;
  }
  uint32_t count = (uint32_t)bytes / (uint32_t)sizeof(markers[0]);
  if (count > KPW5_ANY_UPDATE_MARKERS) {
    count = KPW5_ANY_UPDATE_MARKERS;
  }
  if (count > capacity) {
    count = capacity;
  }
  memcpy(out_markers, markers, (size_t)count * sizeof(markers[0]));
  return (int32_t)count;
}

int32_t kindle_kpw5_panel_info_get(kindle_kpw5_bsp *bsp, kindle_kpw5_panel_info *out) {
  if (bsp == NULL || bsp->fb_fd < 0 || out == NULL) {
    return -1;
  }
  struct kpw5_mxcfb_panel_info pi;
  memset(&pi, 0, sizeof(pi));
  if (ioctl(bsp->fb_fd, KPW5_MXCFB_GET_PANEL_INFO_MTK, &pi) < 0) {
    return -errno;
  }
  memcpy(out->waveform_file, pi.wf_file_name, sizeof(out->waveform_file));
  out->waveform_file[sizeof(out->waveform_file) - 1u] = '\0';
  out->vcom_mv = pi.vcom_value;
  out->temp_c = pi.temp;
  out->temp_zone = pi.temp_zone;
  return 0;
}

static void drain_touch(kindle_kpw5_bsp *bsp) {
  if (bsp->touch_fd < 0) {
    return;
  }
  struct input_event evs[64];
  for (int iter = 0; iter < 8; ++iter) {
    ssize_t n = read(bsp->touch_fd, evs, sizeof(evs));
    if (n <= 0) {
      break;
    }
    size_t count = (size_t)n / sizeof(struct input_event);
    for (size_t i = 0u; i < count; ++i) {
      const struct input_event *ev = &evs[i];
      if (ev->type == EV_SYN && ev->code == SYN_DROPPED) {
        for (size_t s = 0u; s < MAX_MT_SLOTS; ++s) {
          bsp->slots[s].tracking_id = -1;
        }
        bsp->slots_dropped = true;
        continue;
      }
      if (ev->type != EV_ABS) {
        continue;
      }
      if (ev->code == ABS_MT_SLOT) {
        if (ev->value >= 0 && ev->value < (int32_t)MAX_MT_SLOTS) {
          bsp->cur_slot = ev->value;
        }
      } else if (bsp->cur_slot >= 0 && bsp->cur_slot < (int32_t)MAX_MT_SLOTS) {
        mt_slot_state *st = &bsp->slots[bsp->cur_slot];
        switch (ev->code) {
        case ABS_MT_TRACKING_ID:
          st->tracking_id = ev->value;
          if (ev->value < 0) {
            st->pressure = 0;
            st->major = 0;
          }
          break;
        case ABS_MT_POSITION_X:
          st->x = ev->value;
          break;
        case ABS_MT_POSITION_Y:
          st->y = ev->value;
          break;
        case ABS_MT_PRESSURE:
          st->pressure = ev->value;
          break;
        case ABS_MT_TOUCH_MAJOR:
          st->major = ev->value;
          break;
        default:
          break;
        }
      }
    }
  }
}

static void drain_power_key(kindle_kpw5_bsp *bsp) {
  if (bsp->pwr_fd < 0) {
    return;
  }
  struct input_event evs[16];
  ssize_t n = read(bsp->pwr_fd, evs, sizeof(evs));
  if (n <= 0) {
    return;
  }
  size_t count = (size_t)n / sizeof(struct input_event);
  for (size_t i = 0u; i < count; ++i) {
    if (evs[i].type == EV_KEY && evs[i].code == KEY_POWER) {
      bool down = evs[i].value != 0;
      if (bsp->pwr_down && !down) {
        bsp->pwr_clicked = true;
      }
      bsp->pwr_down = down;
    }
  }
}

void kindle_kpw5_input_poll(kindle_kpw5_bsp *bsp, kindle_kpw5_input_state *out) {
  if (out == NULL) {
    return;
  }
  memset(out, 0, sizeof(*out));
  if (bsp == NULL) {
    return;
  }
  drain_touch(bsp);
  drain_power_key(bsp);

  out->dropped = bsp->slots_dropped;
  bsp->slots_dropped = false;
  out->power_key_down = bsp->pwr_down;
  out->power_key_clicked = bsp->pwr_clicked;
  bsp->pwr_clicked = false;

  uint32_t n = 0u;
  for (size_t i = 0u; i < MAX_MT_SLOTS && n < KINDLE_KPW5_MAX_CONTACTS; ++i) {
    const mt_slot_state *st = &bsp->slots[i];
    if (st->tracking_id < 0) {
      continue;
    }
    int32_t px = st->x;
    int32_t py = st->y;
    if (bsp->touch_max_x > 0 && (uint32_t)(bsp->touch_max_x + 1) != bsp->width) {
      px = (int32_t)(((int64_t)px * (int64_t)(bsp->width - 1u)) / bsp->touch_max_x);
    }
    if (bsp->touch_max_y > 0 && (uint32_t)(bsp->touch_max_y + 1) != bsp->height) {
      py = (int32_t)(((int64_t)py * (int64_t)(bsp->height - 1u)) / bsp->touch_max_y);
    }
    if (px < 0) {
      px = 0;
    } else if ((uint32_t)px >= bsp->width) {
      px = (int32_t)bsp->width - 1;
    }
    if (py < 0) {
      py = 0;
    } else if ((uint32_t)py >= bsp->height) {
      py = (int32_t)bsp->height - 1;
    }
    out->points[n].id = (uint32_t)i;
    out->points[n].x = px;
    out->points[n].y = py;
    out->points[n].pressure = st->pressure;
    out->points[n].major = st->major;
    ++n;
  }
  out->count = n;
}

static bool read_sysfs_str(const char *path, char *buf, size_t cap) {
  FILE *fp = fopen(path, "r");
  if (fp == NULL) {
    return false;
  }
  size_t n = fread(buf, 1u, cap - 1u, fp);
  fclose(fp);
  buf[n] = '\0';
  while (n > 0u && (buf[n - 1u] == '\n' || buf[n - 1u] == '\r' || buf[n - 1u] == ' ')) {
    buf[--n] = '\0';
  }
  return n > 0u;
}

static bool read_sysfs_int(const char *path, int32_t *out) {
  char buf[64];
  if (!read_sysfs_str(path, buf, sizeof(buf))) {
    return false;
  }
  char *end = NULL;
  long v = strtol(buf, &end, 10);
  if (end == buf) {
    return false;
  }
  *out = (int32_t)v;
  return true;
}

static bool write_sysfs_int(const char *path, int32_t value) {
  FILE *fp = fopen(path, "w");
  if (fp == NULL) {
    return false;
  }
  int rc = fprintf(fp, "%d\n", (int)value);
  fclose(fp);
  return rc > 0;
}

static bool run_lipc_get_int(const char *prop, int32_t *out) {
  int pipefd[2];
  if (pipe(pipefd) != 0) {
    return false;
  }
  pid_t pid = fork();
  if (pid < 0) {
    close(pipefd[0]);
    close(pipefd[1]);
    return false;
  }
  if (pid == 0) {
    close(pipefd[0]);
    dup2(pipefd[1], STDOUT_FILENO);
    close(pipefd[1]);
    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) {
      dup2(devnull, STDERR_FILENO);
      close(devnull);
    }
    execl("/usr/bin/lipc-get-prop", "lipc-get-prop", "com.lab126.powerd", prop, (char *)NULL);
    _exit(127);
  }
  close(pipefd[1]);
  char buf[64];
  ssize_t n = read(pipefd[0], buf, sizeof(buf) - 1u);
  close(pipefd[0]);
  int status = 0;
  (void)waitpid(pid, &status, 0);
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 || n <= 0) {
    return false;
  }
  buf[n] = '\0';
  char *end = NULL;
  long v = strtol(buf, &end, 10);
  if (end == buf) {
    return false;
  }
  *out = (int32_t)v;
  return true;
}

static bool run_lipc_set_int(const char *prop, int32_t value) {
  char num[24];
  snprintf(num, sizeof(num), "%d", (int)value);
  pid_t pid = fork();
  if (pid < 0) {
    return false;
  }
  if (pid == 0) {
    int devnull = open("/dev/null", O_RDWR);
    if (devnull >= 0) {
      dup2(devnull, STDOUT_FILENO);
      dup2(devnull, STDERR_FILENO);
      close(devnull);
    }
    execl("/usr/bin/lipc-set-prop", "lipc-set-prop", "com.lab126.powerd", prop, num, (char *)NULL);
    _exit(127);
  }
  int status = 0;
  (void)waitpid(pid, &status, 0);
  return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

int32_t kindle_kpw5_frontlight_get(int32_t *out_intensity, int32_t *out_warmth) {
  int32_t fl = 0;
  int32_t amber = 0;
  bool ok_fl = run_lipc_get_int("flIntensity", &fl);
  bool ok_amber = run_lipc_get_int("currentAmberLevel", &amber);
  if (!ok_fl) {
    int32_t raw0 = 0;
    if (read_sysfs_int("/sys/class/backlight/fp9966-bl0/brightness", &raw0)) {
      fl = (raw0 * 24) / 2047;
      ok_fl = true;
    }
  }
  if (!ok_amber) {
    int32_t raw1 = 0;
    if (read_sysfs_int("/sys/class/backlight/fp9966-bl1/brightness", &raw1)) {
      amber = (raw1 * 24) / 2047;
      ok_amber = true;
    }
  }
  if (out_intensity != NULL) {
    *out_intensity = fl;
  }
  if (out_warmth != NULL) {
    *out_warmth = amber;
  }
  return (ok_fl || ok_amber) ? 0 : -1;
}

int32_t kindle_kpw5_frontlight_set_intensity(int32_t intensity) {
  if (intensity < 0) {
    intensity = 0;
  } else if (intensity > 24) {
    intensity = 24;
  }
  if (run_lipc_set_int("flIntensity", intensity)) {
    if (intensity == 0) {
      (void)write_sysfs_int("/sys/class/backlight/fp9966-bl0/brightness", 0);
      (void)write_sysfs_int("/sys/class/backlight/fp9966-bl1/brightness", 0);
    }
    return 0;
  }
  int32_t raw = (intensity * 2047) / 24;
  return write_sysfs_int("/sys/class/backlight/fp9966-bl0/brightness", raw) ? 0 : -1;
}

int32_t kindle_kpw5_frontlight_set_warmth(int32_t warmth) {
  if (warmth < 0) {
    warmth = 0;
  } else if (warmth > 24) {
    warmth = 24;
  }
  if (run_lipc_set_int("currentAmberLevel", warmth)) {
    return 0;
  }
  int32_t raw = (warmth * 2047) / 24;
  return write_sysfs_int("/sys/class/backlight/fp9966-bl1/brightness", raw) ? 0 : -1;
}

int32_t kindle_kpw5_power_get(kindle_kpw5_power_info *out) {
  if (out == NULL) {
    return -1;
  }
  memset(out, 0, sizeof(*out));
  int32_t v = 0;
  if (read_sysfs_int("/sys/class/power_supply/bd71827_bat/capacity", &v)) {
    out->capacity_pct = v;
  }
  char status[32];
  if (read_sysfs_str("/sys/class/power_supply/bd71827_bat/status", status, sizeof(status))) {
    out->charging = (strcmp(status, "Charging") == 0 || strcmp(status, "Full") == 0);
  }
  if (read_sysfs_int("/sys/class/power_supply/bd71827_bat/voltage_now", &v)) {
    out->voltage_mv = v / 1000;
  }
  if (read_sysfs_int("/sys/class/power_supply/bd71827_bat/current_now", &v)) {
    out->current_ma = v / 1000;
  }
  if (read_sysfs_int("/sys/class/power_supply/bd71827_bat/temp", &v)) {
    out->temp_c = v;
  }
  if (read_sysfs_int("/sys/class/power_supply/bd71827_bat/battery_cycle", &v)) {
    out->cycles = v;
  }
  if (read_sysfs_int("/sys/devices/platform/eink_hall/hall_hw_state", &v)) {
    out->lid_closed = (v != 0);
  }
  return 0;
}
