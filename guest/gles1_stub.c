#include <stdint.h>
#define GL1_API __attribute__((visibility("default")))
GL1_API uint32_t glGetError(void) { return 0; }
GL1_API void glFinish(void) {}
GL1_API void glFlush(void) {}
GL1_API const uint8_t *glGetString(uint32_t name) {
    if (name == 0x1F00) return (const uint8_t *)"wayclassic";
    if (name == 0x1F01) return (const uint8_t *)"wayclassic-gl";
    if (name == 0x1F02) return (const uint8_t *)"OpenGL ES-CM 1.1";
    return (const uint8_t *)"";
}
