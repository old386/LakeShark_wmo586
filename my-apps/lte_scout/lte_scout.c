/*
 * LTE Scout para LakeShark (.lap)
 * Varredura de espectro e intensidade de sinal nas faixas LTE Sub-GHz (Brasil - Anatel)
 * Hardware alvo: LakeShark / LILYGO T-Display P4 (retrato e paisagem)
 * Suporte a radios RX com espectro (LR2021, RTL-SDR, HackRF)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#include "lakeshark_app.h"

#define APP_ID          "lte_scout"
#define APP_VERSION     "2.0"

#define MAX_BINS        96
#define DB_MIN_X10      (-1200)   /* -120.0 dB */
#define DB_MAX_X10      (-200)    /*  -20.0 dB */
#define SPEC_SEG_BINS   32
#define DWELL_MIN_MS    120u
#define DWELL_MAX_MS    500u
#define ALERT_COOL_MS   450u
#define CSV_PATH        "/sdcard/lte_scout_log.csv"
#define CSV_BUF_SZ      2048

/* Cores semanticas (padrao TUI LakeShark) */
#define C_BG        LAP_BLACK
#define C_BAR_BG    LAP_BLUE
#define C_FRAME     LAP_CYAN
#define C_TEXT      (LAP_WHITE | LAP_BRIGHT)
#define C_MUTED     LAP_WHITE
#define C_CYAN      (LAP_CYAN | LAP_BRIGHT)
#define C_MAGENTA   (LAP_MAGENTA | LAP_BRIGHT)
#define C_GREEN     (LAP_GREEN | LAP_BRIGHT)
#define C_YELLOW    (LAP_YELLOW | LAP_BRIGHT)
#define C_RED       (LAP_RED | LAP_BRIGHT)

/* IDs dos botoes e zonas de toque */
enum {
    BTN_NONE = 0,
    BTN_EXIT,
    BTN_BAND_PREV,
    BTN_BAND_NEXT,
    BTN_PAUSE,
    BTN_RESET,
    BTN_SOUND,
    BTN_SAVE,
    BTN_RADIO,
    BTN_THRESH_DN,
    BTN_THRESH_UP,
    BTN_GRAPH
};

typedef struct {
    int x, y, w, h;
    int id;
} btn_t;

typedef struct {
    const char *name;
    const char *short_name;
    const char *desc;
    uint32_t start_hz;
    uint32_t end_hz;
    uint32_t step_hz;
    bool is_uplink;
} lte_band_t;

/* Faixas LTE Sub-GHz padronizadas no Brasil (Anatel) */
static const lte_band_t BANDS[] = {
    { "B28 DL (700 MHz)", "B28 DL 700", "Downlink Torres (Claro/Vivo/TIM)", 758000000UL, 803000000UL, 500000UL, false },
    { "B28 UL (700 MHz)", "B28 UL 700", "Uplink Celulares/Rastreadores",    703000000UL, 748000000UL, 500000UL, true  },
    { "B5  DL (850 MHz)", "B5 DL 850",  "Downlink Torres 850 MHz",          869000000UL, 894000000UL, 500000UL, false },
    { "B5  UL (850 MHz)", "B5 UL 850",  "Uplink Celulares 850 MHz",         824000000UL, 849000000UL, 500000UL, true  }
};

#define NUM_BANDS ((int)(sizeof(BANDS) / sizeof(BANDS[0])))

typedef struct {
    int32_t band_idx;
    int32_t thresh_x10;
    uint8_t beep_alert;
    uint8_t pad[3];
} scout_cfg_t;

typedef enum {
    RS_IDLE = 0,
    RS_OPENING,
    RS_RUNNING,
    RS_ERROR
} radio_state_t;

typedef struct {
    int current_band;
    int num_bins;
    int16_t rssi_curr[MAX_BINS];   /* em decimos de dB (ex: -755 = -75.5 dB) */
    int16_t rssi_peak[MAX_BINS];
    uint32_t freqs[MAX_BINS];

    int scan_idx;
    int seg_start_idx;
    int seg_bins;
    uint32_t seg_span_hz;
    uint32_t last_spec_seq;
    uint32_t tune_ms;
    uint32_t last_alert_ms;

    bool paused;
    bool beep_alert;
    int16_t alert_thresh_x10;      /* -750 = -75.0 dB */

    int16_t max_rssi_x10;
    uint32_t max_freq_hz;
    int16_t floor_x10;
    uint32_t sweeps;
    uint32_t log_count;

    /* Radio */
    lap_radio_info_t radios[LAP_RADIOS_MAX];
    int n_radios;
    int radio_idx;
    int rx_h;
    radio_state_t rs;
    bool rx_is_dbm;
    char radio_name[24];

    /* Exportacao CSV assincrona */
    int sd_job;
    char csv_buf[CSV_BUF_SZ];
    size_t csv_len;

    /* Area do grafico para ajuste de limiar por toque */
    int gx, gy, gw, gh;

    char status_msg[64];
} scout_state_t;

static scout_state_t S;
static btn_t btns[24];
static int nbtn;

/* ======================================================================
   UTILITARIOS SEM %f EM snprintf
   ====================================================================== */

static void set_status(const char *msg)
{
    snprintf(S.status_msg, sizeof(S.status_msg), "%s", msg ? msg : "");
}

static int16_t clamp_i16(int32_t v, int16_t lo, int16_t hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return (int16_t)v;
}

static void fmt_db1(char *out, size_t cap, int16_t x10)
{
    int v = (int)x10;
    bool neg = v < 0;
    if (neg) v = -v;
    snprintf(out, cap, "%s%d.%d", neg ? "-" : "", v / 10, v % 10);
}

static void fmt_db0(char *out, size_t cap, int16_t x10)
{
    int v = (x10 >= 0) ? (x10 + 5) / 10 : (x10 - 5) / 10;
    snprintf(out, cap, "%d", v);
}

static void fmt_mhz2(char *out, size_t cap, uint32_t hz)
{
    unsigned mhz = (unsigned)(hz / 1000000UL);
    unsigned rem = (unsigned)((hz % 1000000UL) / 10000UL);
    snprintf(out, cap, "%u.%02u", mhz, rem);
}

static void fmt_mhz1(char *out, size_t cap, uint32_t hz)
{
    unsigned mhz = (unsigned)(hz / 1000000UL);
    unsigned rem = (unsigned)((hz % 1000000UL) / 100000UL);
    snprintf(out, cap, "%u.%u", mhz, rem);
}

static void save_prefs(void)
{
    scout_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.band_idx = S.current_band;
    cfg.thresh_x10 = S.alert_thresh_x10;
    cfg.beep_alert = S.beep_alert ? 1 : 0;
    lap_settings_set("cfg", &cfg, sizeof(cfg));
}

static void load_prefs(void)
{
    scout_cfg_t cfg;
    if (lap_settings_get("cfg", &cfg, sizeof(cfg)) == (int)sizeof(cfg)) {
        if (cfg.band_idx >= 0 && cfg.band_idx < NUM_BANDS)
            S.current_band = (int)cfg.band_idx;
        if (cfg.thresh_x10 >= DB_MIN_X10 && cfg.thresh_x10 <= DB_MAX_X10)
            S.alert_thresh_x10 = (int16_t)cfg.thresh_x10;
        S.beep_alert = cfg.beep_alert != 0;
    }
}

static void update_floor_and_peak(void)
{
    int16_t tmp[MAX_BINS];
    int n = S.num_bins;
    if (n <= 0) return;

    int16_t pk = DB_MIN_X10;
    uint32_t pk_hz = S.freqs[0];

    for (int i = 0; i < n; i++) {
        tmp[i] = S.rssi_curr[i];
        if (S.rssi_peak[i] > pk) {
            pk = S.rssi_peak[i];
            pk_hz = S.freqs[i];
        }
    }

    /* Insertion sort para mediana (piso de ruido) */
    for (int i = 1; i < n; i++) {
        int16_t k = tmp[i];
        int j = i - 1;
        while (j >= 0 && tmp[j] > k) {
            tmp[j + 1] = tmp[j];
            j--;
        }
        tmp[j + 1] = k;
    }

    S.floor_x10 = tmp[n / 2];
    S.max_rssi_x10 = pk;
    S.max_freq_hz = pk_hz;
}

/* ======================================================================
   CONTROLE DE BANDA E RADIO (NAO BLOQUEANTE)
   ====================================================================== */

static void tune_segment(int start_idx)
{
    const lte_band_t *b = &BANDS[S.current_band];
    if (start_idx >= S.num_bins) {
        start_idx = 0;
        S.sweeps++;
    }

    /* Agrupa bins dentro da largura de banda do espectro retornado pelo radio */
    uint32_t span = S.seg_span_hz ? S.seg_span_hz : 2000000UL;
    int count = (int)(span / b->step_hz);
    if (count < 1) count = 1;
    if (count > SPEC_SEG_BINS) count = SPEC_SEG_BINS;
    if (start_idx + count > S.num_bins) count = S.num_bins - start_idx;

    S.seg_start_idx = start_idx;
    S.seg_bins = count;
    S.scan_idx = start_idx;

    uint32_t f_lo = S.freqs[start_idx];
    uint32_t f_hi = S.freqs[start_idx + count - 1];
    uint32_t center_hz = f_lo + (f_hi - f_lo) / 2UL;

    if (S.rs == RS_RUNNING && S.rx_h >= 0) {
        lap_rx_tune(S.rx_h, center_hz);
    }
    S.tune_ms = lap_millis();
}

static void init_band(int band_idx)
{
    if (band_idx < 0) band_idx = NUM_BANDS - 1;
    if (band_idx >= NUM_BANDS) band_idx = 0;

    S.current_band = band_idx;
    const lte_band_t *b = &BANDS[band_idx];

    uint32_t span = b->end_hz - b->start_hz;
    int bins = (int)(span / b->step_hz) + 1;
    if (bins > MAX_BINS) bins = MAX_BINS;

    S.num_bins = bins;
    S.scan_idx = 0;
    S.sweeps = 0;
    S.max_rssi_x10 = DB_MIN_X10;
    S.max_freq_hz = b->start_hz;
    S.floor_x10 = DB_MIN_X10;

    for (int i = 0; i < bins; i++) {
        S.freqs[i] = b->start_hz + (uint32_t)i * b->step_hz;
        S.rssi_curr[i] = DB_MIN_X10;
        S.rssi_peak[i] = DB_MIN_X10;
    }

    char msg[64];
    snprintf(msg, sizeof(msg), "Banda: %s", b->name);
    set_status(msg);
    save_prefs();

    if (S.rs == RS_RUNNING) {
        tune_segment(0);
    }
}

static void reset_peaks(void)
{
    for (int i = 0; i < S.num_bins; i++) {
        S.rssi_peak[i] = S.rssi_curr[i];
    }
    update_floor_and_peak();
    set_status("Picos zerados");
}

static void close_radio(void)
{
    if (S.rx_h >= 0) {
        lap_rx_close(S.rx_h);
        S.rx_h = -1;
    }
    S.rs = RS_IDLE;
}

static bool radio_supports_lte(const lap_radio_info_t *r)
{
    if (!r->present || r->busy) return false;
    if (!(r->features & LAP_RXF_SPECTRUM)) return false;
    return true;
}

static void open_radio(int preferred_idx)
{
    close_radio();
    S.n_radios = lap_radio_list(S.radios, LAP_RADIOS_MAX);
    if (S.n_radios <= 0) {
        S.rs = RS_ERROR;
        snprintf(S.radio_name, sizeof(S.radio_name), "SEM RADIO");
        set_status("Nenhum radio RX encontrado");
        return;
    }

    int chosen = -1;
    if (preferred_idx >= 0 && preferred_idx < S.n_radios && radio_supports_lte(&S.radios[preferred_idx])) {
        chosen = preferred_idx;
    } else {
        for (int i = 0; i < S.n_radios; i++) {
            if (radio_supports_lte(&S.radios[i])) {
                chosen = i;
                break;
            }
        }
    }

    if (chosen < 0) {
        S.rs = RS_ERROR;
        snprintf(S.radio_name, sizeof(S.radio_name), "INDISPONIVEL");
        set_status("Radio RX ocupado ou sem espectro");
        return;
    }

    S.radio_idx = chosen;
    snprintf(S.radio_name, sizeof(S.radio_name), "%.23s", S.radios[chosen].name);

    /* Detecta se o radio e Sub-GHz calibrado em dBm (LR2021) ou SDR em dBFS */
    S.rx_is_dbm = (strstr(S.radio_name, "LR2021") != NULL || strstr(S.radio_name, "SX126") != NULL);

    /* Largura de passo de sintonia conforme tipo de radio */
    S.seg_span_hz = S.rx_is_dbm ? 1000000UL : 2000000UL;

    const lte_band_t *b = &BANDS[S.current_band];
    lap_rx_config_t cfg = {
        b->start_hz + S.seg_span_hz / 2UL,
        0,
        LAP_GAIN_AUTO,
        LAP_RX_SPECTRUM_ONLY
    };

    int h = lap_rx_open(chosen, &cfg);
    if (h < 0) {
        S.rs = RS_ERROR;
        set_status("Falha ao abrir radio RX");
        return;
    }

    S.rx_h = h;
    S.rs = RS_OPENING;
    S.last_spec_seq = 0;
    S.tune_ms = lap_millis();
    set_status("Abrindo radio RX...");
}

static void cycle_radio(void)
{
    S.n_radios = lap_radio_list(S.radios, LAP_RADIOS_MAX);
    if (S.n_radios <= 1) {
        open_radio(S.radio_idx);
        return;
    }
    for (int k = 1; k <= S.n_radios; k++) {
        int idx = (S.radio_idx + k) % S.n_radios;
        if (radio_supports_lte(&S.radios[idx])) {
            open_radio(idx);
            return;
        }
    }
    set_status("Outro radio RX indisponivel");
}

static void poll_radio(uint32_t now)
{
    if (S.rx_h < 0) return;

    int st_code = lap_rx_state(S.rx_h);
    if (S.rs == RS_OPENING) {
        if (st_code == LAP_RX_RUNNING) {
            S.rs = RS_RUNNING;
            char msg[64];
            snprintf(msg, sizeof(msg), "Ativo: %s", S.radio_name);
            set_status(msg);
            tune_segment(0);
        } else if (st_code < 0 || st_code == LAP_RX_ERROR) {
            close_radio();
            S.rs = RS_ERROR;
            set_status("Erro ao iniciar receptor");
        }
        return;
    }

    if (S.rs != RS_RUNNING) return;
    if (st_code < 0 || st_code == LAP_RX_ERROR) {
        close_radio();
        S.rs = RS_ERROR;
        set_status("Conexao de radio perdida");
        return;
    }

    if (S.paused) return;

    lap_rx_status_t st;
    memset(&st, 0, sizeof(st));
    lap_rx_status(S.rx_h, &st);

    uint32_t elapsed = now - S.tune_ms;
    bool fresh = (st.spec_seq != 0 && st.spec_seq != S.last_spec_seq && elapsed >= DWELL_MIN_MS);
    bool timeout = (elapsed >= DWELL_MAX_MS);

    if (!fresh && !timeout) return;

    int cnt = S.seg_bins;
    if (cnt < 1) cnt = 1;
    if (cnt > SPEC_SEG_BINS) cnt = SPEC_SEG_BINS;

    float bins_db[SPEC_SEG_BINS];
    int got = lap_rx_spectrum(S.rx_h, bins_db, cnt);
    if (got > 0) {
        S.last_spec_seq = st.spec_seq;
        bool triggered = false;

        for (int i = 0; i < got && (S.seg_start_idx + i) < S.num_bins; i++) {
            int idx = S.seg_start_idx + i;
            int32_t v10 = (int32_t)(bins_db[i] * 10.0f);
            int16_t val = clamp_i16(v10, DB_MIN_X10, DB_MAX_X10);

            S.rssi_curr[idx] = val;
            if (val > S.rssi_peak[idx]) {
                S.rssi_peak[idx] = val;
            }
            if (val >= S.alert_thresh_x10) {
                triggered = true;
            }
            S.scan_idx = idx;
        }

        update_floor_and_peak();

        if (triggered && S.beep_alert && (now - S.last_alert_ms) >= ALERT_COOL_MS) {
            S.last_alert_ms = now;
            lap_sound(LAP_SOUND_CHIRP);
            lap_haptic(LAP_HAPTIC_TICK);
        }

        tune_segment(S.seg_start_idx + cnt);
    } else if (timeout) {
        tune_segment(S.seg_start_idx + cnt);
    }
}

/* ======================================================================
   EXPORTACAO CSV NO CARTAO SD (NAO BLOQUEANTE)
   ====================================================================== */

static void start_csv_save(void)
{
    if (S.sd_job >= 0) {
        set_status("Gravacao SD em andamento...");
        return;
    }

    const lte_band_t *b = &BANDS[S.current_band];
    char fpk[16], rpk[16], rfl[16];
    fmt_mhz2(fpk, sizeof(fpk), S.max_freq_hz);
    fmt_db1(rpk, sizeof(rpk), S.max_rssi_x10);
    fmt_db1(rfl, sizeof(rfl), S.floor_x10);

    S.log_count++;
    if (S.csv_len == 0) {
        int n = snprintf(S.csv_buf, sizeof(S.csv_buf),
                         "registro,banda,freq_pico_mhz,pico_db,piso_db,unidade,tipo,radio\n");
        if (n > 0) S.csv_len = (size_t)n;
    }

    int avail = (int)(sizeof(S.csv_buf) - S.csv_len);
    if (avail < 96) {
        /* Reinicia buffer mantendo cabecalho se lotar */
        int n = snprintf(S.csv_buf, sizeof(S.csv_buf),
                         "registro,banda,freq_pico_mhz,pico_db,piso_db,unidade,tipo,radio\n");
        S.csv_len = (n > 0) ? (size_t)n : 0;
        avail = (int)(sizeof(S.csv_buf) - S.csv_len);
    }

    int add = snprintf(S.csv_buf + S.csv_len, (size_t)avail,
                       "%lu,%s,%s,%s,%s,%s,%s,%s\n",
                       (unsigned long)S.log_count,
                       b->name,
                       fpk,
                       rpk,
                       rfl,
                       S.rx_is_dbm ? "dBm" : "dBFS",
                       b->is_uplink ? "UPLINK" : "DOWNLINK",
                       S.radio_name);
    if (add > 0 && add < avail) {
        S.csv_len += (size_t)add;
    }

    S.sd_job = lap_sd_write(CSV_PATH, S.csv_buf, S.csv_len);
    if (S.sd_job < 0) {
        set_status("Erro ao gravar no SD");
    } else {
        set_status("Salvando CSV no SD...");
    }
}

static void poll_csv_save(void)
{
    if (S.sd_job < 0) return;
    int r = lap_sd_poll(S.sd_job);
    if (r == 0) return;
    S.sd_job = -1;

    if (r > 0) {
        char fpk[16], msg[64];
        fmt_mhz1(fpk, sizeof(fpk), S.max_freq_hz);
        snprintf(msg, sizeof(msg), "Salvo #%lu (%s MHz)", (unsigned long)S.log_count, fpk);
        set_status(msg);
    } else {
        set_status("Falha ao salvar CSV no SD");
    }
}

/* ======================================================================
   PRIMITIVAS DE DESENHO TUI (RETRATO E PAISAGEM)
   ====================================================================== */

static void add_zone(int x, int y, int w, int h, int id)
{
    if (nbtn < (int)(sizeof(btns) / sizeof(btns[0]))) {
        btns[nbtn].x = x;
        btns[nbtn].y = y;
        btns[nbtn].w = w;
        btns[nbtn].h = h;
        btns[nbtn].id = id;
        nbtn++;
    }
}

static void put_clip(int x, int y, int w, const char *s, uint8_t a)
{
    if (w <= 0 || !s) return;
    char t[96];
    int lim = w < 95 ? w : 95;
    snprintf(t, sizeof(t), "%.*s", lim, s);
    lap_put_str(x, y, t, a);
}

static void add_btn(int x, int y, int w, int h, int id, const char *label, uint8_t bg, bool active)
{
    if (w <= 0 || h <= 0) return;
    uint8_t fg = active ? LAP_BLACK : C_TEXT;
    uint8_t use_bg = active ? bg : bg;
    if (bg == LAP_YELLOW) fg = LAP_BLACK;
    uint8_t a = LAP_ATTR(fg, use_bg);

    lap_fill(x, y, w, h, ' ', a);
    int len = (int)strlen(label);
    if (len > w) len = w;
    put_clip(x + (w - len) / 2, y + h / 2, w, label, a);
    add_zone(x, y, w, h, id);
}

static int big_width(const char *s)
{
    int w = 0;
    for (; *s; s++) w += (*s == '.') ? 2 : 4;
    return w > 0 ? w - 1 : 0;
}

static void put_big(int x, int y, const char *s, uint8_t attr)
{
    for (; *s; s++) {
        if (*s == '.') {
            lap_put_cell(x, y + 4, LAP_BLOCK, attr);
            x += 2;
        } else {
            lap_big_char(x, y, *s, attr);
            x += 4;
        }
    }
}

static uint8_t color_for_db(int16_t db_x10, bool is_uplink)
{
    if (db_x10 >= -650) return C_RED;
    if (db_x10 >= -820) return is_uplink ? C_MAGENTA : C_YELLOW;
    return is_uplink ? C_MAGENTA : C_CYAN;
}

static void draw_spectrum(int gx, int gy, int gw, int gh)
{
    const lte_band_t *b = &BANDS[S.current_band];
    char buf[32];

    if (gw < 14 || gh < 6) return;

    /* Moldura do espectro */
    char title[48];
    snprintf(title, sizeof(title), "ESPECTRO %s", b->short_name);
    lap_box(gx, gy, gw, gh, title, LAP_ATTR(C_FRAME, C_BG));

    int px = gx + 5;      /* reserva 4 cols para escala dB */
    int py = gy + 1;
    int pw = gw - 6;
    int ph = gh - 3;      /* reserva linha de frequencias na base */
    if (pw < 8 || ph < 3) return;

    S.gx = px;
    S.gy = py;
    S.gw = pw;
    S.gh = ph;
    add_zone(px, py, pw, ph, BTN_GRAPH);

    /* Linhas de grade horizontais (-40, -60, -80, -100 dB) */
    for (int db = -100; db <= -40; db += 20) {
        int32_t num = (int32_t)(db * 10 - DB_MIN_X10) * (ph - 1);
        int row_off = (int)(num / (DB_MAX_X10 - DB_MIN_X10));
        int ly = py + (ph - 1) - row_off;
        if (ly >= py && ly < py + ph) {
            lap_hline(px, ly, pw, '.', LAP_ATTR(LAP_BLUE, C_BG));
            snprintf(buf, sizeof(buf), "%4d", db);
            lap_put_str(gx + 1, ly, buf, LAP_ATTR(C_MUTED, C_BG));
        }
    }

    /* Linha horizontal do limiar de alerta */
    int32_t tnum = (int32_t)(S.alert_thresh_x10 - DB_MIN_X10) * (ph - 1);
    int trow = (int)(tnum / (DB_MAX_X10 - DB_MIN_X10));
    if (trow < 0) trow = 0;
    if (trow >= ph) trow = ph - 1;
    int alert_y = py + (ph - 1) - trow;
    lap_hline(px, alert_y, pw, '-', LAP_ATTR(C_RED, C_BG));

    /* Barras de espectro + marcadores de pico + cursor de varredura */
    for (int col = 0; col < pw; col++) {
        int i0 = (col * S.num_bins) / pw;
        int i1 = ((col + 1) * S.num_bins) / pw;
        if (i1 <= i0) i1 = i0 + 1;
        if (i1 > S.num_bins) i1 = S.num_bins;

        int16_t cur = DB_MIN_X10;
        int16_t pk = DB_MIN_X10;
        bool has_cursor = false;

        for (int i = i0; i < i1; i++) {
            if (S.rssi_curr[i] > cur) cur = S.rssi_curr[i];
            if (S.rssi_peak[i] > pk) pk = S.rssi_peak[i];
            if (i == S.scan_idx) has_cursor = true;
        }

        int32_t h_cur = ((int32_t)(cur - DB_MIN_X10) * ph) / (DB_MAX_X10 - DB_MIN_X10);
        if (h_cur < 0) h_cur = 0;
        if (h_cur > ph) h_cur = ph;

        uint8_t bar_col = color_for_db(cur, b->is_uplink);
        for (int r = 0; r < h_cur; r++) {
            int ry = py + ph - 1 - r;
            lap_put_cell(px + col, ry, LAP_BLOCK, LAP_ATTR(bar_col, C_BG));
        }

        int32_t h_pk = ((int32_t)(pk - DB_MIN_X10) * (ph - 1)) / (DB_MAX_X10 - DB_MIN_X10);
        if (h_pk > 0) {
            if (h_pk >= ph) h_pk = ph - 1;
            int pky = py + (ph - 1) - (int)h_pk;
            lap_put_cell(px + col, pky, '^', LAP_ATTR(C_YELLOW, C_BG));
        }

        if (has_cursor && !S.paused && S.rs == RS_RUNNING) {
            lap_put_cell(px + col, py, 'v', LAP_ATTR(C_GREEN, C_BG));
        }
    }

    /* Eixo inferior de frequencias */
    int fy = gy + gh - 2;
    char f0[16], fm[16], f1[16];
    fmt_mhz1(f0, sizeof(f0), b->start_hz);
    fmt_mhz1(fm, sizeof(fm), b->start_hz + (b->end_hz - b->start_hz) / 2UL);
    fmt_mhz1(f1, sizeof(f1), b->end_hz);

    lap_put_str(px, fy, f0, LAP_ATTR(C_MUTED, C_BG));
    int ml = (int)strlen(fm);
    if (pw > ml + 14) {
        lap_put_str(px + (pw - ml) / 2, fy, fm, LAP_ATTR(C_MUTED, C_BG));
    }
    snprintf(buf, sizeof(buf), "%s MHz", f1);
    int rl = (int)strlen(buf);
    if (px + pw - rl > px + (int)strlen(f0)) {
        lap_put_str(px + pw - rl, fy, buf, LAP_ATTR(C_MUTED, C_BG));
    }
}

static void draw_header(int C)
{
    const lte_band_t *b = &BANDS[S.current_band];
    const int exit_w = 8;

    lap_fill(0, 0, C, 1, ' ', LAP_ATTR(LAP_BLACK, C_CYAN));
    lap_put_str(1, 0, "LTE SCOUT", LAP_ATTR(LAP_BLACK, C_CYAN));

    char mid[48];
    snprintf(mid, sizeof(mid), "%s  [%s]", b->short_name, S.radio_name);
    int mx = 12;
    int mw = C - exit_w - mx - 1;
    if (mw > 4) {
        put_clip(mx, 0, mw, mid, LAP_ATTR(LAP_BLACK, C_CYAN));
    }

    /* Botao SAIR sempre visivel no canto superior direito */
    add_btn(C - exit_w, 0, exit_w, 1, BTN_EXIT, "SAIR", LAP_RED, false);
}

static void draw_portrait(int C, int R)
{
    const lte_band_t *b = &BANDS[S.current_band];
    char buf[80], fpk[16], rpk[16], rfl[16], thr[16];
    const char *unit = S.rx_is_dbm ? "dBm" : "dBFS";

    int y = 1;
    /* Faixa de descricao da banda */
    char f0[16], f1[16];
    fmt_mhz1(f0, sizeof(f0), b->start_hz);
    fmt_mhz1(f1, sizeof(f1), b->end_hz);
    snprintf(buf, sizeof(buf), "%s-%s MHz | %s", f0, f1, b->desc);
    put_clip(1, y, C - 2, buf, LAP_ATTR(b->is_uplink ? C_MAGENTA : C_GREEN, C_BG));
    y++;

    /* Painel de telemetria de pico */
    int py = y;
    int ph = 7;
    lap_box(1, py, C - 2, ph, "TELEMETRIA DE PICO", LAP_ATTR(C_FRAME, C_BG));

    fmt_db0(rpk, sizeof(rpk), S.max_rssi_x10);
    fmt_mhz2(fpk, sizeof(fpk), S.max_freq_hz);
    fmt_db1(rfl, sizeof(rfl), S.floor_x10);
    fmt_db0(thr, sizeof(thr), S.alert_thresh_x10);

    int16_t snr_x10 = (int16_t)(S.max_rssi_x10 - S.floor_x10);
    char snr_s[16];
    fmt_db1(snr_s, sizeof(snr_s), snr_x10);

    uint8_t pk_col = color_for_db(S.max_rssi_x10, b->is_uplink);
    int bw = big_width(rpk);
    if (bw + 22 <= C - 4) {
        put_big(3, py + 1, rpk, LAP_ATTR(pk_col, C_BG));
        int ix = 3 + bw + 2;
        snprintf(buf, sizeof(buf), "%s @ %s MHz", unit, fpk);
        put_clip(ix, py + 1, C - ix - 2, buf, LAP_ATTR(C_YELLOW, C_BG));
        snprintf(buf, sizeof(buf), "Piso %s | SNR +%s dB", rfl, snr_s);
        put_clip(ix, py + 2, C - ix - 2, buf, LAP_ATTR(C_TEXT, C_BG));
        snprintf(buf, sizeof(buf), "Alerta > %s %s [%s]", thr, unit, S.beep_alert ? "SOM" : "MUDO");
        put_clip(ix, py + 3, C - ix - 2, buf, LAP_ATTR(C_MUTED, C_BG));
        snprintf(buf, sizeof(buf), "%s", S.status_msg);
        put_clip(ix, py + 5, C - ix - 2, buf, LAP_ATTR(C_CYAN, C_BG));
    } else {
        snprintf(buf, sizeof(buf), "PICO: %s %s @ %s MHz", rpk, unit, fpk);
        put_clip(3, py + 1, C - 6, buf, LAP_ATTR(C_YELLOW, C_BG));
        snprintf(buf, sizeof(buf), "PISO: %s  SNR: +%s dB", rfl, snr_s);
        put_clip(3, py + 2, C - 6, buf, LAP_ATTR(C_TEXT, C_BG));
        snprintf(buf, sizeof(buf), "LIMIAR: > %s %s [%s]", thr, unit, S.beep_alert ? "SOM" : "MUDO");
        put_clip(3, py + 3, C - 6, buf, LAP_ATTR(C_MUTED, C_BG));
        put_clip(3, py + 5, C - 6, S.status_msg, LAP_ATTR(C_CYAN, C_BG));
    }
    y = py + ph;

    /* Area do espectro (toca na altura para mover limiar) */
    int btn_area_h = 8;
    int gh = R - y - btn_area_h;
    if (gh >= 6) {
        draw_spectrum(1, y, C - 2, gh);
    }

    /* Linha 1 de botoes (3 linhas de altura) */
    int r1 = R - 7;
    int w3 = (C - 4) / 3;
    add_btn(1,          r1, w3,          3, BTN_BAND_PREV, "< BANDA", C_BAR_BG, false);
    add_btn(2 + w3,     r1, w3,          3, BTN_BAND_NEXT, "BANDA >", C_BAR_BG, false);
    add_btn(3 + 2 * w3, r1, C - 4 - 2*w3, 3, BTN_PAUSE,    S.paused ? "RETOMAR" : "PAUSAR",
            S.paused ? LAP_YELLOW : LAP_MAGENTA, S.paused);

    /* Linha 2 de botoes */
    int r2 = R - 3;
    int w4 = (C - 5) / 4;
    int x = 1;
    add_btn(x, r2, w4, 3, BTN_RESET, "ZERAR",  LAP_BLUE, false);           x += w4 + 1;
    add_btn(x, r2, w4, 3, BTN_SOUND, S.beep_alert ? "SOM ON" : "MUDO",
            S.beep_alert ? LAP_GREEN : LAP_RED, false);                    x += w4 + 1;
    add_btn(x, r2, w4, 3, BTN_RADIO, "RADIO",  LAP_BLUE, false);           x += w4 + 1;
    add_btn(x, r2, C - 1 - x, 3, BTN_SAVE, S.sd_job >= 0 ? "GRAV.." : "SALVAR", LAP_GREEN, false);
}

static void draw_landscape(int C, int R)
{
    const lte_band_t *b = &BANDS[S.current_band];
    char buf[80], fpk[16], rpk[16], rfl[16], thr[16], snr_s[16];
    const char *unit = S.rx_is_dbm ? "dBm" : "dBFS";

    /* Barra de status sob o cabecalho */
    char f0[16], f1[16];
    fmt_mhz1(f0, sizeof(f0), b->start_hz);
    fmt_mhz1(f1, sizeof(f1), b->end_hz);
    snprintf(buf, sizeof(buf), "%s-%s MHz | %s | %s", f0, f1, b->desc, S.status_msg);
    put_clip(1, 1, C - 2, buf, LAP_ATTR(b->is_uplink ? C_MAGENTA : C_GREEN, C_BG));

    int top_y = 2;
    int body_h = R - top_y - 1;
    if (body_h < 10) body_h = 10;

    /* Coluna esquerda (~64%): espectro amplo */
    int left_w = (C * 64) / 100;
    if (C - left_w < 26) left_w = C - 26;
    if (left_w < 24) left_w = 24;

    draw_spectrum(1, top_y, left_w - 1, body_h);

    /* Coluna direita: telemetria + botoes */
    int rx = left_w + 1;
    int rw = C - rx - 1;

    fmt_db0(rpk, sizeof(rpk), S.max_rssi_x10);
    fmt_mhz2(fpk, sizeof(fpk), S.max_freq_hz);
    fmt_db1(rfl, sizeof(rfl), S.floor_x10);
    fmt_db0(thr, sizeof(thr), S.alert_thresh_x10);
    fmt_db1(snr_s, sizeof(snr_s), (int16_t)(S.max_rssi_x10 - S.floor_x10));

    int tel_h = body_h - 10;
    if (tel_h < 6) tel_h = 6;
    lap_box(rx, top_y, rw, tel_h, "PICO MAX", LAP_ATTR(C_FRAME, C_BG));

    uint8_t pk_col = color_for_db(S.max_rssi_x10, b->is_uplink);
    int ty = top_y + 1;
    if (tel_h >= 10 && big_width(rpk) + 4 <= rw - 2) {
        put_big(rx + 2, ty, rpk, LAP_ATTR(pk_col, C_BG));
        put_clip(rx + 3 + big_width(rpk), ty + 3, rw - big_width(rpk) - 4, unit, LAP_ATTR(C_MUTED, C_BG));
        ty += 5;
    } else {
        snprintf(buf, sizeof(buf), "%s %s", rpk, unit);
        put_clip(rx + 2, ty++, rw - 4, buf, LAP_ATTR(pk_col, C_BG));
    }

    if (ty < top_y + tel_h - 1) {
        snprintf(buf, sizeof(buf), "Freq: %s MHz", fpk);
        put_clip(rx + 2, ty++, rw - 4, buf, LAP_ATTR(C_YELLOW, C_BG));
    }
    if (ty < top_y + tel_h - 1) {
        snprintf(buf, sizeof(buf), "Piso: %s SNR +%s", rfl, snr_s);
        put_clip(rx + 2, ty++, rw - 4, buf, LAP_ATTR(C_TEXT, C_BG));
    }
    if (ty < top_y + tel_h - 1) {
        snprintf(buf, sizeof(buf), "Alerta > %s %s", thr, unit);
        put_clip(rx + 2, ty++, rw - 4, buf, LAP_ATTR(C_RED, C_BG));
    }

    /* Grade 2x3 de botoes na coluna direita */
    int by = top_y + tel_h + 1;
    int bw2 = (rw - 1) / 2;
    int bw2_r = rw - bw2 - 1;
    int bh = 3;

    if (by + 9 <= R) {
        add_btn(rx,           by,     bw2,   bh, BTN_BAND_PREV, "< BANDA", C_BAR_BG, false);
        add_btn(rx + bw2 + 1, by,     bw2_r, bh, BTN_BAND_NEXT, "BANDA >", C_BAR_BG, false);

        add_btn(rx,           by + 3, bw2,   bh, BTN_PAUSE,     S.paused ? "RETOMAR" : "PAUSAR",
                S.paused ? LAP_YELLOW : LAP_MAGENTA, S.paused);
        add_btn(rx + bw2 + 1, by + 3, bw2_r, bh, BTN_RESET,     "ZERAR",   LAP_BLUE, false);

        add_btn(rx,           by + 6, bw2,   bh, BTN_SOUND,     S.beep_alert ? "SOM ON" : "MUDO",
                S.beep_alert ? LAP_GREEN : LAP_RED, false);
        add_btn(rx + bw2 + 1, by + 6, bw2_r, bh, BTN_SAVE,      S.sd_job >= 0 ? "GRAV.." : "SALVAR SD",
                LAP_GREEN, false);
    } else {
        /* Fallback compacto para telas mais baixas */
        int bh2 = 2;
        add_btn(rx,           by,     bw2,   bh2, BTN_BAND_PREV, "< BANDA", C_BAR_BG, false);
        add_btn(rx + bw2 + 1, by,     bw2_r, bh2, BTN_BAND_NEXT, "BANDA >", C_BAR_BG, false);
        add_btn(rx,           by + 2, bw2,   bh2, BTN_PAUSE,     S.paused ? "RETOMAR" : "PAUSAR",
                S.paused ? LAP_YELLOW : LAP_MAGENTA, S.paused);
        add_btn(rx + bw2 + 1, by + 2, bw2_r, bh2, BTN_RESET,     "ZERAR",   LAP_BLUE, false);
        add_btn(rx,           by + 4, bw2,   bh2, BTN_SOUND,     S.beep_alert ? "SOM ON" : "MUDO",
                S.beep_alert ? LAP_GREEN : LAP_RED, false);
        add_btn(rx + bw2 + 1, by + 4, bw2_r, bh2, BTN_SAVE,      "SALVAR",  LAP_GREEN, false);
    }
}

/* ======================================================================
   CALLBACKS DO LAKESHARP APP (.lap)
   ====================================================================== */

static void draw(void)
{
    uint32_t now = lap_millis();
    poll_radio(now);
    poll_csv_save();

    int C = lap_cols();
    int R = lap_rows();
    int cw = 1, ch = 1;
    lap_cell_px(&cw, &ch);
    bool landscape = (C * cw > R * ch);

    nbtn = 0;
    lap_clear(LAP_ATTR(C_TEXT, C_BG));
    draw_header(C);

    if (landscape) {
        draw_landscape(C, R);
    } else {
        draw_portrait(C, R);
    }
}

static bool touch(int col, int row)
{
    for (int i = nbtn - 1; i >= 0; i--) {
        const btn_t *b = &btns[i];
        if (col < b->x || col >= b->x + b->w || row < b->y || row >= b->y + b->h)
            continue;

        switch (b->id) {
        case BTN_EXIT:
            lap_haptic(LAP_HAPTIC_TICK);
            lap_exit();
            return false;

        case BTN_BAND_PREV:
            init_band(S.current_band - 1);
            break;

        case BTN_BAND_NEXT:
            init_band(S.current_band + 1);
            break;

        case BTN_PAUSE:
            S.paused = !S.paused;
            set_status(S.paused ? "Varredura pausada" : "Varredura ativa");
            break;

        case BTN_RESET:
            reset_peaks();
            break;

        case BTN_SOUND:
            S.beep_alert = !S.beep_alert;
            set_status(S.beep_alert ? "Alerta sonoro ativado" : "Alerta sonoro mudo");
            save_prefs();
            break;

        case BTN_RADIO:
            cycle_radio();
            break;

        case BTN_SAVE:
            start_csv_save();
            break;

        case BTN_GRAPH:
            if (S.gh > 1) {
                int rel = (S.gy + S.gh - 1) - row;
                if (rel < 0) rel = 0;
                if (rel >= S.gh) rel = S.gh - 1;
                int32_t v10 = DB_MIN_X10 + (rel * (DB_MAX_X10 - DB_MIN_X10)) / (S.gh - 1);
                /* Arredonda para multiplos de 5 dB */
                v10 = ((v10 + (v10 >= 0 ? 25 : -25)) / 50) * 50;
                S.alert_thresh_x10 = clamp_i16(v10, DB_MIN_X10, DB_MAX_X10);
                char thr[16], msg[64];
                fmt_db0(thr, sizeof(thr), S.alert_thresh_x10);
                snprintf(msg, sizeof(msg), "Limiar: %s %s", thr, S.rx_is_dbm ? "dBm" : "dBFS");
                set_status(msg);
                save_prefs();
            }
            break;
        }

        lap_haptic(LAP_HAPTIC_TICK);
        return true;
    }
    return true;
}

static bool key(lap_key_t k, char ch)
{
    if (k == LAP_KEY_BACK) return false;
    if (k == LAP_KEY_LEFT)  { init_band(S.current_band - 1); return true; }
    if (k == LAP_KEY_RIGHT) { init_band(S.current_band + 1); return true; }
    if (k == LAP_KEY_UP) {
        S.alert_thresh_x10 = clamp_i16(S.alert_thresh_x10 + 50, DB_MIN_X10, DB_MAX_X10);
        save_prefs();
        return true;
    }
    if (k == LAP_KEY_DOWN) {
        S.alert_thresh_x10 = clamp_i16(S.alert_thresh_x10 - 50, DB_MIN_X10, DB_MAX_X10);
        save_prefs();
        return true;
    }

    if (ch == ' ' || ch == 'p' || ch == 'P') {
        S.paused = !S.paused;
        set_status(S.paused ? "Varredura pausada" : "Varredura ativa");
    } else if (ch == 'z' || ch == 'Z') {
        reset_peaks();
    } else if (ch == 'm' || ch == 'M') {
        S.beep_alert = !S.beep_alert;
        save_prefs();
    } else if (ch == 's' || ch == 'S') {
        start_csv_save();
    } else if (ch == 'r' || ch == 'R') {
        cycle_radio();
    }
    return true;
}

static void enter(void)
{
    memset(&S, 0, sizeof(S));
    S.rx_h = -1;
    S.sd_job = -1;
    S.alert_thresh_x10 = -750;   /* -75.0 dB */
    S.beep_alert = true;
    snprintf(S.radio_name, sizeof(S.radio_name), "BUSCANDO");

    load_prefs();
    lap_hold_rotation(false);    /* Suporte livre a retrato e paisagem */
    lap_keep_awake(false);       /* Regra padrao dos apps de RF */

    init_band(S.current_band);
    open_radio(-1);
}

static void leave(void)
{
    save_prefs();
    close_radio();
}

LAP_GROUP(LAP_GROUP_RADIO);

LAP_ICON_PX("....................",
            "....bb........bb....",
            "..bb............bb..",
            ".b...bb......bb...b.",
            ".b..b....bb....b..b.",
            ".b..b...bbbb...b..b.",
            "..b..b...bb...b..b..",
            "....b....bb....b....",
            ".........bb.........",
            "........bbbb........",
            "........b..b........",
            ".......bb..bb.......",
            ".......b....b.......",
            "......bb.bb.bb......",
            "......b......b......",
            ".....bb......bb.....",
            "....bbbbbbbbbbbb....",
            "....................");

LAP_APP(
    .id = APP_ID,
    .name = "LTE SCOUT",
    .sub = "Espectro LTE 700/850",
    .version = APP_VERSION,
    .author = "LakeShark",
    .icon = LAP_ICON_STAR,
    .color = LAP_CYAN,
    .flags = LAP_CAP_RADIO_RX,
    .enter = enter,
    .leave = leave,
    .draw = draw,
    .key = key,
    .touch = touch
);
