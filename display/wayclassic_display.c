#include <SDL2/SDL.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    char magic[4];
    uint32_t version, width, height, stride, format, frame_seq, flags;
} FbHeader;

static int run_loop(SDL_Window *win, SDL_Renderer *ren, SDL_Texture *tex,
                    const FbHeader *hdr, const uint8_t *pixels);

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: wayclassic-display <fb0-path> [input-sock] [title]\n");
        return 2;
    }
    const char *fb_path = argv[1];
    const char *title = argc >= 4 ? argv[3] : "wayclassic";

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
    SDL_Window *win = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       (int)hdr->width, (int)hdr->height, SDL_WINDOW_RESIZABLE);
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING,
                                         (int)hdr->width, (int)hdr->height);

    int rc = run_loop(win, ren, tex, hdr, map + sizeof(FbHeader));
    SDL_DestroyTexture(tex); SDL_DestroyRenderer(ren); SDL_DestroyWindow(win); SDL_Quit();
    munmap(map, (size_t)st.st_size); close(fd);
    return rc;
}

static int run_loop(SDL_Window *win, SDL_Renderer *ren, SDL_Texture *tex,
                    const FbHeader *hdr, const uint8_t *pixels) {
    (void)win;
    SDL_RendererInfo info;
    if (SDL_GetRendererInfo(ren, &info) == 0) {
        fprintf(stderr, "wayclassic-display: renderer=%s (%ux%u)\n", info.name, hdr->width, hdr->height);
    }
    int running = 1;
    uint32_t last_seq = UINT32_MAX;
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) running = 0;
            else if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_q && (ev.key.keysym.mod & KMOD_CTRL)) {
                running = 0;
            }
        }
        if (hdr->frame_seq != last_seq || last_seq == UINT32_MAX) {
            SDL_UpdateTexture(tex, NULL, pixels, (int)hdr->stride);
            last_seq = hdr->frame_seq;
        }
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_RenderPresent(ren);
        SDL_Delay(16);
    }
    return 0;
}
