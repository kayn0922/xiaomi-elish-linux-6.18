/*
 * K81A 的 ALSA 主 HAL。扬声器和模拟耳机使用 MultiMedia1，
 * 内置、背面或耳麦输入使用 MultiMedia2。A2DP 和 USB 由独立模块提供。
 */
#include "audio_hal_internal.h"

/* ---- Audio HW Device 方法 ---- */

static int adev_init_check(const audio_hw_device_t *dev) {
    (void)dev;
    return 0;
}

static int adev_set_voice_volume(audio_hw_device_t *dev, float volume) {
    elish_audio_device_t *adev = (elish_audio_device_t *)dev;
    if (volume < 0.0f) volume = 0.0f;
    if (volume > 1.0f) volume = 1.0f;
    adev->voice_vol = volume;
    return 0;
}

static int adev_set_master_volume(audio_hw_device_t *dev, float volume) {
    elish_audio_device_t *adev = (elish_audio_device_t *)dev;
    if (volume < 0.0f) volume = 0.0f;
    if (volume > 1.0f) volume = 1.0f;
    adev->master_vol = volume;
    return 0;
}

static int adev_get_master_volume(audio_hw_device_t *dev, float *volume) {
    if (!volume) return -EINVAL;
    *volume = ((elish_audio_device_t *)dev)->master_vol;
    return 0;
}

static int adev_set_master_mute(audio_hw_device_t *dev, bool mute) {
    ((elish_audio_device_t *)dev)->master_mute = mute;
    return 0;
}

static int adev_get_master_mute(audio_hw_device_t *dev, bool *mute) {
    if (!mute) return -EINVAL;
    *mute = ((elish_audio_device_t *)dev)->master_mute;
    return 0;
}

static int adev_set_mode(audio_hw_device_t *dev, audio_mode_t mode) {
    elish_audio_device_t *adev = (elish_audio_device_t *)dev;
    pthread_mutex_lock(&adev->out_pcm_lock);
    adev->mode = mode;
    int status = 0;
    if (adev->shared_out_fd >= 0 && adev->headphone)
        status = apply_output_route_locked(adev, true);
    pthread_mutex_unlock(&adev->out_pcm_lock);
    return status;
}

static int adev_set_mic_mute(audio_hw_device_t *dev, bool state) {
    ((elish_audio_device_t *)dev)->mic_mute = state;
    return 0;
}

static int adev_get_mic_mute(const audio_hw_device_t *dev, bool *state) {
    if (!state) return -EINVAL;
    *state = ((const elish_audio_device_t *)dev)->mic_mute;
    return 0;
}

static int adev_set_parameters(audio_hw_device_t *dev, const char *kv_pairs) {
    (void)dev; (void)kv_pairs;
    return 0;
}

static char *adev_get_parameters(const audio_hw_device_t *dev, const char *keys) {
    (void)dev; (void)keys;
    return strdup("");
}

static size_t adev_get_input_buffer_size(const audio_hw_device_t *dev, const audio_config_t *config) {
    (void)dev;
    if (!config) return 0;
    uint32_t sr = config->sample_rate ? config->sample_rate : HW_RATE;
    uint32_t ch = (config->channel_mask == AUDIO_CHANNEL_IN_MONO) ? 1U : 2U;
    size_t frames = (sr * 20U) / 1000U;
    if (frames < 160) frames = 160;
    return frames * ch * sizeof(int16_t);
}

static int adev_open_output_stream(audio_hw_device_t *dev, audio_io_handle_t handle,
                                   audio_devices_t devices, audio_output_flags_t flags,
                                   audio_config_t *config, audio_stream_out_t **stream_out,
                                   const char *address) {
    (void)handle; (void)flags; (void)address;
    if (!stream_out) return -EINVAL;
    *stream_out = NULL;

    /* A2DP 音量由蓝牙设备处理，避免按蓝牙满增益把 PCM 送到平板扬声器。 */
    if (devices & AUDIO_DEVICE_OUT_BLUETOOTH_A2DP_MASK) return -ENODEV;

    /* 拒绝压缩直通流 (AUDIO_OUTPUT_FLAG_COMPRESS_OFFLOAD=0x10 或非 PCM 格式)，强制系统走软件解码到 48kHz PCM */
    if ((flags & 0x10U) != 0 || (config && (config->format & 0xff000000U) != 0)) {
        return -ENOSYS;
    }

    elish_stream_out_t *out = calloc(1, sizeof(*out));
    if (!out) return -ENOMEM;

    pthread_mutex_init(&out->lock, NULL);
    out->dev = (elish_audio_device_t *)dev;
    out->pcm_fd = -1;
    out->standby = true;
    out->vol_l = 1.0f;
    out->vol_r = 1.0f;
    out->devices = devices;
    out->sample_rate = HW_RATE;
    out->channel_mask = (config && config->channel_mask) ? config->channel_mask : AUDIO_CHANNEL_OUT_STEREO;
    out->format = (config && config->format != AUDIO_FORMAT_DEFAULT)
                      ? config->format
                      : AUDIO_FORMAT_PCM_16_BIT;

    if (config) {
        config->sample_rate = out->sample_rate;
        config->channel_mask = out->channel_mask;
        config->format = out->format;
    }

    out->stream.common.get_sample_rate = out_get_sample_rate;
    out->stream.common.set_sample_rate = out_set_sample_rate;
    out->stream.common.get_buffer_size = out_get_buffer_size;
    out->stream.common.get_channels = out_get_channels;
    out->stream.common.get_format = out_get_format;
    out->stream.common.set_format = out_set_format;
    out->stream.common.standby = out_standby;
    out->stream.common.dump = out_dump;
    out->stream.common.get_device = out_get_device;
    out->stream.common.set_device = out_set_device;
    out->stream.common.set_parameters = out_set_parameters;
    out->stream.common.get_parameters = out_get_parameters;
    out->stream.common.add_audio_effect = out_add_remove_effect;
    out->stream.common.remove_audio_effect = out_add_remove_effect;

    out->stream.get_latency = out_get_latency;
    out->stream.set_volume = out_set_volume;
    out->stream.write = out_write;
    out->stream.get_render_position = out_get_render_position;
    out->stream.get_next_write_timestamp = out_get_next_write_timestamp;
    out->stream.get_presentation_position = out_get_presentation_position;

    *stream_out = &out->stream;
    ALOGI("open_output_stream: rate=%u ch_mask=0x%x fmt=0x%x",
          out->sample_rate, out->channel_mask, out->format);
    return 0;
}

static void adev_close_output_stream(audio_hw_device_t *dev, audio_stream_out_t *stream) {
    (void)dev;
    if (!stream) return;
    elish_stream_out_t *out = (elish_stream_out_t *)stream;
    out_standby(&stream->common);
    pthread_mutex_destroy(&out->lock);
    free(out);
}

static int adev_open_input_stream(audio_hw_device_t *dev, audio_io_handle_t handle,
                                  audio_devices_t devices, audio_config_t *config,
                                  audio_stream_in_t **stream_in, audio_input_flags_t flags,
                                  const char *address, audio_source_t source) {
    (void)handle; (void)flags; (void)address;
    if (!stream_in) return -EINVAL;
    *stream_in = NULL;

    elish_stream_in_t *in = calloc(1, sizeof(*in));
    if (!in) return -ENOMEM;

    pthread_mutex_init(&in->lock, NULL);
    in->dev = (elish_audio_device_t *)dev;
    in->pcm_fd = -1;
    in->standby = true;
    in->devices = devices;
    in->sample_rate = (config && config->sample_rate >= 8000 && config->sample_rate <= 48000)
                          ? config->sample_rate
                          : HW_RATE;
    in->channel_mask = (config && config->channel_mask == AUDIO_CHANNEL_IN_MONO)
                           ? AUDIO_CHANNEL_IN_MONO
                           : AUDIO_CHANNEL_IN_STEREO;
    in->format = AUDIO_FORMAT_PCM_16_BIT;

    if (config) {
        config->sample_rate = in->sample_rate;
        config->channel_mask = in->channel_mask;
        config->format = in->format;
    }

    in->stream.common.get_sample_rate = in_get_sample_rate;
    in->stream.common.set_sample_rate = in_set_sample_rate;
    in->stream.common.get_buffer_size = in_get_buffer_size;
    in->stream.common.get_channels = in_get_channels;
    in->stream.common.get_format = in_get_format;
    in->stream.common.set_format = in_set_format;
    in->stream.common.standby = in_standby;
    in->stream.common.dump = in_dump;
    in->stream.common.get_device = in_get_device;
    in->stream.common.set_device = in_set_device;
    in->stream.common.set_parameters = in_set_parameters;
    in->stream.common.get_parameters = in_get_parameters;
    in->stream.common.add_audio_effect = out_add_remove_effect;
    in->stream.common.remove_audio_effect = out_add_remove_effect;

    in->stream.set_gain = in_set_gain;
    in->stream.read = in_read;
    in->stream.get_input_frames_lost = in_get_input_frames_lost;
    in->stream.get_capture_position = in_get_capture_position;

    in->source = source;

    *stream_in = &in->stream;
    ALOGI("open_input_stream: rate=%u ch_mask=0x%x fmt=0x%x",
          in->sample_rate, in->channel_mask, in->format);
    return 0;
}

static void adev_close_input_stream(audio_hw_device_t *dev, audio_stream_in_t *stream) {
    (void)dev;
    if (!stream) return;
    elish_stream_in_t *in = (elish_stream_in_t *)stream;
    in_standby(&stream->common);
    pthread_mutex_destroy(&in->lock);
    free(in);
}

static int adev_dump(const audio_hw_device_t *dev, int fd) {
    (void)dev; (void)fd;
    return 0;
}

static int adev_close(hw_device_t *device) {
    if (!device) return 0;
    elish_audio_device_t *adev = (elish_audio_device_t *)device;
    pthread_mutex_lock(&adev->out_pcm_lock);
    if (adev->shared_out_fd >= 0) {
        ioctl(adev->shared_out_fd, SNDRV_PCM_IOCTL_DROP, 0);
        close(adev->shared_out_fd);
        adev->shared_out_fd = -1;
    }
    pthread_mutex_unlock(&adev->out_pcm_lock);
    pthread_mutex_destroy(&adev->out_pcm_lock);
    pthread_mutex_destroy(&adev->lock);
    free(adev);
    return 0;
}

static int adev_open(const hw_module_t *module, const char *name, hw_device_t **device) {
    if (!name || strcmp(name, AUDIO_HARDWARE_INTERFACE) != 0 || !device) {
        return -EINVAL;
    }

    elish_audio_device_t *adev = calloc(1, sizeof(*adev));
    if (!adev) return -ENOMEM;

    pthread_mutex_init(&adev->lock, NULL);
    pthread_mutex_init(&adev->out_pcm_lock, NULL);
    adev->shared_out_fd = -1;
    adev->master_vol = 1.0f;
    adev->voice_vol = 1.0f;

    adev->hw.common.tag = HARDWARE_DEVICE_TAG;
    adev->hw.common.version = AUDIO_DEVICE_API_VERSION_2_0;
    adev->hw.common.module = (hw_module_t *)module;
    adev->hw.common.close = adev_close;

    adev->hw.init_check = adev_init_check;
    adev->hw.set_voice_volume = adev_set_voice_volume;
    adev->hw.set_master_volume = adev_set_master_volume;
    adev->hw.get_master_volume = adev_get_master_volume;
    adev->hw.set_mode = adev_set_mode;
    adev->hw.set_mic_mute = adev_set_mic_mute;
    adev->hw.get_mic_mute = adev_get_mic_mute;
    adev->hw.set_parameters = adev_set_parameters;
    adev->hw.get_parameters = adev_get_parameters;
    adev->hw.get_input_buffer_size = adev_get_input_buffer_size;
    adev->hw.open_output_stream = adev_open_output_stream;
    adev->hw.close_output_stream = adev_close_output_stream;
    adev->hw.open_input_stream = adev_open_input_stream;
    adev->hw.close_input_stream = adev_close_input_stream;
    adev->hw.dump = adev_dump;
    adev->hw.set_master_mute = adev_set_master_mute;
    adev->hw.get_master_mute = adev_get_master_mute;

    *device = &adev->hw.common;
    ALOGI("elish618 mainline ALSA Audio Primary HAL opened");
    return 0;
}

static hw_module_methods_t g_audio_module_methods = {
    .open = adev_open,
};

__attribute__((visibility("default")))
audio_module_t HMI = {
    .common = {
        .tag = HARDWARE_MODULE_TAG,
        .module_api_version = AUDIO_MODULE_API_VERSION_0_1,
        .hal_api_version = HARDWARE_HAL_API_VERSION,
        .id = AUDIO_HARDWARE_MODULE_ID,
        .name = "Xiaomi elish Linux 6.18.32 Mainline ALSA Audio HAL",
        .author = "elish-6.18.32",
        .methods = &g_audio_module_methods,
        .dso = NULL,
        .reserved = {0},
    },
};
