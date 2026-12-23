/*
 * alsa_mixer_pcm.c — 主线 ALSA 控制面 (`/dev/snd/controlC0`) 路由与 PCM (`/dev/snd/pcmC0D*`) 底层辅助函数
 */

#include "audio_hal_internal.h"
#include <sys/system_properties.h>

static pthread_mutex_t g_mixer_lock = PTHREAD_MUTEX_INITIALIZER;
static int ctl_set_int(int cfd, const char *name, long val) {
    struct snd_ctl_elem_info info;
    memset(&info, 0, sizeof(info));
    info.id.iface = SNDRV_CTL_ELEM_IFACE_MIXER;
    strncpy((char *)info.id.name, name, sizeof(info.id.name) - 1);
    if (ioctl(cfd, SNDRV_CTL_IOCTL_ELEM_INFO, &info) < 0) {
        return -1;
    }

    struct snd_ctl_elem_value ev;
    memset(&ev, 0, sizeof(ev));
    ev.id = info.id;

    unsigned int cnt = info.count;
    if (cnt > 16) cnt = 16;

    if (info.type == SNDRV_CTL_ELEM_TYPE_BOOLEAN) {
        for (unsigned int i = 0; i < cnt; ++i) {
            ev.value.integer.value[i] = val ? 1 : 0;
        }
    } else if (info.type == SNDRV_CTL_ELEM_TYPE_INTEGER) {
        long clamped = val;
        if (clamped < info.value.integer.min) clamped = info.value.integer.min;
        if (clamped > info.value.integer.max) clamped = info.value.integer.max;
        for (unsigned int i = 0; i < cnt; ++i) {
            ev.value.integer.value[i] = clamped;
        }
    } else {
        return -1;
    }

    return ioctl(cfd, SNDRV_CTL_IOCTL_ELEM_WRITE, &ev);
}

static int ctl_set_enum_str(int cfd, const char *name, const char *item_name) {
    struct snd_ctl_elem_info info;
    memset(&info, 0, sizeof(info));
    info.id.iface = SNDRV_CTL_ELEM_IFACE_MIXER;
    strncpy((char *)info.id.name, name, sizeof(info.id.name) - 1);
    if (ioctl(cfd, SNDRV_CTL_IOCTL_ELEM_INFO, &info) < 0 ||
        info.type != SNDRV_CTL_ELEM_TYPE_ENUMERATED) {
        return -1;
    }

    unsigned int items = info.value.enumerated.items;
    unsigned int matched = UINT_MAX;
    for (unsigned int idx = 0; idx < items; ++idx) {
        struct snd_ctl_elem_info q = info;
        q.value.enumerated.item = idx;
        if (ioctl(cfd, SNDRV_CTL_IOCTL_ELEM_INFO, &q) == 0 &&
            strcmp(q.value.enumerated.name, item_name) == 0) {
            matched = idx;
            break;
        }
    }
    if (matched == UINT_MAX) return -1;

    struct snd_ctl_elem_value ev;
    memset(&ev, 0, sizeof(ev));
    ev.id = info.id;
    unsigned int cnt = info.count > 8 ? 8 : info.count;
    for (unsigned int i = 0; i < cnt; ++i) {
        ev.value.enumerated.item[i] = matched;
    }
    return ioctl(cfd, SNDRV_CTL_IOCTL_ELEM_WRITE, &ev);
}

/* K81A 的静态/动态覆盖表分别定义模拟和数字增益。路由切换先断开旧通路，
 * 配置好目标增益再接通，避免耳机初始化期间误开外放。 */
int configure_playback_route(bool headphone, audio_mode_t mode) {
    pthread_mutex_lock(&g_mixer_lock);
    int fd = open("/dev/snd/controlC0", O_RDWR | O_CLOEXEC);
    int rc = 0;
    if (fd < 0) {
        rc = -errno;
        goto done;
    }
    if (headphone) {
        const int gain = mode == AUDIO_MODE_IN_CALL || mode == AUDIO_MODE_IN_COMMUNICATION ? 16 : 20;
        rc |= ctl_set_int(fd, "TERT_MI2S_RX Audio Mixer MultiMedia1", 0);
        rc |= ctl_set_enum_str(fd, "RX_MACRO RX0 MUX", "AIF1_PB");
        rc |= ctl_set_enum_str(fd, "RX_MACRO RX1 MUX", "AIF1_PB");
        rc |= ctl_set_enum_str(fd, "RX INT0_1 MIX1 INP0", "RX0");
        rc |= ctl_set_enum_str(fd, "RX INT1_1 MIX1 INP0", "RX1");
        rc |= ctl_set_enum_str(fd, "RX INT0 DEM MUX", "CLSH_DSM_OUT");
        rc |= ctl_set_enum_str(fd, "RX INT1 DEM MUX", "CLSH_DSM_OUT");
        rc |= ctl_set_enum_str(fd, "RX HPH Mode", "CLS_H_LOHIFI");
        rc |= ctl_set_int(fd, "RX_COMP1 Switch", 0);
        rc |= ctl_set_int(fd, "RX_COMP2 Switch", 0);
        rc |= ctl_set_int(fd, "HPHL_COMP Switch", 0);
        rc |= ctl_set_int(fd, "HPHR_COMP Switch", 0);
        rc |= ctl_set_int(fd, "RX_RX0 Digital Volume", 72);
        rc |= ctl_set_int(fd, "RX_RX1 Digital Volume", 72);
        rc |= ctl_set_int(fd, "HPHL Volume", gain);
        rc |= ctl_set_int(fd, "HPHR Volume", gain);
        rc |= ctl_set_int(fd, "HPHL_RDAC Switch", 1);
        rc |= ctl_set_int(fd, "HPHR_RDAC Switch", 1);
        rc |= ctl_set_int(fd, "HPHL Switch", 1);
        rc |= ctl_set_int(fd, "HPHR Switch", 1);
        if (!rc) rc = ctl_set_int(fd, "RX_CODEC_DMA_RX_0 Audio Mixer MultiMedia1", 1);
    } else {
        static const char *const amps[] = {"TRH","TLH","TRL","TLL","BRH","BLH","BLL","BRL"};
        char ready[PROP_VALUE_MAX] = {};
        __system_property_get("vendor.audio.elish.protection.ready", ready);
        const bool protected = !strcmp(ready, "1");
        rc |= ctl_set_int(fd, "RX_CODEC_DMA_RX_0 Audio Mixer MultiMedia1", 0);
        rc |= ctl_set_int(fd, "HPHL Switch", 0);
        rc |= ctl_set_int(fd, "HPHR Switch", 0);
        for (size_t i = 0; i < sizeof(amps) / sizeof(amps[0]); ++i) {
            char name[64];
            snprintf(name, sizeof(name), "%s PCM Source", amps[i]);
            rc |= ctl_set_enum_str(fd, name, protected ? "DSP" : "ASP");
            snprintf(name, sizeof(name), "%s DRE Switch", amps[i]);
            rc |= ctl_set_int(fd, name, 1);
            snprintf(name, sizeof(name), "%s Digital PCM Volume", amps[i]);
            rc |= ctl_set_int(fd, name, 817);
            snprintf(name, sizeof(name), "%s Analog PCM Volume", amps[i]);
            // 原厂 18 档与分扬声器保护参数配套。旧树临时引导仍用已有 ASP 音量。
            rc |= ctl_set_int(fd, name, protected ? 18 : SAFE_CS35L41_ANALOG_GAIN);
        }
        if (!rc) rc = ctl_set_int(fd, "TERT_MI2S_RX Audio Mixer MultiMedia1", 1);
    }
    close(fd);
done:
    pthread_mutex_unlock(&g_mixer_lock);
    return rc ? -EIO : 0;
}

/* 原厂 handset-mic / handset-dmic-endfire / speaker-mic / headset-mic。
 * 主线 PCM 固定两通道，单麦录音只取 DEC0，避免混入另一支麦克风。 */
int configure_capture_route(const elish_stream_in_t *in) {
    const bool headset = in->devices == AUDIO_DEVICE_IN_WIRED_HEADSET;
    const bool back = in->devices == AUDIO_DEVICE_IN_BACK_MIC;
    const bool dual = !headset && !back;
    const bool stereo = in->channel_mask == AUDIO_CHANNEL_IN_STEREO ||
                        in->source == AUDIO_SOURCE_VOICE_COMMUNICATION;
    const int gain = stereo && in->source != AUDIO_SOURCE_VOICE_COMMUNICATION ? 8 : 6;
    pthread_mutex_lock(&g_mixer_lock);
    int fd = open("/dev/snd/controlC0", O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        pthread_mutex_unlock(&g_mixer_lock);
        return -ENODEV;
    }
    int rc = ctl_set_int(fd, "MultiMedia2 Mixer TX_CODEC_DMA_TX_3", 0);
    rc |= ctl_set_int(fd, "ADC1_MIXER Switch", dual);
    rc |= ctl_set_int(fd, "ADC2_MIXER Switch", headset);
    rc |= ctl_set_int(fd, "ADC4_MIXER Switch", !headset);
    rc |= ctl_set_int(fd, "ADC1 Switch", dual);
    rc |= ctl_set_int(fd, "ADC2 Switch", headset);
    rc |= ctl_set_int(fd, "ADC4 Switch", !headset);
    rc |= ctl_set_int(fd, "DEC0_BCS Switch", headset);
    if (headset) {
        rc |= ctl_set_enum_str(fd, "HDR12 MUX", "NO_HDR12");
        rc |= ctl_set_enum_str(fd, "ADC2 MUX", "INP2");
        rc |= ctl_set_int(fd, "ADC2 Volume", 8);
    } else {
        rc |= ctl_set_enum_str(fd, "ADC4 MUX", "INP5");
        rc |= ctl_set_int(fd, "ADC4 Volume", back ? 6 : gain);
        if (dual) rc |= ctl_set_int(fd, "ADC1 Volume", gain);
    }
    rc |= ctl_set_enum_str(fd, "TX DEC0 MUX", "SWR_MIC");
    rc |= ctl_set_enum_str(fd, "TX SMIC MUX0", headset ? "ADC1" : dual && stereo ? "ADC0" : "ADC3");
    rc |= ctl_set_int(fd, "TX_DEC0 Volume", 84);
    rc |= ctl_set_int(fd, "TX_AIF1_CAP Mixer DEC0", 1);
    rc |= ctl_set_int(fd, "TX_AIF1_CAP Mixer DEC1", dual);
    if (dual) {
        rc |= ctl_set_enum_str(fd, "TX DEC1 MUX", "SWR_MIC");
        rc |= ctl_set_enum_str(fd, "TX SMIC MUX1", stereo ? "ADC3" : "ADC0");
        rc |= ctl_set_int(fd, "TX_DEC1 Volume", 84);
    }
    if (!rc) rc = ctl_set_int(fd, "MultiMedia2 Mixer TX_CODEC_DMA_TX_3", 1);
    close(fd);
    pthread_mutex_unlock(&g_mixer_lock);
    return rc ? -EIO : 0;
}

static void param_init_any(struct snd_pcm_hw_params *p) {
    memset(p, 0, sizeof(*p));
    for (int i = 0; i <= (SNDRV_PCM_HW_PARAM_LAST_MASK - SNDRV_PCM_HW_PARAM_FIRST_MASK); ++i) {
        p->masks[i].bits[0] = ~0U;
        p->masks[i].bits[1] = ~0U;
    }
    for (int i = 0; i <= (SNDRV_PCM_HW_PARAM_LAST_INTERVAL - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL); ++i) {
        p->intervals[i].min = 0;
        p->intervals[i].max = ~0U;
    }
    p->rmask = ~0U;
    p->cmask = 0;
    p->info = ~0U;
}

static void param_set_mask(struct snd_pcm_hw_params *p, int var, unsigned int bit) {
    struct snd_mask *m = &p->masks[var - SNDRV_PCM_HW_PARAM_FIRST_MASK];
    memset(m, 0, sizeof(*m));
    m->bits[bit >> 5] |= (1U << (bit & 31U));
}

static void param_set_int(struct snd_pcm_hw_params *p, int var, unsigned int val) {
    struct snd_interval *iv = &p->intervals[var - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
    memset(iv, 0, sizeof(*iv));
    iv->min = val;
    iv->max = val;
    iv->integer = 1;
}

int open_alsa_pcm(const char *devnode, bool is_capture) {

    int flags = O_RDWR | O_CLOEXEC | (is_capture ? O_NONBLOCK : 0);
    int fd = open(devnode, flags);
    if (fd < 0) return -1;

    struct snd_pcm_hw_params hwp;
    param_init_any(&hwp);
    param_set_mask(&hwp, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
    param_set_mask(&hwp, SNDRV_PCM_HW_PARAM_FORMAT, SNDRV_PCM_FORMAT_S16_LE);
    param_set_mask(&hwp, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
    param_set_int(&hwp, SNDRV_PCM_HW_PARAM_CHANNELS, HW_CHANNELS);
    param_set_int(&hwp, SNDRV_PCM_HW_PARAM_RATE, HW_RATE);
    param_set_int(&hwp, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, HW_PERIOD_FRAMES);
    param_set_int(&hwp, SNDRV_PCM_HW_PARAM_PERIODS, HW_PERIOD_COUNT);
    param_set_int(&hwp, SNDRV_PCM_HW_PARAM_BUFFER_SIZE, HW_BUFFER_FRAMES);

    if (ioctl(fd, SNDRV_PCM_IOCTL_HW_PARAMS, &hwp) < 0) {
        ALOGW("SNDRV_PCM_IOCTL_HW_PARAMS(%s) failed: %s", devnode, strerror(errno));
        close(fd);
        return -1;
    }

    struct snd_pcm_sw_params swp;
    memset(&swp, 0, sizeof(swp));
    swp.tstamp_mode = SNDRV_PCM_TSTAMP_ENABLE;
    if (!is_capture) {
        // 内核只在 proto >= 2.0.12 时读取 tstamp_type，否则仍返回实时时钟。
        swp.proto = SNDRV_PCM_VERSION;
        swp.tstamp_type = SNDRV_PCM_TSTAMP_TYPE_MONOTONIC;
    }
    swp.period_step = 1;
    swp.avail_min = HW_PERIOD_FRAMES;
    swp.start_threshold = is_capture ? 1 : (HW_PERIOD_FRAMES * 3U);
    swp.stop_threshold = HW_BUFFER_FRAMES;
    swp.xfer_align = 1;

    if (ioctl(fd, SNDRV_PCM_IOCTL_SW_PARAMS, &swp) < 0) goto failed;
    if (!is_capture && swp.boundary > 0) {
        /* 启用 ALSA 连续静音回填边界模式，防止 QDSP6 首周期锁存或短音效间隔触发 XRUN 断开 ADSP 会话 */
        swp.stop_threshold = swp.boundary;
        swp.silence_threshold = 0;
        swp.silence_size = swp.boundary;
        if (ioctl(fd, SNDRV_PCM_IOCTL_SW_PARAMS, &swp) < 0) goto failed;
    }
    if (ioctl(fd, SNDRV_PCM_IOCTL_PREPARE, 0) < 0) {
        ALOGW("SNDRV_PCM_IOCTL_PREPARE(%s) failed: %s", devnode, strerror(errno));
        close(fd);
        return -1;
    }

    if (!is_capture) {
        /* 预填 2 个周期静音帧 (1920 frames < start_threshold 2880)，使首包真实音频触发 START 时拥有充足前导余量 */
        int16_t prefill[HW_PERIOD_FRAMES * 2U * HW_CHANNELS];
        memset(prefill, 0, sizeof(prefill));
        struct snd_xferi xfer;
        memset(&xfer, 0, sizeof(xfer));
        xfer.buf = prefill;
        xfer.frames = HW_PERIOD_FRAMES * 2U;
        if (ioctl(fd, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &xfer) < 0 ||
            xfer.result != (snd_pcm_sframes_t)xfer.frames) goto failed;
    }

    ALOGI("Opened ALSA PCM %s (%uHz %uch S16_LE)", devnode, HW_RATE, HW_CHANNELS);
    return fd;
failed:
    close(fd);
    return -1;
}
