/*
 * jarvis-vqe-android — нативный Android 9 захват 8-кан. PDM микрофонов + 2-кан. loopback
 * через libtinyalsa.so и Yandex VQE (libyandex_vqe.so) для работы YaJarvis без Алисы.
 *
 * Отдаёт очищенный канал vqe_0 (16 кГц mono s16le) пакетами по 320 байт (10 мс) в Unix DGRAM
 * сокет (--mic-sock), принимает команды управления (JSON) на --ctl-sock, и при проигрывании
 * системного звука без AirPlay/Spotify обновляет спектр в /data/local/tmp/audio-viz.shm.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define DEFAULT_MIC_SOCK "/data/local/tmp/jarvisd/mic.sock"
#define DEFAULT_CTL_SOCK "/data/local/tmp/jarvisd/vqe.ctl"
#define DEFAULT_NO_AEC_FLAG "/data/opt/jarvisd/vqe-no-aec"
#define DEFAULT_MODELS "/data/quasar_1149/vqe_models"
#define AUDIO_VIZ_SHM_PATH "/data/local/tmp/audio-viz.shm"
#define AUDIO_VIZ_MAGIC 0x5956495Au
#define AUDIO_VIZ_NUM_BANDS 25
#define AUDIO_SRC_NONE 0u
#define AUDIO_SRC_SPEAKER 3u

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t seq;
    uint32_t active_source;
    uint64_t updated_ms;
    uint32_t sample_rate;
    uint8_t bands[AUDIO_VIZ_NUM_BANDS];
    uint8_t peak_rms;
    uint8_t pad[2];
} AudioVizShm;

/* AOSP Android 9 tinyalsa struct pcm_config */
struct pcm_config {
    unsigned int channels;
    unsigned int rate;
    unsigned int period_size;
    unsigned int period_count;
    unsigned int format; /* 0 = PCM_FORMAT_S16_LE */
    unsigned int start_threshold;
    unsigned int stop_threshold;
    unsigned int silence_threshold;
    unsigned int silence_size;
    unsigned int avail_min;
};

#define PCM_IN 0x10000000u
#define PCM_FORMAT_S16_LE 0u

struct pcm;

/* libyandex_vqe.so symbols */
static void *(*vqe_cfg_preset)(const char *, void **);
static void (*vqe_cfg_free)(void *);
static uint32_t (*vqe_cfg_mics)(void *);
static int32_t (*vqe_cfg_speakers)(void *);
static uint32_t (*vqe_cfg_in_rate)(void *);
static uint32_t (*vqe_cfg_out_rate)(void *);
static int32_t (*vqe_cfg_in_chunk)(void *);
static void *(*vqe_create)(void *, void **);
static void (*vqe_free)(void *);
static void *(*vqe_process)(void *, const float *, size_t, const float *, size_t);
static void *(*vqe_get_out)(void *, unsigned int, unsigned int, const float **, size_t *);
static void *(*vqe_get_doa)(void *, int32_t *);
static void *(*vqe_get_zone)(void *, uint32_t *);
static void *(*vqe_get_omni)(void *, uint32_t *);
static void *(*vqe_get_health)(void *, const float **, size_t *);
static void *(*vqe_get_shift)(void *, uint8_t[3], int32_t[3]);
static void *(*vqe_set_asr)(void *, uint8_t);
static void *(*vqe_set_vol)(void *, int32_t);
static void *(*vqe_is_degraded)(void *, uint8_t *);
static const char *(*vqe_err_msg)(void *);
static void (*vqe_err_free)(void *);

/* libtinyalsa.so symbols */
static struct pcm *(*t_pcm_open)(unsigned int card, unsigned int device, unsigned int flags, const struct pcm_config *config);
static int (*t_pcm_is_ready)(const struct pcm *pcm);
static int (*t_pcm_read)(struct pcm *pcm, void *data, unsigned int count);
static int (*t_pcm_close)(struct pcm *pcm);
static const char *(*t_pcm_get_error)(const struct pcm *pcm);
static unsigned int (*t_pcm_frames_to_bytes)(const struct pcm *pcm, unsigned int frames);

static volatile sig_atomic_t g_stop = 0;

static void on_sig(int s) {
    (void)s;
    g_stop = 1;
}

static uint64_t mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000LL);
}

#define LOAD_SYM(lib, var, name)                                     \
    do {                                                             \
        *(void **)&(var) = dlsym((lib), (name));                     \
        if (!(var)) {                                                \
            fprintf(stderr, "vqe-android: no sym %s\n", (name));     \
            return -1;                                               \
        }                                                            \
    } while (0)

static void *dlopen_any(const char *const *paths) {
    for (int i = 0; paths[i]; i++) {
        void *h = dlopen(paths[i], RTLD_NOW | RTLD_LOCAL);
        if (h) return h;
    }
    return NULL;
}

static int load_vqe(void) {
    const char *cands[] = {
        "/data/quasar_1149/libs/libyandex_vqe.so",
        "/system/vendor/quasar/libs/libyandex_vqe.so",
        "/vendor/quasar/libs/libyandex_vqe.so",
        "libyandex_vqe.so",
        NULL
    };
    void *lib = dlopen_any(cands);
    if (!lib) {
        fprintf(stderr, "vqe-android: dlopen libyandex_vqe failed: %s\n", dlerror());
        return -1;
    }
    LOAD_SYM(lib, vqe_cfg_preset, "YandexVqeC_Config_CreateFromPreset");
    LOAD_SYM(lib, vqe_cfg_free, "YandexVqeC_Config_Free");
    LOAD_SYM(lib, vqe_cfg_mics, "YandexVqeC_Config_GetMicsCount");
    LOAD_SYM(lib, vqe_cfg_speakers, "YandexVqeC_Config_GetSpeakersCount");
    LOAD_SYM(lib, vqe_cfg_in_rate, "YandexVqeC_Config_GetInputSamplingRate");
    LOAD_SYM(lib, vqe_cfg_out_rate, "YandexVqeC_Config_GetOutputSamplingRate");
    LOAD_SYM(lib, vqe_cfg_in_chunk, "YandexVqeC_Config_GetInputChunkSize");
    LOAD_SYM(lib, vqe_create, "YandexVqeC_Create");
    LOAD_SYM(lib, vqe_free, "YandexVqeC_Free");
    LOAD_SYM(lib, vqe_process, "YandexVqeC_Process");
    LOAD_SYM(lib, vqe_get_out, "YandexVqeC_GetOutputChannelData");
    LOAD_SYM(lib, vqe_err_msg, "YandexVqeC_Error_GetMessage");
    LOAD_SYM(lib, vqe_err_free, "YandexVqeC_Error_Free");

    *(void **)&vqe_get_doa = dlsym(lib, "YandexVqeC_GetDoa");
    *(void **)&vqe_get_zone = dlsym(lib, "YandexVqeC_GetCurrentActiveZone");
    *(void **)&vqe_get_omni = dlsym(lib, "YandexVqeC_GetOmniMicIndex");
    *(void **)&vqe_get_health = dlsym(lib, "YandexVqeC_GetMicHealthConfidences");
    *(void **)&vqe_get_shift = dlsym(lib, "YandexVqeC_GetMicSpeakShift");
    *(void **)&vqe_set_asr = dlsym(lib, "YandexVqeC_SetASRMode");
    *(void **)&vqe_set_vol = dlsym(lib, "YandexVqeC_SetSpeakerVolume");
    *(void **)&vqe_is_degraded = dlsym(lib, "YandexVqeC_IsDegradationModeEnabled");
    return 0;
}

static int load_tinyalsa(void) {
    const char *cands[] = {
        "/system/lib64/libtinyalsa.so",
        "/vendor/lib64/libtinyalsa.so",
        "libtinyalsa.so",
        NULL
    };
    void *lib = dlopen_any(cands);
    if (!lib) {
        fprintf(stderr, "vqe-android: dlopen libtinyalsa failed: %s\n", dlerror());
        return -1;
    }
    LOAD_SYM(lib, t_pcm_open, "pcm_open");
    LOAD_SYM(lib, t_pcm_is_ready, "pcm_is_ready");
    LOAD_SYM(lib, t_pcm_read, "pcm_read");
    LOAD_SYM(lib, t_pcm_close, "pcm_close");
    LOAD_SYM(lib, t_pcm_get_error, "pcm_get_error");
    LOAD_SYM(lib, t_pcm_frames_to_bytes, "pcm_frames_to_bytes");
    return 0;
}

static void log_vqe_err(const char *what, void *err) {
    if (!err) return;
    const char *m = vqe_err_msg ? vqe_err_msg(err) : "?";
    fprintf(stderr, "vqe-android: %s: %s\n", what, m ? m : "?");
    if (vqe_err_free) vqe_err_free(err);
}

static void *init_vqe(const char *explicit_preset, const char *models_dir,
                      char *chosen, size_t chosen_sz,
                      uint32_t *out_mics, uint32_t *out_spks,
                      uint32_t *out_in_rate, uint32_t *out_out_rate,
                      uint32_t *out_chunk) {
    (void)models_dir;
    const char *presets[5] = {
        explicit_preset,
        "yandexstation_2_rev1",
        "yandexstation_2",
        "yandexmidi",
        NULL
    };

    for (int i = 0; i < 4; i++) {
        const char *p = presets[i];
        if (!p || !*p) continue;
        void *cfg = NULL;
        void *err = vqe_cfg_preset(p, &cfg);
        if (err || !cfg) {
            log_vqe_err("CreateFromPreset", err);
            continue;
        }
        uint32_t mics = vqe_cfg_mics(cfg);
        int32_t spks = vqe_cfg_speakers(cfg);
        uint32_t in_rate = vqe_cfg_in_rate(cfg);
        uint32_t out_rate = vqe_cfg_out_rate(cfg);
        int32_t chunk = vqe_cfg_in_chunk(cfg);
        if (mics == 0 || mics > 16 || spks < 0 || spks > 8 || chunk <= 0 || chunk > 16384) {
            vqe_cfg_free(cfg);
            continue;
        }
        void *vqe = NULL;
        err = vqe_create(cfg, &vqe);
        vqe_cfg_free(cfg);
        if (err || !vqe) {
            log_vqe_err("VqeCreate", err);
            continue;
        }
        snprintf(chosen, chosen_sz, "%s", p);
        *out_mics = mics;
        *out_spks = (uint32_t)spks;
        *out_in_rate = in_rate;
        *out_out_rate = out_rate;
        *out_chunk = (uint32_t)chunk;
        return vqe;
    }
    return NULL;
}

static int do_selftest(const char *preset, const char *models_dir) {
    char chosen[64] = {0};
    uint32_t mics = 0, spks = 0, in_rate = 0, out_rate = 0, chunk = 0;
    void *vqe = init_vqe(preset, models_dir, chosen, sizeof(chosen), &mics, &spks, &in_rate, &out_rate, &chunk);
    if (!vqe) {
        fprintf(stderr, "{\"ok\":false,\"error\":\"init_vqe failed\"}\n");
        return 1;
    }
    float *mic = calloc((size_t)mics * chunk, sizeof(float));
    float *spk = spks ? calloc((size_t)spks * chunk, sizeof(float)) : NULL;
    if (!mic || (spks && !spk)) return 2;

    size_t out_total = 0;
    float peak_vqe = 0.0f;
    float peak_ch[9] = {0}, peak_asr1[9] = {0};
    double rms_sum_a[9] = {0}, rms_sum_b[9] = {0};
    size_t cnt_a[9] = {0}, cnt_b[9] = {0};
    float peak_after_ch6 = 0.0f;
    uint64_t sample_idx = 0;

    for (int phase = 0; phase < 3; phase++) {
        if (phase == 1) {
            if (vqe_set_vol) { void *e = vqe_set_vol(vqe, 0); if (e && vqe_err_free) vqe_err_free(e); }
            if (vqe_set_asr) { void *e = vqe_set_asr(vqe, 1); if (e && vqe_err_free) vqe_err_free(e); }
        } else if (phase == 2) {
            if (vqe_set_asr) { void *e = vqe_set_asr(vqe, 0); if (e && vqe_err_free) vqe_err_free(e); }
            if (vqe_set_vol) { void *e = vqe_set_vol(vqe, 5); if (e && vqe_err_free) vqe_err_free(e); }
        }
        for (int f = 0; f < 10; f++) {
            for (uint32_t i = 0; i < chunk; i++, sample_idx++) {
                float val = 0.15f * sinf(2.0f * (float)M_PI * 1000.0f * (float)sample_idx / (float)in_rate);
                for (uint32_t c = 0; c < mics; c++) mic[(size_t)i * mics + c] = val;
            }
            void *err = vqe_process(vqe, mic, (size_t)mics * chunk, spk ? spk : mic, (size_t)spks * chunk);
            if (err) {
                log_vqe_err("Process", err);
                vqe_free(vqe);
                free(mic);
                free(spk);
                return 3;
            }
            for (unsigned int t = 2; t <= 8; t++) {
                if (phase == 2 && t != 6) continue;
                const float *out = NULL;
                size_t n = 0;
                err = vqe_get_out(vqe, t, 0, &out, &n);
                if (!err && out && n > 0) {
                    if (phase == 0 && t == 6) out_total += n;
                    for (size_t i = 0; i < n; i++) {
                        float a = fabsf(out[i]);
                        if (phase == 0) {
                            if (a > peak_ch[t]) peak_ch[t] = a;
                            rms_sum_a[t] += (double)out[i] * (double)out[i];
                            cnt_a[t]++;
                            if (t == 6 && a > peak_vqe) peak_vqe = a;
                        } else if (phase == 1) {
                            if (a > peak_asr1[t]) peak_asr1[t] = a;
                            rms_sum_b[t] += (double)out[i] * (double)out[i];
                            cnt_b[t]++;
                        } else if (phase == 2 && t == 6) {
                            if (a > peak_after_ch6) peak_after_ch6 = a;
                        }
                    }
                } else if (err && vqe_err_free) {
                    vqe_err_free(err);
                }
            }
        }
    }
    printf("{\"ok\":true,\"preset\":\"%s\",\"mics\":%u,\"spks\":%u,\"in_rate\":%u,\"out_rate\":%u,\"chunk\":%u,"
           "\"vqe_frames\":%zu,\"peak_vqe\":%.4f,\"peak_after_ch6\":%.4f,\"ch_a\":[",
           chosen, mics, spks, in_rate, out_rate, chunk, out_total, peak_vqe, peak_after_ch6);
    for (int t = 2; t <= 8; t++) {
        double r = cnt_a[t] ? sqrt(rms_sum_a[t] / (double)cnt_a[t]) : -1.0;
        printf("%s{\"t\":%d,\"peak\":%.4f,\"rms\":%.4f}", t > 2 ? "," : "", t, peak_ch[t], r);
    }
    printf("],\"ch_b\":[");
    for (int t = 2; t <= 8; t++) {
        double r = cnt_b[t] ? sqrt(rms_sum_b[t] / (double)cnt_b[t]) : -1.0;
        printf("%s{\"t\":%d,\"peak\":%.4f,\"rms\":%.4f}", t > 2 ? "," : "", t, peak_asr1[t], r);
    }
    printf("]}\n");
    vqe_free(vqe);
    free(mic);
    free(spk);
    return (out_total > 0 && peak_vqe > 0.001f) ? 0 : 4;
}

static const uint32_t STATION_MAX_MIC_MAP[7] = {3, 4, 5, 0, 1, 2, 6};

#define DECIM_TAPS 21

typedef struct {
    float coeff[DECIM_TAPS];
    float hist[8][DECIM_TAPS];
    uint32_t pos[8];
} decim3_fir_t;

static void decim3_fir_init(decim3_fir_t *d) {
    memset(d, 0, sizeof(*d));
    const double fc = 7200.0 / 48000.0;
    const int center = (DECIM_TAPS - 1) / 2;
    double sum = 0.0;
    for (int i = 0; i < DECIM_TAPS; i++) {
        int m = i - center;
        double s = (m == 0) ? (2.0 * fc) : (sin(2.0 * M_PI * fc * (double)m) / (M_PI * (double)m));
        double w = 0.42 - 0.5 * cos(2.0 * M_PI * (double)i / (double)(DECIM_TAPS - 1))
                        + 0.08 * cos(4.0 * M_PI * (double)i / (double)(DECIM_TAPS - 1));
        d->coeff[i] = (float)(s * w);
        sum += (double)d->coeff[i];
    }
    if (sum > 0.0) {
        float inv_sum = (float)(1.0 / sum);
        for (int i = 0; i < DECIM_TAPS; i++) d->coeff[i] *= inv_sum;
    }
}

static void decim3_fir_chunk(decim3_fir_t *d, const int16_t *raw, uint32_t hw_ch,
                             uint32_t chunk, uint32_t mics, float *mic_out) {
    const float inv16 = 1.0f / 32768.0f;
    uint32_t nch = (mics <= 8u) ? mics : 8u;
    for (uint32_t i = 0; i < chunk; i++) {
        size_t base = (size_t)(i * 3u) * hw_ch;
        for (uint32_t c = 0; c < nch; c++) {
            uint32_t p = d->pos[c];
            for (uint32_t k = 0; k < 3u; k++) {
                d->hist[c][p] = (float)raw[base + (size_t)k * hw_ch + c] * inv16;
                p++;
                if (p == DECIM_TAPS) p = 0;
            }
            d->pos[c] = p;
            float acc = 0.0f;
            for (int t = 0; t < DECIM_TAPS; t++) {
                uint32_t idx = (p + DECIM_TAPS - 1u - (uint32_t)t) % DECIM_TAPS;
                acc += d->hist[c][idx] * d->coeff[t];
            }
            uint32_t dst_ch = (mics == 7u) ? STATION_MAX_MIC_MAP[c] : c;
            mic_out[(size_t)i * mics + dst_ch] = acc;
        }
        for (uint32_t c = nch; c < mics; c++) {
            mic_out[(size_t)i * mics + c] = 0.0f;
        }
    }
}

static void mic_map_1x_chunk(const int16_t *raw, uint32_t hw_ch,
                             uint32_t chunk, uint32_t mics, float *mic_out) {
    const float inv16 = 1.0f / 32768.0f;
    for (uint32_t i = 0; i < chunk; i++) {
        for (uint32_t c = 0; c < mics; c++) {
            uint32_t dst_ch = (mics == 7u && c < 7u) ? STATION_MAX_MIC_MAP[c] : c;
            mic_out[(size_t)i * mics + dst_ch] = (float)raw[(size_t)i * hw_ch + c] * inv16;
        }
    }
}

static int16_t f32_to_s16(float x);

static void decim3_fir_stereo(decim3_fir_t *d, const int16_t *raw48,
                              uint32_t out_frames, int16_t *out16) {
    const float inv16 = 1.0f / 32768.0f;
    for (uint32_t i = 0; i < out_frames; i++) {
        size_t base = (size_t)(i * 3u) * 2u;
        for (uint32_t c = 0; c < 2u; c++) {
            uint32_t p = d->pos[c];
            for (uint32_t k = 0; k < 3u; k++) {
                d->hist[c][p] = (float)raw48[base + (size_t)k * 2u + c] * inv16;
                p++;
                if (p == DECIM_TAPS) p = 0;
            }
            d->pos[c] = p;
            float acc = 0.0f;
            for (int t = 0; t < DECIM_TAPS; t++) {
                uint32_t idx = (p + DECIM_TAPS - 1u - (uint32_t)t) % DECIM_TAPS;
                acc += d->hist[c][idx] * d->coeff[t];
            }
            out16[(size_t)i * 2u + c] = f32_to_s16(acc);
        }
    }
}

static int do_diag(const char *preset, const char *models_dir) {
    char chosen[64] = {0};
    uint32_t mics = 0, spks = 0, in_rate = 0, out_rate = 0, chunk = 0;
    void *vqe = init_vqe(preset, models_dir, chosen, sizeof(chosen), &mics, &spks, &in_rate, &out_rate, &chunk);
    if (!vqe) {
        fprintf(stderr, "{\"ok\":false,\"error\":\"init_vqe failed\"}\n");
        return 1;
    }
    const unsigned int hw_ch = (mics > 8) ? mics : 8u;
    int16_t *raw = malloc((size_t)chunk * 3u * hw_ch * sizeof(int16_t));
    float *mic = malloc((size_t)chunk * mics * sizeof(float));
    float *spk = spks ? calloc((size_t)chunk * spks, sizeof(float)) : NULL;
    if (!raw || !mic || (spks && !spk)) return 2;

    struct pcm_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.channels = hw_ch;
    cfg.rate = 48000u;
    cfg.period_size = chunk * 3u;
    cfg.period_count = 4;
    cfg.format = PCM_FORMAT_S16_LE;
    uint32_t decim = 3u;
    struct pcm *pcm = t_pcm_open(0, 1, PCM_IN, &cfg);
    if (!pcm || !t_pcm_is_ready(pcm)) {
        if (pcm) t_pcm_close(pcm);
        cfg.rate = in_rate;
        cfg.period_size = chunk;
        decim = 1u;
        pcm = t_pcm_open(0, 1, PCM_IN, &cfg);
    }
    if (!pcm || !t_pcm_is_ready(pcm)) {
        fprintf(stderr, "{\"ok\":false,\"error\":\"pcm_open(0,1) failed\"}\n");
        if (pcm) t_pcm_close(pcm);
        vqe_free(vqe);
        free(raw); free(mic); free(spk);
        return 3;
    }

    double raw_sum[8] = {0};
    double raw_peak[8] = {0};
    uint64_t raw_cnt = 0;
    double vqe0_sum[2] = {0}, vqe1_sum0 = 0;
    double vqe0_peak[2] = {0}, vqe1_peak0 = 0;
    uint64_t vqe0_cnt[2] = {0}, vqe1_cnt0 = 0;
    decim3_fir_t fir;
    decim3_fir_init(&fir);

    /* Пропускаем первые 4 чанка (~256 мс) — аппаратный стартовый щелчок PDM при открытии + разогрев FIR */
    for (int w = 0; w < 4; w++) {
        uint32_t hw_frames = chunk * decim;
        unsigned int need = t_pcm_frames_to_bytes(pcm, hw_frames);
        if (t_pcm_read(pcm, raw, need) != 0) break;
        if (decim == 3u) {
            decim3_fir_chunk(&fir, raw, hw_ch, chunk, mics, mic);
        }
    }

    for (int phase = 0; phase < 2; phase++) {
        if (phase == 1 && vqe_set_asr) {
            void *err = vqe_set_asr(vqe, 1);
            if (err && vqe_err_free) vqe_err_free(err);
        }
        for (int f = 0; f < 16; f++) {
            uint32_t hw_frames = chunk * decim;
            unsigned int need = t_pcm_frames_to_bytes(pcm, hw_frames);
            if (t_pcm_read(pcm, raw, need) != 0) break;
            if (phase == 0) {
                for (uint32_t i = 0; i < hw_frames; i++) {
                    for (unsigned int c = 0; c < 8 && c < hw_ch; c++) {
                        double s = (double)raw[(size_t)i * hw_ch + c];
                        raw_sum[c] += s * s;
                        if (fabs(s) > raw_peak[c]) raw_peak[c] = fabs(s);
                    }
                }
                raw_cnt += hw_frames;
            }
            if (decim == 3u) {
                decim3_fir_chunk(&fir, raw, hw_ch, chunk, mics, mic);
            } else {
                mic_map_1x_chunk(raw, hw_ch, chunk, mics, mic);
            }
            void *err = vqe_process(vqe, mic, (size_t)mics * chunk, spk ? spk : mic, (size_t)spks * chunk);
            if (err) { log_vqe_err("Process", err); continue; }
            const float *out = NULL;
            size_t n = 0;
            err = vqe_get_out(vqe, 6, 0, &out, &n);
            if (!err && out && n > 0) {
                for (size_t i = 0; i < n; i++) {
                    double v = (double)out[i] * 32768.0;
                    vqe0_sum[phase] += v * v;
                    if (fabs(v) > vqe0_peak[phase]) vqe0_peak[phase] = fabs(v);
                }
                vqe0_cnt[phase] += n;
            } else if (err && vqe_err_free) vqe_err_free(err);

            if (phase == 0) {
                const float *out1 = NULL;
                size_t n1 = 0;
                err = vqe_get_out(vqe, 1, 0, &out1, &n1);
                if (!err && out1 && n1 > 0) {
                    for (size_t i = 0; i < n1; i++) {
                        double v = (double)out1[i] * 32768.0;
                        vqe1_sum0 += v * v;
                        if (fabs(v) > vqe1_peak0) vqe1_peak0 = fabs(v);
                    }
                    vqe1_cnt0 += n1;
                } else if (err && vqe_err_free) vqe_err_free(err);
            }
        }
    }

    int32_t doa = -1;
    uint32_t omni = 0;
    uint8_t deg = 0;
    if (vqe_get_doa) { void *e = vqe_get_doa(vqe, &doa); if (e && vqe_err_free) vqe_err_free(e); }
    if (vqe_get_omni) { void *e = vqe_get_omni(vqe, &omni); if (e && vqe_err_free) vqe_err_free(e); }
    if (vqe_is_degraded) { void *e = vqe_is_degraded(vqe, &deg); if (e && vqe_err_free) vqe_err_free(e); }
    const float *hp = NULL;
    size_t hn = 0;
    if (vqe_get_health) { void *e = vqe_get_health(vqe, &hp, &hn); if (e && vqe_err_free) vqe_err_free(e); }

    printf("{\"preset\":\"%s\",\"hw_rate\":%u,\"decim\":%u,\"raw_ch_rms\":[", chosen, cfg.rate, decim);
    for (int c = 0; c < 8; c++) printf("%s%.1f", c ? "," : "", raw_cnt ? sqrt(raw_sum[c] / (double)raw_cnt) : 0.0);
    printf("],\"raw_ch_peak\":[");
    for (int c = 0; c < 8; c++) printf("%s%.0f", c ? "," : "", raw_peak[c]);
    printf("],\"vqe0_rms_asr0\":%.1f,\"vqe0_peak_asr0\":%.1f,\"vqe0_rms_asr1\":%.1f,\"vqe0_peak_asr1\":%.1f,"
           "\"vqe1_rms_asr0\":%.1f,\"vqe1_peak_asr0\":%.1f,\"degraded\":%s,\"omni_mic\":%u,\"doa_deg\":%d,\"health\":[",
           vqe0_cnt[0] ? sqrt(vqe0_sum[0] / (double)vqe0_cnt[0]) : 0.0, vqe0_peak[0],
           vqe0_cnt[1] ? sqrt(vqe0_sum[1] / (double)vqe0_cnt[1]) : 0.0, vqe0_peak[1],
           vqe1_cnt0 ? sqrt(vqe1_sum0 / (double)vqe1_cnt0) : 0.0, vqe1_peak0,
           deg ? "true" : "false", (unsigned)omni, (int)doa);
    for (size_t i = 0; i < hn; i++) printf("%s%.3f", i ? "," : "", hp[i]);
    printf("]}\n");

    t_pcm_close(pcm);
    vqe_free(vqe);
    free(raw); free(mic); free(spk);
    return 0;
}

/* ---------------- Speaker Loopback Thread + Visualizer SHM ---------------- */

#define SPK_RING_FRAMES 8192u /* 512 ms @ 16 kHz, power of 2 */
#define SPK_RING_MASK (SPK_RING_FRAMES - 1u)

typedef struct {
    pthread_mutex_t mu;
    int16_t ring[SPK_RING_FRAMES * 2u];
    uint32_t rd;
    uint32_t wr;
    uint32_t count;
    uint32_t cap_frames;
    uint32_t rate;
    int ready;
    uint64_t updated_ms;
    uint64_t overruns;
    uint64_t underruns;
} SpkState;

static void wait_spk_ready(SpkState *ss, int max_wait_ms) {
    for (int i = 0; i < max_wait_ms / 10; i++) {
        pthread_mutex_lock(&ss->mu);
        int r = ss->ready;
        pthread_mutex_unlock(&ss->mu);
        if (r || g_stop) break;
        usleep(10000);
    }
}

#define AEC_DLY_CAP 8192u
#define AEC_DLY_MASK (AEC_DLY_CAP - 1u)
#define AEC_MAX_DELAY 1536 /* 96 ms @ 16 kHz */

typedef struct {
    uint32_t mics;
    int16_t *spk_dly;
    float *mic_dly;
    float *mic_out;
    uint32_t spk_rd;
    uint32_t spk_wr;
    uint32_t mic_rd;
    uint32_t mic_wr;
    int mic_delay;
    int spk_delay;
    int auto_enabled;
    int stable_cnt;
    int32_t prev_shift;
    int adjusts;
    uint64_t last_adj_frame;
} AecAlign;

static int aec_align_init(AecAlign *al, uint32_t mics, uint32_t chunk, int init_spk_delay, int auto_enabled) {
    memset(al, 0, sizeof(*al));
    al->mics = mics;
    al->auto_enabled = auto_enabled;
    al->spk_dly = calloc((size_t)AEC_DLY_CAP * 2u, sizeof(int16_t));
    al->mic_dly = calloc((size_t)AEC_DLY_CAP * mics, sizeof(float));
    al->mic_out = malloc((size_t)chunk * mics * sizeof(float));
    if (!al->spk_dly || !al->mic_dly || !al->mic_out) {
        free(al->spk_dly);
        free(al->mic_dly);
        free(al->mic_out);
        memset(al, 0, sizeof(*al));
        return -1;
    }
    if (init_spk_delay > 4096) init_spk_delay = 4096;
    if (init_spk_delay < -4096) init_spk_delay = -4096;
    if (init_spk_delay > 0) {
        al->spk_delay = init_spk_delay;
        al->spk_wr = (uint32_t)init_spk_delay;
    } else if (init_spk_delay < 0) {
        al->mic_delay = -init_spk_delay;
        al->mic_wr = (uint32_t)(-init_spk_delay);
    }
    return 0;
}

static void aec_align_free(AecAlign *al) {
    free(al->spk_dly);
    free(al->mic_dly);
    free(al->mic_out);
    memset(al, 0, sizeof(*al));
}

static void aec_align_reset(AecAlign *al) {
    memset(al->spk_dly, 0, (size_t)AEC_DLY_CAP * 2u * sizeof(int16_t));
    memset(al->mic_dly, 0, (size_t)AEC_DLY_CAP * al->mics * sizeof(float));
    al->spk_rd = 0;
    al->spk_wr = (uint32_t)al->spk_delay;
    al->mic_rd = 0;
    al->mic_wr = (uint32_t)al->mic_delay;
    al->stable_cnt = 0;
    al->prev_shift = 0;
    al->adjusts = 0;
    al->last_adj_frame = 0;
}

static const float *aec_align_apply(AecAlign *al, const float *mic_in, int16_t *spk_io, uint32_t chunk) {
    for (uint32_t i = 0; i < chunk; i++) {
        uint32_t w = al->spk_wr & AEC_DLY_MASK;
        al->spk_dly[(size_t)w * 2u + 0u] = spk_io[(size_t)i * 2u + 0u];
        al->spk_dly[(size_t)w * 2u + 1u] = spk_io[(size_t)i * 2u + 1u];
        al->spk_wr = (al->spk_wr + 1u) & AEC_DLY_MASK;
        uint32_t r = al->spk_rd & AEC_DLY_MASK;
        spk_io[(size_t)i * 2u + 0u] = al->spk_dly[(size_t)r * 2u + 0u];
        spk_io[(size_t)i * 2u + 1u] = al->spk_dly[(size_t)r * 2u + 1u];
        al->spk_rd = (al->spk_rd + 1u) & AEC_DLY_MASK;
    }
    for (uint32_t i = 0; i < chunk; i++) {
        uint32_t w = al->mic_wr & AEC_DLY_MASK;
        memcpy(&al->mic_dly[(size_t)w * al->mics], &mic_in[(size_t)i * al->mics], (size_t)al->mics * sizeof(float));
        al->mic_wr = (al->mic_wr + 1u) & AEC_DLY_MASK;
        uint32_t r = al->mic_rd & AEC_DLY_MASK;
        memcpy(&al->mic_out[(size_t)i * al->mics], &al->mic_dly[(size_t)r * al->mics], (size_t)al->mics * sizeof(float));
        al->mic_rd = (al->mic_rd + 1u) & AEC_DLY_MASK;
    }
    return al->mic_out;
}

static void aec_align_observe(AecAlign *al, void *vqe, uint64_t frame_idx) {
    if (!al->auto_enabled || !vqe_get_shift || al->adjusts >= 3) return;
    if (frame_idx < 8 || (al->last_adj_frame > 0 && (frame_idx - al->last_adj_frame) < 40)) return;
    uint8_t sv[3] = {0, 0, 0};
    int32_t sh[3] = {0, 0, 0};
    void *e = vqe_get_shift(vqe, sv, sh);
    if (e) {
        if (vqe_err_free) vqe_err_free(e);
        al->stable_cnt = 0;
        return;
    }
    if (!sv[0] || abs((int)sh[0]) <= 128 || abs((int)sh[0]) > 2048) {
        al->stable_cnt = 0;
        return;
    }
    if (al->stable_cnt == 0 || abs((int)(sh[0] - al->prev_shift)) <= 64) {
        al->stable_cnt++;
    } else {
        al->stable_cnt = 1;
    }
    al->prev_shift = sh[0];
    if (al->stable_cnt < 4) return;

    int net = (al->mic_delay - al->spk_delay) - (int)sh[0];
    if (net > AEC_MAX_DELAY) net = AEC_MAX_DELAY;
    if (net < -AEC_MAX_DELAY) net = -AEC_MAX_DELAY;
    int new_mic = (net > 0) ? net : 0;
    int new_spk = (net < 0) ? -net : 0;
    al->stable_cnt = 0;
    if (abs(new_mic - al->mic_delay) <= 64 && abs(new_spk - al->spk_delay) <= 64) return;

    al->mic_delay = new_mic;
    al->spk_delay = new_spk;
    al->mic_rd = (al->mic_wr - (uint32_t)new_mic) & AEC_DLY_MASK;
    al->spk_rd = (al->spk_wr - (uint32_t)new_spk) & AEC_DLY_MASK;
    al->adjusts++;
    al->last_adj_frame = frame_idx;
    fprintf(stderr, "jarvis-vqe-android: aec align shift=%d -> mic_delay=%d spk_delay=%d\n",
            (int)sh[0], al->mic_delay, al->spk_delay);
}

static void spk_ring_reset(SpkState *ss) {
    pthread_mutex_lock(&ss->mu);
    ss->rd = 0;
    ss->wr = 0;
    ss->count = 0;
    pthread_mutex_unlock(&ss->mu);
}

static void spk_ring_push(SpkState *ss, const int16_t *stereo, uint32_t frames, uint64_t now_ms) {
    pthread_mutex_lock(&ss->mu);
    uint32_t max_keep = ss->cap_frames * 3u;
    if (max_keep > SPK_RING_FRAMES) max_keep = SPK_RING_FRAMES;
    if (frames > SPK_RING_FRAMES) {
        stereo += (size_t)(frames - SPK_RING_FRAMES) * 2u;
        frames = SPK_RING_FRAMES;
        ss->overruns++;
    }
    if (ss->count + frames > SPK_RING_FRAMES) {
        uint32_t drop = (ss->count + frames) - SPK_RING_FRAMES;
        ss->rd = (ss->rd + drop) & SPK_RING_MASK;
        ss->count -= drop;
        ss->overruns++;
    }
    for (uint32_t i = 0; i < frames; i++) {
        uint32_t idx = ss->wr & SPK_RING_MASK;
        ss->ring[(size_t)idx * 2u + 0u] = stereo[(size_t)i * 2u + 0u];
        ss->ring[(size_t)idx * 2u + 1u] = stereo[(size_t)i * 2u + 1u];
        ss->wr = (ss->wr + 1u) & SPK_RING_MASK;
    }
    ss->count += frames;
    if (max_keep > 0 && ss->count > max_keep) {
        uint32_t target = ss->cap_frames * 2u;
        if (target > max_keep) target = max_keep;
        uint32_t drop = ss->count - target;
        ss->rd = (ss->rd + drop) & SPK_RING_MASK;
        ss->count = target;
        ss->overruns++;
    }
    ss->updated_ms = now_ms;
    pthread_mutex_unlock(&ss->mu);
}

static uint32_t spk_ring_pop(SpkState *ss, int16_t *dst, uint32_t need) {
    pthread_mutex_lock(&ss->mu);
    if (ss->count > need * 3u) {
        uint32_t target = need * 2u;
        uint32_t drop = ss->count - target;
        ss->rd = (ss->rd + drop) & SPK_RING_MASK;
        ss->count = target;
        ss->overruns++;
    }
    uint32_t avail = (ss->count < need) ? ss->count : need;
    for (uint32_t i = 0; i < avail; i++) {
        uint32_t idx = ss->rd & SPK_RING_MASK;
        dst[(size_t)i * 2u + 0u] = ss->ring[(size_t)idx * 2u + 0u];
        dst[(size_t)i * 2u + 1u] = ss->ring[(size_t)idx * 2u + 1u];
        ss->rd = (ss->rd + 1u) & SPK_RING_MASK;
    }
    ss->count -= avail;
    if (avail < need) {
        memset(dst + (size_t)avail * 2u, 0, (size_t)(need - avail) * 2u * sizeof(int16_t));
        ss->underruns++;
    }
    pthread_mutex_unlock(&ss->mu);
    return avail;
}

#define VIZ_FFT_N 512

typedef struct {
    int inited;
    uint32_t eff_rate;
    uint64_t last_push_ms;
    float agc_env;
    float hann[VIZ_FFT_N];
    float cos_tab[VIZ_FFT_N / 2];
    float sin_tab[VIZ_FFT_N / 2];
    int bitrev[VIZ_FFT_N];
    int bin_lo[AUDIO_VIZ_NUM_BANDS];
    int bin_hi[AUDIO_VIZ_NUM_BANDS];
    float sample_ring[VIZ_FFT_N];
    int ring_have;
    float smooth_bands[AUDIO_VIZ_NUM_BANDS];
    float re[VIZ_FFT_N];
    float im[VIZ_FFT_N];
} VizFftState;

static void viz_fft_init(VizFftState *v) {
    memset(v, 0, sizeof(*v));
    v->inited = 1;
    v->agc_env = 0.05f;
    for (int i = 0; i < VIZ_FFT_N; i++) {
        v->hann[i] = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * (float)i / (float)(VIZ_FFT_N - 1));
        int r = 0;
        for (int b = 0; b < 9; b++) r = (r << 1) | ((i >> b) & 1);
        v->bitrev[i] = r;
    }
    for (int i = 0; i < VIZ_FFT_N / 2; i++) {
        float ang = -2.0f * (float)M_PI * (float)i / (float)VIZ_FFT_N;
        v->cos_tab[i] = cosf(ang);
        v->sin_tab[i] = sinf(ang);
    }
}

static void viz_fft_update_bins(VizFftState *v, uint32_t eff_rate) {
    if (eff_rate < 8000u) eff_rate = 16000u;
    if (v->eff_rate == eff_rate) return;
    v->eff_rate = eff_rate;
    double fmin = 45.0;
    double fmax = (double)eff_rate * 0.40;
    if (fmax > 10000.0) fmax = 10000.0;
    for (int i = 0; i < AUDIO_VIZ_NUM_BANDS; i++) {
        double f0 = fmin * pow(fmax / fmin, (double)i / AUDIO_VIZ_NUM_BANDS);
        double f1 = fmin * pow(fmax / fmin, (double)(i + 1) / AUDIO_VIZ_NUM_BANDS);
        int lo = (int)(f0 * VIZ_FFT_N / (double)eff_rate);
        int hi = (int)(f1 * VIZ_FFT_N / (double)eff_rate);
        if (lo < 1) lo = 1;
        if (hi <= lo) hi = lo + 1;
        if (hi > VIZ_FFT_N / 2) hi = VIZ_FFT_N / 2;
        v->bin_lo[i] = lo;
        v->bin_hi[i] = hi;
    }
}

static void update_viz_shm(VizFftState *v, AudioVizShm *shm, const int16_t *stereo, uint32_t frames, uint32_t rate, uint64_t now_ms) {
    if (!v || !shm || !stereo || frames == 0) return;
    if (!v->inited) viz_fft_init(v);
    if (shm->magic == AUDIO_VIZ_MAGIC && shm->active_source != AUDIO_SRC_NONE && shm->active_source != AUDIO_SRC_SPEAKER) {
        if (now_ms >= shm->updated_ms && (now_ms - shm->updated_ms) < 400) {
            return;
        }
    }

    uint32_t stride = (rate == 48000u) ? 2u : 1u;
    uint32_t eff_rate = rate / stride;
    viz_fft_update_bins(v, eff_rate);

    double energy = 0.0;
    float tmp[VIZ_FFT_N];
    int n_take = 0;
    for (uint32_t i = 0; i < frames; i++) {
        float m = ((float)stereo[i * 2] + (float)stereo[i * 2 + 1]) * (0.5f / 32768.0f);
        energy += (double)m * (double)m;
        if ((i % stride) == 0u) {
            if (n_take < VIZ_FFT_N) {
                tmp[n_take++] = m;
            } else {
                memmove(tmp, tmp + 1, (VIZ_FFT_N - 1) * sizeof(float));
                tmp[VIZ_FFT_N - 1] = m;
            }
        }
    }
    if (n_take > 0) {
        if (n_take >= VIZ_FFT_N) {
            memcpy(v->sample_ring, tmp, sizeof(v->sample_ring));
            v->ring_have = VIZ_FFT_N;
        } else {
            memmove(v->sample_ring, v->sample_ring + n_take, (size_t)(VIZ_FFT_N - n_take) * sizeof(float));
            memcpy(v->sample_ring + (VIZ_FFT_N - n_take), tmp, (size_t)n_take * sizeof(float));
            v->ring_have += n_take;
            if (v->ring_have > VIZ_FFT_N) v->ring_have = VIZ_FFT_N;
        }
    }

    float rms = sqrtf((float)(energy / (double)frames));
    int level = (int)(rms * 650.0f);
    if (level > 255) level = 255;

    if (level > 4 && v->ring_have >= VIZ_FFT_N) {
        if (now_ms >= v->last_push_ms && (now_ms - v->last_push_ms) < 25) {
            return;
        }
        v->last_push_ms = now_ms;

        v->agc_env = fmaxf(rms, v->agc_env * 0.985f);
        if (v->agc_env < 0.012f) v->agc_env = 0.012f;
        float gain = 0.24f / v->agc_env;
        if (gain < 1.0f) gain = 1.0f;
        if (gain > 18.0f) gain = 18.0f;

        for (int i = 0; i < VIZ_FFT_N; i++) {
            v->re[v->bitrev[i]] = v->sample_ring[i] * gain * v->hann[i];
            v->im[i] = 0.0f;
        }
        for (int len = 2; len <= VIZ_FFT_N; len <<= 1) {
            int half = len >> 1;
            int step = VIZ_FFT_N / len;
            for (int i = 0; i < VIZ_FFT_N; i += len) {
                for (int j = 0; j < half; j++) {
                    float wr = v->cos_tab[j * step];
                    float wi = v->sin_tab[j * step];
                    int a = i + j, b = i + j + half;
                    float tr = wr * v->re[b] - wi * v->im[b];
                    float ti = wr * v->im[b] + wi * v->re[b];
                    v->re[b] = v->re[a] - tr;
                    v->im[b] = v->im[a] - ti;
                    v->re[a] += tr;
                    v->im[a] += ti;
                }
            }
        }

        uint8_t bands[AUDIO_VIZ_NUM_BANDS];
        for (int band = 0; band < AUDIO_VIZ_NUM_BANDS; band++) {
            float peak = 0.0f;
            int lo = v->bin_lo[band], hi = v->bin_hi[band];
            for (int b = lo; b < hi; b++) {
                float mag = sqrtf(v->re[b] * v->re[b] + v->im[b] * v->im[b]);
                if (mag > peak) peak = mag;
            }
            peak /= (float)(VIZ_FFT_N / 4);
            float db = 20.0f * log10f(peak + 1e-6f);
            float val = (db + 52.0f) / 48.0f;
            if (val < 0.0f) val = 0.0f;
            if (val > 1.0f) val = 1.0f;
            if (val > v->smooth_bands[band]) {
                v->smooth_bands[band] = v->smooth_bands[band] * 0.22f + val * 0.78f;
            } else {
                v->smooth_bands[band] = v->smooth_bands[band] * 0.62f + val * 0.38f;
            }
            int iv = (int)(v->smooth_bands[band] * 255.0f + 0.5f);
            if (iv < 0) iv = 0;
            if (iv > 255) iv = 255;
            bands[band] = (uint8_t)iv;
        }

        uint32_t seq = __atomic_load_n(&shm->seq, __ATOMIC_RELAXED);
        if (seq & 1u) seq++;
        __atomic_store_n(&shm->seq, seq + 1u, __ATOMIC_RELEASE);
        shm->magic = AUDIO_VIZ_MAGIC;
        shm->version = 1;
        shm->active_source = AUDIO_SRC_SPEAKER;
        shm->updated_ms = now_ms;
        shm->sample_rate = rate;
        memcpy(shm->bands, bands, AUDIO_VIZ_NUM_BANDS);
        shm->peak_rms = (uint8_t)level;
        __atomic_store_n(&shm->seq, seq + 2u, __ATOMIC_RELEASE);
    } else if (level <= 4) {
        for (int b = 0; b < AUDIO_VIZ_NUM_BANDS; b++) v->smooth_bands[b] *= 0.7f;
        if (shm->magic == AUDIO_VIZ_MAGIC && shm->active_source == AUDIO_SRC_SPEAKER) {
            uint32_t seq = __atomic_load_n(&shm->seq, __ATOMIC_RELAXED);
            if (seq & 1u) seq++;
            __atomic_store_n(&shm->seq, seq + 1u, __ATOMIC_RELEASE);
            shm->active_source = AUDIO_SRC_NONE;
            shm->updated_ms = now_ms;
            memset(shm->bands, 0, AUDIO_VIZ_NUM_BANDS);
            shm->peak_rms = 0;
            __atomic_store_n(&shm->seq, seq + 2u, __ATOMIC_RELEASE);
        }
    }
}

static AudioVizShm *open_viz_shm(void) {
    int fd = open(AUDIO_VIZ_SHM_PATH, O_RDWR | O_CREAT, 0666);
    if (fd < 0) return NULL;
    if (ftruncate(fd, (off_t)sizeof(AudioVizShm)) != 0) {
        close(fd);
        return NULL;
    }
    void *p = mmap(NULL, sizeof(AudioVizShm), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    return (p == MAP_FAILED) ? NULL : (AudioVizShm *)p;
}

static void *spk_loopback_thread(void *arg) {
    SpkState *ss = (SpkState *)arg;
    struct pcm_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.channels = 2;
    cfg.rate = ss->rate;
    cfg.period_size = ss->cap_frames;
    cfg.period_count = 4;
    cfg.format = PCM_FORMAT_S16_LE;

    uint32_t max_frames = ss->cap_frames * 3u;
    size_t buf_bytes = (size_t)max_frames * 2u * sizeof(int16_t);
    int16_t *tmp = malloc(buf_bytes);
    int16_t *decim_out = malloc((size_t)ss->cap_frames * 2u * sizeof(int16_t));
    if (!tmp || !decim_out) {
        free(tmp);
        free(decim_out);
        return NULL;
    }
    AudioVizShm *shm = open_viz_shm();
    VizFftState viz;
    viz_fft_init(&viz);
    decim3_fir_t spk_fir;
    decim3_fir_init(&spk_fir);

    struct pcm *pcm = NULL;
    uint32_t hw_rate = ss->rate;
    uint32_t decim = 1u;
    int logged_spk = 0;
    while (!g_stop) {
        if (!pcm) {
            if (ss->rate == 16000u) {
                cfg.rate = 48000u;
                cfg.period_size = ss->cap_frames * 3u;
                pcm = t_pcm_open(0, 0, PCM_IN, &cfg);
                if (pcm && t_pcm_is_ready(pcm)) {
                    hw_rate = 48000u;
                    decim = 3u;
                } else {
                    if (pcm) {
                        t_pcm_close(pcm);
                        pcm = NULL;
                    }
                    cfg.rate = ss->rate;
                    cfg.period_size = ss->cap_frames;
                    pcm = t_pcm_open(0, 0, PCM_IN, &cfg);
                    hw_rate = ss->rate;
                    decim = 1u;
                }
            } else {
                cfg.rate = ss->rate;
                cfg.period_size = ss->cap_frames;
                pcm = t_pcm_open(0, 0, PCM_IN, &cfg);
                hw_rate = ss->rate;
                decim = 1u;
            }
            if (!pcm || !t_pcm_is_ready(pcm)) {
                if (pcm) {
                    t_pcm_close(pcm);
                    pcm = NULL;
                }
                usleep(250000);
                continue;
            }
            pthread_mutex_lock(&ss->mu);
            ss->ready = 1;
            pthread_mutex_unlock(&ss->mu);
            if (!logged_spk) {
                fprintf(stderr, "jarvis-vqe-android: spk pcm_open(0,0) hw_rate=%u decim=%u\n", hw_rate, decim);
                logged_spk = 1;
            }
        }
        uint32_t hw_frames = ss->cap_frames * decim;
        unsigned int need = t_pcm_frames_to_bytes(pcm, hw_frames);
        if (need > buf_bytes) need = (unsigned int)buf_bytes;
        if (t_pcm_read(pcm, tmp, need) != 0) {
            t_pcm_close(pcm);
            pcm = NULL;
            usleep(100000);
            continue;
        }
        uint64_t now = mono_ms();
        update_viz_shm(&viz, shm, tmp, hw_frames, hw_rate, now);
        if (decim == 3u) {
            decim3_fir_stereo(&spk_fir, tmp, ss->cap_frames, decim_out);
            spk_ring_push(ss, decim_out, ss->cap_frames, now);
        } else {
            spk_ring_push(ss, tmp, ss->cap_frames, now);
        }
    }
    if (pcm) t_pcm_close(pcm);
    if (shm) munmap(shm, sizeof(AudioVizShm));
    free(decim_out);
    free(tmp);
    return NULL;
}

static int do_diag_aec(const char *preset, const char *models_dir, int spk_offset, int spk_delay) {
    if (spk_delay > 4096) spk_delay = 4096;
    if (spk_delay < -4096) spk_delay = -4096;
    char chosen_aec[64] = {0}, chosen_ref[64] = {0};
    uint32_t mics = 0, spks = 0, in_rate = 0, out_rate = 0, chunk = 0;
    uint32_t mics_r = 0, spks_r = 0, in_rate_r = 0, out_rate_r = 0, chunk_r = 0;
    void *vqe_aec = init_vqe(preset, models_dir, chosen_aec, sizeof(chosen_aec), &mics, &spks, &in_rate, &out_rate, &chunk);
    void *vqe_ref = init_vqe(preset, models_dir, chosen_ref, sizeof(chosen_ref), &mics_r, &spks_r, &in_rate_r, &out_rate_r, &chunk_r);
    if (!vqe_aec || !vqe_ref) {
        if (vqe_aec) vqe_free(vqe_aec);
        if (vqe_ref) vqe_free(vqe_ref);
        fprintf(stderr, "{\"ok\":false,\"error\":\"init_vqe failed\"}\n");
        return 1;
    }
    if (spk_offset < 0 || (uint32_t)(spk_offset + 2) > spks) {
        vqe_free(vqe_aec);
        vqe_free(vqe_ref);
        fprintf(stderr, "{\"ok\":false,\"error\":\"invalid spk_offset\",\"spk_offset\":%d,\"spks\":%u}\n", spk_offset, spks);
        return 1;
    }
    if (vqe_set_vol) {
        void *e1 = vqe_set_vol(vqe_aec, 5);
        if (e1 && vqe_err_free) vqe_err_free(e1);
        void *e2 = vqe_set_vol(vqe_ref, 5);
        if (e2 && vqe_err_free) vqe_err_free(e2);
    }

    const unsigned int hw_ch = (mics > 8) ? mics : 8u;
    size_t mic_pcm_bytes = (size_t)chunk * 3u * hw_ch * sizeof(int16_t);
    int16_t *raw = malloc(mic_pcm_bytes);
    float *mic = malloc((size_t)chunk * mics * sizeof(float));
    float *spk_aec = spks ? calloc((size_t)chunk * spks, sizeof(float)) : NULL;
    float *spk_zero = spks ? calloc((size_t)chunk * spks, sizeof(float)) : NULL;
    int16_t *spk_snap = malloc((size_t)chunk * 2u * sizeof(int16_t));
    AecAlign al;
    if (!raw || !mic || (spks && (!spk_aec || !spk_zero)) || !spk_snap ||
        aec_align_init(&al, mics, chunk, spk_delay, spk_delay == 0) != 0) {
        free(raw); free(mic); free(spk_aec); free(spk_zero); free(spk_snap);
        aec_align_free(&al);
        vqe_free(vqe_aec); vqe_free(vqe_ref);
        return 2;
    }

    SpkState ss;
    memset(&ss, 0, sizeof(ss));
    pthread_mutex_init(&ss.mu, NULL);
    ss.cap_frames = chunk;
    ss.rate = in_rate;
    pthread_t spk_th;
    pthread_create(&spk_th, NULL, spk_loopback_thread, &ss);
    wait_spk_ready(&ss, 300);

    struct pcm_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.channels = hw_ch;
    cfg.rate = (in_rate == 16000u) ? 48000u : in_rate;
    cfg.period_size = (in_rate == 16000u) ? chunk * 3u : chunk;
    cfg.period_count = 4;
    cfg.format = PCM_FORMAT_S16_LE;
    uint32_t decim = (in_rate == 16000u) ? 3u : 1u;
    struct pcm *pcm = t_pcm_open(0, 1, PCM_IN, &cfg);
    if (!pcm || !t_pcm_is_ready(pcm)) {
        if (pcm) t_pcm_close(pcm);
        cfg.rate = in_rate;
        cfg.period_size = chunk;
        decim = 1u;
        pcm = t_pcm_open(0, 1, PCM_IN, &cfg);
    }
    if (!pcm || !t_pcm_is_ready(pcm)) {
        g_stop = 1;
        pthread_join(spk_th, NULL);
        if (pcm) t_pcm_close(pcm);
        free(raw); free(mic); free(spk_aec); free(spk_zero); free(spk_snap);
        aec_align_free(&al);
        vqe_free(vqe_aec); vqe_free(vqe_ref);
        fprintf(stderr, "{\"ok\":false,\"error\":\"pcm_open(0,1) failed\"}\n");
        return 3;
    }

    decim3_fir_t fir;
    decim3_fir_init(&fir);
    const float inv16 = 1.0f / 32768.0f;

    /* Warmup 6 chunks (~384 ms) and align loopback ring */
    for (int w = 0; w < 6; w++) {
        uint32_t hw_frames = chunk * decim;
        unsigned int need = t_pcm_frames_to_bytes(pcm, hw_frames);
        if (need > mic_pcm_bytes) need = (unsigned int)mic_pcm_bytes;
        if (t_pcm_read(pcm, raw, need) != 0) break;
        if (decim == 3u) decim3_fir_chunk(&fir, raw, hw_ch, chunk, mics, mic);
        spk_ring_pop(&ss, spk_snap, chunk);
    }
    spk_ring_reset(&ss);

    double raw_peak = 0.0;
    double mic_sq = 0.0, spk_sq = 0.0, aec_sq = 0.0, ref_sq = 0.0;
    double aec2_sq = 0.0, ref2_sq = 0.0;
    uint64_t mic_n = 0, spk_n = 0, aec_n = 0, ref_n = 0;
    uint64_t aec2_n = 0, ref2_n = 0;
    const int total_chunks = 90;
    const int meas_start = 45; /* last 45 chunks (~2.88 s) after auto-align + convergence */

    for (int f = 0; f < total_chunks && !g_stop; f++) {
        uint32_t hw_frames = chunk * decim;
        unsigned int need = t_pcm_frames_to_bytes(pcm, hw_frames);
        if (need > mic_pcm_bytes) need = (unsigned int)mic_pcm_bytes;
        if (t_pcm_read(pcm, raw, need) != 0) break;

        if (decim == 3u) decim3_fir_chunk(&fir, raw, hw_ch, chunk, mics, mic);
        else mic_map_1x_chunk(raw, hw_ch, chunk, mics, mic);

        spk_ring_pop(&ss, spk_snap, chunk);
        const float *mic_in = aec_align_apply(&al, mic, spk_snap, chunk);
        memset(spk_aec, 0, (size_t)chunk * spks * sizeof(float));
        for (uint32_t i = 0; i < chunk; i++) {
            float l = (float)spk_snap[(size_t)i * 2u + 0u] * inv16;
            float r = (float)spk_snap[(size_t)i * 2u + 1u] * inv16;
            spk_aec[(size_t)i * spks + (uint32_t)spk_offset + 0u] = l;
            spk_aec[(size_t)i * spks + (uint32_t)spk_offset + 1u] = r;
        }

        if (f >= meas_start) {
            for (uint32_t i = 0; i < hw_frames; i++) {
                for (unsigned int c = 0; c < 7u && c < hw_ch; c++) {
                    double a = fabs((double)raw[(size_t)i * hw_ch + c]);
                    if (a > raw_peak) raw_peak = a;
                }
            }
            for (uint32_t i = 0; i < chunk; i++) {
                double m = (double)mic_in[(size_t)i * mics] * 32768.0;
                mic_sq += m * m;
                double s0 = (double)spk_snap[(size_t)i * 2u + 0u];
                double s1 = (double)spk_snap[(size_t)i * 2u + 1u];
                spk_sq += 0.5 * (s0 * s0 + s1 * s1);
            }
            mic_n += chunk;
            spk_n += chunk;
        }

        void *e1 = vqe_process(vqe_aec, mic_in, (size_t)mics * chunk, spk_aec, (size_t)spks * chunk);
        if (e1) { log_vqe_err("diag_aec Process(aec)", e1); continue; }
        void *e2 = vqe_process(vqe_ref, mic_in, (size_t)mics * chunk, spk_zero, (size_t)spks * chunk);
        if (e2) { log_vqe_err("diag_aec Process(ref)", e2); continue; }
        aec_align_observe(&al, vqe_aec, (uint64_t)(f + 1));

        const float *out_a = NULL, *out_r = NULL;
        size_t na = 0, nr = 0;
        e1 = vqe_get_out(vqe_aec, 6, 0, &out_a, &na);
        if (!e1 && out_a && na > 0 && f >= meas_start) {
            for (size_t i = 0; i < na; i++) {
                double v = (double)out_a[i] * 32768.0;
                aec_sq += v * v;
            }
            aec_n += na;
        } else if (e1 && vqe_err_free) vqe_err_free(e1);

        e2 = vqe_get_out(vqe_ref, 6, 0, &out_r, &nr);
        if (!e2 && out_r && nr > 0 && f >= meas_start) {
            for (size_t i = 0; i < nr; i++) {
                double v = (double)out_r[i] * 32768.0;
                ref_sq += v * v;
            }
            ref_n += nr;
        } else if (e2 && vqe_err_free) vqe_err_free(e2);

        const float *out_a2 = NULL, *out_r2 = NULL;
        size_t na2 = 0, nr2 = 0;
        e1 = vqe_get_out(vqe_aec, 2, 0, &out_a2, &na2);
        if (!e1 && out_a2 && na2 > 0 && f >= meas_start) {
            for (size_t i = 0; i < na2; i++) {
                double v = (double)out_a2[i] * 32768.0;
                aec2_sq += v * v;
            }
            aec2_n += na2;
        } else if (e1 && vqe_err_free) vqe_err_free(e1);

        e2 = vqe_get_out(vqe_ref, 2, 0, &out_r2, &nr2);
        if (!e2 && out_r2 && nr2 > 0 && f >= meas_start) {
            for (size_t i = 0; i < nr2; i++) {
                double v = (double)out_r2[i] * 32768.0;
                ref2_sq += v * v;
            }
            ref2_n += nr2;
        } else if (e2 && vqe_err_free) vqe_err_free(e2);
    }

    uint8_t sv[3] = {0, 0, 0};
    int32_t sh[3] = {0, 0, 0};
    if (vqe_get_shift) {
        void *e = vqe_get_shift(vqe_aec, sv, sh);
        if (e && vqe_err_free) vqe_err_free(e);
    }
    uint8_t deg_a = 0, deg_r = 0;
    if (vqe_is_degraded) {
        void *e = vqe_is_degraded(vqe_aec, &deg_a);
        if (e && vqe_err_free) vqe_err_free(e);
        e = vqe_is_degraded(vqe_ref, &deg_r);
        if (e && vqe_err_free) vqe_err_free(e);
    }

    double mic_rms = mic_n ? sqrt(mic_sq / (double)mic_n) : 0.0;
    double spk_rms = spk_n ? sqrt(spk_sq / (double)spk_n) : 0.0;
    double aec_rms = aec_n ? sqrt(aec_sq / (double)aec_n) : 0.0;
    double ref_rms = ref_n ? sqrt(ref_sq / (double)ref_n) : 0.0;
    double erle_db = (aec_rms > 0.5 && ref_rms > 0.5) ? (20.0 * log10(ref_rms / aec_rms)) : 0.0;
    double aec2_rms = aec2_n ? sqrt(aec2_sq / (double)aec2_n) : 0.0;
    double ref2_rms = ref2_n ? sqrt(ref2_sq / (double)ref2_n) : 0.0;
    double erle2_db = (aec2_rms > 0.5 && ref2_rms > 0.5) ? (20.0 * log10(ref2_rms / aec2_rms)) : 0.0;

    printf("{\"ok\":true,\"preset\":\"%s\",\"spk_offset\":%d,\"mic_delay\":%d,\"spk_delay\":%d,\"spks\":%u,\"raw_mic_peak\":%.0f,"
           "\"mic_rms\":%.1f,\"spk_rms\":%.1f,\"vqe_no_aec_rms\":%.1f,\"vqe_with_aec_rms\":%.1f,\"erle_db\":%.2f,"
           "\"vqe_ch2_no_aec_rms\":%.1f,\"vqe_ch2_with_aec_rms\":%.1f,\"erle_ch2_db\":%.2f,"
           "\"shift_valid\":[%u,%u,%u],\"shifts\":[%d,%d,%d],"
           "\"degraded_aec\":%s,\"degraded_ref\":%s,\"overruns\":%llu,\"underruns\":%llu}\n",
           chosen_aec, spk_offset, al.mic_delay, al.spk_delay, spks, raw_peak,
           mic_rms, spk_rms, ref_rms, aec_rms, erle_db,
           ref2_rms, aec2_rms, erle2_db,
           (unsigned)sv[0], (unsigned)sv[1], (unsigned)sv[2],
           (int)sh[0], (int)sh[1], (int)sh[2],
           deg_a ? "true" : "false", deg_r ? "true" : "false",
           (unsigned long long)ss.overruns, (unsigned long long)ss.underruns);

    g_stop = 1;
    t_pcm_close(pcm);
    pthread_join(spk_th, NULL);
    pthread_mutex_destroy(&ss.mu);
    vqe_free(vqe_aec);
    vqe_free(vqe_ref);
    free(raw); free(mic); free(spk_aec); free(spk_zero); free(spk_snap);
    aec_align_free(&al);
    return 0;
}

/* ---------------- Sockets & Ctl ---------------- */

typedef struct {
    void *vqe;
    const char *preset;
    SpkState *ss;
    int volume;
    int asr_mode;
    int muted;
    int aec_enabled;
    int spk_offset;
    float mic_rms;
    float spk_rms;
    float vqe_rms;
    uint64_t frames;
    uint64_t xruns;
} ctl_state_t;

static int open_dgram_dest(const char *path, struct sockaddr_un *dst, socklen_t *dlen) {
    if (!path || !*path || strlen(path) >= sizeof(dst->sun_path)) return -1;
    memset(dst, 0, sizeof(*dst));
    dst->sun_family = AF_UNIX;
    strcpy(dst->sun_path, path);
    *dlen = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + strlen(path) + 1);
    return socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
}

static int open_ctl_socket(const char *path) {
    if (!path || !*path || strlen(path) >= sizeof(((struct sockaddr_un *)0)->sun_path)) return -1;
    unlink(path);
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return -1;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strcpy(addr.sun_path, path);
    socklen_t len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + strlen(path) + 1);
    if (bind(fd, (struct sockaddr *)&addr, len) != 0) {
        close(fd);
        return -1;
    }
    chmod(path, 0660);
    return fd;
}

static void poll_ctl(int ctl_fd, ctl_state_t *st) {
    if (ctl_fd < 0) return;
    char buf[512];
    struct sockaddr_un src;
    socklen_t slen = sizeof(src);
    for (int i = 0; i < 8; i++) {
        slen = sizeof(src);
        ssize_t n = recvfrom(ctl_fd, buf, sizeof(buf) - 1, 0, (struct sockaddr *)&src, &slen);
        if (n <= 0) break;
        buf[n] = '\0';
        if (strncmp(buf, "VOL ", 4) == 0 || strstr(buf, "\"volume\"")) {
            const char *p = strncmp(buf, "VOL ", 4) == 0 ? buf + 4 : strstr(buf, "\"level\"");
            if (p && *p == '"') p = strchr(p, ':');
            while (p && (*p == ':' || *p == ' ')) p++;
            if (p) {
                int lvl = atoi(p);
                if (lvl < 0) lvl = 0;
                if (lvl > 10) lvl = 10;
                st->volume = lvl;
                if (vqe_set_vol) {
                    void *err = vqe_set_vol(st->vqe, lvl);
                    if (err && vqe_err_free) vqe_err_free(err);
                }
            }
        } else if (strncmp(buf, "ASR ", 4) == 0 || strstr(buf, "\"asr\"")) {
            int on = strncmp(buf, "ASR ", 4) == 0
                         ? (atoi(buf + 4) != 0)
                         : (strstr(buf, "true") != NULL || strstr(buf, ":1") != NULL);
            st->asr_mode = on;
            if (vqe_set_asr) {
                void *err = vqe_set_asr(st->vqe, (uint8_t)on);
                if (err && vqe_err_free) vqe_err_free(err);
            }
        } else if (strncmp(buf, "MUTE ", 5) == 0 || strstr(buf, "\"mute\"")) {
            st->muted = strncmp(buf, "MUTE ", 5) == 0
                            ? (atoi(buf + 5) != 0)
                            : (strstr(buf, "true") != NULL || strstr(buf, ":1") != NULL);
        } else if ((strcmp(buf, "STATUS") == 0 || strstr(buf, "\"status\"") != NULL)
                   && slen > (socklen_t)offsetof(struct sockaddr_un, sun_path)) {
            int32_t doa = 0;
            int has_doa = (vqe_get_doa && vqe_get_doa(st->vqe, &doa) == NULL && doa >= 0 && doa <= 360);
            uint32_t zone = 0;
            int has_zone = (vqe_get_zone && vqe_get_zone(st->vqe, &zone) == NULL);
            uint32_t omni = 0;
            int has_omni = (vqe_get_omni && vqe_get_omni(st->vqe, &omni) == NULL);
            uint8_t deg = 0;
            if (vqe_is_degraded) {
                void *err = vqe_is_degraded(st->vqe, &deg);
                if (err && vqe_err_free) vqe_err_free(err);
            }
            const float *health = NULL;
            size_t health_n = 0;
            if (vqe_get_health) {
                void *err = vqe_get_health(st->vqe, &health, &health_n);
                if (err) {
                    if (vqe_err_free) vqe_err_free(err);
                    health = NULL;
                    health_n = 0;
                }
            }
            char health_s[128] = "[]";
            if (health && health_n > 0 && health_n <= 16) {
                size_t pos = (size_t)snprintf(health_s, sizeof(health_s), "[");
                for (size_t hi = 0; hi < health_n && pos + 16 < sizeof(health_s); hi++) {
                    pos += (size_t)snprintf(health_s + pos, sizeof(health_s) - pos, "%s%.3f", hi ? "," : "", health[hi]);
                }
                snprintf(health_s + pos, sizeof(health_s) - pos, "]");
            }
            uint8_t shift_valid[3] = {0, 0, 0};
            int32_t shifts[3] = {0, 0, 0};
            if (vqe_get_shift) {
                void *err = vqe_get_shift(st->vqe, shift_valid, shifts);
                if (err) {
                    if (vqe_err_free) vqe_err_free(err);
                    memset(shift_valid, 0, sizeof(shift_valid));
                }
            }
            char shift_s[24] = "null";
            for (int si = 0; si < 3; si++) {
                if (shift_valid[si]) {
                    snprintf(shift_s, sizeof(shift_s), "%d", (int)shifts[si]);
                    break;
                }
            }
            uint64_t overruns = 0, underruns = 0;
            if (st->ss) {
                pthread_mutex_lock(&st->ss->mu);
                overruns = st->ss->overruns;
                underruns = st->ss->underruns;
                pthread_mutex_unlock(&st->ss->mu);
            }
            double erle_db = 0.0;
            if (st->spk_rms > 50.0f && st->vqe_rms > 1.0f && st->mic_rms > 1.0f) {
                erle_db = 20.0 * log10((double)st->mic_rms / (double)st->vqe_rms);
            }
            char resp[1024];
            int rn = snprintf(resp, sizeof(resp),
                              "{\"preset\":\"%s\",\"doa_deg\":%d,\"has_doa\":%s,\"active_zone\":%u,"
                              "\"omni_mic\":%u,\"mic_health\":%s,\"degraded\":%s,\"speak_shift_ms\":%s,"
                              "\"aec_enabled\":%s,\"spk_offset\":%d,\"mic_rms\":%.1f,\"spk_rms\":%.1f,"
                              "\"vqe_rms\":%.1f,\"aec_erle_db\":%.1f,\"spk_overruns\":%llu,\"spk_underruns\":%llu,"
                              "\"volume\":%d,\"asr_mode\":%s,\"frames\":%llu,\"xruns\":%llu,\"muted\":%s}",
                              st->preset,
                              has_doa ? (int)doa : 0,
                              has_doa ? "true" : "false",
                              has_zone ? (unsigned)zone : 0u,
                              has_omni ? (unsigned)omni : 0u,
                              health_s,
                              deg ? "true" : "false",
                              shift_s,
                              st->aec_enabled ? "true" : "false",
                              st->spk_offset,
                              st->mic_rms,
                              st->spk_rms,
                              st->vqe_rms,
                              erle_db,
                              (unsigned long long)overruns,
                              (unsigned long long)underruns,
                              st->volume,
                              st->asr_mode ? "true" : "false",
                              (unsigned long long)st->frames,
                              (unsigned long long)st->xruns,
                              st->muted ? "true" : "false");
            if (rn > 0) {
                sendto(ctl_fd, resp, (size_t)rn, MSG_DONTWAIT | MSG_NOSIGNAL, (const struct sockaddr *)&src, slen);
            }
        }
    }
}

static int16_t f32_to_s16(float x) {
    if (x != x) return 0;
    if (x >= 1.0f) return 32767;
    if (x <= -1.0f) return -32768;
    return (int16_t)(x * 32768.0f);
}

static int send_pcm_f32(int fd, const struct sockaddr_un *dst, socklen_t dlen,
                        const float *samples, size_t n, int muted,
                        int16_t *carry, size_t *carry_len) {
    if (fd < 0 || n == 0) return 0;
    const float gain = 1.0f; /* точное масштабирование 32768 как в maind — без клиппинга речи */
    int sent = 0;
    for (size_t i = 0; i < n; i++) {
        carry[(*carry_len)++] = muted ? 0 : f32_to_s16(samples[i] * gain);
        if (*carry_len == 160u) {
            if (sendto(fd, carry, 160u * sizeof(int16_t), MSG_DONTWAIT | MSG_NOSIGNAL,
                       (const struct sockaddr *)dst, dlen) > 0) {
                sent = 1;
            }
            *carry_len = 0;
        }
    }
    return sent;
}

static void mark_seen(int *done, const char *sock_path, const char *preset, uint32_t mics, uint32_t spks, uint32_t rate) {
    if (*done || !sock_path || !*sock_path) return;
    char p[300];
    snprintf(p, sizeof(p), "%s.seen", sock_path);
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) {
        char line[256];
        int ln = snprintf(line, sizeof(line), "vqe-android %s mics=%u spks=%u rate=%u\n",
                          preset, mics, spks, rate);
        if (ln > 0) (void)write(fd, line, (size_t)ln);
        close(fd);
    }
    *done = 1;
}

int main(int argc, char **argv) {
    const char *preset = "yandexstation_2_rev1";
    const char *models = DEFAULT_MODELS;
    const char *mic_sock = DEFAULT_MIC_SOCK;
    const char *ctl_sock = DEFAULT_CTL_SOCK;
    int selftest = 0;
    int diag = 0;
    int diag_aec = 0;
    int no_aec_arg = 0;
    int spk_offset = 0;
    int spk_delay = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--selftest") == 0) selftest = 1;
        else if (strcmp(argv[i], "--diag") == 0) diag = 1;
        else if (strcmp(argv[i], "--diag-aec") == 0) diag_aec = 1;
        else if (strcmp(argv[i], "--no-aec") == 0) no_aec_arg = 1;
        else if (strcmp(argv[i], "--spk-offset") == 0 && i + 1 < argc) spk_offset = atoi(argv[++i]);
        else if (strcmp(argv[i], "--spk-delay") == 0 && i + 1 < argc) spk_delay = atoi(argv[++i]);
        else if (strcmp(argv[i], "--preset") == 0 && i + 1 < argc) preset = argv[++i];
        else if (strcmp(argv[i], "--models") == 0 && i + 1 < argc) models = argv[++i];
        else if (strcmp(argv[i], "--mic-sock") == 0 && i + 1 < argc) mic_sock = argv[++i];
        else if (strcmp(argv[i], "--ctl-sock") == 0 && i + 1 < argc) ctl_sock = argv[++i];
    }

    signal(SIGTERM, on_sig);
    signal(SIGINT, on_sig);
    signal(SIGPIPE, SIG_IGN);

    if (load_vqe() != 0) return 2;
    if (selftest) return do_selftest(preset, models);
    if (load_tinyalsa() != 0) return 2;
    if (diag) return do_diag(preset, models);
    if (diag_aec) return do_diag_aec(preset, models, spk_offset, spk_delay);

    char chosen[64] = {0};
    uint32_t mics = 0, spks = 0, in_rate = 0, out_rate = 0, chunk = 0;
    void *vqe = init_vqe(preset, models, chosen, sizeof(chosen), &mics, &spks, &in_rate, &out_rate, &chunk);
    if (!vqe) {
        fprintf(stderr, "vqe-android: init_vqe failed\n");
        return 3;
    }

    const unsigned int mic_hw_ch = (mics > 8) ? mics : 8u;
    size_t mic_pcm_bytes = (size_t)chunk * 3u * mic_hw_ch * sizeof(int16_t);
    int16_t *raw_mic = malloc(mic_pcm_bytes);
    float *mic_f32 = malloc((size_t)chunk * mics * sizeof(float));
    float *spk_f32 = spks ? calloc((size_t)chunk * spks, sizeof(float)) : NULL;
    int16_t *spk_snap = malloc((size_t)chunk * 2u * sizeof(int16_t));
    if (!raw_mic || !mic_f32 || (spks && !spk_f32) || !spk_snap) return 4;

    int aec_enabled = (!no_aec_arg && access(DEFAULT_NO_AEC_FLAG, F_OK) != 0 &&
                       spk_offset >= 0 && (uint32_t)(spk_offset + 2) <= spks);
    if (spk_offset < 0 || (spks >= 2u && (uint32_t)(spk_offset + 2) > spks)) {
        fprintf(stderr, "jarvis-vqe-android: invalid spk_offset=%d for spks=%u, AEC disabled\n", spk_offset, spks);
        spk_offset = 0;
        aec_enabled = 0;
    }

    AecAlign al;
    if (aec_align_init(&al, mics, chunk, spk_delay, aec_enabled && spk_delay == 0) != 0) return 4;

    SpkState ss;
    memset(&ss, 0, sizeof(ss));
    pthread_mutex_init(&ss.mu, NULL);
    ss.cap_frames = chunk;
    ss.rate = in_rate;
    pthread_t spk_th;
    pthread_create(&spk_th, NULL, spk_loopback_thread, &ss);
    wait_spk_ready(&ss, 300);

    struct sockaddr_un mic_dst;
    socklen_t mic_len = 0;
    int mic_fd = open_dgram_dest(mic_sock, &mic_dst, &mic_len);
    int ctl_fd = open_ctl_socket(ctl_sock);
    int seen_done = 0;

    ctl_state_t st = {
        .vqe = vqe,
        .preset = chosen,
        .ss = &ss,
        .volume = 5,
        .aec_enabled = aec_enabled,
        .spk_offset = spk_offset,
    };
    if (vqe_set_vol) {
        void *err = vqe_set_vol(vqe, st.volume);
        if (err && vqe_err_free) vqe_err_free(err);
    }
    fprintf(stderr, "jarvis-vqe-android: started (preset=%s hw_ch=%u vqe_mics=%u spks=%u rate=%u chunk=%u aec=%s spk_offset=%d)\n",
            chosen, mic_hw_ch, mics, spks, in_rate, chunk, aec_enabled ? "on" : "off", spk_offset);

    struct pcm_config mcfg;
    memset(&mcfg, 0, sizeof(mcfg));
    mcfg.channels = mic_hw_ch;
    mcfg.rate = in_rate;
    mcfg.period_size = chunk;
    mcfg.period_count = 4;
    mcfg.format = PCM_FORMAT_S16_LE;

    struct pcm *mpcm = NULL;
    uint32_t mic_hw_rate = in_rate;
    uint32_t mic_decim = 1u;
    int logged_mic = 0;
    int mic_warmup = 0;
    int16_t carry[160];
    size_t carry_len = 0;
    decim3_fir_t fir;
    decim3_fir_init(&fir);
    int shift_logged = 0;
    const float inv16 = 1.0f / 32768.0f;

    while (!g_stop) {
        poll_ctl(ctl_fd, &st);
        if (!mpcm) {
            if (in_rate == 16000u) {
                mcfg.rate = 48000u;
                mcfg.period_size = chunk * 3u;
                mpcm = t_pcm_open(0, 1, PCM_IN, &mcfg);
                if (mpcm && t_pcm_is_ready(mpcm)) {
                    mic_hw_rate = 48000u;
                    mic_decim = 3u;
                } else {
                    if (mpcm) {
                        t_pcm_close(mpcm);
                        mpcm = NULL;
                    }
                    mcfg.rate = in_rate;
                    mcfg.period_size = chunk;
                    mpcm = t_pcm_open(0, 1, PCM_IN, &mcfg);
                    mic_hw_rate = in_rate;
                    mic_decim = 1u;
                }
            } else {
                mcfg.rate = in_rate;
                mcfg.period_size = chunk;
                mpcm = t_pcm_open(0, 1, PCM_IN, &mcfg);
                mic_hw_rate = in_rate;
                mic_decim = 1u;
            }
            if (!mpcm || !t_pcm_is_ready(mpcm)) {
                fprintf(stderr, "vqe-android: pcm_open(0,1) failed: %s\n", mpcm ? t_pcm_get_error(mpcm) : "null");
                if (mpcm) { t_pcm_close(mpcm); mpcm = NULL; }
                usleep(250000);
                continue;
            }
            mic_warmup = 4;
            if (!logged_mic) {
                fprintf(stderr, "jarvis-vqe-android: mic pcm_open(0,1) hw_rate=%u decim=%u\n", mic_hw_rate, mic_decim);
                logged_mic = 1;
            }
        }
        uint32_t hw_frames = chunk * mic_decim;
        unsigned int need = t_pcm_frames_to_bytes(mpcm, hw_frames);
        if (need > mic_pcm_bytes) need = (unsigned int)mic_pcm_bytes;
        if (t_pcm_read(mpcm, raw_mic, need) != 0) {
            st.xruns++;
            fprintf(stderr, "vqe-android: pcm_read err: %s\n", t_pcm_get_error(mpcm));
            t_pcm_close(mpcm);
            mpcm = NULL;
            usleep(50000);
            continue;
        }
        if (mic_warmup > 0) {
            if (mic_decim == 3u) {
                decim3_fir_chunk(&fir, raw_mic, mic_hw_ch, chunk, mics, mic_f32);
            }
            spk_ring_pop(&ss, spk_snap, chunk);
            mic_warmup--;
            if (mic_warmup == 0) {
                spk_ring_reset(&ss);
                aec_align_reset(&al);
            }
            continue;
        }
        st.frames++;

        if (mic_decim == 3u) {
            decim3_fir_chunk(&fir, raw_mic, mic_hw_ch, chunk, mics, mic_f32);
        } else {
            mic_map_1x_chunk(raw_mic, mic_hw_ch, chunk, mics, mic_f32);
        }

        spk_ring_pop(&ss, spk_snap, chunk);
        const float *mic_in = st.aec_enabled ? aec_align_apply(&al, mic_f32, spk_snap, chunk) : mic_f32;
        if (spks > 0 && spk_f32) {
            memset(spk_f32, 0, (size_t)chunk * spks * sizeof(float));
            if (st.aec_enabled && (uint32_t)(st.spk_offset + 2) <= spks) {
                for (uint32_t i = 0; i < chunk; i++) {
                    spk_f32[(size_t)i * spks + (uint32_t)st.spk_offset + 0u] = (float)spk_snap[(size_t)i * 2u + 0u] * inv16;
                    spk_f32[(size_t)i * spks + (uint32_t)st.spk_offset + 1u] = (float)spk_snap[(size_t)i * 2u + 1u] * inv16;
                }
            }
        }

        double mic_sq = 0.0, spk_sq = 0.0;
        for (uint32_t i = 0; i < chunk; i++) {
            double m = (double)mic_in[(size_t)i * mics] * 32768.0;
            mic_sq += m * m;
            double s0 = (double)spk_snap[(size_t)i * 2u + 0u];
            double s1 = (double)spk_snap[(size_t)i * 2u + 1u];
            spk_sq += 0.5 * (s0 * s0 + s1 * s1);
        }
        float cur_mic = sqrtf((float)(mic_sq / (double)chunk));
        float cur_spk = sqrtf((float)(spk_sq / (double)chunk));
        st.mic_rms = (st.frames == 1) ? cur_mic : (st.mic_rms * 0.75f + cur_mic * 0.25f);
        st.spk_rms = (st.frames == 1) ? cur_spk : (st.spk_rms * 0.75f + cur_spk * 0.25f);

        void *err = vqe_process(vqe, mic_in, (size_t)mics * chunk,
                                spk_f32 ? spk_f32 : mic_in, (size_t)spks * chunk);
        if (err) {
            log_vqe_err("Process", err);
            continue;
        }
        if (st.aec_enabled) {
            aec_align_observe(&al, vqe, st.frames);
        }

        const float *vqe0 = NULL;
        size_t vqe0_n = 0;
        err = vqe_get_out(vqe, 6, 0, &vqe0, &vqe0_n);
        if (!err && vqe0 && vqe0_n > 0 && vqe0_n <= 4096) {
            double vqe_sq = 0.0;
            for (size_t i = 0; i < vqe0_n; i++) {
                double v = (double)vqe0[i] * 32768.0;
                vqe_sq += v * v;
            }
            float cur_vqe = sqrtf((float)(vqe_sq / (double)vqe0_n));
            st.vqe_rms = (st.frames == 1) ? cur_vqe : (st.vqe_rms * 0.75f + cur_vqe * 0.25f);

            if (send_pcm_f32(mic_fd, &mic_dst, mic_len, vqe0, vqe0_n, st.muted, carry, &carry_len)) {
                mark_seen(&seen_done, mic_sock, chosen, mics, spks, in_rate);
            }
        } else if (err && vqe_err_free) {
            vqe_err_free(err);
        }

        if (st.frames == 80 || (!shift_logged && (st.frames % 16) == 0 && vqe_get_shift)) {
            uint8_t sv[3] = {0, 0, 0};
            int32_t sh[3] = {0, 0, 0};
            if (vqe_get_shift) {
                void *e = vqe_get_shift(vqe, sv, sh);
                if (e && vqe_err_free) vqe_err_free(e);
            }
            int locked = (sv[0] || sv[1] || sv[2]);
            if (st.frames == 80 || (locked && !shift_logged)) {
                if (locked) shift_logged = 1;
                uint8_t deg = 0;
                if (vqe_is_degraded) {
                    void *e = vqe_is_degraded(vqe, &deg);
                    if (e && vqe_err_free) vqe_err_free(e);
                }
                int shift_ms = sv[0] ? (int)sh[0] : (sv[1] ? (int)sh[1] : (sv[2] ? (int)sh[2] : -1));
                char shift_buf[32];
                if (locked) snprintf(shift_buf, sizeof(shift_buf), "%dms", shift_ms);
                else snprintf(shift_buf, sizeof(shift_buf), "none");
                double erle = (st.spk_rms > 50.0f && st.vqe_rms > 1.0f && st.mic_rms > 1.0f)
                                  ? 20.0 * log10((double)st.mic_rms / (double)st.vqe_rms)
                                  : 0.0;
                fprintf(stderr, "jarvis-vqe-android: aec=%s spk_offset=%d mic_delay=%d spk_delay=%d shift=%s mic_rms=%.1f spk_rms=%.1f vqe_rms=%.1f erle=%.1fdB degraded=%d\n",
                        st.aec_enabled ? "on" : "off", st.spk_offset, al.mic_delay, al.spk_delay, shift_buf,
                        st.mic_rms, st.spk_rms, st.vqe_rms, erle, (int)deg);
            }
        }
    }

    if (mpcm) t_pcm_close(mpcm);
    pthread_join(spk_th, NULL);
    pthread_mutex_destroy(&ss.mu);
    if (ctl_fd >= 0) { close(ctl_fd); unlink(ctl_sock); }
    if (mic_fd >= 0) close(mic_fd);
    vqe_free(vqe);
    aec_align_free(&al);
    free(raw_mic);
    free(mic_f32);
    free(spk_f32);
    free(spk_snap);
    return 0;
}
