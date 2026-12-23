#include "drm_display.h"

#include <algorithm>
#include <cmath>

extern "C" {
void AIBinder_markVintfStability(AIBinder* binder);
bool ABinderProcess_setThreadPoolMaxThreadCount(uint32_t numThreads);
void ABinderProcess_startThreadPool(void);
void ABinderProcess_joinThreadPool(void);
binder_status_t AServiceManager_addService(AIBinder* binder, const char* instance);
}

static ndk::ScopedAStatus err_status(int32_t code) {
    return ndk::ScopedAStatus::fromServiceSpecificError(code);
}

// 将当前进程/线程提权为 SCHED_FIFO，避免在高负载滚动时被普通任务抢占导致 VSync/提交抖动。
static void promote_display_rt(int prio) {
    struct sched_param sp {};
    sp.sched_priority = prio;
    if (sched_setscheduler(0, SCHED_FIFO, &sp) != 0) {
        ALOGW("sched_setscheduler(SCHED_FIFO, %d) failed: %s", prio, strerror(errno));
    }
    char pid_str[32];
    snprintf(pid_str, sizeof(pid_str), "%d", (int)getpid());
    (void)write_sysfs_str("/dev/cpuset/display-performance/cgroup.procs", pid_str);
    (void)write_sysfs_str("/dev/cpuctl/display/cgroup.procs", pid_str);
}

struct LayerState {
    int64_t id = 0;
    comp3::Composition requested_comp = comp3::Composition::INVALID;
    comp3::Composition validated_comp = comp3::Composition::CLIENT;
    int32_t z = 0;
    float plane_alpha = 1.0f;
    gcomm::BlendMode blend_mode = gcomm::BlendMode::PREMULTIPLIED;
    gcomm::Transform transform = gcomm::Transform::NONE;
    gcomm::Rect display_frame {};
    gcomm::FRect source_crop {};
    gcomm::Dataspace dataspace = gcomm::Dataspace::UNKNOWN;
    float brightness = 1.0f;
    bool has_color_transform = false;
    int32_t active_slot = -1;
    std::vector<DrmFb> buffer_slots;
    ndk::ScopedFileDescriptor acquire_fence;
};

static bool is_identity_color_matrix(const std::vector<float>& m) {
    if (m.size() != 16) return false;
    for (int i = 0; i < 16; i++) {
        const float expected = (i % 5 == 0) ? 1.0f : 0.0f;
        if (fabsf(m[i] - expected) > 1e-4f) return false;
    }
    return true;
}

class ElishComposerClient : public comp3::BnComposerClient {
public:
    ElishComposerClient() {
        vsync_running_ = true;
        vsync_thread_ = std::thread([this]() { vsync_loop(); });
    }

    ~ElishComposerClient() override {
        {
            std::lock_guard<std::mutex> lk(vsync_mtx_);
            vsync_running_ = false;
        }
        vsync_cv_.notify_one();
        if (vsync_thread_.joinable()) vsync_thread_.join();
        std::lock_guard<std::mutex> slk(state_mtx_);
        std::lock_guard<std::mutex> dlk(g_drm.drm_mtx);
        for (auto& kv : layers_) {
            for (auto& fb : kv.second.buffer_slots) {
                g_drm.retire_or_destroy_fb_unlocked(fb);
            }
        }
        layers_.clear();
        g_drm.flush_retired_unlocked();
    }

    ndk::ScopedAStatus registerCallback(
            const std::shared_ptr<comp3::IComposerCallback>& cb) override {
        {
            std::lock_guard<std::mutex> lk(cb_mtx_);
            cb_ = cb;
        }
        if (cb) {
            ALOGI("registerCallback: firing hotplug connected for display 0");
            auto st = cb->onHotplugEvent(kPrimaryDisplayId, gcomm::DisplayHotplugEvent::CONNECTED);
            if (!st.isOk()) {
                #pragma clang diagnostic push
                #pragma clang diagnostic ignored "-Wdeprecated-declarations"
                cb->onHotplug(kPrimaryDisplayId, true);
                #pragma clang diagnostic pop
            }
        }
        return ndk::ScopedAStatus::ok();
    }

    ndk::ScopedAStatus createLayer(int64_t display, int32_t bufferSlotCount, int64_t* out) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        std::lock_guard<std::mutex> lk(state_mtx_);
        int64_t id = next_layer_id_++;
        LayerState ls {};
        ls.id = id;
        if (bufferSlotCount > 0 && bufferSlotCount <= 64) {
            ls.buffer_slots.resize((size_t)bufferSlotCount);
        }
        layers_.emplace(id, std::move(ls));
        *out = id;
        return ndk::ScopedAStatus::ok();
    }

    ndk::ScopedAStatus destroyLayer(int64_t display, int64_t layer) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        std::lock_guard<std::mutex> lk(state_mtx_);
        auto it = layers_.find(layer);
        if (it != layers_.end()) {
            std::lock_guard<std::mutex> dlk(g_drm.drm_mtx);
            for (auto& fb : it->second.buffer_slots) {
                g_drm.retire_or_destroy_fb_unlocked(fb);
            }
            layers_.erase(it);
            g_drm.flush_retired_unlocked();
        }
        return ndk::ScopedAStatus::ok();
    }

    ndk::ScopedAStatus createVirtualDisplay(int32_t, int32_t, gcomm::PixelFormat, int32_t,
                                            comp3::VirtualDisplay*) override {
        return err_status(comp3::IComposerClient::EX_UNSUPPORTED);
    }
    ndk::ScopedAStatus destroyVirtualDisplay(int64_t) override {
        return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
    }
    ndk::ScopedAStatus getMaxVirtualDisplayCount(int32_t* out) override {
        *out = 0;
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus getDisplayName(int64_t display, std::string* out) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        *out = "elish-drm-dsi";
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus getDisplayConnectionType(int64_t display,
                                                comp3::DisplayConnectionType* out) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        *out = comp3::DisplayConnectionType::INTERNAL;
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus getDisplayConfigs(int64_t display, std::vector<int32_t>* out) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        *out = { kDefaultConfigId };
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus getActiveConfig(int64_t display, int32_t* out) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        *out = kDefaultConfigId;
        return ndk::ScopedAStatus::ok();
    }

    ndk::ScopedAStatus getDisplayAttribute(int64_t display, int32_t config,
                                           comp3::DisplayAttribute attr, int32_t* out) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        if (config != kDefaultConfigId) return err_status(comp3::IComposerClient::EX_BAD_CONFIG);
        switch (attr) {
        case comp3::DisplayAttribute::WIDTH:        *out = g_drm.width; break;
        case comp3::DisplayAttribute::HEIGHT:       *out = g_drm.height; break;
        case comp3::DisplayAttribute::VSYNC_PERIOD: *out = g_drm.vsync_period_ns; break;
        case comp3::DisplayAttribute::DPI_X:        *out = g_drm.dpi_x; break;
        case comp3::DisplayAttribute::DPI_Y:        *out = g_drm.dpi_y; break;
        case comp3::DisplayAttribute::CONFIG_GROUP: *out = 0; break;
        default: return err_status(comp3::IComposerClient::EX_BAD_PARAMETER);
        }
        return ndk::ScopedAStatus::ok();
    }

    ndk::ScopedAStatus getDisplayConfigurations(
            int64_t display, int32_t, std::vector<comp3::DisplayConfiguration>* out) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        comp3::DisplayConfiguration cfg {};
        cfg.configId = kDefaultConfigId;
        cfg.width = g_drm.width;
        cfg.height = g_drm.height;
        cfg.dpi = comp3::DisplayConfiguration::Dpi {
            (float)g_drm.dpi_x / 1000.0f,
            (float)g_drm.dpi_y / 1000.0f,
        };
        cfg.configGroup = 0;
        cfg.vsyncPeriod = g_drm.vsync_period_ns;
        out->clear();
        out->push_back(cfg);
        return ndk::ScopedAStatus::ok();
    }

    ndk::ScopedAStatus getDisplayVsyncPeriod(int64_t display, int32_t* out) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        *out = g_drm.vsync_period_ns;
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus getDisplayCapabilities(
            int64_t display, std::vector<comp3::DisplayCapability>* out) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        *out = { comp3::DisplayCapability::BRIGHTNESS };
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus getColorModes(int64_t display, std::vector<comp3::ColorMode>* out) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        *out = { comp3::ColorMode::NATIVE };
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus getRenderIntents(int64_t display, comp3::ColorMode,
                                        std::vector<comp3::RenderIntent>* out) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        *out = { comp3::RenderIntent::COLORIMETRIC };
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus setColorMode(int64_t display, comp3::ColorMode, comp3::RenderIntent) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus getHdrCapabilities(int64_t display, comp3::HdrCapabilities* out) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        out->types.clear();
        out->maxLuminance = 500.0f;
        out->maxAverageLuminance = 500.0f;
        out->minLuminance = 0.5f;
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus getPerFrameMetadataKeys(
            int64_t display, std::vector<comp3::PerFrameMetadataKey>* out) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        out->clear();
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus getDisplayPhysicalOrientation(int64_t display, gcomm::Transform* out) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        *out = gcomm::Transform::NONE;
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus getDisplayIdentificationData(int64_t, comp3::DisplayIdentification*) override {
        return err_status(comp3::IComposerClient::EX_UNSUPPORTED);
    }
    ndk::ScopedAStatus getDataspaceSaturationMatrix(gcomm::Dataspace, std::vector<float>* out) override {
        *out = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus getSupportedContentTypes(int64_t display,
                                                std::vector<comp3::ContentType>* out) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        out->clear();
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus getDisplayDecorationSupport(
            int64_t display, std::optional<gcomm::DisplayDecorationSupport>* out) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        out->reset();
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus setActiveConfig(int64_t display, int32_t config) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        if (config != kDefaultConfigId) return err_status(comp3::IComposerClient::EX_BAD_CONFIG);
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus setActiveConfigWithConstraints(
            int64_t display, int32_t config,
            const comp3::VsyncPeriodChangeConstraints& constraints,
            comp3::VsyncPeriodChangeTimeline* out) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        if (config != kDefaultConfigId) return err_status(comp3::IComposerClient::EX_BAD_CONFIG);
        out->newVsyncAppliedTimeNanos = std::max(constraints.desiredTimeNanos, monotonic_ns());
        out->refreshRequired = false;
        out->refreshTimeNanos = 0;
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus setBootDisplayConfig(int64_t, int32_t) override { return err_status(comp3::IComposerClient::EX_UNSUPPORTED); }
    ndk::ScopedAStatus clearBootDisplayConfig(int64_t) override { return err_status(comp3::IComposerClient::EX_UNSUPPORTED); }
    ndk::ScopedAStatus getPreferredBootDisplayConfig(int64_t, int32_t*) override { return err_status(comp3::IComposerClient::EX_UNSUPPORTED); }
    ndk::ScopedAStatus setAutoLowLatencyMode(int64_t, bool) override { return err_status(comp3::IComposerClient::EX_UNSUPPORTED); }

    ndk::ScopedAStatus setClientTargetSlotCount(int64_t display, int32_t count) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        std::lock_guard<std::mutex> lk(g_drm.drm_mtx);
        if (count > 0 && count <= 64 && (size_t)count > g_drm.slots.size()) {
            g_drm.slots.resize((size_t)count);
        }
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus setContentType(int64_t display, comp3::ContentType) override {
        return (display == kPrimaryDisplayId) ? ndk::ScopedAStatus::ok() : err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
    }
    ndk::ScopedAStatus setPowerMode(int64_t display, comp3::PowerMode mode) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        const bool on = mode == comp3::PowerMode::ON;
        if (!on && mode != comp3::PowerMode::OFF && mode != comp3::PowerMode::DOZE &&
            mode != comp3::PowerMode::DOZE_SUSPEND) {
            return err_status(comp3::IComposerClient::EX_UNSUPPORTED);
        }
        {
            std::lock_guard<std::mutex> lk(state_mtx_);
            if (!g_drm.set_power(on))
                return err_status(comp3::IComposerClient::EX_NO_RESOURCES);
            // 唤醒必须使用重新提交的锁屏画面，禁止复用息屏前的应用画面点亮背光。
            if (!on) {
                last_ct_slot_ = -1;
                last_ct_fence_.set(-1);
                comp_plan_ = CompPlan::CLIENT_ONLY;
                client_target_plane_idx_ = -1;
                prev_device_layers_.clear();
                prev_present_fence_.set(-1);
            }
        }
        {
            std::lock_guard<std::mutex> lk(vsync_mtx_);
            refresh_requested_ = on && !g_drm.modeset_done;
        }
        vsync_cv_.notify_one();
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus setVsyncEnabled(int64_t display, bool enabled) override {
        if (display != kPrimaryDisplayId) return err_status(comp3::IComposerClient::EX_BAD_DISPLAY);
        {
            std::lock_guard<std::mutex> lk(vsync_mtx_);
            vsync_enabled_.store(enabled);
        }
        vsync_cv_.notify_one();
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus setIdleTimerEnabled(int64_t, int32_t) override { return err_status(comp3::IComposerClient::EX_UNSUPPORTED); }
    ndk::ScopedAStatus getReadbackBufferAttributes(int64_t, comp3::ReadbackBufferAttributes*) override { return err_status(comp3::IComposerClient::EX_UNSUPPORTED); }
    ndk::ScopedAStatus setReadbackBuffer(int64_t, const acomm::NativeHandle&, const ndk::ScopedFileDescriptor&) override { return err_status(comp3::IComposerClient::EX_UNSUPPORTED); }
    ndk::ScopedAStatus getReadbackBufferFence(int64_t, ndk::ScopedFileDescriptor*) override { return err_status(comp3::IComposerClient::EX_UNSUPPORTED); }
    ndk::ScopedAStatus getDisplayedContentSamplingAttributes(int64_t, comp3::DisplayContentSamplingAttributes*) override { return err_status(comp3::IComposerClient::EX_UNSUPPORTED); }
    ndk::ScopedAStatus setDisplayedContentSamplingEnabled(int64_t, bool, comp3::FormatColorComponent, int64_t) override { return err_status(comp3::IComposerClient::EX_UNSUPPORTED); }
    ndk::ScopedAStatus getDisplayedContentSample(int64_t, int64_t, int64_t, comp3::DisplayContentSample*) override { return err_status(comp3::IComposerClient::EX_UNSUPPORTED); }
    ndk::ScopedAStatus getOverlaySupport(comp3::OverlayProperties* out) override {
        out->combinations.clear();
        out->supportMixedColorSpaces = false;
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus getHdrConversionCapabilities(std::vector<gcomm::HdrConversionCapability>* out) override {
        out->clear();
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus setHdrConversionStrategy(const gcomm::HdrConversionStrategy&, gcomm::Hdr* out) override {
        *out = gcomm::Hdr::INVALID;
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus setRefreshRateChangedCallbackDebugEnabled(int64_t, bool) override { return ndk::ScopedAStatus::ok(); }
    ndk::ScopedAStatus notifyExpectedPresent(int64_t, const comp3::ClockMonotonicTimestamp&, int32_t) override { return ndk::ScopedAStatus::ok(); }

    ndk::ScopedAStatus executeCommands(
            const std::vector<comp3::DisplayCommand>& commands,
            std::vector<comp3::CommandResultPayload>* results) override {
        results->clear();
        std::lock_guard<std::mutex> slk(state_mtx_);

        for (size_t idx = 0; idx < commands.size(); idx++) {
            const auto& cmd = commands[idx];
            if (cmd.display != kPrimaryDisplayId) {
                comp3::CommandError err { (int32_t)idx, comp3::IComposerClient::EX_BAD_DISPLAY };
                results->push_back(comp3::CommandResultPayload::make<comp3::CommandResultPayload::error>(err));
                continue;
            }
            if (cmd.colorTransformMatrix.has_value()) {
                display_has_color_transform_ = !is_identity_color_matrix(*cmd.colorTransformMatrix);
            }
            for (const auto& lcmd : cmd.layers) {
                if (lcmd.layerLifecycleBatchCommandType == comp3::LayerLifecycleBatchCommandType::CREATE) {
                    LayerState ls {};
                    ls.id = lcmd.layer;
                    if (lcmd.newBufferSlotCount > 0 && lcmd.newBufferSlotCount <= 64) {
                        ls.buffer_slots.resize((size_t)lcmd.newBufferSlotCount);
                    }
                    layers_[lcmd.layer] = std::move(ls);
                } else if (lcmd.layerLifecycleBatchCommandType == comp3::LayerLifecycleBatchCommandType::DESTROY) {
                    auto it = layers_.find(lcmd.layer);
                    if (it != layers_.end()) {
                        std::lock_guard<std::mutex> dlk(g_drm.drm_mtx);
                        for (auto& fb : it->second.buffer_slots) {
                            g_drm.retire_or_destroy_fb_unlocked(fb);
                        }
                        layers_.erase(it);
                    }
                    continue;
                }
                auto it = layers_.find(lcmd.layer);
                if (it == layers_.end()) {
                    LayerState ls {};
                    ls.id = lcmd.layer;
                    it = layers_.emplace(lcmd.layer, std::move(ls)).first;
                }
                LayerState& ls = it->second;
                if (lcmd.newBufferSlotCount > 0 && lcmd.newBufferSlotCount <= 64 &&
                    (size_t)lcmd.newBufferSlotCount > ls.buffer_slots.size()) {
                    ls.buffer_slots.resize((size_t)lcmd.newBufferSlotCount);
                }
                if (lcmd.bufferSlotsToClear.has_value()) {
                    std::lock_guard<std::mutex> dlk(g_drm.drm_mtx);
                    for (int32_t s : *lcmd.bufferSlotsToClear) {
                        if (s >= 0 && (size_t)s < ls.buffer_slots.size()) {
                            g_drm.retire_or_destroy_fb_unlocked(ls.buffer_slots[s]);
                        }
                    }
                }
                if (lcmd.composition.has_value()) ls.requested_comp = lcmd.composition->composition;
                if (lcmd.z.has_value()) ls.z = lcmd.z->z;
                if (lcmd.planeAlpha.has_value()) ls.plane_alpha = lcmd.planeAlpha->alpha;
                if (lcmd.blendMode.has_value()) ls.blend_mode = lcmd.blendMode->blendMode;
                if (lcmd.transform.has_value()) ls.transform = lcmd.transform->transform;
                if (lcmd.displayFrame.has_value()) ls.display_frame = *lcmd.displayFrame;
                if (lcmd.sourceCrop.has_value()) ls.source_crop = *lcmd.sourceCrop;
                if (lcmd.dataspace.has_value()) ls.dataspace = lcmd.dataspace->dataspace;
                if (lcmd.brightness.has_value()) ls.brightness = lcmd.brightness->brightness;
                if (lcmd.colorTransform.has_value()) {
                    ls.has_color_transform = !is_identity_color_matrix(*lcmd.colorTransform);
                }
                if (lcmd.buffer.has_value()) {
                    const auto& buf = *lcmd.buffer;
                    const int fence = buf.fence.get();
                    ls.acquire_fence.set(fence >= 0 ? dup(fence) : -1);
                    if (buf.slot >= 0 && buf.slot < 64) {
                        std::lock_guard<std::mutex> dlk(g_drm.drm_mtx);
                        if ((size_t)buf.slot >= ls.buffer_slots.size()) {
                            ls.buffer_slots.resize((size_t)buf.slot + 1);
                        }
                        if (buf.handle.has_value()) {
                            DrmFb fb {};
                            if (g_drm.create_fb_unlocked(*buf.handle, false, &fb)) {
                                g_drm.retire_or_destroy_fb_unlocked(ls.buffer_slots[buf.slot]);
                                ls.buffer_slots[buf.slot] = fb;
                            } else {
                                g_drm.retire_or_destroy_fb_unlocked(ls.buffer_slots[buf.slot]);
                            }
                        }
                        ls.active_slot = buf.slot;
                    } else {
                        ls.active_slot = -1;
                    }
                }
            }
            if (cmd.brightness.has_value()) {
                g_drm.set_brightness(cmd.brightness->brightness);
            }
            if (cmd.clientTarget.has_value() && g_drm.powered_on) {
                const auto& ct = *cmd.clientTarget;
                std::lock_guard<std::mutex> dlk(g_drm.drm_mtx);
                last_ct_slot_ = -1;
                const int fence = ct.buffer.fence.get();
                last_ct_fence_.set(fence >= 0 ? dup(fence) : -1);
                if ((fence >= 0 && last_ct_fence_.get() < 0) ||
                    (ct.buffer.handle.has_value() &&
                     !g_drm.import_slot_unlocked(ct.buffer.slot, *ct.buffer.handle))) {
                    last_ct_fence_.set(-1);
                    comp3::CommandError err { (int32_t)idx, comp3::IComposerClient::EX_NO_RESOURCES };
                    results->push_back(comp3::CommandResultPayload::make<comp3::CommandResultPayload::error>(err));
                    continue;
                }
                last_ct_slot_ = ct.buffer.slot;
            }
            if (cmd.validateDisplay || cmd.presentOrValidateDisplay) {
                comp3::ChangedCompositionTypes changed {};
                changed.display = kPrimaryDisplayId;

                std::vector<DrmPlaneLayer> candidate_planes;
                std::vector<int64_t> candidate_layer_ids;
                int ct_plane_idx = -1;
                std::vector<int64_t> client_layer_ids;
                CompPlan plan = build_composition_plan(&candidate_planes, &candidate_layer_ids,
                                                       &ct_plane_idx, &client_layer_ids);

                if (plan == CompPlan::DEVICE_ONLY) {
                    comp_plan_ = CompPlan::DEVICE_ONLY;
                    client_target_plane_idx_ = -1;
                    validated_planes_ = std::move(candidate_planes);
                    validated_layer_ids_ = std::move(candidate_layer_ids);
                    for (auto& kv : layers_) {
                        kv.second.validated_comp = comp3::Composition::DEVICE;
                        if (kv.second.requested_comp != comp3::Composition::DEVICE) {
                            changed.layers.push_back(comp3::ChangedCompositionLayer { kv.first, comp3::Composition::DEVICE });
                        }
                    }
                } else if (plan == CompPlan::MIXED) {
                    comp_plan_ = CompPlan::MIXED;
                    client_target_plane_idx_ = ct_plane_idx;
                    validated_planes_ = std::move(candidate_planes);
                    validated_layer_ids_ = std::move(candidate_layer_ids);
                    for (auto& kv : layers_) {
                        const bool is_client = std::find(client_layer_ids.begin(), client_layer_ids.end(),
                                                         kv.first) != client_layer_ids.end();
                        const auto target = is_client ? comp3::Composition::CLIENT : comp3::Composition::DEVICE;
                        kv.second.validated_comp = target;
                        if (kv.second.requested_comp != target) {
                            changed.layers.push_back(comp3::ChangedCompositionLayer { kv.first, target });
                        }
                    }
                } else {
                    comp_plan_ = CompPlan::CLIENT_ONLY;
                    client_target_plane_idx_ = -1;
                    validated_planes_.clear();
                    validated_layer_ids_.clear();
                    for (auto& kv : layers_) {
                        kv.second.validated_comp = comp3::Composition::CLIENT;
                        if (kv.second.requested_comp != comp3::Composition::CLIENT) {
                            changed.layers.push_back(comp3::ChangedCompositionLayer { kv.first, comp3::Composition::CLIENT });
                        }
                    }
                }
                const bool can_skip_validate =
                    cmd.presentOrValidateDisplay && changed.layers.empty() &&
                    (comp_plan_ == CompPlan::DEVICE_ONLY ||
                     (cmd.clientTarget.has_value() && last_ct_slot_ >= 0));
                if (can_skip_validate) {
                    comp3::PresentOrValidate pov { kPrimaryDisplayId, comp3::PresentOrValidate::Result::Presented };
                    results->push_back(comp3::CommandResultPayload::make<comp3::CommandResultPayload::presentOrValidateResult>(pov));
                    present(results);
                    continue;
                }
                if (cmd.presentOrValidateDisplay) {
                    comp3::PresentOrValidate pov { kPrimaryDisplayId, comp3::PresentOrValidate::Result::Validated };
                    results->push_back(comp3::CommandResultPayload::make<comp3::CommandResultPayload::presentOrValidateResult>(pov));
                }
                if (!changed.layers.empty()) {
                    results->push_back(comp3::CommandResultPayload::make<comp3::CommandResultPayload::changedCompositionTypes>(std::move(changed)));
                }
            }
            if (cmd.presentDisplay) present(results);
        }
        return ndk::ScopedAStatus::ok();
    }

private:
    enum class CompPlan { CLIENT_ONLY, DEVICE_ONLY, MIXED };

    bool build_single_plane_layer(const LayerState& ls, uint32_t zpos, DrmPlaneLayer* out) const {
        if (ls.requested_comp != comp3::Composition::DEVICE) return false;
        if (ls.has_color_transform) return false;
        if (fabsf(ls.brightness - 1.0f) > 1e-3f) return false;
        // 只允许常规 sRGB / 默认 dataspace，HDR/广色域交由 GPU 色彩管理。
        const int32_t ds = static_cast<int32_t>(ls.dataspace);
        const bool ds_ok = (ls.dataspace == gcomm::Dataspace::UNKNOWN ||
                            ls.dataspace == gcomm::Dataspace::SRGB ||
                            ls.dataspace == gcomm::Dataspace::BT709 ||
                            ls.dataspace == gcomm::Dataspace::BT601_625 ||
                            ls.dataspace == gcomm::Dataspace::BT601_525 ||
                            ls.dataspace == gcomm::Dataspace::JFIF ||
                            ds == 142671872);
        if (!ds_ok) return false;
        // 主线 DPU 线性平面不支持 90/270 内联旋转（仅 UBWC 支持），旋转层交回 GPU。
        if (ls.transform != gcomm::Transform::NONE) return false;
        if (ls.active_slot < 0 || (size_t)ls.active_slot >= ls.buffer_slots.size()) return false;
        const DrmFb& fb = ls.buffer_slots[ls.active_slot];
        if (fb.fb_id == 0) return false;

        const int32_t dx = ls.display_frame.left;
        const int32_t dy = ls.display_frame.top;
        const int32_t dw = ls.display_frame.right - ls.display_frame.left;
        const int32_t dh = ls.display_frame.bottom - ls.display_frame.top;
        if (dw <= 0 || dh <= 0) return false;
        if (dx < 0 || dy < 0 || ls.display_frame.right > g_drm.width || ls.display_frame.bottom > g_drm.height) {
            return false;
        }

        const float sx_f = ls.source_crop.left;
        const float sy_f = ls.source_crop.top;
        const float sw_f = ls.source_crop.right - ls.source_crop.left;
        const float sh_f = ls.source_crop.bottom - ls.source_crop.top;
        if (sx_f < 0.0f || sy_f < 0.0f || sw_f <= 0.0f || sh_f <= 0.0f ||
            ls.source_crop.right > (float)fb.width + 1e-3f ||
            ls.source_crop.bottom > (float)fb.height + 1e-3f) {
            return false;
        }
        const bool is_yuv = (fb.fourcc == E6_DRM_FORMAT_NV12 ||
                             fb.fourcc == E6_DRM_FORMAT_NV21 ||
                             fb.fourcc == E6_DRM_FORMAT_YVU420);
        uint32_t src_x = (uint32_t)lroundf(sx_f * 65536.0f);
        uint32_t src_y = (uint32_t)lroundf(sy_f * 65536.0f);
        uint32_t src_w = (uint32_t)lroundf(sw_f * 65536.0f);
        uint32_t src_h = (uint32_t)lroundf(sh_f * 65536.0f);
        if (is_yuv) {
            // DPU 要求 YUV420 源矩形为偶数像素对齐。
            src_x &= ~0x1ffffU;
            src_y &= ~0x1ffffU;
            src_w &= ~0x1ffffU;
            src_h &= ~0x1ffffU;
            if (src_w == 0 || src_h == 0) return false;
        }
        // SM8250 DPU QSEED3 支持最大 20x 放大 / 4x 缩小，超出直接交 GPU 处理。
        if ((float)dw > sw_f * 20.0f || sw_f > (float)dw * 4.0f ||
            (float)dh > sh_f * 20.0f || sh_f > (float)dh * 4.0f) {
            return false;
        }

        DrmPlaneLayer pl {};
        pl.fb_id = fb.fb_id;
        pl.in_fence = ls.acquire_fence.get();
        pl.src_x = src_x;
        pl.src_y = src_y;
        pl.src_w = src_w;
        pl.src_h = src_h;
        pl.crtc_x = dx;
        pl.crtc_y = dy;
        pl.crtc_w = (uint32_t)dw;
        pl.crtc_h = (uint32_t)dh;
        pl.zpos = zpos;
        float a = std::clamp(ls.plane_alpha, 0.0f, 1.0f);
        pl.alpha = (uint16_t)lroundf(a * 65535.0f);
        if (ls.blend_mode == gcomm::BlendMode::NONE) {
            pl.blend_mode = 2;
        } else if (ls.blend_mode == gcomm::BlendMode::PREMULTIPLIED) {
            pl.blend_mode = 0;
        } else if (ls.blend_mode == gcomm::BlendMode::COVERAGE) {
            pl.blend_mode = 1;
        } else {
            return false;
        }
        pl.rotation = 1; // DRM_MODE_ROTATE_0
        pl.needs_vig = is_yuv || (src_w != ((uint32_t)dw << 16)) || (src_h != ((uint32_t)dh << 16));
        *out = pl;
        return true;
    }

    // 优先尝试全硬件多平面（DEVICE_ONLY）；当仅中间连续若干层需 GPU 合成（如横屏 ROT_90 桌面）时，
    // 降级为混合合成（MIXED），让底层壁纸与顶层状态栏/导航栏仍走 DPU 零拷贝，大幅削减 RenderEngine 带宽；
    // 任一硬件校验不通过则安全回退全 CLIENT。
    CompPlan build_composition_plan(std::vector<DrmPlaneLayer>* out_planes,
                                    std::vector<int64_t>* out_layer_ids,
                                    int* out_ct_plane_idx,
                                    std::vector<int64_t>* out_client_layer_ids) {
        out_planes->clear();
        out_layer_ids->clear();
        *out_ct_plane_idx = -1;
        out_client_layer_ids->clear();
        if (!g_drm.powered_on || !g_drm.modeset_done || g_drm.boot_splash_active_) return CompPlan::CLIENT_ONLY;
        if (display_has_color_transform_) return CompPlan::CLIENT_ONLY;
        if (layers_.empty() || g_drm.planes.empty()) return CompPlan::CLIENT_ONLY;

        std::vector<const LayerState*> ordered;
        ordered.reserve(layers_.size());
        for (const auto& kv : layers_) ordered.push_back(&kv.second);
        std::sort(ordered.begin(), ordered.end(), [](const LayerState* a, const LayerState* b) {
            return (a->z != b->z) ? (a->z < b->z) : (a->id < b->id);
        });

        std::vector<bool> can_dev(ordered.size(), false);
        std::vector<DrmPlaneLayer> single_planes(ordered.size());
        size_t first_client = ordered.size();
        size_t last_client = 0;
        for (size_t i = 0; i < ordered.size(); i++) {
            can_dev[i] = build_single_plane_layer(*ordered[i], (uint32_t)i, &single_planes[i]);
            if (!can_dev[i]) {
                if (first_client == ordered.size()) first_client = i;
                last_client = i;
            }
        }

        std::lock_guard<std::mutex> dlk(g_drm.drm_mtx);
        if (first_client == ordered.size() && ordered.size() <= g_drm.planes.size()) {
            if (g_drm.test_planes_unlocked(single_planes)) {
                *out_planes = std::move(single_planes);
                for (const LayerState* ls : ordered) out_layer_ids->push_back(ls->id);
                return CompPlan::DEVICE_ONLY;
            }
        }

        if (first_client == ordered.size()) return CompPlan::CLIENT_ONLY;
        const size_t num_below = first_client;
        const size_t num_above = ordered.size() - 1 - last_client;
        if ((num_below + num_above) == 0 || (num_below + 1 + num_above) > g_drm.planes.size()) {
            return CompPlan::CLIENT_ONLY;
        }

        // 用已导入的全屏 clientTarget 槽位做 DRM ATOMIC_TEST_ONLY 占位校验，确保 DPU 带宽与 zpos 合法。
        uint32_t probe_ct_fb = 0;
        if (last_ct_slot_ >= 0 && (size_t)last_ct_slot_ < g_drm.slots.size()) {
            const DrmFb& fb = g_drm.slots[last_ct_slot_];
            if (fb.fb_id != 0 && fb.width == (uint32_t)g_drm.width && fb.height == (uint32_t)g_drm.height) {
                probe_ct_fb = fb.fb_id;
            }
        }
        if (probe_ct_fb == 0) {
            for (const DrmFb& fb : g_drm.slots) {
                if (fb.fb_id != 0 && fb.width == (uint32_t)g_drm.width && fb.height == (uint32_t)g_drm.height) {
                    probe_ct_fb = fb.fb_id;
                    break;
                }
            }
        }
        if (probe_ct_fb == 0) return CompPlan::CLIENT_ONLY;

        std::vector<DrmPlaneLayer> mixed_planes;
        std::vector<int64_t> mixed_ids;
        mixed_planes.reserve(num_below + 1 + num_above);
        mixed_ids.reserve(num_below + 1 + num_above);
        uint32_t zpos = 0;
        for (size_t i = 0; i < first_client; i++) {
            DrmPlaneLayer pl = single_planes[i];
            pl.zpos = zpos++;
            mixed_planes.push_back(pl);
            mixed_ids.push_back(ordered[i]->id);
        }
        const int ct_idx = (int)mixed_planes.size();
        DrmPlaneLayer ct_pl {};
        ct_pl.fb_id = probe_ct_fb;
        ct_pl.in_fence = -1;
        ct_pl.src_x = 0;
        ct_pl.src_y = 0;
        ct_pl.src_w = (uint32_t)g_drm.width << 16;
        ct_pl.src_h = (uint32_t)g_drm.height << 16;
        ct_pl.crtc_x = 0;
        ct_pl.crtc_y = 0;
        ct_pl.crtc_w = (uint32_t)g_drm.width;
        ct_pl.crtc_h = (uint32_t)g_drm.height;
        ct_pl.zpos = zpos++;
        ct_pl.alpha = 0xffff;
        ct_pl.blend_mode = (num_below > 0) ? 0 : 2; // 下方有硬件层时按预乘 Alpha 叠加，否则覆盖
        ct_pl.rotation = 1;
        ct_pl.needs_vig = false;
        mixed_planes.push_back(ct_pl);
        mixed_ids.push_back(-1);
        for (size_t i = last_client + 1; i < ordered.size(); i++) {
            DrmPlaneLayer pl = single_planes[i];
            pl.zpos = zpos++;
            mixed_planes.push_back(pl);
            mixed_ids.push_back(ordered[i]->id);
        }
        if (!g_drm.test_planes_unlocked(mixed_planes)) {
            return CompPlan::CLIENT_ONLY;
        }

        *out_planes = std::move(mixed_planes);
        *out_layer_ids = std::move(mixed_ids);
        *out_ct_plane_idx = ct_idx;
        for (size_t i = first_client; i <= last_client; i++) {
            out_client_layer_ids->push_back(ordered[i]->id);
        }
        return CompPlan::MIXED;
    }

    void present(std::vector<comp3::CommandResultPayload>* results) {
        int present_fd = -1;
        bool used_multi_plane = false;
        std::vector<std::pair<int64_t, uint32_t>> cur_device_layers;

        if ((comp_plan_ == CompPlan::DEVICE_ONLY || comp_plan_ == CompPlan::MIXED) && !validated_planes_.empty()) {
            std::lock_guard<std::mutex> lk(g_drm.drm_mtx);
            bool ready = true;
            for (size_t i = 0; i < validated_layer_ids_.size(); i++) {
                const int64_t lid = validated_layer_ids_[i];
                if (lid < 0) {
                    // 混合模式中的 clientTarget 硬件平面：绑定本次最新合成结果与 GPU 完成 fence。
                    if (last_ct_slot_ < 0 || (size_t)last_ct_slot_ >= g_drm.slots.size() ||
                        g_drm.slots[last_ct_slot_].fb_id == 0) {
                        ready = false;
                        break;
                    }
                    validated_planes_[i].fb_id = g_drm.slots[last_ct_slot_].fb_id;
                    validated_planes_[i].in_fence = last_ct_fence_.get();
                    continue;
                }
                auto it = layers_.find(lid);
                if (it == layers_.end() || it->second.active_slot < 0 ||
                    (size_t)it->second.active_slot >= it->second.buffer_slots.size()) {
                    ready = false;
                    break;
                }
                const DrmFb& fb = it->second.buffer_slots[it->second.active_slot];
                if (fb.fb_id == 0) {
                    ready = false;
                    break;
                }
                validated_planes_[i].fb_id = fb.fb_id;
                validated_planes_[i].in_fence = it->second.acquire_fence.get();
            }
            if (ready) {
                present_fd = g_drm.present_planes_unlocked(validated_planes_, comp_plan_ == CompPlan::MIXED);
                used_multi_plane = (present_fd >= 0);
            }
            if (used_multi_plane) {
                for (size_t i = 0; i < validated_layer_ids_.size(); i++) {
                    const int64_t lid = validated_layer_ids_[i];
                    if (lid < 0) {
                        last_ct_fence_.set(-1);
                        continue;
                    }
                    auto it = layers_.find(lid);
                    if (it != layers_.end()) it->second.acquire_fence.set(-1);
                    cur_device_layers.emplace_back(lid, validated_planes_[i].fb_id);
                }
            }
        }
        if (!used_multi_plane) {
            present_fd = present_client_target();
        }

        // 只有当本帧成功提交到 DPU（present_fd >= 0）且硬件层更换了新 buffer 或退出硬件平面时，
        // 才发送 releaseFence 并更新扫描记录；提交失败或关屏跳过时不得向非空 AIDL 描述符写入 -1。
        if (present_fd >= 0) {
            if (!prev_device_layers_.empty()) {
                comp3::ReleaseFences rf {};
                rf.display = kPrimaryDisplayId;
                for (const auto& prev : prev_device_layers_) {
                    const int64_t prev_lid = prev.first;
                    const uint32_t prev_fb = prev.second;
                    if (layers_.find(prev_lid) == layers_.end()) continue;
                    bool still_scanning_same_fb = false;
                    for (const auto& cur : cur_device_layers) {
                        if (cur.first == prev_lid && cur.second == prev_fb) {
                            still_scanning_same_fb = true;
                            break;
                        }
                    }
                    if (still_scanning_same_fb) continue;
                    comp3::ReleaseFences::Layer rl {};
                    rl.layer = prev_lid;
                    rl.fence.set(dup(present_fd));
                    rf.layers.push_back(std::move(rl));
                }
                if (!rf.layers.empty()) {
                    results->push_back(comp3::CommandResultPayload::make<comp3::CommandResultPayload::releaseFences>(std::move(rf)));
                }
            }
            prev_device_layers_ = std::move(cur_device_layers);
            prev_present_fence_.set(dup(present_fd));

            comp3::PresentFence pf {};
            pf.display = kPrimaryDisplayId;
            pf.fence.set(present_fd);
            results->push_back(comp3::CommandResultPayload::make<comp3::CommandResultPayload::presentFence>(std::move(pf)));
        }
    }

    int present_client_target() {
        if (last_ct_slot_ < 0) return -1;
        std::lock_guard<std::mutex> lk(g_drm.drm_mtx);
        const int out = g_drm.present_slot_unlocked(last_ct_slot_, last_ct_fence_.get());
        last_ct_fence_.set(-1);
        // 超时后不能把仍由 GPU 写入的目标当作已完成的缓存帧再次提交。
        if (out < 0 && g_drm.prop_crtc_out_fence) last_ct_slot_ = -1;
        return out;
    }

    // 复用 VSync 线程等待首帧。超时从回调侧请求重绘，调用 Binder 前释放锁。
    // 亮屏后只请求一次新画面。息屏和静止画面都没有定时器。
    bool wait_for_vsync() {
        std::unique_lock<std::mutex> lk(vsync_mtx_);
        while (vsync_running_) {
            vsync_cv_.wait(lk, [this] {
                return !vsync_running_ || (g_drm.powered_on && (refresh_requested_ || vsync_enabled_));
            });
            if (!vsync_running_) return false;
            if (!refresh_requested_) return true;
            refresh_requested_ = false;
            lk.unlock();
            std::shared_ptr<comp3::IComposerCallback> cb;
            { std::lock_guard<std::mutex> guard(cb_mtx_); cb = cb_; }
            if (cb && g_drm.powered_on) cb->onRefresh(kPrimaryDisplayId);
            lk.lock();
        }
        return false;
    }

    void vsync_loop() {
        promote_display_rt(2);
        int64_t next_ts = monotonic_ns();
        while (wait_for_vsync()) {
            int32_t period = g_drm.vsync_period_ns;
            if (period < 4000000 || period > 50000000) period = 8333333;

            if (vsync_enabled_.load() && g_drm.powered_on && g_drm.modeset_done && g_drm.fd >= 0) {
                drmVBlank vbl {};
                uint32_t crtc_mask = (g_drm.crtc_idx > 0)
                    ? ((uint32_t)(g_drm.crtc_idx << DRM_VBLANK_HIGH_CRTC_SHIFT) & DRM_VBLANK_HIGH_CRTC_MASK)
                    : 0u;
                vbl.request.type = (drmVBlankSeqType)(DRM_VBLANK_RELATIVE | crtc_mask);
                vbl.request.sequence = 1;
                if (drmWaitVBlank(g_drm.fd, &vbl) == 0) {
                    if (!vsync_running_) break;
                    int64_t hw_ts = (int64_t)vbl.reply.tval_sec * 1000000000LL +
                                    (int64_t)vbl.reply.tval_usec * 1000LL;
                    int64_t now = monotonic_ns();
                    if (hw_ts <= 0 || hw_ts > now + 20000000LL || hw_ts < now - 50000000LL) hw_ts = now;
                    next_ts = hw_ts;
                    std::shared_ptr<comp3::IComposerCallback> cb;
                    { std::lock_guard<std::mutex> lk(cb_mtx_); cb = cb_; }
                    if (cb && vsync_enabled_ && g_drm.powered_on) cb->onVsync(kPrimaryDisplayId, hw_ts, period);
                    continue;
                }
            }
            next_ts += period;
            int64_t now = monotonic_ns();
            if (next_ts < now) next_ts = now + period;
            struct timespec ts { next_ts / 1000000000LL, next_ts % 1000000000LL };
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr);
            if (!vsync_running_) break;
            if (vsync_enabled_ && g_drm.powered_on) {
                std::shared_ptr<comp3::IComposerCallback> cb;
                { std::lock_guard<std::mutex> lk(cb_mtx_); cb = cb_; }
                if (cb) cb->onVsync(kPrimaryDisplayId, monotonic_ns(), period);
            }
        }
    }

    std::mutex cb_mtx_;
    std::shared_ptr<comp3::IComposerCallback> cb_;
    std::mutex state_mtx_;
    int64_t next_layer_id_ = 1;
    std::map<int64_t, LayerState> layers_;
    bool display_has_color_transform_ = false;
    CompPlan comp_plan_ = CompPlan::CLIENT_ONLY;
    int client_target_plane_idx_ = -1;
    std::vector<DrmPlaneLayer> validated_planes_;
    std::vector<int64_t> validated_layer_ids_;
    std::vector<std::pair<int64_t, uint32_t>> prev_device_layers_;
    ndk::ScopedFileDescriptor prev_present_fence_;
    int32_t last_ct_slot_ = -1;
    ndk::ScopedFileDescriptor last_ct_fence_;
    std::mutex vsync_mtx_;
    std::condition_variable vsync_cv_;
    bool refresh_requested_ = false;
    std::atomic<bool> vsync_running_ { false };
    std::atomic<bool> vsync_enabled_ { false };
    std::thread vsync_thread_;
};

class ElishComposer : public comp3::BnComposer {
public:
    ndk::ScopedAStatus createClient(std::shared_ptr<comp3::IComposerClient>* out) override {
        std::lock_guard<std::mutex> lk(mtx_);
        auto client = ndk::SharedRefBase::make<ElishComposerClient>();
        client_ = client;
        *out = client;
        return ndk::ScopedAStatus::ok();
    }
    ndk::ScopedAStatus getCapabilities(std::vector<comp3::Capability>* out) override {
        out->clear();
        return ndk::ScopedAStatus::ok();
    }
private:
    std::mutex mtx_;
    std::weak_ptr<ElishComposerClient> client_;
};

int main() {
    ALOGI("starting elish618 AIDL IComposer3 V3 DRM/KMS service");
    promote_display_rt(2);
    if (!g_drm.init()) return 1;
    for (int w = 0; w < 400; w++) {
        char sm_st[PROP_VALUE_MAX] = {};
        __system_property_get("init.svc.servicemanager", sm_st);
        if (access("/dev/binderfs/binder", R_OK | W_OK) == 0 && strcmp(sm_st, "running") == 0) break;
        usleep(100000);
    }
    ABinderProcess_setThreadPoolMaxThreadCount(4);
    ABinderProcess_startThreadPool();
    auto service = ndk::SharedRefBase::make<ElishComposer>();
    auto binder = service->asBinder();
    AIBinder_markVintfStability(binder.get());
    const char* instance = "android.hardware.graphics.composer3.IComposer/default";
    binder_status_t st = STATUS_FAILED_TRANSACTION;
    for (int retry = 0; retry < 100; retry++) {
        st = AServiceManager_addService(binder.get(), instance);
        if (st == STATUS_OK) break;
        usleep(100000);
    }
    ALOGI("AServiceManager_addService(%s) = %d", instance, (int)st);
    if (st != STATUS_OK) return 2;
    ABinderProcess_joinThreadPool();
    return 0;
}
