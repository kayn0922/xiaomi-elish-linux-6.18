/*
 * audio_streams.c — Audio HAL 输出流 (`out_*`) 与输入流 (`in_*`) 状态机、软件音量与重采样实现
 */

#include "audio_hal_internal.h"

/* ---- Output Stream 方法 ---- */

uint32_t out_get_sample_rate(const audio_stream_t *s) {
    const elish_stream_out_t *out = (const elish_stream_out_t *)s;
    return out->sample_rate;
}

int out_set_sample_rate(audio_stream_t *s, uint32_t rate) {
    (void)s;
    return (rate == HW_RATE) ? 0 : -ENOSYS;
}

size_t out_get_buffer_size(const audio_stream_t *s) {
    const elish_stream_out_t *out = (const elish_stream_out_t *)s;
    return HW_PERIOD_FRAMES * out_frame_size(out);
}

audio_channel_mask_t out_get_channels(const audio_stream_t *s) {
    const elish_stream_out_t *out = (const elish_stream_out_t *)s;
    return out->channel_mask;
}

audio_format_t out_get_format(const audio_stream_t *s) {
    const elish_stream_out_t *out = (const elish_stream_out_t *)s;
    return out->format;
}

int out_set_format(audio_stream_t *s, audio_format_t format) {
    (void)s; (void)format;
    return -ENOSYS;
}

int out_standby(audio_stream_t *s) {
    elish_stream_out_t *out = (elish_stream_out_t *)s;
    elish_audio_device_t *adev = out->dev;
    pthread_mutex_lock(&out->lock);
    if (!out->standby) {
        pthread_mutex_lock(&adev->out_pcm_lock);
        out->standby = true;
        if (adev->active_out_streams > 0) {
            adev->active_out_streams--;
        }
        if (adev->active_out_streams == 0 && adev->shared_out_fd >= 0) {
            ioctl(adev->shared_out_fd, SNDRV_PCM_IOCTL_DROP, 0);
            close(adev->shared_out_fd);
            adev->shared_out_fd = -1;
        }
        pthread_mutex_unlock(&adev->out_pcm_lock);
    }
    pthread_mutex_unlock(&out->lock);
    return 0;
}

int out_dump(const audio_stream_t *s, int fd) {
    (void)s; (void)fd;
    return 0;
}

audio_devices_t out_get_device(const audio_stream_t *s) {
    return ((const elish_stream_out_t *)s)->devices;
}

// 调用方持有 out_pcm_lock。混音器可能已断开旧通路，失败后不能继续向未知路由送帧。
int apply_output_route_locked(elish_audio_device_t *adev, bool headphone) {
    adev->headphone = headphone;
    int status = configure_playback_route(headphone, adev->mode);
    if (status && adev->shared_out_fd >= 0) {
        ioctl(adev->shared_out_fd, SNDRV_PCM_IOCTL_DROP, 0);
        close(adev->shared_out_fd);
        adev->shared_out_fd = -1;
    }
    return status;
}

int out_set_device(audio_stream_t *s, audio_devices_t device) {
    if (device & AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_MASK) return -ENODEV;
    elish_stream_out_t *out = (elish_stream_out_t *)s;
    pthread_mutex_lock(&out->lock);
    elish_audio_device_t *adev = out->dev;
    pthread_mutex_lock(&adev->out_pcm_lock);
    bool headphone = (device & AUDIO_DEVICE_OUT_WIRED_MASK) != 0;
    int status = 0;
    if (adev->shared_out_fd >= 0 && headphone != adev->headphone)
        status = apply_output_route_locked(adev, headphone);
    else if (adev->active_out_streams > 0)
        adev->headphone = headphone;
    // 保存框架最新请求，耳机插入失败时不能自动回退外放。
    out->devices = device;
    pthread_mutex_unlock(&adev->out_pcm_lock);
    pthread_mutex_unlock(&out->lock);
    return status;
}

int out_set_parameters(audio_stream_t *s, const char *kv_pairs) {
    if (kv_pairs) {
        const char *p = strstr(kv_pairs, "routing=");
        if (p) {
            unsigned long dev = strtoul(p + 8, NULL, 0);
            if (dev != 0) {
                return out_set_device(s, (audio_devices_t)dev);
            }
        }
    }
    return 0;
}

char *out_get_parameters(const audio_stream_t *s, const char *keys) {
    (void)s; (void)keys;
    return strdup("");
}

int out_add_remove_effect(const audio_stream_t *s, void *effect) {
    (void)s; (void)effect;
    return 0;
}

uint32_t out_get_latency(const audio_stream_out_t *s) {
    (void)s;
    return (HW_BUFFER_FRAMES * 1000U) / HW_RATE; /* 8 个 20ms 周期 */
}

int out_set_volume(audio_stream_out_t *s, float left, float right) {
    elish_stream_out_t *out = (elish_stream_out_t *)s;
    if (left < 0.0f || left > 1.0f || right < 0.0f || right > 1.0f) return -EINVAL;
    out->vol_l = left;
    out->vol_r = right;
    return 0;
}

static inline int16_t clamp_s16(int32_t v) {
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return (int16_t)v;
}

static void convert_to_s16_stereo(const void *src, audio_format_t fmt, uint32_t ch,
                                  size_t frames, float gain_l, float gain_r, int16_t *dst) {
    const uint8_t *p8 = (const uint8_t *)src;
    const int16_t *p16 = (const int16_t *)src;
    const int32_t *p32 = (const int32_t *)src;
    const float *pf = (const float *)src;

    int32_t gl_q15 = (int32_t)(gain_l * 32767.0f);
    int32_t gr_q15 = (int32_t)(gain_r * 32767.0f);

    for (size_t i = 0; i < frames; ++i) {
        int32_t sl = 0, sr = 0;
        switch (fmt) {
        case AUDIO_FORMAT_PCM_8_BIT:
            // Android 8 位 PCM 的静音值为 128，每声道只占一个字节。
            sl = ((int32_t)p8[i * ch] - 128) * 256;
            sr = ch >= 2 ? ((int32_t)p8[i * ch + 1] - 128) * 256 : sl;
            break;
        case AUDIO_FORMAT_PCM_24_BIT_PACKED: {
            const uint8_t *f0 = p8 + i * ch * 3;
            sl = (int32_t)(int8_t)f0[2] * 256 + f0[1];
            if (ch >= 2) {
                const uint8_t *f1 = f0 + 3;
                sr = (int32_t)(int8_t)f1[2] * 256 + f1[1];
            } else {
                sr = sl;
            }
            break;
        }
        case AUDIO_FORMAT_PCM_8_24_BIT: {
            int32_t v0 = p32[i * ch];
            sl = clamp_s16(v0 >> 8);
            sr = (ch >= 2) ? clamp_s16(p32[i * ch + 1] >> 8) : sl;
            break;
        }
        case AUDIO_FORMAT_PCM_32_BIT: {
            sl = p32[i * ch] >> 16;
            sr = (ch >= 2) ? (p32[i * ch + 1] >> 16) : sl;
            break;
        }
        case AUDIO_FORMAT_PCM_FLOAT: {
            float fl = pf[i * ch];
            float fr = (ch >= 2) ? pf[i * ch + 1] : fl;
            if (fl > 1.0f) fl = 1.0f; else if (fl < -1.0f) fl = -1.0f;
            if (fr > 1.0f) fr = 1.0f; else if (fr < -1.0f) fr = -1.0f;
            sl = (int32_t)(fl * 32767.0f);
            sr = (int32_t)(fr * 32767.0f);
            break;
        }
        case AUDIO_FORMAT_PCM_16_BIT:
        default:
            sl = p16[i * ch];
            sr = (ch >= 2) ? p16[i * ch + 1] : sl;
            break;
        }

        dst[i * 2 + 0] = clamp_s16((sl * gl_q15) >> 15);
        dst[i * 2 + 1] = clamp_s16((sr * gr_q15) >> 15);
    }
}

ssize_t out_write(audio_stream_out_t *s, const void *buffer, size_t bytes) {
    elish_stream_out_t *out = (elish_stream_out_t *)s;
    size_t fsz = out_frame_size(out);
    if (fsz == 0 || bytes == 0) return 0;
    size_t total_frames = bytes / fsz;
    uint32_t ch = popcount32(out->channel_mask & 0x3fffffffU);
    if (ch == 0) ch = 2;

    elish_audio_device_t *adev = out->dev;
    pthread_mutex_lock(&out->lock);
    if (out->standby) {
        pthread_mutex_lock(&adev->out_pcm_lock);
        out->standby = false;
        // 只有首条流选择初始设备。故障重开共享 PCM 时沿用最近一次全局路由请求。
        if (!adev->active_out_streams) adev->headphone = (out->devices & AUDIO_DEVICE_OUT_WIRED_MASK) != 0;
        adev->active_out_streams++;
        pthread_mutex_unlock(&adev->out_pcm_lock);
    }

    float master_gain = adev->master_mute ? 0.0f : adev->master_vol;
    float gl = out->vol_l * master_gain;
    float gr = out->vol_r * master_gain;

    // ALSA 返回成功也可能只写入部分帧。只有声卡接收的数据才能推进播放位置。
    size_t written = 0;
    int status = 0;
    pthread_mutex_lock(&adev->out_pcm_lock);
    if (adev->shared_out_fd < 0) {
        out->session_start_frames = out->rendered_frames;
        status = apply_output_route_locked(adev, adev->headphone);
        if (!status) {
            adev->shared_out_fd = open_alsa_pcm("/dev/snd/pcmC0D0p", false);
            if (adev->shared_out_fd < 0) status = -EIO;
        }
    }
    while (!status && written < total_frames) {
        size_t chunk = total_frames - written;
        if (chunk > HW_BUFFER_FRAMES) chunk = HW_BUFFER_FRAMES;
        convert_to_s16_stereo((const uint8_t *)buffer + written * fsz, out->format,
                              ch, chunk, gl, gr, out->conv_buf);
        struct snd_xferi xfer = { .buf = out->conv_buf, .frames = chunk };
        if (ioctl(adev->shared_out_fd, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &xfer) < 0)
            status = -errno;
        else if (xfer.result < 0)
            status = (int)xfer.result;
        else if (xfer.result == 0)
            status = -EIO;
        else
            written += xfer.result;
    }
    if (status && adev->shared_out_fd >= 0) {
        // q6asm 在 STOPPED 状态重复 PREPARE 会泄漏会话，下一次写入重新打开。
        close(adev->shared_out_fd);
        adev->shared_out_fd = -1;
    }
    out->rendered_frames += written;
    pthread_mutex_unlock(&adev->out_pcm_lock);
    pthread_mutex_unlock(&out->lock);
    return written ? (ssize_t)(written * fsz) : status;
}

int out_get_render_position(const audio_stream_out_t *s, uint32_t *dsp_frames) {
    if (!dsp_frames) return -EINVAL;
    const elish_stream_out_t *out = (const elish_stream_out_t *)s;
    pthread_mutex_lock(&out->dev->out_pcm_lock);
    *dsp_frames = (uint32_t)(out->rendered_frames & 0xffffffffULL);
    pthread_mutex_unlock(&out->dev->out_pcm_lock);
    return 0;
}

int out_get_next_write_timestamp(const audio_stream_out_t *s, int64_t *timestamp) {
    (void)s; (void)timestamp;
    return -ENOSYS;
}

int out_get_presentation_position(const audio_stream_out_t *s,
                                 uint64_t *frames, struct timespec *timestamp) {
    if (!frames || !timestamp) return -EINVAL;
    const elish_stream_out_t *out = (const elish_stream_out_t *)s;
    elish_audio_device_t *adev = out->dev;
    struct snd_pcm_status status = {0};
    int result = -ENODATA;

    // 同一次快照读取待播量和单调时间。预填静音尚未耗尽时，不能回退到上次播放的位置。
    pthread_mutex_lock(&adev->out_pcm_lock);
    if (adev->shared_out_fd >= 0 && adev->active_out_streams == 1 && !out->standby) {
        if (ioctl(adev->shared_out_fd, SNDRV_PCM_IOCTL_STATUS, &status) < 0) {
            result = -errno;
        } else if (status.state == SNDRV_PCM_STATE_RUNNING && status.delay >= 0 &&
                   (uint64_t)status.delay <= out->rendered_frames - out->session_start_frames) {
            *frames = out->rendered_frames - status.delay;
            *timestamp = status.tstamp;
            result = 0;
        }
    }
    pthread_mutex_unlock(&adev->out_pcm_lock);
    return result;
}

/* ---- Input Stream 方法 ---- */

uint32_t in_get_sample_rate(const audio_stream_t *s) {
    return ((const elish_stream_in_t *)s)->sample_rate;
}

int in_set_sample_rate(audio_stream_t *s, uint32_t rate) {
    (void)s; (void)rate;
    return -ENOSYS;
}

size_t in_get_buffer_size(const audio_stream_t *s) {
    const elish_stream_in_t *in = (const elish_stream_in_t *)s;
    size_t frames = ((size_t)in->sample_rate * 20U) / 1000U; /* 20ms */
    if (frames < 160) frames = 160;
    return frames * in_frame_size(in);
}

audio_channel_mask_t in_get_channels(const audio_stream_t *s) {
    return ((const elish_stream_in_t *)s)->channel_mask;
}

audio_format_t in_get_format(const audio_stream_t *s) {
    return ((const elish_stream_in_t *)s)->format;
}

int in_set_format(audio_stream_t *s, audio_format_t format) {
    (void)s; (void)format;
    return -ENOSYS;
}

int in_standby(audio_stream_t *s) {
    elish_stream_in_t *in = (elish_stream_in_t *)s;
    pthread_mutex_lock(&in->lock);
    if (!in->standby) {
        if (in->pcm_fd >= 0) {
            ioctl(in->pcm_fd, SNDRV_PCM_IOCTL_DROP, 0);
            close(in->pcm_fd);
            in->pcm_fd = -1;
        }
        in->standby = true;
    }
    pthread_mutex_unlock(&in->lock);
    return 0;
}

int in_dump(const audio_stream_t *s, int fd) {
    (void)s; (void)fd;
    return 0;
}

audio_devices_t in_get_device(const audio_stream_t *s) {
    return ((const elish_stream_in_t *)s)->devices;
}

int in_set_device(audio_stream_t *s, audio_devices_t device) {
    elish_stream_in_t *in = (elish_stream_in_t *)s;
    pthread_mutex_lock(&in->lock);
    if (device != in->devices) {
        // 采集设备变化时先结束当前数据流，下一次读取按新麦克风重新建路。
        if (in->pcm_fd >= 0) {
            ioctl(in->pcm_fd, SNDRV_PCM_IOCTL_DROP, 0);
            close(in->pcm_fd);
            in->pcm_fd = -1;
        }
        in->devices = device;
        in->standby = true;
    }
    pthread_mutex_unlock(&in->lock);
    return 0;
}

int in_set_parameters(audio_stream_t *s, const char *kv_pairs) {
    const char *route = kv_pairs ? strstr(kv_pairs, "routing=") : NULL;
    if (route) {
        audio_devices_t device = (audio_devices_t)strtoul(route + 8, NULL, 0);
        if (device) return in_set_device(s, device);
    }
    return 0;
}

char *in_get_parameters(const audio_stream_t *s, const char *keys) {
    (void)s; (void)keys;
    return strdup("");
}

int in_set_gain(audio_stream_in_t *s, float gain) {
    (void)s; (void)gain;
    return 0;
}

uint32_t in_get_input_frames_lost(audio_stream_in_t *s) {
    (void)s;
    return 0;
}

int in_get_capture_position(const audio_stream_in_t *s, int64_t *frames, int64_t *time) {
    if (!frames || !time) return -EINVAL;
    const elish_stream_in_t *in = (const elish_stream_in_t *)s;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    *frames = (int64_t)in->captured_frames;
    *time = (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
    return 0;
}

ssize_t in_read(audio_stream_in_t *s, void *buffer, size_t bytes) {
    elish_stream_in_t *in = (elish_stream_in_t *)s;
    size_t fsz = in_frame_size(in);
    if (fsz == 0 || bytes == 0) return 0;
    size_t req_frames = bytes / fsz;
    uint32_t out_ch = (in->channel_mask == AUDIO_CHANNEL_IN_MONO) ? 1U : 2U;

    pthread_mutex_lock(&in->lock);
    // 只有用户明确静音才合成静音帧。停止采集，避免解除静音后读出旧录音。
    if (in->dev->mic_mute) {
        if (in->pcm_fd >= 0) {
            close(in->pcm_fd);
            in->pcm_fd = -1;
            in->standby = true;
        }
        memset(buffer, 0, bytes);
        in->captured_frames += req_frames;
        pthread_mutex_unlock(&in->lock);
        usleep((useconds_t)(req_frames * 1000000ULL / in->sample_rate));
        return (ssize_t)bytes;
    }

    int status = 0;
    if (in->pcm_fd < 0) {
        status = configure_capture_route(in);
        if (status) goto done;
        in->pcm_fd = open_alsa_pcm("/dev/snd/pcmC0D1c", true);
        if (in->pcm_fd < 0) {
            status = -EIO;
            goto done;
        }
        in->standby = false;
    }

    // 非阻塞 READI 启动采集。短读继续填充同一段，避免把缺失的帧拉伸成慢放。
    size_t needed = (req_frames * (uint64_t)HW_RATE + in->sample_rate - 1) / in->sample_rate;
    if (needed > HW_BUFFER_FRAMES) {
        req_frames = HW_BUFFER_FRAMES * in->sample_rate / HW_RATE;
        needed = HW_BUFFER_FRAMES;
    }
    size_t received = 0;
    while (received < needed) {
        struct snd_xferi xfer = {
            .buf = in->hw_buf + received * HW_CHANNELS,
            .frames = needed - received,
        };
        if (ioctl(in->pcm_fd, SNDRV_PCM_IOCTL_READI_FRAMES, &xfer) < 0) {
            status = -errno;
            if (status == -EAGAIN) {
                struct pollfd pfd = { .fd = in->pcm_fd, .events = POLLIN };
                int ready = poll(&pfd, 1, 60);
                if (ready > 0 && (pfd.revents & POLLIN)) {
                    status = 0;
                    continue;
                }
                status = ready < 0 ? -errno : ready == 0 ? -ETIMEDOUT : -EIO;
            }
            break;
        }
        if (!xfer.result) {
            status = -EIO;
            break;
        }
        received += xfer.result;
    }
    if (status) {
        close(in->pcm_fd);
        in->pcm_fd = -1;
        in->standby = true;
        goto done;
    }

    int16_t *dst = buffer;
    for (size_t i = 0; i < req_frames; ++i) {
        size_t si = i * HW_RATE / in->sample_rate;
        int16_t l = in->hw_buf[si * 2];
        int16_t r = (in->devices == AUDIO_DEVICE_IN_WIRED_HEADSET ||
                     in->devices == AUDIO_DEVICE_IN_BACK_MIC) ? l : in->hw_buf[si * 2 + 1];
        if (out_ch == 1)
            dst[i] = (int16_t)(((int32_t)l + r) / 2);
        else {
            dst[i * 2] = l;
            dst[i * 2 + 1] = r;
        }
    }
    in->captured_frames += req_frames;
done:
    pthread_mutex_unlock(&in->lock);
    return status ? status : (ssize_t)(req_frames * fsz);
}
