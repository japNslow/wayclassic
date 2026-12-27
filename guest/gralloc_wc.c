#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

typedef struct {
    char magic[4];
    uint32_t version, width, height, stride, format, frame_seq, flags;
} wc_fb_header_t;

typedef struct {
    uint32_t tag;
    uint16_t module_api_version;
    uint16_t hal_api_version;
    const char *id;
    const char *name;
    const char *author;
    void *methods;
    void *dso;
    uint32_t reserved[32 - 7];
} wc_hw_module_t;

int wc_gralloc_post_frame(const void *rgba_pixels, size_t len) {
    const char *fb_path = getenv("WAYCLASSIC_FB");
    if (!fb_path || !rgba_pixels) return -1;
    int fd = open(fb_path, O_RDWR);
    if (fd < 0) return -1;
    size_t map_len = sizeof(wc_fb_header_t) + len;
    uint8_t *map = mmap(NULL, map_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) { close(fd); return -1; }
    wc_fb_header_t *hdr = (wc_fb_header_t *)map;
    memcpy(map + sizeof(wc_fb_header_t), rgba_pixels, len);
    hdr->frame_seq++;
    munmap(map, map_len);
    close(fd);
    return 0;
}

__attribute__((visibility("default")))
wc_hw_module_t HAL_MODULE_INFO_SYM = {
    .tag = 0x48574D54, /* HWMT */
    .module_api_version = 1,
    .hal_api_version = 0,
    .id = "gralloc",
    .name = "wayclassic shared-fb gralloc HAL",
    .author = "wayclassic",
};
