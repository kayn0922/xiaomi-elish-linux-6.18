#include "drm_display.h"

DrmDisplay g_drm;

uint32_t DrmDisplay::find_prop(uint32_t obj_id, uint32_t obj_type, const char* name) {
    drmModeObjectPropertiesPtr props = drmModeObjectGetProperties(fd, obj_id, obj_type);
    if (!props) return 0;
    uint32_t found = 0;
    for (uint32_t i = 0; i < props->count_props; i++) {
        drmModePropertyPtr p = drmModeGetProperty(fd, props->props[i]);
        if (p) {
            if (strcmp(p->name, name) == 0) {
                found = p->prop_id;
                drmModeFreeProperty(p);
                break;
            }
            drmModeFreeProperty(p);
        }
    }
    drmModeFreeObjectProperties(props);
    return found;
}

uint32_t DrmDisplay::find_prop_enum(uint32_t obj_id, uint32_t obj_type, const char* name,
                                    const char* enum_name, uint64_t* out_val) {
    drmModeObjectPropertiesPtr props = drmModeObjectGetProperties(fd, obj_id, obj_type);
    if (!props) return 0;
    uint32_t found = 0;
    for (uint32_t i = 0; i < props->count_props; i++) {
        drmModePropertyPtr p = drmModeGetProperty(fd, props->props[i]);
        if (!p) continue;
        if (strcmp(p->name, name) == 0) {
            found = p->prop_id;
            if (out_val && enum_name) {
                for (int e = 0; e < p->count_enums; e++) {
                    if (strcmp(p->enums[e].name, enum_name) == 0) {
                        *out_val = (uint64_t)p->enums[e].value;
                        break;
                    }
                }
            }
            drmModeFreeProperty(p);
            break;
        }
        drmModeFreeProperty(p);
    }
    drmModeFreeObjectProperties(props);
    return found;
}

bool DrmDisplay::init() {
    const char* paths[] = { "/dev/dri/card1", "/dev/dri/card0" };
    for (int wait_i = 0; wait_i < 60; wait_i++) {
        for (const char* path : paths) {
            int f = open(path, O_RDWR | O_CLOEXEC);
            if (f < 0) continue;
            drmModeResPtr res = drmModeGetResources(f);
            if (!res || res->count_connectors == 0) {
                if (res) drmModeFreeResources(res);
                close(f);
                continue;
            }
            fd = f;
            ALOGI("opened DRM KMS device %s (conns=%d crtcs=%d)", path,
                  res->count_connectors, res->count_crtcs);

            drmSetMaster(fd);
            drmSetClientCap(fd, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1);
            drmSetClientCap(fd, DRM_CLIENT_CAP_ATOMIC, 1);

            drmModeConnectorPtr chosen = nullptr;
            for (int i = 0; i < res->count_connectors; i++) {
                drmModeConnectorPtr c = drmModeGetConnector(fd, res->connectors[i]);
                if (!c) continue;
                if (c->connection == DRM_MODE_CONNECTED && c->count_modes > 0) {
                    if (!chosen || c->connector_type == DRM_MODE_CONNECTOR_DSI) {
                        if (chosen) drmModeFreeConnector(chosen);
                        chosen = c;
                        if (c->connector_type == DRM_MODE_CONNECTOR_DSI) break;
                        continue;
                    }
                }
                drmModeFreeConnector(c);
            }
            if (!chosen) {
                drmModeFreeResources(res);
                close(fd);
                fd = -1;
                continue;
            }

            conn_id = chosen->connector_id;
            mode = chosen->modes[0];
            for (int i = 0; i < chosen->count_modes; i++) {
                if (chosen->modes[i].type & DRM_MODE_TYPE_PREFERRED) {
                    mode = chosen->modes[i];
                    break;
                }
            }
            width = mode.hdisplay;
            height = mode.vdisplay;
            if (mode.vrefresh > 0) {
                vsync_period_ns = (int32_t)(1000000000LL / mode.vrefresh);
            }
            if (chosen->mmWidth > 0 && chosen->mmHeight > 0) {
                dpi_x = (int32_t)((int64_t)width * 25400 / chosen->mmWidth);
                dpi_y = (int32_t)((int64_t)height * 25400 / chosen->mmHeight);
            }

            if (chosen->encoder_id) {
                drmModeEncoderPtr enc = drmModeGetEncoder(fd, chosen->encoder_id);
                if (enc) {
                    crtc_id = enc->crtc_id;
                    drmModeFreeEncoder(enc);
                }
            }
            if (!crtc_id && res->count_crtcs > 0) {
                crtc_id = res->crtcs[0];
            }
            int crtc_index = 0;
            for (int i = 0; i < res->count_crtcs; i++) {
                if (res->crtcs[i] == crtc_id) {
                    crtc_index = i;
                    break;
                }
            }
            crtc_idx = crtc_index;
            drmModeFreeConnector(chosen);
            drmModeFreeResources(res);

            drmModePlaneResPtr pres = drmModeGetPlaneResources(fd);
            planes.clear();
            if (pres) {
                for (uint32_t i = 0; i < pres->count_planes; i++) {
                    drmModePlanePtr pl = drmModeGetPlane(fd, pres->planes[i]);
                    if (!pl) continue;
                    if (pl->possible_crtcs & (1u << crtc_index)) {
                        uint64_t ptype = 0;
                        drmModeObjectPropertiesPtr props =
                            drmModeObjectGetProperties(fd, pl->plane_id, DRM_MODE_OBJECT_PLANE);
                        if (props) {
                            for (uint32_t j = 0; j < props->count_props; j++) {
                                drmModePropertyPtr p = drmModeGetProperty(fd, props->props[j]);
                                if (p) {
                                    if (strcmp(p->name, "type") == 0) {
                                        ptype = props->prop_values[j];
                                    }
                                    drmModeFreeProperty(p);
                                }
                            }
                            drmModeFreeObjectProperties(props);
                        }
                        DrmPlaneInfo pinfo {};
                        pinfo.plane_id       = pl->plane_id;
                        pinfo.type           = ptype;
                        pinfo.prop_fb_id     = find_prop(pl->plane_id, DRM_MODE_OBJECT_PLANE, "FB_ID");
                        pinfo.prop_in_fence  = find_prop(pl->plane_id, DRM_MODE_OBJECT_PLANE, "IN_FENCE_FD");
                        pinfo.prop_crtc_id   = find_prop(pl->plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_ID");
                        pinfo.prop_src_x     = find_prop(pl->plane_id, DRM_MODE_OBJECT_PLANE, "SRC_X");
                        pinfo.prop_src_y     = find_prop(pl->plane_id, DRM_MODE_OBJECT_PLANE, "SRC_Y");
                        pinfo.prop_src_w     = find_prop(pl->plane_id, DRM_MODE_OBJECT_PLANE, "SRC_W");
                        pinfo.prop_src_h     = find_prop(pl->plane_id, DRM_MODE_OBJECT_PLANE, "SRC_H");
                        pinfo.prop_crtc_x    = find_prop(pl->plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_X");
                        pinfo.prop_crtc_y    = find_prop(pl->plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_Y");
                        pinfo.prop_crtc_w    = find_prop(pl->plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_W");
                        pinfo.prop_crtc_h    = find_prop(pl->plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_H");
                        pinfo.prop_zpos      = find_prop(pl->plane_id, DRM_MODE_OBJECT_PLANE, "zpos");
                        pinfo.prop_alpha     = find_prop(pl->plane_id, DRM_MODE_OBJECT_PLANE, "alpha");
                        pinfo.prop_rotation  = find_prop(pl->plane_id, DRM_MODE_OBJECT_PLANE, "rotation");
                        pinfo.prop_blend_mode = find_prop_enum(pl->plane_id, DRM_MODE_OBJECT_PLANE,
                                                               "pixel blend mode", "None", &pinfo.blend_none);
                        find_prop_enum(pl->plane_id, DRM_MODE_OBJECT_PLANE,
                                       "pixel blend mode", "Pre-multiplied", &pinfo.blend_premulti);
                        find_prop_enum(pl->plane_id, DRM_MODE_OBJECT_PLANE,
                                       "pixel blend mode", "Coverage", &pinfo.blend_coverage);
                        pinfo.has_zpos       = pinfo.prop_zpos != 0;
                        pinfo.has_alpha      = pinfo.prop_alpha != 0;
                        pinfo.has_blend_mode = pinfo.prop_blend_mode != 0;
                        pinfo.has_rotation   = pinfo.prop_rotation != 0;
                        // 支持 NV12 的平面为 VIG 管线，具备 QSEED3 硬件缩放与 YUV 色彩空间转换能力。
                        for (uint32_t f = 0; f < pl->count_formats; f++) {
                            if (pl->formats[f] == E6_DRM_FORMAT_NV12) {
                                pinfo.has_yuv_scaler = true;
                                break;
                            }
                        }
                        if (ptype == DRM_PLANE_TYPE_PRIMARY) {
                            plane_id = pl->plane_id;
                            planes.insert(planes.begin(), pinfo);
                        } else if (ptype == DRM_PLANE_TYPE_OVERLAY || ptype == DRM_PLANE_TYPE_CURSOR) {
                            planes.push_back(pinfo);
                        }
                    }
                    drmModeFreePlane(pl);
                }
                drmModeFreePlaneResources(pres);
            }

            drmModeCreatePropertyBlob(fd, &mode, sizeof(mode), &mode_blob_id);

            prop_conn_crtc_id   = find_prop(conn_id, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID");
            prop_crtc_active    = find_prop(crtc_id, DRM_MODE_OBJECT_CRTC, "ACTIVE");
            prop_crtc_mode_id   = find_prop(crtc_id, DRM_MODE_OBJECT_CRTC, "MODE_ID");
            prop_crtc_out_fence = find_prop(crtc_id, DRM_MODE_OBJECT_CRTC, "OUT_FENCE_PTR");
            prop_plane_fb_id    = find_prop(plane_id, DRM_MODE_OBJECT_PLANE, "FB_ID");
            prop_plane_in_fence = find_prop(plane_id, DRM_MODE_OBJECT_PLANE, "IN_FENCE_FD");
            prop_plane_crtc_id  = find_prop(plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_ID");
            prop_plane_src_x    = find_prop(plane_id, DRM_MODE_OBJECT_PLANE, "SRC_X");
            prop_plane_src_y    = find_prop(plane_id, DRM_MODE_OBJECT_PLANE, "SRC_Y");
            prop_plane_src_w    = find_prop(plane_id, DRM_MODE_OBJECT_PLANE, "SRC_W");
            prop_plane_src_h    = find_prop(plane_id, DRM_MODE_OBJECT_PLANE, "SRC_H");
            prop_plane_crtc_x   = find_prop(plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_X");
            prop_plane_crtc_y   = find_prop(plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_Y");
            prop_plane_crtc_w   = find_prop(plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_W");
            prop_plane_crtc_h   = find_prop(plane_id, DRM_MODE_OBJECT_PLANE, "CRTC_H");

            ALOGI("DRM display ready: %dx%d@%dHz (vsync=%dns) conn=%u crtc=%u plane=%u total_planes=%zu",
                  width, height, mode.vrefresh, vsync_period_ns, conn_id, crtc_id, plane_id, planes.size());

            slots.resize(16);
            present_boot_splash_unlocked();
            int rfd_ready = open("/dev/elish618_drm_ready", O_CREAT | O_WRONLY | O_CLOEXEC, 0644);
            if (rfd_ready >= 0) close(rfd_ready);
            return true;
        }
        usleep(100000);
    }
    ALOGE("no usable DRM KMS display found");
    return false;
}

void DrmDisplay::present_boot_splash_unlocked() {
    uint32_t stride_px = e6_align_up((uint32_t)width, 64);
    uint32_t stride_b  = stride_px * 4U;
    size_t   buf_sz    = ((size_t)stride_b * (uint32_t)height + 4095U) & ~4095U;

    int hfd = open("/dev/dma_heap/system", O_RDONLY | O_CLOEXEC);
    if (hfd < 0) return;
    struct dma_heap_allocation_data alloc_req {};
    alloc_req.len = buf_sz;
    alloc_req.fd_flags = O_RDWR | O_CLOEXEC;
    if (ioctl(hfd, DMA_HEAP_IOCTL_ALLOC, &alloc_req) < 0) {
        close(hfd);
        return;
    }
    close(hfd);
    int dfd = (int)alloc_req.fd;

    bool rle_loaded = false;
    void* map_ptr = mmap(nullptr, buf_sz, PROT_READ | PROT_WRITE, MAP_SHARED, dfd, 0);
    if (map_ptr != MAP_FAILED) {
        struct dma_buf_sync s_start { DMA_BUF_SYNC_START | DMA_BUF_SYNC_WRITE };
        (void)ioctl(dfd, DMA_BUF_IOCTL_SYNC, &s_start);
        memset(map_ptr, 0, buf_sz);

        int rfd = open("/debug_ramdisk/splash_hyperos.rle", O_RDONLY | O_CLOEXEC);
        if (rfd >= 0) {
            off_t fsz = lseek(rfd, 0, SEEK_END);
            lseek(rfd, 0, SEEK_SET);
            if (fsz > 12 && fsz < (4 * 1024 * 1024)) {
                std::vector<uint8_t> rbuf((size_t)fsz);
                if (read(rfd, rbuf.data(), rbuf.size()) == fsz &&
                    memcmp(rbuf.data(), "E6SP", 4) == 0) {
                    uint32_t sw = 0, sh = 0;
                    memcpy(&sw, rbuf.data() + 4, 4);
                    memcpy(&sh, rbuf.data() + 8, 4);
                    if (sw == (uint32_t)width && sh == (uint32_t)height) {
                        uint32_t* dst = (uint32_t*)map_ptr;
                        size_t x = 0, y = 0;
                        for (size_t off = 12; off + 8 <= rbuf.size() && y < sh; off += 8) {
                            uint32_t cnt = 0, px = 0;
                            memcpy(&cnt, rbuf.data() + off, 4);
                            memcpy(&px,  rbuf.data() + off + 4, 4);
                            while (cnt > 0 && y < sh) {
                                uint32_t rem = sw - (uint32_t)x;
                                uint32_t run = (cnt < rem) ? cnt : rem;
                                uint32_t* row = dst + y * stride_px + x;
                                for (uint32_t k = 0; k < run; k++) row[k] = px;
                                x += run;
                                cnt -= run;
                                if (x >= sw) { x = 0; y++; }
                            }
                        }
                        rle_loaded = (y > 0);
                    }
                }
            }
            close(rfd);
        }
        struct dma_buf_sync s_end { DMA_BUF_SYNC_END | DMA_BUF_SYNC_WRITE };
        (void)ioctl(dfd, DMA_BUF_IOCTL_SYNC, &s_end);
        munmap(map_ptr, buf_sz);
    }

    uint32_t gem = 0;
    if (drmPrimeFDToHandle(fd, dfd, &gem) != 0) {
        close(dfd);
        return;
    }
    uint32_t handles[4] = { gem, 0, 0, 0 };
    uint32_t pitches[4] = { stride_b, 0, 0, 0 };
    uint32_t offsets[4] = { 0, 0, 0, 0 };
    uint32_t fb_id = 0;
    if (drmModeAddFB2(fd, (uint32_t)width, (uint32_t)height, E6_DRM_FORMAT_XBGR8888,
                      handles, pitches, offsets, &fb_id, 0) != 0) {
        struct drm_gem_close creq { gem, 0 };
        drmIoctl(fd, DRM_IOCTL_GEM_CLOSE, &creq);
        close(dfd);
        return;
    }

    auto commit_splash = [&](bool allow_modeset) -> int {
        drmModeAtomicReqPtr req = drmModeAtomicAlloc();
        if (!req) return -ENOMEM;
        if (allow_modeset) {
            drmModeAtomicAddProperty(req, conn_id, prop_conn_crtc_id, crtc_id);
            drmModeAtomicAddProperty(req, crtc_id, prop_crtc_active, 1);
            drmModeAtomicAddProperty(req, crtc_id, prop_crtc_mode_id, mode_blob_id);
        }
        drmModeAtomicAddProperty(req, plane_id, prop_plane_fb_id, fb_id);
        if (prop_plane_in_fence) {
            drmModeAtomicAddProperty(req, plane_id, prop_plane_in_fence, (uint64_t)(int64_t)-1);
        }
        drmModeAtomicAddProperty(req, plane_id, prop_plane_crtc_id, crtc_id);
        drmModeAtomicAddProperty(req, plane_id, prop_plane_src_x, 0);
        drmModeAtomicAddProperty(req, plane_id, prop_plane_src_y, 0);
        drmModeAtomicAddProperty(req, plane_id, prop_plane_src_w, (uint64_t)width << 16);
        drmModeAtomicAddProperty(req, plane_id, prop_plane_src_h, (uint64_t)height << 16);
        drmModeAtomicAddProperty(req, plane_id, prop_plane_crtc_x, 0);
        drmModeAtomicAddProperty(req, plane_id, prop_plane_crtc_y, 0);
        drmModeAtomicAddProperty(req, plane_id, prop_plane_crtc_w, (uint64_t)width);
        drmModeAtomicAddProperty(req, plane_id, prop_plane_crtc_h, (uint64_t)height);
        uint32_t flags = allow_modeset ? DRM_MODE_ATOMIC_ALLOW_MODESET : 0;
        int r = drmModeAtomicCommit(fd, req, flags, nullptr);
        drmModeAtomicFree(req);
        return r;
    };

    // 延迟到 DMA-BUF 分配与 RLE 解码完成后再关闭背光，避免提前黑屏打断 UEFI 第一屏显示。
    int64_t t_mute = monotonic_ns();
    write_sysfs_str("/sys/class/backlight/ktz8866-backlight/brightness", "0");

    drmModeCrtcPtr cur_crtc = drmModeGetCrtc(fd, crtc_id);
    bool sw_active = (cur_crtc && cur_crtc->mode_valid);
    if (cur_crtc) drmModeFreeCrtc(cur_crtc);
    // 冷启动时由第一次原子提交接管 ABL 画面。触控随 DRM 的面板通知启动。
    bool first_boot_init = access("/dev/elish618_drm_ready", F_OK) != 0;
    int r = commit_splash(first_boot_init || !sw_active);
    int64_t t_commit = monotonic_ns();
    if (r == 0) apply_brightness_unlocked();
    int64_t t_unmute = monotonic_ns();

    auto read_sysfs_trim = [](const char* path, char* out, size_t cap) {
        out[0] = '?';
        out[1] = '\0';
        int sfd = open(path, O_RDONLY | O_CLOEXEC);
        if (sfd < 0) return;
        ssize_t n = read(sfd, out, cap - 1);
        close(sfd);
        if (n <= 0) return;
        out[n] = '\0';
        while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r' || out[n - 1] == ' ')) {
            out[--n] = '\0';
        }
    };
    char bl_act[16], bl_pwr[16];
    read_sysfs_trim("/sys/class/backlight/ktz8866-backlight/actual_brightness", bl_act, sizeof(bl_act));
    read_sysfs_trim("/sys/class/backlight/ktz8866-backlight/bl_power", bl_pwr, sizeof(bl_pwr));

    /* logd 在 early-init 尚未启动，同步记录一行到 /dev/kmsg 供冷启动验收核对开屏时序与背光状态 */
    int kfd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
    if (kfd >= 0) {
        char kbuf[256];
        int kn = snprintf(kbuf, sizeof(kbuf),
                          "elish618_composer3: early splash fb=%u rle=%d first=%d sw_active=%d ret=%d commit_ms=%lld dark_ms=%lld bl=%s blp=%s\n",
                          fb_id, rle_loaded ? 1 : 0, first_boot_init ? 1 : 0,
                          sw_active ? 1 : 0, r,
                          (long long)((t_commit - t_mute) / 1000000LL),
                          (long long)((t_unmute - t_mute) / 1000000LL),
                          bl_act, bl_pwr);
        if (kn > 0) (void)write(kfd, kbuf, (size_t)kn);
        close(kfd);
    }
    if (r == 0) {
        modeset_done = true;
        active_fb_id = fb_id;
        boot_splash_active_ = true;
        boot_black_skipped_ = 0;
        retired_fbs.push_back(DrmFb { fb_id, gem, (uint32_t)width, (uint32_t)height,
                                      stride_b, E6_DRM_FORMAT_XBGR8888, dfd });
        ALOGI("DRM early splash modeset (ACTIVE=1, fb=%u) succeeded", fb_id);
        return;
    }
    drmModeRmFB(fd, fb_id);
    struct drm_gem_close creq { gem, 0 };
    drmIoctl(fd, DRM_IOCTL_GEM_CLOSE, &creq);
    close(dfd);
}

void DrmDisplay::destroy_fb_unlocked(DrmFb& fb) {
    if (fb.fb_id) {
        drmModeRmFB(fd, fb.fb_id);
        fb.fb_id = 0;
    }
    if (fb.gem_handle) {
        struct drm_gem_close req {};
        req.handle = fb.gem_handle;
        drmIoctl(fd, DRM_IOCTL_GEM_CLOSE, &req);
        fb.gem_handle = 0;
    }
    if (fb.dmabuf_fd >= 0) {
        close(fb.dmabuf_fd);
        fb.dmabuf_fd = -1;
    }
}

void DrmDisplay::flush_retired_unlocked() {
    for (auto it = retired_fbs.begin(); it != retired_fbs.end(); ) {
        if (it->fb_id != active_fb_id && !is_fb_active_unlocked(it->fb_id)) {
            destroy_fb_unlocked(*it);
            it = retired_fbs.erase(it);
        } else {
            ++it;
        }
    }
}
