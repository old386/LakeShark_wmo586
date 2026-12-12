/*
 * SAT BOLINHA - Receptor e Scanner UHF SATCOM (243-270 MHz) para LakeShark
 * Somente escuta (RX) em FM - LR2021, RTL-SDR e HackRF
 *
 * Recursos:
 *   - Aba SCANNER: varredura rapida 243-270 MHz (subfaixas + completa),
 *     ajuste fino (5 / 12,5 / 25 kHz), S-meter por SNR, espectro RF ao vivo
 *     com lap_dots e botao "+ FAV" para salvar qualquer canal ativo na hora.
 *   - Aba FAVORITOS: lista pre-carregada com frequencias classicas do
 *     satelite bolinha + ate 32 slots salvaveis (persistidos no aparelho),
 *     varredura rapida dedicada ("VARRER FAV") e inclusao manual ("NOVO").
 *   - Aba AJUSTES: selecao de radio (AUTO / LR2021 / RTL-SDR / HackRF),
 *     passo, squelch SNR, log CSV no SD (/sdcard/satbolinha/hits.csv) e
 *     restauracao dos favoritos padrao.
 *   - Teclado grande em tela cheia (padrao LakeShark) com caracteres
 *     maximizados e botoes DEL, APAGAR, CANCEL e OK.
 *   - Rotacao livre em Retrato e Paisagem.
 */

#include "lakeshark_app.h"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define APP_VER         "1.0.0"

#define FREQ_MIN_HZ     243000000u
#define FREQ_MAX_HZ     270000000u
#define FAV_MAX         32
#define FAV_NAME_LEN    15
#define SPEC_BINS       64
#define SPEC_MAX_W      80
#define SPEC_MAX_H      24

#define SD_DIR_PATH     "/sdcard/satbolinha"
#define SD_LOG_PATH     "/sdcard/satbolinha/hits.csv"

/* Paleta padrao LakeShark */
#define A_TXT           LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_BLACK)
#define A_DIM           LAP_ATTR(LAP_WHITE, LAP_BLACK)
#define A_FAINT         LAP_ATTR(LAP_BLACK | LAP_BRIGHT, LAP_BLACK)
#define A_ACC           LAP_ATTR(LAP_CYAN | LAP_BRIGHT, LAP_BLACK)
#define A_BAR           LAP_ATTR(LAP_BLACK, LAP_CYAN | LAP_BRIGHT)
#define A_PANEL         LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_BLUE)
#define A_PLBL          LAP_ATTR(LAP_CYAN | LAP_BRIGHT, LAP_BLUE)
#define A_OK            LAP_ATTR(LAP_GREEN | LAP_BRIGHT, LAP_BLACK)
#define A_WARN          LAP_ATTR(LAP_YELLOW | LAP_BRIGHT, LAP_BLACK)
#define A_ERR           LAP_ATTR(LAP_RED | LAP_BRIGHT, LAP_BLACK)

/* Subfaixas de varredura */
typedef struct {
    const char *label;
    uint32_t min_hz;
    uint32_t max_hz;
} subband_t;

static const subband_t SUBBANDS[4] = {
    { "250-260", 250000000u, 260000000u },
    { "260-270", 260000000u, 270000000u },
    { "243-250", 243000000u, 250000000u },
    { "243-270", 243000000u, 270000000u }
};

static const uint32_t STEPS_HZ[3] = { 5000u, 12500u, 25000u };

/* Canais classicos pre-carregados nos Favoritos */
typedef struct {
    uint32_t hz;
    const char *name;
} preset_fav_t;

static const preset_fav_t DEFAULT_FAVS[] = {
    { 255550000u, "BOLINHA 255.55" },
    { 255400000u, "SATCOM 255.40"  },
    { 255250000u, "SATCOM 255.25"  },
    { 256950000u, "SATCOM 256.95"  },
    { 257150000u, "SATCOM 257.15"  },
    { 258650000u, "SATCOM 258.65"  },
    { 261575000u, "SATCOM 261.57"  },
    { 265550000u, "SATCOM 265.55"  },
    { 267050000u, "SATCOM 267.05"  },
    { 269950000u, "SATCOM 269.95"  }
};
#define DEFAULT_FAV_COUNT ((int)(sizeof(DEFAULT_FAVS) / sizeof(DEFAULT_FAVS[0])))

/* Preferencia de radio */
enum {
    RPREF_AUTO = 0,
    RPREF_LR2021,
    RPREF_RTL,
    RPREF_HACKRF
};

/* Abas principais */
enum {
    TAB_SCAN = 0,
    TAB_FAV,
    TAB_CFG
};

/* Modo de operacao do scanner */
enum {
    SCAN_OFF = 0,
    SCAN_BAND,
    SCAN_FAV
};

/* Destino do teclado grande */
enum {
    KP_NONE = 0,
    KP_TUNE,
    KP_ADD_FAV
};

/* IDs de botoes (hitboxes) */
enum {
    B_NONE = 0,
    B_TAB0, B_TAB1, B_TAB2,
    /* Scanner */
    B_VFO, B_SUB0, B_SUB1, B_SUB2, B_SUB3,
    B_STEP_DN, B_STEP_UP, B_STEP_CYCLE,
    B_SQ_DN, B_SQ_UP,
    B_RUN, B_SKIP, B_ADDFAV, B_MUTE,
    /* Favoritos */
    B_F_SCAN, B_F_NEW, B_F_TOGSCAN, B_F_DEL, B_F_UP, B_F_DOWN,
    /* Ajustes */
    B_C_RADIO0, B_C_RADIO1, B_C_RADIO2, B_C_RADIO3,
    B_C_STEP, B_C_SQ_DN, B_C_SQ_UP, B_C_LOG, B_C_RESET_FAV,
    /* Teclado grande */
    B_KP_0 = 60, B_KP_1, B_KP_2, B_KP_3, B_KP_4,
    B_KP_5, B_KP_6, B_KP_7, B_KP_8, B_KP_9,
    B_KP_DOT, B_KP_DEL, B_KP_CLEAR, B_KP_CANCEL, B_KP_OK,
    /* Linhas da lista de favoritos */
    B_FROW0 = 100
};

/* Estruturas persistidas */
typedef struct {
    uint32_t magic;         /* 0x53424331 ("SBC1") */
    uint32_t freq_hz;
    uint8_t  subband;       /* 0..3 */
    uint8_t  step_idx;      /* 0..2 */
    int8_t   sq_snr_db;     /* 2..26 dB acima do piso */
    uint8_t  radio_pref;    /* RPREF_* */
    uint8_t  mute;
    uint8_t  sd_log;
    uint8_t  pad[2];
} app_cfg_t;

typedef struct {
    uint32_t hz;
    char     name[FAV_NAME_LEN + 1];
    uint8_t  scan;          /* 1 = participa de VARRER FAV */
    uint8_t  pad[3];
} fav_item_t;

typedef struct {
    char       magic[4];    /* "SBF1" */
    uint32_t   count;
    fav_item_t item[FAV_MAX];
} fav_file_t;

typedef struct {
    int x, y, w, h, id;
} hit_t;

/* Estado global */
static struct {
    app_cfg_t cfg;
    fav_file_t favs;
    bool cfg_dirty;

    int tab;
    int fav_sel;
    int fav_top;

    /* Scanner */
    int      scan_mode;     /* SCAN_OFF / SCAN_BAND / SCAN_FAV */
    int      scan_fav_idx;
    bool     scan_holding;
    uint32_t tune_ms;
    uint32_t last_sig_ms;

    /* Radio & audio */
    lap_radio_info_t rlist[LAP_RADIOS_MAX];
    int      rcount;
    uint32_t rlist_ms;

    int      rx_h;
    int      dec_h;
    int      radio_idx;
    uint8_t  radio_kind;
    char     radio_name[20];
    uint64_t tuned_hz;
    uint32_t rx_retry_at;
    uint32_t dec_retry_at;
    bool     audio_listening;
    char     rstat[40];
    bool     rerr;

    /* Espectro & sinal */
    float    spec_db[SPEC_BINS];
    uint32_t spec_seq;
    bool     spec_valid;
    float    peak_db;
    float    floor_db;
    float    snr_db;
    bool     sq_open;

    /* Log SD */
    int      sd_mkdir_job;
    int      sd_log_job;
    char     sd_log_buf[128];
    uint32_t last_log_hz;
    uint32_t last_log_ms;
    uint32_t log_hits;

    /* Teclado grande em tela cheia */
    int      kp_mode;       /* KP_NONE / KP_TUNE / KP_ADD_FAV */
    char     kp_buf[12];
    int      kp_len;
    char     kp_err[32];
    uint32_t kp_err_until;

    /* Mensagem rapida (toast) */
    char     toast[36];
    uint32_t toast_until;

    /* Toque & hitboxes */
    hit_t    hits[72];
    int      nhits;
    int      flash_id;
    uint32_t flash_until;
    uint32_t last_touch_ms;
} g;

static int16_t pcm_buf[1024];
static uint8_t spec_dots[SPEC_MAX_W * 2 * SPEC_MAX_H * 3];

/* ================= Utilitarios ================= */

static inline bool time_reached(uint32_t now, uint32_t target)
{
    return (int32_t)(now - target) >= 0;
}

static uint32_t clamp_freq(uint32_t hz)
{
    if (hz < FREQ_MIN_HZ) return FREQ_MIN_HZ;
    if (hz > FREQ_MAX_HZ) return FREQ_MAX_HZ;
    return hz;
}

static void fmt_mhz3(char *out, size_t cap, uint32_t hz)
{
    snprintf(out, cap, "%u.%03u",
             (unsigned)(hz / 1000000u),
             (unsigned)((hz % 1000000u) / 1000u));
}

static void fmt_mhz4(char *out, size_t cap, uint32_t hz)
{
    unsigned frac = (unsigned)((hz % 1000000u) / 100u);
    if (frac % 10u == 0u) {
        snprintf(out, cap, "%u.%03u", (unsigned)(hz / 1000000u), frac / 10u);
    } else {
        snprintf(out, cap, "%u.%04u", (unsigned)(hz / 1000000u), frac);
    }
}

static const char *step_label(uint8_t idx)
{
    if (idx == 0) return "5k";
    if (idx == 1) return "12,5k";
    return "25k";
}

static const char *rpref_label(uint8_t p)
{
    switch (p) {
    case RPREF_LR2021: return "LR2021";
    case RPREF_RTL:    return "RTL-SDR";
    case RPREF_HACKRF: return "HACKRF";
    default:           return "AUTO";
    }
}

static void show_toast(const char *msg, uint32_t ms)
{
    snprintf(g.toast, sizeof(g.toast), "%s", msg);
    g.toast_until = lap_millis() + ms;
}

/* Quickselect O(N) para achar percentil 25 do piso de ruido */
static float quickselect_f(float *a, int n, int k)
{
    int l = 0, r = n - 1;
    while (l < r) {
        float pv = a[(l + r) >> 1];
        int i = l, j = r;
        while (i <= j) {
            while (a[i] < pv) i++;
            while (a[j] > pv) j--;
            if (i <= j) {
                float t = a[i]; a[i] = a[j]; a[j] = t;
                i++; j--;
            }
        }
        if (k <= j) r = j;
        else if (k >= i) l = i;
        else break;
    }
    return a[k];
}

static bool is_landscape(void)
{
    int cw = 8, ch = 16;
    lap_cell_px(&cw, &ch);
    if (cw < 1) cw = 1;
    if (ch < 1) ch = 1;
    return lap_cols() * cw > lap_rows() * ch;
}

/* ================= Persistencia e Favoritos ================= */

static void save_cfg(void)
{
    g.cfg.magic = 0x53424331u;
    lap_settings_set("cfg", &g.cfg, sizeof(g.cfg));
    g.cfg_dirty = false;
}

static void save_favs(void)
{
    memcpy(g.favs.magic, "SBF1", 4);
    lap_save("favs", &g.favs, sizeof(g.favs));
}

static void reset_default_favs(void)
{
    memset(&g.favs, 0, sizeof(g.favs));
    memcpy(g.favs.magic, "SBF1", 4);
    g.favs.count = (uint32_t)DEFAULT_FAV_COUNT;
    for (int i = 0; i < DEFAULT_FAV_COUNT; i++) {
        g.favs.item[i].hz = DEFAULT_FAVS[i].hz;
        snprintf(g.favs.item[i].name, sizeof(g.favs.item[i].name), "%s", DEFAULT_FAVS[i].name);
        g.favs.item[i].scan = 1;
    }
    g.fav_sel = 0;
    g.fav_top = 0;
    save_favs();
}

static int fav_find(uint32_t hz)
{
    for (uint32_t i = 0; i < g.favs.count; i++) {
        int64_t diff = (int64_t)g.favs.item[i].hz - (int64_t)hz;
        if (diff < 0) diff = -diff;
        if (diff <= 500) return (int)i;
    }
    return -1;
}

static bool fav_add(uint32_t hz, const char *custom_name)
{
    hz = clamp_freq(hz);
    int idx = fav_find(hz);
    if (idx >= 0) {
        g.fav_sel = idx;
        show_toast("JA ESTA NOS FAVORITOS", 1500u);
        return false;
    }
    if (g.favs.count >= FAV_MAX) {
        show_toast("FAVORITOS CHEIO (32)", 1800u);
        return false;
    }
    idx = (int)g.favs.count++;
    memset(&g.favs.item[idx], 0, sizeof(g.favs.item[idx]));
    g.favs.item[idx].hz = hz;
    g.favs.item[idx].scan = 1;
    if (custom_name && custom_name[0]) {
        snprintf(g.favs.item[idx].name, sizeof(g.favs.item[idx].name), "%.*s", FAV_NAME_LEN, custom_name);
    } else {
        char f[16];
        fmt_mhz4(f, sizeof(f), hz);
        snprintf(g.favs.item[idx].name, sizeof(g.favs.item[idx].name), "BOL %s", f);
    }
    g.fav_sel = idx;
    save_favs();
    show_toast("SALVO NOS FAVORITOS", 1500u);
    return true;
}

static void fav_delete_selected(void)
{
    if (g.fav_sel < 0 || g.fav_sel >= (int)g.favs.count) return;
    for (uint32_t i = (uint32_t)g.fav_sel; i + 1 < g.favs.count; i++) {
        g.favs.item[i] = g.favs.item[i + 1];
    }
    g.favs.count--;
    if (g.fav_sel >= (int)g.favs.count) g.fav_sel = (int)g.favs.count - 1;
    if (g.fav_sel < 0) g.fav_sel = 0;
    save_favs();
    show_toast("FAVORITO REMOVIDO", 1300u);
}

static void load_all(void)
{
    app_cfg_t c;
    if (lap_settings_get("cfg", &c, sizeof(c)) == (int)sizeof(c) && c.magic == 0x53424331u) {
        g.cfg = c;
        g.cfg.freq_hz = clamp_freq(g.cfg.freq_hz);
        if (g.cfg.subband > 3) g.cfg.subband = 0;
        if (g.cfg.step_idx > 2) g.cfg.step_idx = 2;
        if (g.cfg.sq_snr_db < 2) g.cfg.sq_snr_db = 2;
        if (g.cfg.sq_snr_db > 26) g.cfg.sq_snr_db = 26;
        if (g.cfg.radio_pref > RPREF_HACKRF) g.cfg.radio_pref = RPREF_AUTO;
    } else {
        memset(&g.cfg, 0, sizeof(g.cfg));
        g.cfg.magic = 0x53424331u;
        g.cfg.freq_hz = 255550000u;
        g.cfg.subband = 0;       /* 250-260 MHz */
        g.cfg.step_idx = 2;      /* 25 kHz */
        g.cfg.sq_snr_db = 6;     /* +6 dB acima do piso */
        g.cfg.radio_pref = RPREF_AUTO;
        g.cfg.mute = 0;
        g.cfg.sd_log = 1;
    }

    static fav_file_t ff;
    if (lap_load("favs", &ff, sizeof(ff)) == (int)sizeof(ff) &&
        memcmp(ff.magic, "SBF1", 4) == 0 && ff.count <= FAV_MAX) {
        g.favs = ff;
        for (uint32_t i = 0; i < g.favs.count; i++) {
            g.favs.item[i].hz = clamp_freq(g.favs.item[i].hz);
            g.favs.item[i].name[FAV_NAME_LEN] = '\0';
        }
    } else {
        reset_default_favs();
    }
}

/* ================= Radio, Espectro e Log SD ================= */

static void reset_spectrum(void)
{
    g.spec_valid = false;
    g.peak_db = -135.0f;
    g.floor_db = -135.0f;
    g.snr_db = 0.0f;
    g.sq_open = false;
    for (int i = 0; i < SPEC_BINS; i++) g.spec_db[i] = -135.0f;
}

static void decoder_detach(void)
{
    if (g.dec_h > 0) lap_rx_decoder_detach(g.dec_h);
    g.dec_h = -1;
    if (g.audio_listening) {
        lap_audio_listen(false);
        g.audio_listening = false;
    }
}

static void rx_close(void)
{
    decoder_detach();
    if (g.rx_h > 0) lap_rx_close(g.rx_h);
    g.rx_h = -1;
    g.tuned_hz = 0;
    reset_spectrum();
}

static void refresh_radios(uint32_t now, bool force)
{
    if (!force && !time_reached(now, g.rlist_ms)) return;
    g.rlist_ms = now + 1000u;
    g.rcount = lap_radio_list(g.rlist, LAP_RADIOS_MAX);
    if (g.rcount < 0) g.rcount = 0;
}

static int pick_radio(void)
{
    int best = -1, best_score = -1;
    for (int i = 0; i < g.rcount; i++) {
        const lap_radio_info_t *r = &g.rlist[i];
        if (!r->present || r->busy) continue;
        if (g.cfg.radio_pref == RPREF_LR2021 && r->kind != LAP_RADIO_KIND_LR2021) continue;
        if (g.cfg.radio_pref == RPREF_RTL    && r->kind != LAP_RADIO_KIND_RTL)    continue;
        if (g.cfg.radio_pref == RPREF_HACKRF && r->kind != LAP_RADIO_KIND_HACKRF) continue;

        int sc = 0;
        if (r->kind == LAP_RADIO_KIND_RTL)         sc = 40;
        else if (r->kind == LAP_RADIO_KIND_LR2021) sc = 30;
        else if (r->kind == LAP_RADIO_KIND_HACKRF) sc = 20;
        else sc = 5;

        if (r->min_hz <= FREQ_MIN_HZ && r->max_hz >= FREQ_MAX_HZ) sc += 100;
        else if (r->min_hz <= g.cfg.freq_hz && r->max_hz >= g.cfg.freq_hz) sc += 50;

        if (sc > best_score) {
            best_score = sc;
            best = i;
        }
    }
    return best;
}

static void tune_freq(uint32_t hz, bool mark_dirty)
{
    hz = clamp_freq(hz);
    g.cfg.freq_hz = hz;
    g.tune_ms = lap_millis();
    reset_spectrum();
    if (g.rx_h > 0 && lap_rx_state(g.rx_h) == LAP_RX_RUNNING) {
        if (lap_rx_tune(g.rx_h, hz) == 0) g.tuned_hz = hz;
    }
    if (mark_dirty) g.cfg_dirty = true;
}

static void poll_sd(void)
{
    if (g.sd_mkdir_job >= 0 && lap_sd_poll(g.sd_mkdir_job) != LAP_SD_PENDING) {
        g.sd_mkdir_job = -1;
    }
    if (g.sd_log_job >= 0 && lap_sd_poll(g.sd_log_job) != LAP_SD_PENDING) {
        g.sd_log_job = -1;
    }
}

static void log_signal_hit(uint32_t now)
{
    if (!g.cfg.sd_log) return;
    if (g.sd_mkdir_job >= 0 || g.sd_log_job >= 0) return;
    if (g.cfg.freq_hz == g.last_log_hz && (now - g.last_log_ms) < 15000u) return;

    char f[16];
    fmt_mhz4(f, sizeof(f), g.cfg.freq_hz);
    lap_time_t tm;
    memset(&tm, 0, sizeof(tm));
    lap_time(&tm);
    unsigned long ts = tm.unix > 0 ? (unsigned long)tm.unix : (unsigned long)(now / 1000u);

    snprintf(g.sd_log_buf, sizeof(g.sd_log_buf),
             "%lu,%s,%.1f,%.1f,%.1f,%s\n",
             ts, f, (double)g.snr_db, (double)g.peak_db, (double)g.floor_db,
             g.radio_name[0] ? g.radio_name : "RF");
    g.sd_log_job = lap_sd_write(SD_LOG_PATH, LAP_SD_APPEND,
                                g.sd_log_buf, (uint32_t)strlen(g.sd_log_buf));
    if (g.sd_log_job >= 0) {
        g.last_log_hz = g.cfg.freq_hz;
        g.last_log_ms = now;
        g.log_hits++;
    }
}

static void radio_service(uint32_t now)
{
    refresh_radios(now, g.tab == TAB_CFG || g.rx_h <= 0);

    if (g.rx_h <= 0) {
        if (!time_reached(now, g.rx_retry_at)) return;
        int idx = pick_radio();
        if (idx < 0) {
            snprintf(g.rstat, sizeof(g.rstat), "SEM RADIO (%s)", rpref_label(g.cfg.radio_pref));
            g.rerr = true;
            g.rx_retry_at = now + 1000u;
            return;
        }
        g.radio_idx = idx;
        g.radio_kind = g.rlist[idx].kind;
        snprintf(g.radio_name, sizeof(g.radio_name), "%s", g.rlist[idx].name);

        lap_rx_config_t rc;
        memset(&rc, 0, sizeof(rc));
        rc.center_hz = g.cfg.freq_hz;
        rc.rate_hz = (g.radio_kind == LAP_RADIO_KIND_LR2021) ? 125000u : 0u;
        rc.gain_tenths_db = LAP_GAIN_AUTO;

        int h = lap_rx_open(idx, &rc);
        if (h <= 0) {
            snprintf(g.rstat, sizeof(g.rstat), "ERRO ABRIR %s", g.radio_name);
            g.rerr = true;
            g.rx_h = -1;
            g.rx_retry_at = now + 2500u;
            return;
        }
        g.rx_h = h;
        g.tuned_hz = g.cfg.freq_hz;
        g.dec_retry_at = now;
        g.rerr = false;
        snprintf(g.rstat, sizeof(g.rstat), "ABRINDO %s...", g.radio_name);
        return;
    }

    int st = lap_rx_state(g.rx_h);
    if (st < 0) {
        rx_close();
        snprintf(g.rstat, sizeof(g.rstat), "RADIO DESCONECTADO");
        g.rerr = true;
        g.rx_retry_at = now + 2000u;
        return;
    }
    if (st != LAP_RX_RUNNING) return;

    if (g.tuned_hz != g.cfg.freq_hz) {
        if (lap_rx_tune(g.rx_h, g.cfg.freq_hz) == 0) {
            g.tuned_hz = g.cfg.freq_hz;
        }
    }

    /* Anexa decodificador FM nativo */
    if (g.dec_h <= 0 && time_reached(now, g.dec_retry_at)) {
        lap_decoder_config_t dcfg;
        memset(&dcfg, 0, sizeof(dcfg));
        dcfg.size = sizeof(dcfg);
        dcfg.version = 1;
        dcfg.decoder = LAP_DEC_FM;
        int dh = lap_rx_decoder_attach(g.rx_h, &dcfg);
        if (dh > 0) {
            g.dec_h = dh;
            snprintf(g.rstat, sizeof(g.rstat), "%s FM OK", g.radio_name);
            g.rerr = false;
        } else {
            g.dec_retry_at = now + 1500u;
            snprintf(g.rstat, sizeof(g.rstat), "%s (SO ESPECTRO)", g.radio_name);
            g.rerr = false;
        }
    }

    bool want_audio = (g.dec_h > 0 && !g.cfg.mute);
    if (want_audio != g.audio_listening) {
        lap_audio_listen(want_audio);
        g.audio_listening = want_audio;
    }

    /* Le espectro somente quando ha linha nova */
    uint32_t seq = g.spec_seq;
    float tmp[SPEC_BINS];
    if (lap_rx_spectrum(g.rx_h, tmp, SPEC_BINS, &seq) > 0 && seq != g.spec_seq) {
        g.spec_seq = seq;
        /* Aguarda 55 ms apos sintonia para evitar leitura fantasma */
        if ((now - g.tune_ms) >= 55u) {
            memcpy(g.spec_db, tmp, sizeof(tmp));
            float sorted[SPEC_BINS];
            memcpy(sorted, tmp, sizeof(tmp));
            g.floor_db = quickselect_f(sorted, SPEC_BINS, SPEC_BINS / 4);

            /* Pico no centro do canal (+/- ~15% da largura) */
            float pk = -140.0f;
            int c0 = (SPEC_BINS / 2) - 4;
            int c1 = (SPEC_BINS / 2) + 4;
            for (int i = c0; i <= c1; i++) {
                if (g.spec_db[i] > pk) pk = g.spec_db[i];
            }
            g.peak_db = pk;
            g.snr_db = g.peak_db - g.floor_db;
            g.spec_valid = true;
            g.sq_open = (g.snr_db >= (float)g.cfg.sq_snr_db);
            if (g.sq_open) {
                g.last_sig_ms = now;
                log_signal_hit(now);
            }
        }
    }

    /* Drena sempre o buffer de audio FM; envia ao falante so com squelch aberto */
    if (g.audio_listening) {
        for (int i = 0; i < 2; i++) {
            int n = lap_audio_read(pcm_buf, (int)(sizeof(pcm_buf) / sizeof(pcm_buf[0])));
            if (n <= 0) break;
            if (g.sq_open) lap_audio_write(pcm_buf, n);
        }
    }
}

/* ================= Motor do Scanner ================= */

static int next_scan_fav(int from)
{
    if (g.favs.count == 0) return -1;
    for (uint32_t k = 1; k <= g.favs.count; k++) {
        int i = (int)(((uint32_t)(from < 0 ? (int)g.favs.count - 1 : from) + k) % g.favs.count);
        if (g.favs.item[i].scan) return i;
    }
    return -1;
}

static void scan_stop(void)
{
    if (g.scan_mode == SCAN_OFF) return;
    g.scan_mode = SCAN_OFF;
    g.scan_holding = false;
    save_cfg();
}

static void scan_start_band(void)
{
    const subband_t *sb = &SUBBANDS[g.cfg.subband];
    g.scan_mode = SCAN_BAND;
    g.scan_holding = false;
    if (g.cfg.freq_hz < sb->min_hz || g.cfg.freq_hz > sb->max_hz) {
        tune_freq(sb->min_hz, false);
    } else {
        g.tune_ms = lap_millis();
    }
}

static void scan_start_favs(void)
{
    int idx = next_scan_fav(g.fav_sel - 1);
    if (idx < 0) {
        show_toast("NENHUM FAV COM [S]", 1500u);
        return;
    }
    g.scan_mode = SCAN_FAV;
    g.scan_holding = false;
    g.scan_fav_idx = idx;
    g.fav_sel = idx;
    tune_freq(g.favs.item[idx].hz, false);
}

static void scan_step_next(void)
{
    g.scan_holding = false;
    if (g.scan_mode == SCAN_BAND) {
        const subband_t *sb = &SUBBANDS[g.cfg.subband];
        uint32_t step = STEPS_HZ[g.cfg.step_idx];
        uint32_t next = g.cfg.freq_hz + step;
        if (next > sb->max_hz || next < sb->min_hz) next = sb->min_hz;
        tune_freq(next, false);
    } else if (g.scan_mode == SCAN_FAV) {
        int idx = next_scan_fav(g.scan_fav_idx);
        if (idx < 0) { scan_stop(); return; }
        g.scan_fav_idx = idx;
        g.fav_sel = idx;
        tune_freq(g.favs.item[idx].hz, false);
    }
}

static void scan_pump(uint32_t now)
{
    if (g.scan_mode == SCAN_OFF) return;
    if (g.rx_h <= 0 || lap_rx_state(g.rx_h) != LAP_RX_RUNNING) return;

    if (g.sq_open) {
        g.scan_holding = true;
        return;
    }
    if (g.scan_holding) {
        if ((now - g.last_sig_ms) >= 3000u) {
            scan_step_next();
        }
        return;
    }
    /* Dwell rapido de 120 ms por canal */
    if ((now - g.tune_ms) >= 120u) {
        scan_step_next();
    }
}

/* ================= Primitivas de Desenho ================= */

static void add_hit(int x, int y, int w, int h, int id)
{
    if (w <= 0 || h <= 0) return;
    if (g.nhits < (int)(sizeof(g.hits) / sizeof(g.hits[0]))) {
        hit_t *k = &g.hits[g.nhits++];
        k->x = x; k->y = y; k->w = w; k->h = h; k->id = id;
    }
}

static void put_clip(int x, int y, int w, const char *s, uint8_t attr)
{
    int C = lap_cols(), R = lap_rows();
    if (w <= 0 || y < 0 || y >= R || x >= C) return;
    if (x < 0) {
        int skip = -x;
        if ((int)strlen(s) <= skip) return;
        s += skip;
        w -= skip;
        x = 0;
    }
    if (x + w > C) w = C - x;
    if (w <= 0) return;
    char buf[96];
    if (w >= (int)sizeof(buf)) w = (int)sizeof(buf) - 1;
    snprintf(buf, sizeof(buf), "%.*s", w, s);
    lap_put_str(x, y, buf, attr);
}

static void put_center(int x, int y, int w, const char *s, uint8_t attr)
{
    int len = (int)strlen(s);
    if (len > w) len = w;
    if (len <= 0) return;
    put_clip(x + (w - len) / 2, y, len, s, attr);
}

static int big_width(const char *s)
{
    int w = 0;
    for (const char *p = s; *p; p++) w += (*p == '.') ? 2 : 4;
    return w > 0 ? w - 1 : 0;
}

static void big_text(int x, int y, const char *s, uint8_t attr)
{
    for (const char *p = s; *p; p++) {
        if (*p == '.') { lap_put_cell(x, y + 4, LAP_BLOCK, attr); x += 2; }
        else if (*p == ' ') { x += 4; }
        else { lap_big_char(x, y, *p, attr); x += 4; }
    }
}

static void draw_btn(int x, int y, int w, int h, const char *lbl, int bg, int id)
{
    if (w <= 0 || h <= 0) return;
    uint32_t now = lap_millis();
    bool lit = (g.flash_id == id) && !time_reached(now, g.flash_until);
    int fg = (bg == LAP_YELLOW || bg == LAP_CYAN || bg == LAP_GREEN ||
              bg == (LAP_CYAN | LAP_BRIGHT) || bg == (LAP_GREEN | LAP_BRIGHT) ||
              bg == (LAP_YELLOW | LAP_BRIGHT))
             ? LAP_BLACK : (LAP_WHITE | LAP_BRIGHT);
    uint8_t a = lit ? LAP_ATTR(LAP_BLACK, LAP_WHITE | LAP_BRIGHT) : LAP_ATTR(fg, bg);
    lap_fill(x, y, w, h, ' ', a);
    put_center(x, y + (h - 1) / 2, w, lbl, a);
    if (w > 2 && h > 1 && !lit) {
        lap_hline(x, y + h - 1, w, LAP_QUAD(0, 0, 1, 1), LAP_ATTR(LAP_BLACK, bg));
    }
    add_hit(x, y, w, h, id);
}

/* ================= Teclado Grande Padrao LakeShark ================= */

/* Desenha um digito (0-9 ou '.') no maior tamanho possivel dentro da tecla */
static void draw_kp_glyph(int x, int y, int w, int h, char ch, uint8_t attr)
{
    if (w >= 5 && h >= 5) {
        int gx = x + (w - 3) / 2;
        int gy = y + (h - 5) / 2;
        if (ch == '.') {
            lap_fill(gx, gy + 3, 2, 2, ' ', LAP_ATTR(LAP_BLACK, attr & 0x0Fu));
            lap_put_cell(gx,     gy + 4, LAP_BLOCK, attr);
            lap_put_cell(gx + 1, gy + 4, LAP_BLOCK, attr);
        } else {
            lap_big_char(gx, gy, ch, attr);
        }
        return;
    }
    /* Fallback 3x3 em blocos caso a tecla fique com altura 3 ou 4 */
    if (w >= 5 && h >= 3 && ch >= '0' && ch <= '9') {
        static const uint8_t G3[10][3] = {
            { 7, 5, 7 }, /* 0 */
            { 2, 2, 7 }, /* 1 */
            { 7, 3, 7 }, /* 2 */
            { 7, 3, 7 }, /* 3 - ajustado abaixo */
            { 5, 7, 1 }, /* 4 */
            { 7, 6, 7 }, /* 5 */
            { 4, 7, 7 }, /* 6 */
            { 7, 1, 1 }, /* 7 */
            { 7, 7, 7 }, /* 8 */
            { 7, 7, 1 }  /* 9 */
        };
        (void)G3;
        char s[2] = { ch, '\0' };
        put_center(x, y + (h - 1) / 2, w, s, attr);
        return;
    }
    char s[2] = { ch, '\0' };
    put_center(x, y + (h - 1) / 2, w, s, attr);
}

static void draw_kp_key(int x, int y, int w, int h, const char *lbl, char big_ch, int bg, int id)
{
    if (w <= 0 || h <= 0) return;
    uint32_t now = lap_millis();
    bool lit = (g.flash_id == id) && !time_reached(now, g.flash_until);
    int fg = (bg == LAP_YELLOW || bg == LAP_CYAN || bg == LAP_GREEN ||
              bg == (LAP_YELLOW | LAP_BRIGHT) || bg == (LAP_GREEN | LAP_BRIGHT))
             ? LAP_BLACK : (LAP_WHITE | LAP_BRIGHT);
    uint8_t a = lit ? LAP_ATTR(LAP_BLACK, LAP_WHITE | LAP_BRIGHT) : LAP_ATTR(fg, bg);
    lap_fill(x, y, w, h, ' ', a);

    if (big_ch) {
        draw_kp_glyph(x, y, w, h, big_ch, a);
    } else {
        put_center(x, y + (h - 1) / 2, w, lbl, a);
    }
    if (w > 2 && h > 1 && !lit) {
        lap_hline(x, y + h - 1, w, LAP_QUAD(0, 0, 1, 1), LAP_ATTR(LAP_BLACK, bg));
    }
    add_hit(x, y, w, h, id);
}

static void kp_open(int mode, uint32_t initial_hz)
{
    g.kp_mode = mode;
    g.kp_err[0] = '\0';
    g.kp_err_until = 0;
    if (mode == KP_TUNE && initial_hz >= FREQ_MIN_HZ && initial_hz <= FREQ_MAX_HZ) {
        fmt_mhz3(g.kp_buf, sizeof(g.kp_buf), initial_hz);
        g.kp_len = (int)strlen(g.kp_buf);
    } else {
        g.kp_buf[0] = '\0';
        g.kp_len = 0;
    }
}

static bool kp_parse_mhz(const char *s, uint32_t *out_hz)
{
    if (!s || !s[0]) return false;
    uint64_t int_part = 0;
    uint64_t frac_part = 0;
    uint64_t frac_div = 1;
    bool seen_digit = false;
    bool in_frac = false;

    for (const char *p = s; *p; p++) {
        if (*p >= '0' && *p <= '9') {
            seen_digit = true;
            uint32_t d = (uint32_t)(*p - '0');
            if (!in_frac) {
                int_part = int_part * 10u + d;
                if (int_part > 999u) return false;
            } else if (frac_div < 1000000u) {
                frac_part = frac_part * 10u + d;
                frac_div *= 10u;
            }
        } else if (*p == '.' && !in_frac) {
            in_frac = true;
        } else {
            return false;
        }
    }
    if (!seen_digit) return false;

    uint64_t hz = int_part * 1000000ULL + (frac_part * 1000000ULL + frac_div / 2ULL) / frac_div;
    hz = ((hz + 250ULL) / 500ULL) * 500ULL; /* alinha em 0,5 kHz */
    if (hz < FREQ_MIN_HZ || hz > FREQ_MAX_HZ) return false;
    *out_hz = (uint32_t)hz;
    return true;
}

static void draw_keypad_fullscreen(int C, int R)
{
    uint32_t now = lap_millis();
    lap_clear(A_TXT);

    /* Cabecalho compacto */
    lap_fill(0, 0, C, 1, ' ', A_BAR);
    put_clip(1, 0, C - 2,
             g.kp_mode == KP_ADD_FAV ? "NOVO FAVORITO (243-270 MHz)" : "DIGITAR FREQUENCIA (243-270)",
             A_BAR);

    /* Visor do valor digitado (fonte grande se houver altura) */
    int disp_h = (R >= 28) ? 7 : 3;
    lap_fill(1, 1, C - 2, disp_h, ' ', A_PANEL);
    lap_box(1, 1, C - 2, disp_h, "MHz", A_PLBL);

    const char *shown = g.kp_len > 0 ? g.kp_buf : "255.550";
    uint8_t dattr = g.kp_len > 0 ? A_PANEL : LAP_ATTR(LAP_CYAN, LAP_BLUE);
    if (disp_h >= 7 && C - 4 >= big_width(shown)) {
        big_text(1 + (C - 2 - big_width(shown)) / 2, 2, shown, dattr);
    } else {
        char line[32];
        snprintf(line, sizeof(line), "%s MHz", shown);
        put_center(2, 1 + disp_h / 2, C - 4, line, dattr);
    }

    int gy = 1 + disp_h + 1;
    if (g.kp_err[0] && !time_reached(now, g.kp_err_until)) {
        lap_fill(1, gy - 1, C - 2, 1, ' ', LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_RED));
        put_center(1, gy - 1, C - 2, g.kp_err, LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_RED));
    }

    int avail_h = R - gy;
    if (avail_h < 8) avail_h = 8;

    if (is_landscape() && C >= 48) {
        /* PAISAGEM: grade 4 colunas x 4 linhas ocupando toda a tela restante */
        int rows_g = 4;
        int gap_y = (avail_h >= 19) ? 1 : 0;
        int kh = (avail_h - gap_y * (rows_g - 1)) / rows_g;
        if (kh < 2) kh = 2;

        int gap_x = 1;
        int kw = (C - 2 - gap_x * 3) / 4;
        int x0 = 1;
        int x1 = x0 + kw + gap_x;
        int x2 = x1 + kw + gap_x;
        int x3 = x2 + kw + gap_x;
        int kw3 = C - 1 - x3;

        int y0 = gy;
        int y1 = y0 + kh + gap_y;
        int y2 = y1 + kh + gap_y;
        int y3 = y2 + kh + gap_y;
        int kh3 = R - y3;

        draw_kp_key(x0, y0, kw,  kh,  "1", '1', LAP_BLUE, B_KP_1);
        draw_kp_key(x1, y0, kw,  kh,  "2", '2', LAP_BLUE, B_KP_2);
        draw_kp_key(x2, y0, kw,  kh,  "3", '3', LAP_BLUE, B_KP_3);
        draw_kp_key(x3, y0, kw3, kh,  "DEL", 0, LAP_YELLOW, B_KP_DEL);

        draw_kp_key(x0, y1, kw,  kh,  "4", '4', LAP_BLUE, B_KP_4);
        draw_kp_key(x1, y1, kw,  kh,  "5", '5', LAP_BLUE, B_KP_5);
        draw_kp_key(x2, y1, kw,  kh,  "6", '6', LAP_BLUE, B_KP_6);
        draw_kp_key(x3, y1, kw3, kh,  "APAGAR", 0, LAP_RED, B_KP_CLEAR);

        draw_kp_key(x0, y2, kw,  kh,  "7", '7', LAP_BLUE, B_KP_7);
        draw_kp_key(x1, y2, kw,  kh,  "8", '8', LAP_BLUE, B_KP_8);
        draw_kp_key(x2, y2, kw,  kh,  "9", '9', LAP_BLUE, B_KP_9);
        draw_kp_key(x3, y2, kw3, kh,  "CANCEL", 0, LAP_MAGENTA, B_KP_CANCEL);

        draw_kp_key(x0, y3, kw,  kh3, ".", '.', LAP_BLUE, B_KP_DOT);
        draw_kp_key(x1, y3, kw,  kh3, "0", '0', LAP_BLUE, B_KP_0);
        draw_kp_key(x2, y3, C - 1 - x2, kh3, "OK", 0, LAP_GREEN, B_KP_OK);
        return;
    }

    /* RETRATO: 4 linhas de digitos + 1 linha inferior (APAGAR | CANCEL | OK) */
    int rows_g = 5;
    int gap_y = (avail_h >= 24) ? 1 : 0;
    int kh = (avail_h - gap_y * (rows_g - 1)) / rows_g;
    if (kh < 2) kh = 2;

    int gap_x = 1;
    int kw = (C - 2 - gap_x * 2) / 3;
    int x0 = 1;
    int x1 = x0 + kw + gap_x;
    int x2 = x1 + kw + gap_x;
    int kw2 = C - 1 - x2;

    int ys[5];
    for (int i = 0; i < 5; i++) ys[i] = gy + i * (kh + gap_y);
    int kh_last = R - ys[4];
    if (kh_last < 2) kh_last = 2;

    draw_kp_key(x0, ys[0], kw,  kh, "1", '1', LAP_BLUE, B_KP_1);
    draw_kp_key(x1, ys[0], kw,  kh, "2", '2', LAP_BLUE, B_KP_2);
    draw_kp_key(x2, ys[0], kw2, kh, "3", '3', LAP_BLUE, B_KP_3);

    draw_kp_key(x0, ys[1], kw,  kh, "4", '4', LAP_BLUE, B_KP_4);
    draw_kp_key(x1, ys[1], kw,  kh, "5", '5', LAP_BLUE, B_KP_5);
    draw_kp_key(x2, ys[1], kw2, kh, "6", '6', LAP_BLUE, B_KP_6);

    draw_kp_key(x0, ys[2], kw,  kh, "7", '7', LAP_BLUE, B_KP_7);
    draw_kp_key(x1, ys[2], kw,  kh, "8", '8', LAP_BLUE, B_KP_8);
    draw_kp_key(x2, ys[2], kw2, kh, "9", '9', LAP_BLUE, B_KP_9);

    draw_kp_key(x0, ys[3], kw,  kh, ".", '.', LAP_BLUE, B_KP_DOT);
    draw_kp_key(x1, ys[3], kw,  kh, "0", '0', LAP_BLUE, B_KP_0);
    draw_kp_key(x2, ys[3], kw2, kh, "DEL", 0, LAP_YELLOW, B_KP_DEL);

    draw_kp_key(x0, ys[4], kw,  kh_last, "APAGAR", 0, LAP_RED, B_KP_CLEAR);
    draw_kp_key(x1, ys[4], kw,  kh_last, "CANCEL", 0, LAP_MAGENTA, B_KP_CANCEL);
    draw_kp_key(x2, ys[4], kw2, kh_last, "OK",     0, LAP_GREEN, B_KP_OK);
}

/* ================= Componentes Visuais Principais ================= */

static void draw_header_and_tabs(int C)
{
    lap_fill(0, 0, C, 1, ' ', A_BAR);
    put_clip(1, 0, C - 12, "SAT BOLINHA", A_BAR);

    const char *st = g.sq_open ? " SINAL " :
                     (g.scan_mode == SCAN_BAND ? " VARRE " :
                     (g.scan_mode == SCAN_FAV  ? " V.FAV " : " MANUAL"));
    uint8_t sattr = g.sq_open ? LAP_ATTR(LAP_BLACK, LAP_GREEN | LAP_BRIGHT) :
                    (g.scan_mode != SCAN_OFF ? LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_MAGENTA) :
                                               LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_BLUE));
    int sw = (int)strlen(st);
    int rx = C - 1 - sw;
    if (rx > 12) put_clip(rx, 0, sw, st, sattr);

    if (g.cfg.mute && rx > 19) {
        rx -= 6;
        put_clip(rx, 0, 5, " MUDO", LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_RED));
    }

    /* Abas (linhas 1..3) */
    static const char *TABS[3] = { "SCANNER", "FAVORITOS", "AJUSTES" };
    int tw = (C - 4) / 3;
    for (int i = 0; i < 3; i++) {
        int tx = 1 + i * (tw + 1);
        int w = (i == 2) ? (C - 1 - tx) : tw;
        bool on = (g.tab == i);
        uint8_t a = on ? LAP_ATTR(LAP_BLACK, LAP_CYAN | LAP_BRIGHT)
                       : LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_BLUE);
        lap_fill(tx, 1, w, 3, ' ', a);
        char lbl[20];
        if (i == TAB_FAV) snprintf(lbl, sizeof(lbl), "FAV(%u)", (unsigned)g.favs.count);
        else snprintf(lbl, sizeof(lbl), "%s", TABS[i]);
        put_center(tx, 2, w, lbl, a);
        if (on) lap_hline(tx, 3, w, LAP_QUAD(0, 0, 1, 1), LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_CYAN | LAP_BRIGHT));
        add_hit(tx, 1, w, 3, B_TAB0 + i);
    }

    /* Linha de status do radio / toast (linha 4) */
    uint32_t now = lap_millis();
    lap_fill(0, 4, C, 1, ' ', A_DIM);
    if (g.toast[0] && !time_reached(now, g.toast_until)) {
        lap_fill(0, 4, C, 1, ' ', LAP_ATTR(LAP_BLACK, LAP_YELLOW | LAP_BRIGHT));
        put_center(0, 4, C, g.toast, LAP_ATTR(LAP_BLACK, LAP_YELLOW | LAP_BRIGHT));
    } else {
        char info[64];
        snprintf(info, sizeof(info), " %s", g.rstat[0] ? g.rstat : "INICIANDO...");
        put_clip(0, 4, C - 12, info, g.rerr ? A_ERR : A_DIM);
        char rtag[16];
        snprintf(rtag, sizeof(rtag), "LOG:%s ", g.cfg.sd_log ? "ON" : "OFF");
        put_clip(C - (int)strlen(rtag), 4, (int)strlen(rtag), rtag, g.cfg.sd_log ? A_OK : A_FAINT);
    }
}

static int draw_vfo_card(int x, int y, int w, int max_h)
{
    char f[16];
    fmt_mhz4(f, sizeof(f), g.cfg.freq_hz);
    bool big = (w >= big_width(f) + 4) && (max_h >= 7);
    int ph = big ? 7 : 4;

    int fidx = fav_find(g.cfg.freq_hz);
    uint8_t bg_attr = g.sq_open ? LAP_ATTR(LAP_BLACK, LAP_GREEN | LAP_BRIGHT) : A_PANEL;
    uint8_t border_attr = g.sq_open ? LAP_ATTR(LAP_BLACK, LAP_GREEN | LAP_BRIGHT) : A_PLBL;

    lap_fill(x, y, w, ph, ' ', bg_attr);
    lap_box(x, y, w, ph, "", border_attr);
    put_clip(x + 2, y, w - 4, fidx >= 0 ? g.favs.item[fidx].name : "SATCOM UHF MHz", border_attr);

    if (big) {
        big_text(x + (w - big_width(f)) / 2, y + 1, f, bg_attr);
        put_center(x + 1, y + ph - 1, w - 2, "toque para digitar MHz", border_attr);
    } else {
        char line[24];
        snprintf(line, sizeof(line), "%s MHz", f);
        put_center(x + 1, y + 2, w - 2, line, bg_attr);
    }
    add_hit(x, y, w, ph, B_VFO);
    return ph;
}

static void draw_smeter(int x, int y, int w)
{
    if (w < 14) return;
    char s[64];
    snprintf(s, sizeof(s), "SNR %+.0fdB  SQ +%ddB  PK %.0f",
             (double)g.snr_db, (int)g.cfg.sq_snr_db, (double)g.peak_db);
    put_clip(x, y, w, s, g.sq_open ? A_OK : A_DIM);

    /* Barra grafica de SNR (0..30 dB) com marcador amarelo de squelch */
    int bw = w;
    int fill = (int)((g.snr_db / 30.0f) * (float)bw);
    if (fill < 0) fill = 0;
    if (fill > bw) fill = bw;
    int sqx = (int)(((float)g.cfg.sq_snr_db / 30.0f) * (float)bw);
    if (sqx < 0) sqx = 0;
    if (sqx >= bw) sqx = bw - 1;

    for (int i = 0; i < bw; i++) {
        if (i == sqx) {
            lap_put_cell(x + i, y + 1, LAP_BLOCK, A_WARN);
        } else if (i < fill) {
            uint8_t ca = (i >= sqx) ? A_OK : A_ACC;
            lap_put_cell(x + i, y + 1, LAP_BLOCK, ca);
        } else {
            lap_put_cell(x + i, y + 1, LAP_QUAD(0, 0, 1, 1), A_FAINT);
        }
    }
}

static void draw_spectrum_box(int x, int y, int w, int h)
{
    if (w < 10 || h < 4) return;
    lap_box(x, y, w, h, "ESPECTRO RF", g.sq_open ? A_OK : A_ACC);

    int cw = w - 2;
    int ch = h - 2;
    if (cw < 4 || ch < 2) return;
    if (cw > SPEC_MAX_W) cw = SPEC_MAX_W;
    if (ch > SPEC_MAX_H) ch = SPEC_MAX_H;

    int dw = cw * 2;
    int dh = ch * 3;
    memset(spec_dots, LAP_DOT_CLEAR, (size_t)(dw * dh));

    float base_db = g.spec_valid ? (g.floor_db - 6.0f) : -125.0f;
    float span_db = 42.0f;
    int sq_row = dh - 1 - (int)(((float)g.cfg.sq_snr_db + 6.0f) / span_db * (float)(dh - 1));
    if (sq_row < 0) sq_row = 0;
    if (sq_row >= dh) sq_row = dh - 1;

    /* Linha pontilhada de squelch */
    for (int px = 0; px < dw; px += 2) {
        spec_dots[sq_row * dw + px] = LAP_YELLOW | LAP_BRIGHT;
    }

    for (int px = 0; px < dw; px++) {
        int bi = (px * SPEC_BINS) / dw;
        float v = (g.spec_db[bi] - base_db) / span_db;
        if (v < 0.0f) v = 0.0f;
        if (v > 1.0f) v = 1.0f;
        int top = dh - 1 - (int)(v * (float)(dh - 1));
        bool center = (bi >= (SPEC_BINS / 2) - 4 && bi <= (SPEC_BINS / 2) + 4);
        uint8_t col = center ? (g.sq_open ? (LAP_GREEN | LAP_BRIGHT) : (LAP_CYAN | LAP_BRIGHT))
                             : LAP_BLUE | LAP_BRIGHT;
        for (int py = top; py < dh; py++) {
            spec_dots[py * dw + px] = col;
        }
    }

    lap_dots(x + 1, y + 1, cw, ch, spec_dots);
}

/* ================= Aba 0: SCANNER ================= */

static void draw_tab_scanner(int C, int R)
{
    int top_y = 5;
    int bh = 3;

    if (is_landscape() && C >= 56) {
        /* ---- PAISAGEM (2 colunas) ---- */
        int lw = C / 2 - 1;
        int rx = lw + 2;
        int rw = C - rx - 1;

        /* Coluna esquerda: subfaixas + VFO + ajuste fino + S-meter */
        int y = top_y;
        int sw = (lw - 3) / 4;
        for (int i = 0; i < 4; i++) {
            int bx = 1 + i * (sw + 1);
            int bw = (i == 3) ? (1 + lw - bx) : sw;
            draw_btn(bx, y, bw, 2, SUBBANDS[i].label,
                     g.cfg.subband == i ? (LAP_CYAN | LAP_BRIGHT) : LAP_BLUE, B_SUB0 + i);
        }
        y += 3;

        int vfo_h = draw_vfo_card(1, y, lw, R - y - 7);
        y += vfo_h + 1;

        int fw = (lw - 2) / 3;
        char slbl[16];
        snprintf(slbl, sizeof(slbl), "P:%s", step_label(g.cfg.step_idx));
        draw_btn(1, y, fw, bh, "< -PASSO", LAP_BLUE, B_STEP_DN);
        draw_btn(2 + fw, y, fw, bh, slbl, LAP_MAGENTA, B_STEP_CYCLE);
        draw_btn(3 + 2 * fw, y, 1 + lw - (3 + 2 * fw), bh, "+PASSO >", LAP_BLUE, B_STEP_UP);
        y += bh + 1;

        if (y + 1 < R) draw_smeter(1, y, lw);

        /* Coluna direita: espectro + botoes de controle */
        int act_y2 = R - bh;
        int act_y1 = act_y2 - bh - 1;
        int spec_h = act_y1 - top_y - 1;
        if (spec_h >= 4) draw_spectrum_box(rx, top_y, rw, spec_h);

        int w3 = (rw - 2) / 3;
        draw_btn(rx, act_y1, w3, bh, "SQ -", LAP_BLUE, B_SQ_DN);
        draw_btn(rx + w3 + 1, act_y1, w3, bh, "SQ +", LAP_BLUE, B_SQ_UP);
        draw_btn(rx + 2 * (w3 + 1), act_y1, rx + rw - (rx + 2 * (w3 + 1)), bh,
                 g.cfg.mute ? "SOM OFF" : "SOM ON", g.cfg.mute ? LAP_RED : LAP_GREEN, B_MUTE);

        draw_btn(rx, act_y2, w3, bh,
                 g.scan_mode != SCAN_OFF ? "PARAR" : "VARRER",
                 g.scan_mode != SCAN_OFF ? LAP_RED : LAP_GREEN, B_RUN);
        draw_btn(rx + w3 + 1, act_y2, w3, bh, "PULAR", LAP_MAGENTA, B_SKIP);
        draw_btn(rx + 2 * (w3 + 1), act_y2, rx + rw - (rx + 2 * (w3 + 1)), bh,
                 "+ FAV", LAP_YELLOW, B_ADDFAV);
        return;
    }

    /* ---- RETRATO (1 coluna) ---- */
    int y = top_y;
    int sw = (C - 5) / 4;
    for (int i = 0; i < 4; i++) {
        int bx = 1 + i * (sw + 1);
        int bw = (i == 3) ? (C - 1 - bx) : sw;
        draw_btn(bx, y, bw, 2, SUBBANDS[i].label,
                 g.cfg.subband == i ? (LAP_CYAN | LAP_BRIGHT) : LAP_BLUE, B_SUB0 + i);
    }
    y += 3;

    int vfo_h = draw_vfo_card(1, y, C - 2, R >= 34 ? 7 : 4);
    y += vfo_h + 1;

    /* Ajuste fino */
    int fw = (C - 4) / 3;
    char slbl[16];
    snprintf(slbl, sizeof(slbl), "PASSO %s", step_label(g.cfg.step_idx));
    draw_btn(1, y, fw, bh, "< -PASSO", LAP_BLUE, B_STEP_DN);
    draw_btn(2 + fw, y, fw, bh, slbl, LAP_MAGENTA, B_STEP_CYCLE);
    draw_btn(3 + 2 * fw, y, C - 1 - (3 + 2 * fw), bh, "+PASSO >", LAP_BLUE, B_STEP_UP);
    y += bh + 1;

    draw_smeter(1, y, C - 2);
    y += 3;

    /* Rodape: 2 linhas de botoes */
    int act_y2 = R - bh;
    int act_y1 = act_y2 - bh - 1;
    int spec_h = act_y1 - y - 1;
    if (spec_h >= 4) draw_spectrum_box(1, y, C - 2, spec_h);

    int w3 = (C - 4) / 3;
    draw_btn(1, act_y1, w3, bh, "SQ -", LAP_BLUE, B_SQ_DN);
    draw_btn(2 + w3, act_y1, w3, bh, "SQ +", LAP_BLUE, B_SQ_UP);
    draw_btn(3 + 2 * w3, act_y1, C - 1 - (3 + 2 * w3), bh,
             g.cfg.mute ? "SOM OFF" : "SOM ON", g.cfg.mute ? LAP_RED : LAP_GREEN, B_MUTE);

    draw_btn(1, act_y2, w3, bh,
             g.scan_mode != SCAN_OFF ? "PARAR" : "VARRER",
             g.scan_mode != SCAN_OFF ? LAP_RED : LAP_GREEN, B_RUN);
    draw_btn(2 + w3, act_y2, w3, bh, "PULAR", LAP_MAGENTA, B_SKIP);
    draw_btn(3 + 2 * w3, act_y2, C - 1 - (3 + 2 * w3), bh, "+ FAV", LAP_YELLOW, B_ADDFAV);
}

/* ================= Aba 1: FAVORITOS ================= */

static int fav_page_rows(int C, int R)
{
    if (is_landscape() && C >= 56) {
        int lh = R - 8;
        return lh / 2 > 1 ? lh / 2 : 1;
    }
    int lh = R - 14;
    return lh / 2 > 1 ? lh / 2 : 1;
}

static void draw_tab_favs(int C, int R)
{
    int nrows = fav_page_rows(C, R);
    if (g.fav_sel >= (int)g.favs.count) g.fav_sel = (int)g.favs.count - 1;
    if (g.fav_sel < 0) g.fav_sel = 0;
    if (g.fav_top > g.fav_sel) g.fav_top = g.fav_sel;
    if (g.fav_sel >= g.fav_top + nrows) g.fav_top = g.fav_sel - nrows + 1;
    if (g.fav_top < 0) g.fav_top = 0;

    int bh = 3;
    char s[64], fq[16];

    if (is_landscape() && C >= 56) {
        /* ---- PAISAGEM: lista a esquerda, controles a direita ---- */
        int lw = (C * 3) / 5;
        int rx = lw + 2;
        int rw = C - rx - 1;
        int y = 5;
        int lh = R - y - 1;

        snprintf(s, sizeof(s), "FAVORITOS (%u/%d)", (unsigned)g.favs.count, FAV_MAX);
        lap_box(1, y, lw, lh, s, A_ACC);
        if (g.fav_top > 0) put_clip(lw - 3, y, 2, "^^", A_WARN);
        if (g.fav_top + nrows < (int)g.favs.count) put_clip(lw - 3, y + lh - 1, 2, "vv", A_WARN);

        if (g.favs.count == 0) {
            put_center(2, y + lh / 2, lw - 2, "Lista vazia. Toque NOVO.", A_DIM);
        }
        for (int r = 0; r < nrows; r++) {
            int idx = g.fav_top + r;
            if (idx >= (int)g.favs.count) break;
            const fav_item_t *fv = &g.favs.item[idx];
            bool cur = (fv->hz == g.cfg.freq_hz);
            bool sel = (idx == g.fav_sel);
            int bg = sel ? LAP_BLUE : LAP_BLACK;
            uint8_t a = LAP_ATTR(cur ? (LAP_GREEN | LAP_BRIGHT) : (LAP_WHITE | LAP_BRIGHT), bg);
            int ry = y + 1 + r * 2;
            lap_fill(2, ry, lw - 2, 1, ' ', a);
            fmt_mhz4(fq, sizeof(fq), fv->hz);
            snprintf(s, sizeof(s), "%02d [%c] %-14s %s", idx + 1, fv->scan ? 'S' : '-', fv->name, fq);
            put_clip(3, ry, lw - 4, s, a);
            if (r + 1 < nrows) lap_hline(2, ry + 1, lw - 2, '-', A_FAINT);
            add_hit(2, ry, lw - 2, 2, B_FROW0 + idx);
        }

        /* Painel direito */
        int dy = 5;
        lap_box(rx, dy, rw, 5, "CANAL ATIVO", g.sq_open ? A_OK : A_ACC);
        if (g.favs.count > 0 && g.fav_sel < (int)g.favs.count) {
            const fav_item_t *fv = &g.favs.item[g.fav_sel];
            fmt_mhz4(fq, sizeof(fq), fv->hz);
            snprintf(s, sizeof(s), "%s MHz", fq);
            put_clip(rx + 2, dy + 1, rw - 4, s, A_WARN);
            put_clip(rx + 2, dy + 2, rw - 4, fv->name, A_TXT);
            snprintf(s, sizeof(s), "SNR %+.0fdB  SCAN:%s", (double)g.snr_db, fv->scan ? "SIM" : "NAO");
            put_clip(rx + 2, dy + 3, rw - 4, s, g.sq_open ? A_OK : A_DIM);
        }

        int by = dy + 6;
        int hw = (rw - 1) / 2;
        draw_btn(rx, by, rw, bh,
                 g.scan_mode == SCAN_FAV ? "PARAR VARRED." : "VARRER FAV",
                 g.scan_mode == SCAN_FAV ? LAP_RED : LAP_GREEN, B_F_SCAN);
        by += bh + 1;
        draw_btn(rx, by, hw, bh, "NOVO", LAP_CYAN, B_F_NEW);
        draw_btn(rx + hw + 1, by, rw - hw - 1, bh, "SCAN [S]", LAP_MAGENTA, B_F_TOGSCAN);
        by += bh + 1;
        draw_btn(rx, by, hw, bh, "SOBE", LAP_BLUE, B_F_UP);
        draw_btn(rx + hw + 1, by, rw - hw - 1, bh, "DESCE", LAP_BLUE, B_F_DOWN);
        by += bh + 1;
        if (by + bh <= R) {
            draw_btn(rx, by, rw, bh, "APAGAR SELEC.", LAP_RED, B_F_DEL);
        }
        return;
    }

    /* ---- RETRATO ---- */
    int y = 5;
    int act_y2 = R - bh;
    int act_y1 = act_y2 - bh - 1;
    int lh = act_y1 - y - 1;
    if (lh < 5) lh = 5;

    snprintf(s, sizeof(s), "FAVORITOS %u/%d  [S]=SCAN", (unsigned)g.favs.count, FAV_MAX);
    lap_box(1, y, C - 2, lh, s, A_ACC);

    int rows_vis = (lh - 2) / 2;
    if (rows_vis < 1) rows_vis = 1;
    if (g.fav_top > g.fav_sel) g.fav_top = g.fav_sel;
    if (g.fav_sel >= g.fav_top + rows_vis) g.fav_top = g.fav_sel - rows_vis + 1;
    if (g.fav_top < 0) g.fav_top = 0;

    if (g.favs.count == 0) {
        put_center(2, y + lh / 2, C - 4, "Lista vazia. Toque em NOVO.", A_DIM);
    }
    for (int r = 0; r < rows_vis; r++) {
        int idx = g.fav_top + r;
        if (idx >= (int)g.favs.count) break;
        const fav_item_t *fv = &g.favs.item[idx];
        bool cur = (fv->hz == g.cfg.freq_hz);
        bool sel = (idx == g.fav_sel);
        int bg = sel ? LAP_BLUE : LAP_BLACK;
        uint8_t a = LAP_ATTR(cur ? (LAP_GREEN | LAP_BRIGHT) : (LAP_WHITE | LAP_BRIGHT), bg);
        int ry = y + 1 + r * 2;
        lap_fill(2, ry, C - 4, 1, ' ', a);
        fmt_mhz4(fq, sizeof(fq), fv->hz);
        snprintf(s, sizeof(s), "%02d [%c] %-13s %s", idx + 1, fv->scan ? 'S' : '-', fv->name, fq);
        put_clip(3, ry, C - 6, s, a);
        if (r + 1 < rows_vis) lap_hline(2, ry + 1, C - 4, '-', A_FAINT);
        add_hit(2, ry, C - 4, 2, B_FROW0 + idx);
    }

    int w3 = (C - 4) / 3;
    draw_btn(1, act_y1, w3, bh,
             g.scan_mode == SCAN_FAV ? "PARAR" : "VARRER FAV",
             g.scan_mode == SCAN_FAV ? LAP_RED : LAP_GREEN, B_F_SCAN);
    draw_btn(2 + w3, act_y1, w3, bh, "NOVO", LAP_CYAN, B_F_NEW);
    draw_btn(3 + 2 * w3, act_y1, C - 1 - (3 + 2 * w3), bh, "SCAN [S]", LAP_MAGENTA, B_F_TOGSCAN);

    draw_btn(1, act_y2, w3, bh, "SOBE", LAP_BLUE, B_F_UP);
    draw_btn(2 + w3, act_y2, w3, bh, "DESCE", LAP_BLUE, B_F_DOWN);
    draw_btn(3 + 2 * w3, act_y2, C - 1 - (3 + 2 * w3), bh, "APAGAR", LAP_RED, B_F_DEL);
}

/* ================= Aba 2: AJUSTES ================= */

static void draw_radios_card(int x, int y, int w, int h)
{
    if (h < 4) return;
    lap_box(x, y, w, h, "RADIOS DETECTADOS", A_ACC);
    if (g.rcount <= 0) {
        put_clip(x + 2, y + 2, w - 4, "Nenhum radio encontrado.", A_ERR);
        return;
    }
    char s[64];
    int ry = y + 1;
    for (int i = 0; i < g.rcount && ry < y + h - 1; i++) {
        const lap_radio_info_t *r = &g.rlist[i];
        const char *st = !r->present ? "OFF" : (r->busy ? "OCUP" : "OK");
        uint8_t ca = !r->present ? A_FAINT : (r->busy ? A_WARN : A_OK);
        snprintf(s, sizeof(s), "%-8.8s %u-%uM %s",
                 r->name,
                 (unsigned)(r->min_hz / 1000000u),
                 (unsigned)(r->max_hz / 1000000u),
                 st);
        put_clip(x + 2, ry++, w - 4, s, ca);
    }
    if (ry < y + h - 1) {
        put_clip(x + 2, y + h - 2, w - 4, "Dica: antena ~255MHz (28cm) ao ar livre", A_WARN);
    }
}

static void draw_tab_cfg(int C, int R)
{
    int bh = 3;
    char s[48];

    if (is_landscape() && C >= 56) {
        /* ---- PAISAGEM ---- */
        int lw = C / 2 - 1;
        int rx = lw + 2;
        int rw = C - rx - 1;
        int y = 5;

        put_clip(1, y++, lw, "RADIO PREFERIDO:", A_ACC);
        int bw4 = (lw - 3) / 4;
        for (int i = 0; i < 4; i++) {
            int bx = 1 + i * (bw4 + 1);
            int bw = (i == 3) ? (1 + lw - bx) : bw4;
            draw_btn(bx, y, bw, bh, rpref_label((uint8_t)i),
                     g.cfg.radio_pref == i ? (LAP_CYAN | LAP_BRIGHT) : LAP_BLUE, B_C_RADIO0 + i);
        }
        y += bh + 1;

        int w3 = (lw - 2) / 3;
        snprintf(s, sizeof(s), "SQ +%ddB", (int)g.cfg.sq_snr_db);
        draw_btn(1, y, w3, bh, "SQ -", LAP_BLUE, B_C_SQ_DN);
        put_center(2 + w3, y + 1, w3, s, A_WARN);
        draw_btn(3 + 2 * w3, y, 1 + lw - (3 + 2 * w3), bh, "SQ +", LAP_BLUE, B_C_SQ_UP);
        y += bh + 1;

        int hw = (lw - 1) / 2;
        snprintf(s, sizeof(s), "PASSO: %s", step_label(g.cfg.step_idx));
        draw_btn(1, y, hw, bh, s, LAP_MAGENTA, B_C_STEP);
        snprintf(s, sizeof(s), "LOG SD: %s", g.cfg.sd_log ? "ON" : "OFF");
        draw_btn(2 + hw, y, 1 + lw - (2 + hw), bh, s, g.cfg.sd_log ? LAP_GREEN : LAP_RED, B_C_LOG);
        y += bh + 1;

        if (y + bh <= R) {
            draw_btn(1, y, lw, bh, "RESTAURAR FAVORITOS PADRAO", LAP_YELLOW, B_C_RESET_FAV);
        }

        draw_radios_card(rx, 5, rw, R - 6);
        return;
    }

    /* ---- RETRATO ---- */
    int y = 5;
    put_clip(1, y++, C - 2, "RADIO PREFERIDO:", A_ACC);
    int bw4 = (C - 5) / 4;
    for (int i = 0; i < 4; i++) {
        int bx = 1 + i * (bw4 + 1);
        int bw = (i == 3) ? (C - 1 - bx) : bw4;
        draw_btn(bx, y, bw, bh, rpref_label((uint8_t)i),
                 g.cfg.radio_pref == i ? (LAP_CYAN | LAP_BRIGHT) : LAP_BLUE, B_C_RADIO0 + i);
    }
    y += bh + 1;

    int w3 = (C - 4) / 3;
    snprintf(s, sizeof(s), "SQUELCH +%ddB", (int)g.cfg.sq_snr_db);
    draw_btn(1, y, w3, bh, "SQ -", LAP_BLUE, B_C_SQ_DN);
    put_center(2 + w3, y + 1, w3, s, A_WARN);
    draw_btn(3 + 2 * w3, y, C - 1 - (3 + 2 * w3), bh, "SQ +", LAP_BLUE, B_C_SQ_UP);
    y += bh + 1;

    int hw = (C - 3) / 2;
    snprintf(s, sizeof(s), "PASSO: %s", step_label(g.cfg.step_idx));
    draw_btn(1, y, hw, bh, s, LAP_MAGENTA, B_C_STEP);
    snprintf(s, sizeof(s), "LOG SD: %s", g.cfg.sd_log ? "ON" : "OFF");
    draw_btn(2 + hw, y, C - 1 - (2 + hw), bh, s, g.cfg.sd_log ? LAP_GREEN : LAP_RED, B_C_LOG);
    y += bh + 1;

    draw_btn(1, y, C - 2, bh, "RESTAURAR FAVORITOS PADRAO", LAP_YELLOW, B_C_RESET_FAV);
    y += bh + 1;

    if (R - y >= 5) draw_radios_card(1, y, C - 2, R - y - 1);
}

/* ================= Acoes e Eventos ================= */

static void handle_action(int id)
{
    uint32_t now = lap_millis();
    g.flash_id = id;
    g.flash_until = now + 180u;

    /* Acoes do teclado grande */
    if (g.kp_mode != KP_NONE) {
        if (id >= B_KP_0 && id <= B_KP_9) {
            if (g.kp_len < 8) {
                g.kp_buf[g.kp_len++] = (char)('0' + (id - B_KP_0));
                g.kp_buf[g.kp_len] = '\0';
            }
            return;
        }
        if (id == B_KP_DOT) {
            if (g.kp_len > 0 && g.kp_len < 7 && !strchr(g.kp_buf, '.')) {
                g.kp_buf[g.kp_len++] = '.';
                g.kp_buf[g.kp_len] = '\0';
            }
            return;
        }
        if (id == B_KP_DEL) {
            if (g.kp_len > 0) g.kp_buf[--g.kp_len] = '\0';
            return;
        }
        if (id == B_KP_CLEAR) {
            g.kp_len = 0;
            g.kp_buf[0] = '\0';
            return;
        }
        if (id == B_KP_CANCEL) {
            g.kp_mode = KP_NONE;
            return;
        }
        if (id == B_KP_OK) {
            uint32_t hz = 0;
            if (!kp_parse_mhz(g.kp_buf, &hz)) {
                snprintf(g.kp_err, sizeof(g.kp_err), "FAIXA: 243 A 270 MHz!");
                g.kp_err_until = now + 1800u;
                return;
            }
            int mode = g.kp_mode;
            g.kp_mode = KP_NONE;
            scan_stop();
            tune_freq(hz, true);
            save_cfg();
            if (mode == KP_ADD_FAV) fav_add(hz, NULL);
            return;
        }
        return;
    }

    /* Toque em linha da lista de favoritos */
    if (id >= B_FROW0) {
        int idx = id - B_FROW0;
        if (idx >= 0 && idx < (int)g.favs.count) {
            g.fav_sel = idx;
            scan_stop();
            tune_freq(g.favs.item[idx].hz, true);
            save_cfg();
        }
        return;
    }

    switch (id) {
    case B_TAB0: g.tab = TAB_SCAN; break;
    case B_TAB1: g.tab = TAB_FAV;  break;
    case B_TAB2: g.tab = TAB_CFG;  refresh_radios(now, true); break;

    case B_VFO:
        scan_stop();
        kp_open(KP_TUNE, g.cfg.freq_hz);
        break;

    case B_SUB0: case B_SUB1: case B_SUB2: case B_SUB3:
        g.cfg.subband = (uint8_t)(id - B_SUB0);
        g.cfg_dirty = true;
        if (g.cfg.freq_hz < SUBBANDS[g.cfg.subband].min_hz ||
            g.cfg.freq_hz > SUBBANDS[g.cfg.subband].max_hz) {
            tune_freq(SUBBANDS[g.cfg.subband].min_hz, true);
        }
        save_cfg();
        break;

    case B_STEP_DN:
        scan_stop();
        tune_freq(g.cfg.freq_hz > FREQ_MIN_HZ + STEPS_HZ[g.cfg.step_idx]
                  ? g.cfg.freq_hz - STEPS_HZ[g.cfg.step_idx] : FREQ_MIN_HZ, true);
        break;

    case B_STEP_UP:
        scan_stop();
        tune_freq(g.cfg.freq_hz + STEPS_HZ[g.cfg.step_idx], true);
        break;

    case B_STEP_CYCLE:
    case B_C_STEP:
        g.cfg.step_idx = (uint8_t)((g.cfg.step_idx + 1u) % 3u);
        save_cfg();
        break;

    case B_SQ_DN:
    case B_C_SQ_DN:
        if (g.cfg.sq_snr_db > 2) { g.cfg.sq_snr_db--; save_cfg(); }
        break;

    case B_SQ_UP:
    case B_C_SQ_UP:
        if (g.cfg.sq_snr_db < 26) { g.cfg.sq_snr_db++; save_cfg(); }
        break;

    case B_RUN:
        if (g.scan_mode != SCAN_OFF) scan_stop();
        else scan_start_band();
        break;

    case B_SKIP:
        if (g.scan_mode != SCAN_OFF) scan_step_next();
        else tune_freq(g.cfg.freq_hz + STEPS_HZ[g.cfg.step_idx], true);
        break;

    case B_ADDFAV:
        fav_add(g.cfg.freq_hz, NULL);
        break;

    case B_MUTE:
        g.cfg.mute = !g.cfg.mute;
        save_cfg();
        break;

    /* Favoritos */
    case B_F_SCAN:
        if (g.scan_mode == SCAN_FAV) scan_stop();
        else scan_start_favs();
        break;

    case B_F_NEW:
        scan_stop();
        kp_open(KP_ADD_FAV, 0);
        break;

    case B_F_TOGSCAN:
        if (g.favs.count > 0 && g.fav_sel < (int)g.favs.count) {
            g.favs.item[g.fav_sel].scan = !g.favs.item[g.fav_sel].scan;
            save_favs();
        }
        break;

    case B_F_DEL:
        fav_delete_selected();
        break;

    case B_F_UP:
        if (g.fav_sel > 0) g.fav_sel--;
        break;

    case B_F_DOWN:
        if (g.fav_sel + 1 < (int)g.favs.count) g.fav_sel++;
        break;

    /* Ajustes */
    case B_C_RADIO0: case B_C_RADIO1: case B_C_RADIO2: case B_C_RADIO3: {
        uint8_t np = (uint8_t)(id - B_C_RADIO0);
        if (np != g.cfg.radio_pref) {
            g.cfg.radio_pref = np;
            save_cfg();
            rx_close();
            g.rx_retry_at = now;
        }
        break;
    }

    case B_C_LOG:
        g.cfg.sd_log = !g.cfg.sd_log;
        save_cfg();
        break;

    case B_C_RESET_FAV:
        reset_default_favs();
        show_toast("FAVORITOS RESTAURADOS", 1500u);
        break;

    default:
        break;
    }
}

/* ================= Callbacks do LakeShark ================= */

static void draw(void)
{
    uint32_t now = lap_millis();
    poll_sd();
    radio_service(now);
    scan_pump(now);

    int C = lap_cols(), R = lap_rows();
    if (C < 16 || R < 12) return;

    g.nhits = 0;

    if (g.kp_mode != KP_NONE) {
        draw_keypad_fullscreen(C, R);
        return;
    }

    lap_clear(A_TXT);
    draw_header_and_tabs(C);

    if (g.tab == TAB_SCAN)     draw_tab_scanner(C, R);
    else if (g.tab == TAB_FAV) draw_tab_favs(C, R);
    else                       draw_tab_cfg(C, R);
}

static bool touch(int col, int row)
{
    uint32_t now = lap_millis();
    if ((now - g.last_touch_ms) < 120u) return true;
    g.last_touch_ms = now;

    for (int i = g.nhits - 1; i >= 0; i--) {
        const hit_t *k = &g.hits[i];
        if (col >= k->x && col < k->x + k->w && row >= k->y && row < k->y + k->h) {
            handle_action(k->id);
            return true;
        }
    }
    return true;
}

static bool key(lap_key_t k, char ch)
{
    if (g.kp_mode != KP_NONE) {
        if (k == LAP_KEY_BACK) { handle_action(B_KP_CANCEL); return true; }
        if (ch >= '0' && ch <= '9') { handle_action(B_KP_0 + (ch - '0')); return true; }
        if (ch == '.' || ch == ',') { handle_action(B_KP_DOT); return true; }
        if (ch == '\b' || ch == 127) { handle_action(B_KP_DEL); return true; }
        if (ch == '\n' || ch == '\r') { handle_action(B_KP_OK); return true; }
        return true;
    }

    if (k == LAP_KEY_LEFT)  { handle_action(B_STEP_DN); return true; }
    if (k == LAP_KEY_RIGHT) { handle_action(B_STEP_UP); return true; }
    if (k == LAP_KEY_UP && g.tab == TAB_FAV)   { handle_action(B_F_UP); return true; }
    if (k == LAP_KEY_DOWN && g.tab == TAB_FAV) { handle_action(B_F_DOWN); return true; }
    if (k == LAP_KEY_BACK) {
        if (g.tab != TAB_SCAN) { g.tab = TAB_SCAN; return true; }
        return false;
    }
    return true;
}

static void enter(void)
{
    memset(&g, 0, sizeof(g));
    g.rx_h = -1;
    g.dec_h = -1;
    g.radio_idx = -1;
    g.sd_mkdir_job = -1;
    g.sd_log_job = -1;
    reset_spectrum();
    load_all();

    lap_hold_rotation(false);
    lap_keep_awake(true);

    g.sd_mkdir_job = lap_sd_mkdir(SD_DIR_PATH);
    refresh_radios(lap_millis(), true);
}

static void leave(void)
{
    if (g.cfg_dirty || g.scan_mode != SCAN_OFF) save_cfg();
    rx_close();
    lap_keep_awake(false);
    lap_hold_rotation(false);
}

/* Icone 20x18: Satelite Bolinha (esfera dourada/branca, paineis e ondas verdes) */
LAP_ICON_PX(
    "....................",
    ".........bb.........",
    ".........bb.........",
    ".......eeeeee.......",
    "..cc..effffffe..cc..",
    "..cc.effbbbbffe.cc..",
    "cccccefbffffbfeccccc",
    "cccccefbfbbbfbeccccc",
    "..cc.effbbbbffe.cc..",
    "..cc..effffffe..cc..",
    ".......eeeeee.......",
    ".........bb.........",
    "........b..b........",
    ".......a....a.......",
    ".....aa..aa..aa.....",
    "....a..a....a..a....",
    "......a......a......",
    "...................."
);

LAP_GROUP(LAP_GROUP_RADIO);

LAP_APP(
    .id = "satbolinha",
    .name = "SAT BOLINHA",
    .sub = "UHF SATCOM 243-270",
    .version = APP_VER,
    .author = "wmo586",
    .color = LAP_CYAN,
    .flags = LAP_CAP_RADIO_RX,
    .enter = enter,
    .leave = leave,
    .draw = draw,
    .key = key,
    .touch = touch
);
