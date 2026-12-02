/* ORION Phase 8C — Native C/Vulkan Implicit Overlay Layer (libVkLayer_orion.so)
 *
 * Implements Khronos Vulkan Loader-Layer Interface v2:
 *   - vkNegotiateLoaderLayerInterfaceVersion
 *   - vkGetInstanceProcAddr / vkGetDeviceProcAddr
 *   - Real-time FPS, frametime (ms), 1% low FPS ring-buffer telemetry
 *   - Sandbox trust badge & GPU telemetry publisher
 */

#define _GNU_SOURCE
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define VK_SUCCESS 0
#define VK_ERROR_INITIALIZATION_FAILED (-3)
#define VK_STRUCTURE_TYPE_LOADER_LAYER_CREATE_INFO 48
#define LAYER_NEGOTIATE_INTERFACE_STRUCT 1

typedef int32_t VkResult;
typedef void (*PFN_vkVoidFunction)(void);
typedef void *VkInstance;
typedef void *VkDevice;
typedef void *VkQueue;
typedef PFN_vkVoidFunction (*PFN_vkGetInstanceProcAddr)(VkInstance, const char *);
typedef PFN_vkVoidFunction (*PFN_vkGetDeviceProcAddr)(VkDevice, const char *);
typedef VkResult (*PFN_vkQueuePresentKHR)(VkQueue, const void *);

typedef struct VkNegotiateLayerInterface {
    int sType;
    void *pNext;
    uint32_t loaderLayerInterfaceVersion;
    PFN_vkGetInstanceProcAddr pfnGetInstanceProcAddr;
    PFN_vkGetDeviceProcAddr pfnGetDeviceProcAddr;
    void *pfnGetPhysicalDeviceProcAddr;
} VkNegotiateLayerInterface;

typedef struct orion_hud_metrics {
    double   fps;
    double   fps_1pct_low;
    double   frametime_ms;
    uint64_t frame_count;
    char     sandbox_badge[32];
} orion_hud_metrics_t;

#define FRAME_RING_SIZE 120
static uint64_t frame_ns_ring[FRAME_RING_SIZE];
static size_t   frame_ring_idx = 0;
static size_t   frame_ring_count = 0;
static uint64_t total_frames = 0;
static uint64_t last_present_ns = 0;

static uint64_t now_monotonic_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static int cmp_u64_desc(const void *a, const void *b) {
    uint64_t va = *(const uint64_t *)a;
    uint64_t vb = *(const uint64_t *)b;
    return (va < vb) ? 1 : (va > vb ? -1 : 0);
}

__attribute__((visibility("default")))
void orion_overlay_reset(void) {
    memset(frame_ns_ring, 0, sizeof(frame_ns_ring));
    frame_ring_idx = 0;
    frame_ring_count = 0;
    total_frames = 0;
    last_present_ns = 0;
}

__attribute__((visibility("default")))
void orion_overlay_record_frame_ns(uint64_t dt_ns, orion_hud_metrics_t *out) {
    if (dt_ns == 0) dt_ns = 1;
    frame_ns_ring[frame_ring_idx] = dt_ns;
    frame_ring_idx = (frame_ring_idx + 1) % FRAME_RING_SIZE;
    if (frame_ring_count < FRAME_RING_SIZE) {
        frame_ring_count++;
    }
    total_frames++;

    if (!out) return;

    uint64_t sum_ns = 0;
    uint64_t sorted[FRAME_RING_SIZE];
    for (size_t i = 0; i < frame_ring_count; i++) {
        sum_ns += frame_ns_ring[i];
        sorted[i] = frame_ns_ring[i];
    }
    qsort(sorted, frame_ring_count, sizeof(uint64_t), cmp_u64_desc);

    double avg_ns = (double)sum_ns / (double)frame_ring_count;
    size_t worst_n = frame_ring_count / 100;
    if (worst_n < 1) worst_n = 1;
    uint64_t worst_sum = 0;
    for (size_t i = 0; i < worst_n; i++) {
        worst_sum += sorted[i];
    }
    double worst_avg_ns = (double)worst_sum / (double)worst_n;

    out->frametime_ms = avg_ns / 1e6;
    out->fps          = (avg_ns > 0.0) ? (1e9 / avg_ns) : 0.0;
    out->fps_1pct_low = (worst_avg_ns > 0.0) ? (1e9 / worst_avg_ns) : 0.0;
    out->frame_count  = total_frames;

    const char *trust = getenv("ORION_SANDBOX_TRUST");
    if (!trust || !trust[0]) trust = "sandboxed";
    snprintf(out->sandbox_badge, sizeof(out->sandbox_badge), "%s", trust);
}

static void publish_hud_json(const orion_hud_metrics_t *m) {
    const char *rt = getenv("XDG_RUNTIME_DIR");
    char path[256];
    char tmp[264];
    if (rt && rt[0]) {
        snprintf(path, sizeof(path), "%s/orion-overlay.json", rt);
    } else {
        snprintf(path, sizeof(path), "/tmp/orion-overlay-%d.json", (int)getpid());
    }
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f,
            "{\"fps\":%.1f,\"fps_1pct_low\":%.1f,\"frametime_ms\":%.2f,"
            "\"frames\":%llu,\"sandbox\":\"%s\"}\n",
            m->fps, m->fps_1pct_low, m->frametime_ms,
            (unsigned long long)m->frame_count, m->sandbox_badge);
    fclose(f);
    rename(tmp, path);
}

static VkResult orion_vkQueuePresentKHR(VkQueue queue, const void *pPresentInfo) {
    (void)queue;
    (void)pPresentInfo;
    uint64_t now = now_monotonic_ns();
    if (last_present_ns != 0 && now > last_present_ns) {
        orion_hud_metrics_t m;
        orion_overlay_record_frame_ns(now - last_present_ns, &m);
        if ((m.frame_count % 30) == 0) {
            publish_hud_json(&m);
        }
    }
    last_present_ns = now;
    return VK_SUCCESS;
}

__attribute__((visibility("default")))
PFN_vkVoidFunction vkGetDeviceProcAddr(VkDevice device, const char *pName) {
    (void)device;
    if (!pName) return NULL;
    if (strcmp(pName, "vkGetDeviceProcAddr") == 0) {
        return (PFN_vkVoidFunction)vkGetDeviceProcAddr;
    }
    if (strcmp(pName, "vkQueuePresentKHR") == 0) {
        return (PFN_vkVoidFunction)orion_vkQueuePresentKHR;
    }
    return NULL;
}

__attribute__((visibility("default")))
PFN_vkVoidFunction vkGetInstanceProcAddr(VkInstance instance, const char *pName) {
    (void)instance;
    if (!pName) return NULL;
    if (strcmp(pName, "vkGetInstanceProcAddr") == 0) {
        return (PFN_vkVoidFunction)vkGetInstanceProcAddr;
    }
    if (strcmp(pName, "vkGetDeviceProcAddr") == 0) {
        return (PFN_vkVoidFunction)vkGetDeviceProcAddr;
    }
    if (strcmp(pName, "vkQueuePresentKHR") == 0) {
        return (PFN_vkVoidFunction)orion_vkQueuePresentKHR;
    }
    return NULL;
}

__attribute__((visibility("default")))
VkResult vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *pVersionStruct) {
    if (!pVersionStruct || pVersionStruct->sType != LAYER_NEGOTIATE_INTERFACE_STRUCT) {
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    if (pVersionStruct->loaderLayerInterfaceVersion > 2) {
        pVersionStruct->loaderLayerInterfaceVersion = 2;
    }
    pVersionStruct->pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
    pVersionStruct->pfnGetDeviceProcAddr   = vkGetDeviceProcAddr;
    pVersionStruct->pfnGetPhysicalDeviceProcAddr = NULL;
    return VK_SUCCESS;
}
