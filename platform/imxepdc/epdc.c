/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/sync_file.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <drm_fourcc.h>

struct buffer {
    uint32_t fb, pitch;
    uint64_t size;
    uint8_t *pixels;
};

struct epdc {
    int fd, fence, slot, active;
    uint32_t crtc, plane, connector, mode_blob, w, h;
    uint32_t fb_id, damage, waveform, out_fence;
    uint64_t policies[3];
    struct buffer buffers[2];
    struct drm_mode_rect previous;
};

enum { AUTO, DU, GC16_FULL };

static uint32_t property(int fd, uint32_t obj, uint32_t type, const char *name, uint64_t *policies)
{
    drmModeObjectPropertiesPtr props = drmModeObjectGetProperties(fd, obj, type);
    uint32_t id = 0;
    if (!props)
        return 0;
    for (uint32_t i = 0; i < props->count_props && !id; i++) {
        drmModePropertyPtr p = drmModeGetProperty(fd, props->props[i]);
        if (!p)
            continue;
        if (!strcmp(p->name, name)) {
            id = p->prop_id;
            if (policies) {
                const char *names[] = { "Auto", "DU", "GC16_FULL" };
                unsigned found = 0;
                for (int j = 0; j < p->count_enums; j++)
                    for (int k = 0; k < 3; k++)
                        if (!strcmp(p->enums[j].name, names[k])) {
                            policies[k] = p->enums[j].value;
                            found |= 1U << k;
                        }
                if (found != 7)
                    id = 0;
            }
        }
        drmModeFreeProperty(p);
    }
    drmModeFreeObjectProperties(props);
    return id;
}

static int open_card(void)
{
    for (int i = 0; i < 64; i++) {
        char path[32];
        snprintf(path, sizeof(path), "/dev/dri/card%d", i);
        int fd = open(path, O_RDWR | O_CLOEXEC);
        if (fd < 0)
            continue;
        drmVersionPtr version = drmGetVersion(fd);
        int match = version && version->name && !strcmp(version->name, "imx-epdc");
        if (version)
            drmFreeVersion(version);
        if (match)
            return fd;
        close(fd);
    }
    return -ENODEV;
}

static int allocate_buffer(struct epdc *e, struct buffer *b)
{
    struct drm_mode_create_dumb create = { .width = e->w, .height = e->h, .bpp = 8 };
    if (drmIoctl(e->fd, DRM_IOCTL_MODE_CREATE_DUMB, &create))
        return -errno;
    uint32_t handles[4] = { create.handle }, pitches[4] = { create.pitch }, offsets[4] = { 0 };
    struct drm_mode_map_dumb map = { .handle = create.handle };
    if (drmModeAddFB2(e->fd, e->w, e->h, DRM_FORMAT_R8, handles, pitches, offsets, &b->fb, 0) ||
        drmIoctl(e->fd, DRM_IOCTL_MODE_MAP_DUMB, &map))
        return -errno;
    b->pixels = mmap(NULL, create.size, PROT_READ | PROT_WRITE, MAP_SHARED, e->fd, map.offset);
    if (b->pixels == MAP_FAILED) {
        b->pixels = NULL;
        return -errno;
    }
    b->pitch = create.pitch;
    b->size = create.size;
    return 0;
}

int epdc_wait(struct epdc *e)
{
    if (e->fence < 0)
        return 0;
    struct pollfd p = { .fd = e->fence, .events = POLLIN };
    int ret;
    do {
        ret = poll(&p, 1, 6000);
    } while (ret < 0 && errno == EINTR);
    if (ret <= 0)
        return ret ? -errno : -ETIMEDOUT;
    struct sync_file_info info = { 0 };
    ret = ioctl(e->fence, SYNC_IOC_FILE_INFO, &info) ? -errno : info.status;
    close(e->fence);
    e->fence = -1;
    if (ret == 0)
        return -EIO;
    return ret < 0 ? ret : 0;
}

void epdc_close(struct epdc *e)
{
    if (!e)
        return;
    epdc_wait(e);
    if (e->fence >= 0)
        close(e->fence);
    for (int i = 0; i < 2; i++)
        if (e->buffers[i].pixels)
            munmap(e->buffers[i].pixels, e->buffers[i].size);
    if (e->fd >= 0)
        close(e->fd); /* Releases GEM handles, FBs, mode blobs and DRM master. */
    free(e);
}

int epdc_open(struct epdc **result, int *w, int *h)
{
    struct epdc *e = calloc(1, sizeof(*e));
    if (!e)
        return -ENOMEM;
    e->fence = -1;
    e->fd = open_card();
    int ret = e->fd;
    if (ret < 0)
        goto fail;
    if (drmSetClientCap(e->fd, DRM_CLIENT_CAP_ATOMIC, 1) || drmSetMaster(e->fd)) {
        ret = -errno;
        goto fail;
    }
    drmModeResPtr res = drmModeGetResources(e->fd);
    drmModePlaneResPtr planes = drmModeGetPlaneResources(e->fd);
    ret = -ENODEV;
    if (res && planes && res->count_crtcs == 1 && res->count_connectors == 1 && planes->count_planes == 1) {
        e->crtc = res->crtcs[0];
        e->connector = res->connectors[0];
        e->plane = planes->planes[0];
        drmModeConnectorPtr conn = drmModeGetConnector(e->fd, e->connector);
        if (conn && conn->count_modes == 1) {
            e->w = conn->modes[0].hdisplay;
            e->h = conn->modes[0].vdisplay;
            ret = drmModeCreatePropertyBlob(e->fd, conn->modes, sizeof(*conn->modes), &e->mode_blob) ? -errno : 0;
        }
        if (conn)
            drmModeFreeConnector(conn);
    }
    if (res)
        drmModeFreeResources(res);
    if (planes)
        drmModeFreePlaneResources(planes);
    if (ret)
        goto fail;
    e->fb_id = property(e->fd, e->plane, DRM_MODE_OBJECT_PLANE, "FB_ID", NULL);
    e->damage = property(e->fd, e->plane, DRM_MODE_OBJECT_PLANE, "FB_DAMAGE_CLIPS", NULL);
    e->waveform = property(e->fd, e->connector, DRM_MODE_OBJECT_CONNECTOR, "EPDC_UPDATE_WAVEFORM", e->policies);
    e->out_fence = property(e->fd, e->crtc, DRM_MODE_OBJECT_CRTC, "OUT_FENCE_PTR", NULL);
    if (!e->fb_id || !e->damage || !e->waveform || !e->out_fence) {
        ret = -ENOTSUP;
        goto fail;
    }
    for (int i = 0; i < 2; i++)
        if ((ret = allocate_buffer(e, &e->buffers[i])))
            goto fail;
    *w = e->w;
    *h = e->h;
    *result = e;
    return 0;
fail:
    epdc_close(e);
    return ret;
}

static int modeset(struct epdc *e, drmModeAtomicReqPtr req)
{
    struct { uint32_t obj, type; const char *name; uint64_t value; } fields[] = {
        {e->connector, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", e->crtc},
        {e->crtc, DRM_MODE_OBJECT_CRTC, "MODE_ID", e->mode_blob},
        {e->crtc, DRM_MODE_OBJECT_CRTC, "ACTIVE", 1},
        {e->plane, DRM_MODE_OBJECT_PLANE, "CRTC_ID", e->crtc},
        {e->plane, DRM_MODE_OBJECT_PLANE, "SRC_X", 0}, {e->plane, DRM_MODE_OBJECT_PLANE, "SRC_Y", 0},
        {e->plane, DRM_MODE_OBJECT_PLANE, "SRC_W", (uint64_t)e->w << 16},
        {e->plane, DRM_MODE_OBJECT_PLANE, "SRC_H", (uint64_t)e->h << 16},
        {e->plane, DRM_MODE_OBJECT_PLANE, "CRTC_X", 0}, {e->plane, DRM_MODE_OBJECT_PLANE, "CRTC_Y", 0},
        {e->plane, DRM_MODE_OBJECT_PLANE, "CRTC_W", e->w}, {e->plane, DRM_MODE_OBJECT_PLANE, "CRTC_H", e->h},
    };
    for (size_t i = 0; i < sizeof(fields)/sizeof(fields[0]); i++) {
        uint32_t id = property(e->fd, fields[i].obj, fields[i].type, fields[i].name, NULL);
        if (!id || drmModeAtomicAddProperty(req, fields[i].obj, id, fields[i].value) < 0)
            return -EINVAL;
    }
    return 0;
}

static void copy_rect(struct buffer *b, const uint8_t *src, int stride, struct drm_mode_rect r)
{
    for (int y = r.y1; y < r.y2; y++)
        memcpy(b->pixels + (size_t)y * b->pitch + r.x1, src + (size_t)y * stride + r.x1, r.x2 - r.x1);
}

int epdc_present(struct epdc *e, const uint8_t *src, int stride, int x, int y, int w, int h, int policy)
{
    if (!src || stride < (int)e->w || x < 0 || y < 0 || w <= 0 || h <= 0 ||
        (int64_t)x + w > e->w || (int64_t)y + h > e->h || policy < AUTO || policy > GC16_FULL)
        return -EINVAL;
    int ret = epdc_wait(e);
    if (ret)
        return ret;
    struct buffer *b = &e->buffers[e->slot];
    struct drm_mode_rect r = {x, y, x+w, y+h};
    if (!e->active || policy == GC16_FULL) {
        r = (struct drm_mode_rect){ 0, 0, e->w, e->h };
        policy = GC16_FULL;
    } else if (r.x1 || r.y1 || r.x2 != (int)e->w || r.y2 != (int)e->h) {
        /* The alternate buffer missed the preceding flip. */
        copy_rect(b, src, stride, e->previous);
    }
    copy_rect(b, src, stride, r);
    /* DU is suitable only for a transition between two binary images. */
    const struct buffer *front = &e->buffers[e->slot ^ 1];
    if (policy == DU)
        for (int row = r.y1; row < r.y2 && policy == DU; row++)
            for (int col = r.x1; col < r.x2; col++) {
                uint8_t px = src[(size_t)row * stride + col];
                uint8_t old = front->pixels[(size_t)row * front->pitch + col];
                if ((px != 0 && px != 255) || (old != 0 && old != 255)) {
                    policy = AUTO;
                    break;
                }
            }
    uint32_t blob;
    if (drmModeCreatePropertyBlob(e->fd, &r, sizeof(r), &blob))
        return -errno;
    drmModeAtomicReqPtr req = drmModeAtomicAlloc();
    if (!req) {
        drmModeDestroyPropertyBlob(e->fd, blob);
        return -ENOMEM;
    }
    int fence = -1;
    ret = e->active ? 0 : modeset(e, req);
    if (!ret && (drmModeAtomicAddProperty(req, e->plane, e->fb_id, b->fb) < 0 ||
        drmModeAtomicAddProperty(req, e->plane, e->damage, blob) < 0 ||
        drmModeAtomicAddProperty(req, e->connector, e->waveform, e->policies[policy]) < 0 ||
        drmModeAtomicAddProperty(req, e->crtc, e->out_fence, (uintptr_t)&fence) < 0))
        ret = -EINVAL;
    if (!ret && drmModeAtomicCommit(e->fd, req, DRM_MODE_ATOMIC_NONBLOCK |
                                    (e->active ? 0 : DRM_MODE_ATOMIC_ALLOW_MODESET), NULL))
        ret = -errno;
    drmModeAtomicFree(req);
    drmModeDestroyPropertyBlob(e->fd, blob);
    if (ret) {
        if (fence >= 0)
            close(fence);
        return ret;
    }
    e->active = 1;
    e->previous = r;
    e->slot ^= 1;
    e->fence = fence;
    return fence < 0 ? -EIO : 0;
}

int epdc_touch_axes(const char *path, int *limits)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -errno;
    int ret = 0;
    for (int i = 0; i < 2; i++) {
        struct input_absinfo a;
        if (ioctl(fd, EVIOCGABS(i ? ABS_MT_POSITION_Y : ABS_MT_POSITION_X), &a)) {
            ret = -errno;
            break;
        }
        limits[i * 2] = a.minimum;
        limits[i * 2 + 1] = a.maximum;
        if (a.maximum <= a.minimum) {
            ret = -ERANGE;
            break;
        }
    }
    close(fd);
    return ret;
}
