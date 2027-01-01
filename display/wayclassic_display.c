#include <SDL2/SDL.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

typedef struct {
    char magic[4];
    uint32_t version, width, height, stride, format, frame_seq, flags;
} FbHeader;

typedef struct {
    uint32_t kind;
    int32_t x, y;
    uint32_t code;
    int32_t value;
} InputPacket;

static int connect_input(const char *sock_path) {
    if (!sock_path || !sock_path[0]) return -1;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, sock_path, sizeof(sa.sun_path) - 1);
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) { close(fd); return -1; }
    return fd;
}

static void send_input(int fd, uint32_t kind, int32_t x, int32_t y, uint32_t code, int32_t val) {
    if (fd < 0) return;
    InputPacket pkt = { kind, x, y, code, val };
    (void)write(fd, &pkt, sizeof(pkt));
}

static struct sockaddr_un recorder = { .sun_family = AF_UNIX };
static char rec_state[sizeof(recorder.sun_path)];
static char rot_sock_path[sizeof(recorder.sun_path)];
static char rot_state_path[sizeof(recorder.sun_path)];
static char poweroff_path[sizeof(recorder.sun_path)];
static const char *title;

static int open_rot_sock(const char *path) {
    unlink(path);
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    if (fd < 0) return -1;
    struct sockaddr_un sa = { .sun_family = AF_UNIX };
    snprintf(sa.sun_path, sizeof(sa.sun_path), "%s", path);
    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) { close(fd); return -1; }
    chmod(path, 0666);
    return fd;
}

static void map_touch(int mx, int my, int ww, int wh, uint32_t fw, uint32_t fh, int rot, int32_t *gx, int32_t *gy) {
    if (ww <= 0) ww = 1;
    if (wh <= 0) wh = 1;
    if (rot == 90) {
        *gx = (int32_t)((int64_t)my * fw / wh);
        *gy = (int32_t)((int64_t)(ww - 1 - mx) * fh / ww);
    } else if (rot == 270) {
        *gx = (int32_t)((int64_t)(wh - 1 - my) * fw / wh);
        *gy = (int32_t)((int64_t)mx * fh / ww);
    } else if (rot == 180) {
        *gx = (int32_t)((int64_t)(ww - 1 - mx) * fw / ww);
        *gy = (int32_t)((int64_t)(wh - 1 - my) * fh / wh);
    } else {
        *gx = (int32_t)((int64_t)mx * fw / ww);
        *gy = (int32_t)((int64_t)my * fh / wh);
    }
}

static void write_rot_state(int deg) {
    FILE *f = fopen(rot_state_path, "w");
    if (f) { fprintf(f, "%d\n", deg); fclose(f); }
}

static void apply_rotation(SDL_Window *win, int *rot, int next) {
    next = ((next % 360) + 360) % 360;
    if (next == *rot) return;
    int was_land = (*rot == 90 || *rot == 270), is_land = (next == 90 || next == 270);
    *rot = next;
    write_rot_state(next);
    if (was_land != is_land) {
        int ww = 0, wh = 0;
        SDL_GetWindowSize(win, &ww, &wh);
        if (ww > 0 && wh > 0) SDL_SetWindowSize(win, wh, ww);
    }
}

static void toggle_recording(void) {
    int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (fd < 0) return;
    if (sendto(fd, "toggle", 6, MSG_DONTWAIT, (struct sockaddr *)&recorder, sizeof(recorder)) < 0)
        perror("wayclassic-display: recorder unavailable");
    close(fd);
}

static int run_loop(SDL_Window *win, SDL_Renderer *ren, SDL_Texture *tex,
                    const FbHeader *hdr, const uint8_t *pixels, int in_fd);

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: wayclassic-display <fb0-path> [input-sock] [title]\n");
        return 2;
    }
    const char *fb_path = argv[1];
    const char *in_path = argc >= 3 ? argv[2] : "";
    snprintf(recorder.sun_path, sizeof(recorder.sun_path), "%s.rec", fb_path);
    snprintf(rec_state, sizeof(rec_state), "%s.active", fb_path);
    snprintf(rot_sock_path, sizeof(rot_sock_path), "%s.rot", fb_path);
    const char *slash = strrchr(fb_path, '/');
    if (slash) {
        snprintf(rot_state_path, sizeof(rot_state_path), "%.*s/rotation", (int)(slash - fb_path), fb_path);
        snprintf(poweroff_path, sizeof(poweroff_path), "%.*s/poweroff", (int)(slash - fb_path), fb_path);
    } else {
        snprintf(rot_state_path, sizeof(rot_state_path), "rotation");
        snprintf(poweroff_path, sizeof(poweroff_path), "poweroff");
    }
    write_rot_state(0);
    title = argc >= 4 ? argv[3] : "wayclassic";

    int fd = open(fb_path, O_RDONLY);
    if (fd < 0) { perror("open fb0"); return 1; }
    struct stat st;
    if (fstat(fd, &st) < 0 || st.st_size < (off_t)sizeof(FbHeader)) {
        fprintf(stderr, "wayclassic-display: invalid fb0 file\n");
        close(fd); return 1;
    }
    uint8_t *map = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) { perror("mmap fb0"); close(fd); return 1; }

    const FbHeader *hdr = (const FbHeader *)map;
    if (memcmp(hdr->magic, "WCFB", 4) != 0 || hdr->width == 0 || hdr->height == 0) {
        fprintf(stderr, "wayclassic-display: bad WCFB header\n");
        munmap(map, (size_t)st.st_size); close(fd); return 1;
    }

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        munmap(map, (size_t)st.st_size); close(fd); return 1;
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    int win_w = (int)hdr->width, win_h = (int)hdr->height;
    int max_h = 780;
    if (win_h > max_h) { win_w = (int)((int64_t)win_w * max_h / win_h); win_h = max_h; }
    SDL_Window *win = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       win_w, win_h, SDL_WINDOW_RESIZABLE);
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING,
                                         (int)hdr->width, (int)hdr->height);

    int in_fd = connect_input(in_path);
    int rc = run_loop(win, ren, tex, hdr, map + sizeof(FbHeader), in_fd);
    if (in_fd >= 0) close(in_fd);
    SDL_DestroyTexture(tex); SDL_DestroyRenderer(ren); SDL_DestroyWindow(win); SDL_Quit();
    munmap(map, (size_t)st.st_size); close(fd);
    return rc;
}

static uint32_t map_key(SDL_Keycode sym) {
    if (sym == SDLK_ESCAPE) return 158;  /* KEY_BACK */
    if (sym == SDLK_HOME) return 102;    /* KEY_HOME */
    if (sym == SDLK_F10) return 114;  /* KEY_VOLUMEDOWN */
    if (sym == SDLK_F11) return 115;  /* KEY_VOLUMEUP */
    if (sym == SDLK_F12) return 116;     /* KEY_POWER */
    if (sym == SDLK_F2) return 139;      /* KEY_MENU */
    return 0;
}

static int run_loop(SDL_Window *win, SDL_Renderer *ren, SDL_Texture *tex,
                    const FbHeader *hdr, const uint8_t *pixels, int in_fd) {
    SDL_RendererInfo info;
    if (SDL_GetRendererInfo(ren, &info) == 0) {
        fprintf(stderr, "wayclassic-display: renderer=%s (%ux%u, input=%s)\n",
                info.name, hdr->width, hdr->height, in_fd >= 0 ? "connected" : "off");
    }
    int running = 1, pressed = 0, power_down = 0, was_blank = 0, rot = 0;
    int rot_fd = open_rot_sock(rot_sock_path);
    uint32_t last_seq = UINT32_MAX;
    int recording = 0;
    char rec_title[512];
    snprintf(rec_title, sizeof(rec_title), "● REC — %s", title);
    while (running) {
        if (rot_fd >= 0) {
            char rbuf[32];
            ssize_t rn = recv(rot_fd, rbuf, sizeof(rbuf) - 1, MSG_DONTWAIT);
            if (rn > 0) {
                rbuf[rn] = '\0';
                if (!strncmp(rbuf, "quit", 4)) { running = 0; break; }
                else if (!strncmp(rbuf, "next", 4)) apply_rotation(win, &rot, rot == 0 ? 270 : (rot == 270 ? 90 : 0));
                else apply_rotation(win, &rot, atoi(rbuf));
            }
        }
        if (access(poweroff_path, F_OK) == 0) { running = 0; break; }
        int active = access(rec_state, F_OK) == 0;
        if (recording != active) {
            recording = active;
            SDL_SetWindowTitle(win, active ? rec_title : title);
        }
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            int ww = (int)hdr->width, wh = (int)hdr->height;
            SDL_GetWindowSize(win, &ww, &wh);
            if (ev.type == SDL_QUIT) running = 0;
            else if (ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) {
                if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_q && (ev.key.keysym.mod & KMOD_CTRL)) running = 0;
                uint32_t kc = map_key(ev.key.keysym.sym);
                int down = ev.type == SDL_KEYDOWN;
                if (down && !ev.key.repeat && ev.key.keysym.sym == SDLK_F8)
                    apply_rotation(win, &rot, rot == 0 ? 270 : (rot == 270 ? 90 : 0));
                if (down && !ev.key.repeat && ev.key.keysym.sym == SDLK_F9) toggle_recording();
                if (kc == 116) {
                    if (ev.key.repeat || power_down == down) continue;
                    power_down = down;
                }
                if (kc) send_input(in_fd, 2, 0, 0, kc, down);
            } else if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST && power_down) {
                send_input(in_fd, 2, 0, 0, 116, 0);
                power_down = 0;
            } else if (ev.type == SDL_MOUSEBUTTONDOWN || ev.type == SDL_MOUSEBUTTONUP) {
                pressed = (ev.type == SDL_MOUSEBUTTONDOWN);
                int32_t gx, gy;
                map_touch(ev.button.x, ev.button.y, ww, wh, hdr->width, hdr->height, rot, &gx, &gy);
                send_input(in_fd, 1, gx, gy, 330, pressed);
            } else if (ev.type == SDL_MOUSEMOTION && pressed) {
                int32_t gx, gy;
                map_touch(ev.motion.x, ev.motion.y, ww, wh, hdr->width, hdr->height, rot, &gx, &gy);
                send_input(in_fd, 1, gx, gy, 330, 1);
            }
        }
        int blank = __atomic_load_n(&hdr->flags, __ATOMIC_ACQUIRE) & 1u;
        if (!blank && (was_blank || hdr->frame_seq != last_seq || last_seq == UINT32_MAX)) {
            SDL_UpdateTexture(tex, NULL, pixels, (int)hdr->stride);
            last_seq = hdr->frame_seq;
        }
        SDL_RenderClear(ren);
        if (!blank) {
            if (rot == 0) SDL_RenderCopy(ren, tex, NULL, NULL);
            else {
                int ww = 0, wh = 0; SDL_GetWindowSize(win, &ww, &wh);
                int rw = (rot == 90 || rot == 270) ? wh : ww;
                int rh = (rot == 90 || rot == 270) ? ww : wh;
                SDL_Rect dst = { (ww - rw) / 2, (wh - rh) / 2, rw, rh };
                SDL_RenderCopyEx(ren, tex, NULL, &dst, (double)rot, NULL, SDL_FLIP_NONE);
            }
        }
        was_blank = blank;
        SDL_RenderPresent(ren);
        SDL_Delay(16);
    }
    if (rot_fd >= 0) { close(rot_fd); unlink(rot_sock_path); }
    return 0;
}
