/*
 * DUPLA SENA (duplasena.c) - v1.1
 * Desdobramentos, Filtros, Backtest e Base CSV para LakeShark (API 2.3+)
 *
 * Salve em uma pasta propria (ex.: my-apps/duplasena/duplasena.c) SEM copiar lakeshark_app.h.
 * Base historica no SD : /sdcard/duplasena.csv  (leitura/gravacao fatiada <= 32 KB por bloco)
 * Exportacao no SD     : /sdcard/duplasena.txt
 */
#define LAP_TARGET_API_23
#pragma GCC optimize("O2")
#include "lakeshark_app.h"

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_DRAWS       4500
#define MAX_POOL        15
#define MAX_FIXED       5
#define MAX_GAMES       1500
#define COMB_BATCH      500
#define SD_CHUNK_BYTES  32768u
#define MAX_CSV_BYTES   (512u * 1024u)
#define HIST_CSV_PATH   "/sdcard/duplasena.csv"
#define EXPORT_TXT_PATH "/sdcard/duplasena.txt"

enum {
    TAB_ESCOLHA = 0,
    TAB_FILTROS,
    TAB_JOGOS,
    TAB_BASE
};

enum {
    SEL_NONE = 0,
    SEL_VAR,
    SEL_FIX
};

enum {
    HL_OFF = 0,
    HL_LAST,
    HL_FREQ,
    HL_DELAY
};

enum {
    FLT_PARES = 0,
    FLT_SOMA,
    FLT_BAIXAS,
    FLT_PRIMOS,
    FLT_SEQ,
    FLT_REP,
    FLT_COUNT
};

enum {
    SDOP_NONE = 0,
    SDOP_LOAD_SIZE,
    SDOP_LOAD_READ,
    SDOP_SAVE_CSV,
    SDOP_EXPORT_TXT
};

enum {
    DLG_NONE = 0,
    DLG_CONC,
    DLG_DATA,
    DLG_UNDO
};

typedef struct {
    int      concurso;
    char     data[16];
    uint64_t mask;       /* bits 1..50 */
    uint8_t  balls[6];
} draw_t;

typedef struct {
    bool enabled;
    int  lo;
    int  hi;
} filter_t;

typedef struct {
    int x0, y0, x1, y1;
    int act;
    int param;
} hit_t;

#define MAX_HITS 96
static hit_t hits[MAX_HITS];
static int   hits_cnt = 0;

enum {
    ACT_NONE = 0,
    ACT_EXIT,
    ACT_TAB,
    ACT_PICK_NUM,
    ACT_SEL_MODE,
    ACT_CYCLE_HL,
    ACT_CLEAR_GRID,
    ACT_GENERATE,
    ACT_STOP_GEN,
    ACT_GUARANTEE,
    ACT_FLT_TOGGLE,
    ACT_FLT_DEC,
    ACT_FLT_INC,
    ACT_FLT_PRESET,
    ACT_SCROLL_UP,
    ACT_SCROLL_DN,
    ACT_EXPORT_TXT,
    ACT_BACKTEST,
    ACT_NEW_PICK,
    ACT_EDIT_CONC,
    ACT_EDIT_DATA,
    ACT_CLEAR_NEW,
    ACT_SAVE_DRAW,
    ACT_UNDO_LAST,
    ACT_RELOAD_CSV
};

/* ---- Estado global ---- */
static draw_t  *draws = NULL;
static int      num_draws = 0;
static bool     sd_loaded = false;
static char     status_msg[72] = "Pronto";
static bool     status_err = false;
static uint32_t status_until = 0;

static int      active_tab = TAB_ESCOLHA;
static int      sel_mode = SEL_VAR;
static int      hl_mode = HL_LAST;
static uint8_t  num_state[51];           /* 1..50 */
static int      guarantee = 4;           /* 3, 4, 5 ou 6 */
static filter_t flt[FLT_COUNT];

/* Estatisticas da base */
static int      freq_cnt[51];
static int      delay_cnt[51];
static uint64_t last_mask = 0;
static int      last_concurso = 0;

/* Motor combinatorio fatiado */
static bool     gen_running = false;
static bool     gen_stop_req = false;
static int      gen_fix[MAX_FIXED];
static int      gen_fix_n = 0;
static int      gen_var[MAX_POOL];
static int      gen_var_n = 0;
static int      gen_need_k = 0;
static int      gen_idx[MAX_POOL];
static bool     gen_has_comb = false;
static int      gen_total_cand = 0;
static int      gen_filt_ok = 0;

static uint64_t games[MAX_GAMES];
static int      games_cnt = 0;
static int      games_scroll = 0;

/* Backtest */
static bool     bt_done = false;
static int      bt_hits[7];              /* 0..6 acertos */
static int      bt_games_3plus = 0;
static int      bt_best = 0;

/* Aba BASE: novo sorteio */
static int      new_concurso = 1;
static char     new_data[16] = "25/11/2026";
static bool     new_picks[51];

/* SD assincrono fatiado (API 2.3+, blocos <= 32 KB) */
static int      sd_op = SDOP_NONE;
static int      sd_job = -1;
static char    *sd_buf = NULL;
static uint32_t sd_buf_len = 0;
static uint32_t sd_buf_off = 0;
static uint32_t sd_chunk_len = 0;

/* Dialogos nativos */
static int      dlg_h = -1;
static int      dlg_kind = DLG_NONE;

/* ---- Utilitarios (sem strtok e sem __popcountdi2) ---- */
static void set_status(const char *msg, bool is_err)
{
    snprintf(status_msg, sizeof status_msg, "%s", msg ? msg : "");
    status_err = is_err;
    status_until = lap_millis() + (is_err ? 4000u : 3000u);
    if (is_err) {
        lap_sound(LAP_SOUND_ERROR);
        lap_haptic(LAP_HAPTIC_WARN);
    } else {
        lap_sound(LAP_SOUND_ROGER);
    }
}

static int clamp_int(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static int popcount50(uint64_t m)
{
    m &= 0x0007FFFFFFFFFFFEULL;
    m = m - ((m >> 1) & 0x5555555555555555ULL);
    m = (m & 0x3333333333333333ULL) + ((m >> 2) & 0x3333333333333333ULL);
    m = (m + (m >> 4)) & 0x0F0F0F0F0F0F0F0FULL;
    return (int)((m * 0x0101010101010101ULL) >> 56);
}

static int parse_pos_int(const char *s)
{
    if (!s) return 0;
    while (*s == ' ' || *s == '\t') s++;
    int v = 0;
    while (*s >= '0' && *s <= '9') {
        if (v < 100000000) v = v * 10 + (*s - '0');
        s++;
    }
    return v;
}

static char *find_nl(char *p)
{
    while (*p) {
        if (*p == '\n') return p;
        p++;
    }
    return NULL;
}

static char *next_csv_tok(char **cursor)
{
    char *p = *cursor;
    if (!p) return NULL;
    while (*p == ',' || *p == ';') p++;
    if (!*p) {
        *cursor = p;
        return NULL;
    }
    char *start = p;
    while (*p && *p != ',' && *p != ';') p++;
    if (*p) {
        *p = '\0';
        *cursor = p + 1;
    } else {
        *cursor = p;
    }
    return start;
}

static bool is_csv_header(const char *s)
{
    static const char hdr[] = "concurso";
    for (int i = 0; i < 8; i++) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != hdr[i]) return false;
    }
    return (s[8] == ',' || s[8] == ';');
}

static void add_hit(int x0, int y0, int x1, int y1, int act, int param)
{
    if (hits_cnt < MAX_HITS) {
        hits[hits_cnt++] = (hit_t){ x0, y0, x1, y1, act, param };
    }
}

static bool is_primo(int n)
{
    return n == 2 || n == 3 || n == 5 || n == 7 || n == 11 ||
           n == 13 || n == 17 || n == 19 || n == 23 || n == 29 ||
           n == 31 || n == 37 || n == 41 || n == 43 || n == 47;
}

static int max_seq_mask(uint64_t m)
{
    int best = 0, cur = 0;
    for (int n = 1; n <= 50; n++) {
        if (m & (1ULL << n)) {
            cur++;
            if (cur > best) best = cur;
        } else {
            cur = 0;
        }
    }
    return best;
}

static void mask_stats(uint64_t m, int *pares, int *soma, int *baixas,
                       int *prim, int *mseq, int *rep)
{
    int p = 0, s = 0, bx = 0, pr = 0;
    for (int n = 1; n <= 50; n++) {
        if (m & (1ULL << n)) {
            s += n;
            if ((n & 1) == 0) p++;
            if (n <= 25) bx++;
            if (is_primo(n)) pr++;
        }
    }
    *pares = p;
    *soma = s;
    *baixas = bx;
    *prim = pr;
    *mseq = max_seq_mask(m);
    *rep = (num_draws > 0) ? popcount50(m & last_mask) : 0;
}

/* Faixas calibradas pelos 3.034 concursos reais da Dupla Sena */
static void preset_filters_3035(void)
{
    flt[FLT_PARES]  = (filter_t){ true, 1,   5 };
    flt[FLT_SOMA]   = (filter_t){ true, 100, 210 };
    flt[FLT_BAIXAS] = (filter_t){ true, 1,   5 };
    flt[FLT_PRIMOS] = (filter_t){ true, 0,   3 };
    flt[FLT_SEQ]    = (filter_t){ true, 1,   2 };
    flt[FLT_REP]    = (filter_t){ true, 0,   2 };
}

static bool passes_filters(uint64_t m)
{
    int pares, soma, baixas, prim, mseq, rep;
    mask_stats(m, &pares, &soma, &baixas, &prim, &mseq, &rep);

    if (flt[FLT_PARES].enabled  && (pares  < flt[FLT_PARES].lo  || pares  > flt[FLT_PARES].hi))  return false;
    if (flt[FLT_SOMA].enabled   && (soma   < flt[FLT_SOMA].lo   || soma   > flt[FLT_SOMA].hi))   return false;
    if (flt[FLT_BAIXAS].enabled && (baixas < flt[FLT_BAIXAS].lo || baixas > flt[FLT_BAIXAS].hi)) return false;
    if (flt[FLT_PRIMOS].enabled && (prim   < flt[FLT_PRIMOS].lo || prim   > flt[FLT_PRIMOS].hi)) return false;
    if (flt[FLT_SEQ].enabled    && (mseq   < flt[FLT_SEQ].lo    || mseq   > flt[FLT_SEQ].hi))    return false;
    if (flt[FLT_REP].enabled    && num_draws > 0 && (rep < flt[FLT_REP].lo || rep > flt[FLT_REP].hi)) return false;
    return true;
}

static void recompute_stats(void)
{
    memset(freq_cnt, 0, sizeof freq_cnt);
    memset(delay_cnt, 0, sizeof delay_cnt);
    last_mask = 0;
    last_concurso = 0;

    if (num_draws <= 0 || !draws) {
        new_concurso = 1;
        return;
    }

    for (int i = 0; i < num_draws; i++) {
        for (int b = 0; b < 6; b++) {
            int n = draws[i].balls[b];
            if (n >= 1 && n <= 50) freq_cnt[n]++;
        }
    }

    for (int n = 1; n <= 50; n++) {
        int d = 0;
        for (int i = num_draws - 1; i >= 0; i--) {
            if (draws[i].mask & (1ULL << n)) break;
            d++;
        }
        delay_cnt[n] = d;
    }

    last_mask = draws[num_draws - 1].mask;
    last_concurso = draws[num_draws - 1].concurso;
    new_concurso = last_concurso + 1;
    if (draws[num_draws - 1].data[0]) {
        snprintf(new_data, sizeof new_data, "%s", draws[num_draws - 1].data);
    }
}

/* ---- Parse e SD assincrono fatiado (suporta arquivos > 64 KB) ---- */
static bool parse_csv_line(const char *line, draw_t *out)
{
    const char *s = line;
    if ((unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) {
        s += 3;
    }
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s", s);
    size_t len = strlen(tmp);
    while (len > 0 && (tmp[len - 1] == '\n' || tmp[len - 1] == '\r' || tmp[len - 1] == ' ')) {
        tmp[--len] = '\0';
    }
    if (len == 0) return false;
    if (is_csv_header(tmp)) return false;

    char *cur = tmp;
    char *tok = next_csv_tok(&cur);
    if (!tok) return false;
    int conc = parse_pos_int(tok);
    if (conc <= 0) return false;

    char *dt = next_csv_tok(&cur);
    if (!dt) return false;

    uint64_t m = 0;
    uint8_t b[6];
    int cnt = 0;
    while (cnt < 6) {
        char *bt = next_csv_tok(&cur);
        if (!bt) break;
        int n = parse_pos_int(bt);
        if (n < 1 || n > 50) return false;
        if (m & (1ULL << n)) return false;
        m |= (1ULL << n);
        b[cnt++] = (uint8_t)n;
    }
    if (cnt != 6) return false;

    for (int i = 0; i < 5; i++) {
        for (int j = i + 1; j < 6; j++) {
            if (b[j] < b[i]) {
                uint8_t t = b[i]; b[i] = b[j]; b[j] = t;
            }
        }
    }

    out->concurso = conc;
    snprintf(out->data, sizeof out->data, "%.15s", dt);
    out->mask = m;
    memcpy(out->balls, b, sizeof b);
    return true;
}

static void sd_cleanup(void)
{
    if (sd_buf) {
        free(sd_buf);
        sd_buf = NULL;
    }
    sd_buf_len = 0;
    sd_buf_off = 0;
    sd_chunk_len = 0;
    sd_job = -1;
    sd_op = SDOP_NONE;
}

static bool sd_issue_read_chunk(void)
{
    uint32_t rem = sd_buf_len - sd_buf_off;
    uint32_t chunk = (rem > SD_CHUNK_BYTES) ? SD_CHUNK_BYTES : rem;
    sd_chunk_len = chunk;
    int j = lap_sd_read(HIST_CSV_PATH, sd_buf_off, sd_buf + sd_buf_off, chunk);
    if (j < 0) return false;
    sd_job = j;
    return true;
}

static bool sd_issue_write_chunk(const char *path)
{
    uint32_t rem = sd_buf_len - sd_buf_off;
    uint32_t chunk = (rem > SD_CHUNK_BYTES) ? SD_CHUNK_BYTES : rem;
    uint32_t off = (sd_buf_off == 0u) ? 0u : LAP_SD_APPEND;
    sd_chunk_len = chunk;
    int j = lap_sd_write(path, off, sd_buf + sd_buf_off, chunk);
    if (j < 0) return false;
    sd_job = j;
    return true;
}

static void start_load_csv(void)
{
    if (sd_op != SDOP_NONE) return;
    int j = lap_sd_size(HIST_CSV_PATH);
    if (j < 0) {
        set_status("Erro SD ao abrir duplasena.csv", true);
        return;
    }
    sd_job = j;
    sd_op = SDOP_LOAD_SIZE;
}

static void start_save_csv(void)
{
    if (sd_op != SDOP_NONE || !draws) return;
    size_t cap = 64u + (size_t)(num_draws + 2) * 44u;
    sd_buf = (char *)malloc(cap);
    if (!sd_buf) {
        set_status("Sem RAM p/ gravar CSV", true);
        return;
    }
    size_t pos = 0;
    pos += (size_t)snprintf(sd_buf + pos, cap - pos, "concurso,data,b1,b2,b3,b4,b5,b6\n");
    for (int i = 0; i < num_draws && pos + 48 < cap; i++) {
        pos += (size_t)snprintf(sd_buf + pos, cap - pos,
            "%d,%s,%02d,%02d,%02d,%02d,%02d,%02d\n",
            draws[i].concurso, draws[i].data,
            draws[i].balls[0], draws[i].balls[1], draws[i].balls[2],
            draws[i].balls[3], draws[i].balls[4], draws[i].balls[5]);
    }
    sd_buf_len = (uint32_t)pos;
    sd_buf_off = 0;
    if (!sd_issue_write_chunk(HIST_CSV_PATH)) {
        sd_cleanup();
        set_status("SD recusou gravar CSV", true);
        return;
    }
    sd_op = SDOP_SAVE_CSV;
}

static void start_export_txt(void)
{
    if (sd_op != SDOP_NONE) return;
    if (games_cnt <= 0) {
        set_status("Nenhum volante p/ exportar", true);
        return;
    }
    size_t cap = 160u + (size_t)games_cnt * 36u;
    sd_buf = (char *)malloc(cap);
    if (!sd_buf) {
        set_status("Sem RAM p/ exportar .TXT", true);
        return;
    }
    size_t pos = 0;
    pos += (size_t)snprintf(sd_buf + pos, cap - pos,
        "DUPLA SENA | BASE #%d (%d conc) | GAR %d PTS | %d VOLANTES\n",
        last_concurso, num_draws, guarantee, games_cnt);
    pos += (size_t)snprintf(sd_buf + pos, cap - pos,
        "---------------------------------------------------------------\n");
    for (int g = 0; g < games_cnt && pos + 40 < cap; g++) {
        pos += (size_t)snprintf(sd_buf + pos, cap - pos, "J%03d:", g + 1);
        for (int n = 1; n <= 50; n++) {
            if (games[g] & (1ULL << n)) {
                pos += (size_t)snprintf(sd_buf + pos, cap - pos, " %02d", n);
            }
        }
        pos += (size_t)snprintf(sd_buf + pos, cap - pos, "\n");
    }
    sd_buf_len = (uint32_t)pos;
    sd_buf_off = 0;
    if (!sd_issue_write_chunk(EXPORT_TXT_PATH)) {
        sd_cleanup();
        set_status("SD recusou gravar .TXT", true);
        return;
    }
    sd_op = SDOP_EXPORT_TXT;
}

static void finish_load_csv(void)
{
    if (sd_buf && draws) {
        sd_buf[sd_buf_off] = '\0';
        num_draws = 0;
        char *p = sd_buf;
        while (*p && num_draws < MAX_DRAWS) {
            char *nl = find_nl(p);
            if (nl) *nl = '\0';
            draw_t d;
            if (parse_csv_line(p, &d)) {
                draws[num_draws++] = d;
            }
            if (!nl) break;
            p = nl + 1;
        }
        sd_loaded = (num_draws > 0);
        recompute_stats();
        char msg[72];
        snprintf(msg, sizeof msg, "CSV OK: %d conc (ult #%d)", num_draws, last_concurso);
        set_status(msg, false);
    } else {
        set_status("Falha lendo duplasena.csv", true);
    }
    sd_cleanup();
}

static void step_sd(void)
{
    if (sd_op == SDOP_NONE || sd_job < 0) return;
    int r = lap_sd_poll(sd_job);
    if (r == LAP_SD_PENDING) return;
    sd_job = -1;

    if (sd_op == SDOP_LOAD_SIZE) {
        if (r <= 0) {
            sd_op = SDOP_NONE;
            recompute_stats();
            set_status("duplasena.csv nao encontrado", true);
            return;
        }
        uint32_t sz = (uint32_t)r;
        if (sz > MAX_CSV_BYTES) {
            sd_op = SDOP_NONE;
            set_status("duplasena.csv > 512 KB", true);
            return;
        }
        sd_buf = (char *)malloc(sz + 2u);
        if (!sd_buf) {
            sd_op = SDOP_NONE;
            set_status("Sem RAM p/ ler CSV", true);
            return;
        }
        sd_buf_len = sz;
        sd_buf_off = 0;
        if (!sd_issue_read_chunk()) {
            sd_cleanup();
            set_status("Erro ao ler CSV", true);
            return;
        }
        sd_op = SDOP_LOAD_READ;
        return;
    }

    if (sd_op == SDOP_LOAD_READ) {
        if (r < 0) {
            sd_cleanup();
            set_status("Falha lendo duplasena.csv", true);
            return;
        }
        if (r > 0) {
            uint32_t got = (uint32_t)r;
            if (got > sd_buf_len - sd_buf_off) got = sd_buf_len - sd_buf_off;
            sd_buf_off += got;
            if (sd_buf_off < sd_buf_len) {
                if (!sd_issue_read_chunk()) {
                    sd_cleanup();
                    set_status("Erro ao ler bloco do CSV", true);
                }
                return;
            }
        }
        finish_load_csv();
        return;
    }

    if (sd_op == SDOP_SAVE_CSV) {
        if (r < 0) {
            sd_cleanup();
            set_status("Erro ao gravar CSV", true);
            return;
        }
        sd_buf_off += sd_chunk_len;
        if (sd_buf_off < sd_buf_len) {
            if (!sd_issue_write_chunk(HIST_CSV_PATH)) {
                sd_cleanup();
                set_status("Erro ao gravar bloco CSV", true);
            }
            return;
        }
        sd_loaded = true;
        char msg[72];
        snprintf(msg, sizeof msg, "Base salva no SD (%d conc)", num_draws);
        set_status(msg, false);
        sd_cleanup();
        return;
    }

    if (sd_op == SDOP_EXPORT_TXT) {
        if (r < 0) {
            sd_cleanup();
            set_status("Erro ao gravar .TXT", true);
            return;
        }
        sd_buf_off += sd_chunk_len;
        if (sd_buf_off < sd_buf_len) {
            if (!sd_issue_write_chunk(EXPORT_TXT_PATH)) {
                sd_cleanup();
                set_status("Erro ao gravar bloco .TXT", true);
            }
            return;
        }
        char msg[72];
        snprintf(msg, sizeof msg, "Exportado: %d jogos -> duplasena.txt", games_cnt);
        set_status(msg, false);
        sd_cleanup();
        return;
    }
}

/* ---- Motor combinatorio (6 a 15 dezenas, garantia 3/4/5/6 pontos) ---- */
static void count_selected(int *nf, int *nv, int *nt)
{
    int f = 0, v = 0;
    for (int n = 1; n <= 50; n++) {
        if (num_state[n] == SEL_FIX) f++;
        else if (num_state[n] == SEL_VAR) v++;
    }
    *nf = f; *nv = v; *nt = f + v;
}

static void start_generator(void)
{
    int f_cnt = 0, v_cnt = 0;
    for (int n = 1; n <= 50; n++) {
        if (num_state[n] == SEL_FIX) {
            if (f_cnt < MAX_FIXED) gen_fix[f_cnt++] = n;
        } else if (num_state[n] == SEL_VAR) {
            if (v_cnt < MAX_POOL) gen_var[v_cnt++] = n;
        }
    }

    int tot = f_cnt + v_cnt;
    if (tot < 6 || tot > 15) {
        set_status("Escolha de 6 a 15 dezenas (01..50)", true);
        return;
    }
    if (f_cnt > 5) {
        set_status("Maximo de 5 dezenas fixas", true);
        return;
    }

    gen_fix_n = f_cnt;
    gen_var_n = v_cnt;
    gen_need_k = 6 - f_cnt;
    if (gen_need_k < 0 || gen_need_k > gen_var_n) {
        set_status("Variaveis insuficientes", true);
        return;
    }

    games_cnt = 0;
    games_scroll = 0;
    bt_done = false;
    gen_total_cand = 0;
    gen_filt_ok = 0;
    gen_stop_req = false;

    for (int i = 0; i < gen_need_k; i++) gen_idx[i] = i;
    gen_has_comb = true;
    gen_running = true;
    active_tab = TAB_JOGOS;
    set_status("Gerando desdobramento...", false);
}

static bool next_comb(void)
{
    if (!gen_has_comb) return false;
    int k = gen_need_k;
    int n = gen_var_n;
    int i = k - 1;
    while (i >= 0 && gen_idx[i] >= n - k + i) i--;
    if (i < 0) {
        gen_has_comb = false;
        return false;
    }
    gen_idx[i]++;
    for (int j = i + 1; j < k; j++) {
        gen_idx[j] = gen_idx[j - 1] + 1;
    }
    return true;
}

static bool is_covered(uint64_t m)
{
    if (guarantee >= 6) return false; /* fechamento completo */
    for (int g = 0; g < games_cnt; g++) {
        if (popcount50(games[g] & m) >= guarantee) return true;
    }
    return false;
}

static void step_generator(void)
{
    if (!gen_running) return;
    int done = 0;
    while (gen_running && done < COMB_BATCH) {
        if (gen_stop_req || games_cnt >= MAX_GAMES) {
            gen_running = false;
            break;
        }
        uint64_t m = 0;
        for (int i = 0; i < gen_fix_n; i++) m |= (1ULL << gen_fix[i]);
        for (int i = 0; i < gen_need_k; i++) m |= (1ULL << gen_var[gen_idx[i]]);

        gen_total_cand++;
        if (passes_filters(m)) {
            gen_filt_ok++;
            if (!is_covered(m)) {
                games[games_cnt++] = m;
            }
        }
        done++;
        if (!next_comb()) {
            gen_running = false;
            break;
        }
    }
    if (!gen_running) {
        char msg[72];
        snprintf(msg, sizeof msg, "Pronto: %d volantes (gar %d pts)", games_cnt, guarantee);
        set_status(msg, false);
    }
}

static void run_backtest(void)
{
    memset(bt_hits, 0, sizeof bt_hits);
    bt_games_3plus = 0;
    bt_best = 0;

    if (games_cnt <= 0 || num_draws <= 0 || !draws) {
        set_status("Gere jogos e tenha base CSV", true);
        return;
    }

    for (int g = 0; g < games_cnt; g++) {
        int gbest = 0;
        for (int d = 0; d < num_draws; d++) {
            int h = popcount50(games[g] & draws[d].mask);
            if (h >= 0 && h <= 6) bt_hits[h]++;
            if (h > gbest) gbest = h;
            if (h > bt_best) bt_best = h;
        }
        if (gbest >= 3) bt_games_3plus++;
    }
    bt_done = true;
    char msg[72];
    snprintf(msg, sizeof msg, "Backtest: max %d pts em %d conc", bt_best, num_draws);
    set_status(msg, false);
}

static void save_manual_draw(void)
{
    int cnt = 0;
    uint8_t b[6];
    uint64_t m = 0;
    for (int n = 1; n <= 50; n++) {
        if (new_picks[n]) {
            if (cnt < 6) b[cnt] = (uint8_t)n;
            cnt++;
            m |= (1ULL << n);
        }
    }
    if (cnt != 6) {
        char msg[64];
        snprintf(msg, sizeof msg, "Marque 6 dezenas (atual: %d)", cnt);
        set_status(msg, true);
        return;
    }
    if (!draws || new_concurso <= 0 || num_draws >= MAX_DRAWS) {
        set_status("Concurso invalido ou base cheia", true);
        return;
    }

    draw_t nd;
    nd.concurso = new_concurso;
    snprintf(nd.data, sizeof nd.data, "%s", new_data[0] ? new_data : "00/00/2026");
    nd.mask = m;
    memcpy(nd.balls, b, sizeof b);

    if (num_draws > 0 && draws[num_draws - 1].concurso == nd.concurso) {
        draws[num_draws - 1] = nd;
    } else {
        draws[num_draws++] = nd;
    }
    recompute_stats();
    memset(new_picks, 0, sizeof new_picks);
    start_save_csv();
}

/* ---- Dialogos nativos ---- */
static void step_dialog(void)
{
    if (dlg_h < 0) return;
    char txt[32] = {0};
    int val = 0;
    int r = lap_dialog_poll(dlg_h, txt, sizeof txt, &val);
    if (r == 0) return;

    int kind = dlg_kind;
    dlg_h = -1;
    dlg_kind = DLG_NONE;
    if (r != 1) return;

    if (kind == DLG_CONC) {
        int v = parse_pos_int(txt);
        if (v > 0) new_concurso = v;
    } else if (kind == DLG_DATA && txt[0]) {
        snprintf(new_data, sizeof new_data, "%.15s", txt);
    } else if (kind == DLG_UNDO && val == 1 && num_draws > 0) {
        num_draws--;
        recompute_stats();
        start_save_csv();
    }
}

/* ---- Desenho ---- */
static void put_clipped(int x, int y, const char *s, uint8_t attr)
{
    int C = lap_cols(), R = lap_rows();
    if (y < 0 || y >= R || !s) return;
    for (int i = 0; s[i]; i++) {
        int cx = x + i;
        if (cx >= 0 && cx < C) lap_put_cell(cx, y, s[i], attr);
    }
}

static void draw_btn(int x0, int y0, int w, int h, const char *lbl, uint8_t attr, int act, int param)
{
    int C = lap_cols(), R = lap_rows();
    if (x0 >= C || y0 >= R || w <= 0 || h <= 0) return;
    int x1 = x0 + w - 1;
    int y1 = y0 + h - 1;
    if (x1 >= C) x1 = C - 1;
    if (y1 >= R) y1 = R - 1;
    lap_fill(x0, y0, x1 - x0 + 1, y1 - y0 + 1, ' ', attr);
    int len = (int)strlen(lbl);
    int tx = x0 + (w - len) / 2;
    if (tx < x0) tx = x0;
    put_clipped(tx, y0 + h / 2, lbl, attr);
    add_hit(x0, y0, x1, y1, act, param);
}

static uint8_t num_attr(int n)
{
    uint8_t st = num_state[n];
    if (st == SEL_FIX) return LAP_ATTR(LAP_BLACK, LAP_YELLOW | LAP_BRIGHT);
    if (st == SEL_VAR) return LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_RED);

    bool hl = false;
    if (hl_mode == HL_LAST && num_draws > 0)       hl = (last_mask & (1ULL << n)) != 0;
    else if (hl_mode == HL_FREQ && num_draws > 0)  hl = (freq_cnt[n] * 100 >= num_draws * 13);
    else if (hl_mode == HL_DELAY && num_draws > 0) hl = (delay_cnt[n] >= 12);

    return hl ? LAP_ATTR(LAP_CYAN | LAP_BRIGHT, LAP_BLACK)
              : LAP_ATTR(LAP_WHITE, LAP_BLACK);
}

static void draw_50_grid(int x0, int y0, int cw, int ch, bool is_new)
{
    /* 10 colunas x 5 linhas = 50 dezenas (01..50) */
    for (int n = 1; n <= 50; n++) {
        int idx = n - 1;
        int rr = idx / 10;
        int cc = idx % 10;
        int x = x0 + cc * (cw + 1);
        int y = y0 + rr * ch;
        char tag[6];
        uint8_t a;
        if (is_new) {
            snprintf(tag, sizeof tag, "%02d", n);
            a = new_picks[n] ? LAP_ATTR(LAP_BLACK, LAP_GREEN | LAP_BRIGHT)
                             : LAP_ATTR(LAP_WHITE, LAP_BLACK);
            draw_btn(x, y, cw, ch, tag, a, ACT_NEW_PICK, n);
        } else {
            if (num_state[n] == SEL_FIX && cw >= 3) snprintf(tag, sizeof tag, "%02d*", n);
            else                                    snprintf(tag, sizeof tag, "%02d", n);
            a = num_attr(n);
            draw_btn(x, y, cw, ch, tag, a, ACT_PICK_NUM, n);
        }
    }
}

static void draw_header(int C)
{
    uint8_t hdr = LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_RED);
    lap_hline(0, 0, C, ' ', hdr);
    char t[48];
    if (last_concurso > 0) snprintf(t, sizeof t, "DUPLA SENA #%d", last_concurso);
    else                   snprintf(t, sizeof t, "DUPLA SENA");
    put_clipped(1, 0, t, hdr);

    /* Botao SAIR sempre visivel e clicavel no canto superior direito */
    if (C >= 18) {
        draw_btn(C - 6, 0, 6, 1, "[SAIR]", LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_BLACK), ACT_EXIT, 0);
    }

    const char *tabs[4] = { "ESCOLHA", "FILTROS", "JOGOS", "BASE" };
    int tw = C / 4;
    if (tw < 5) tw = 5;
    for (int i = 0; i < 4; i++) {
        int x = i * tw;
        int w = (i == 3) ? (C - x) : tw;
        uint8_t a = (active_tab == i)
                  ? LAP_ATTR(LAP_BLACK, LAP_YELLOW | LAP_BRIGHT)
                  : LAP_ATTR(LAP_CYAN, LAP_BLACK);
        draw_btn(x, 1, w, 1, tabs[i], a, ACT_TAB, i);
    }
}

static void draw_footer(int C, int R)
{
    int y = R - 1;
    uint8_t fa = status_err ? LAP_ATTR(LAP_RED | LAP_BRIGHT, LAP_BLACK)
                            : LAP_ATTR(LAP_CYAN | LAP_BRIGHT, LAP_BLACK);
    lap_hline(0, y, C, ' ', fa);
    char line[80];
    if (gen_running) {
        snprintf(line, sizeof line, "GERANDO... cand:%d | volantes:%d", gen_total_cand, games_cnt);
    } else if (sd_op != SDOP_NONE) {
        if (sd_buf_len > 0) {
            snprintf(line, sizeof line, "SD %s... %lu/%lu KB",
                     (sd_op == SDOP_LOAD_READ) ? "lendo" : "gravando",
                     (unsigned long)(sd_buf_off / 1024u),
                     (unsigned long)((sd_buf_len + 1023u) / 1024u));
        } else {
            snprintf(line, sizeof line, "Acessando cartao SD...");
        }
    } else if (status_msg[0] && (int32_t)(status_until - lap_millis()) > 0) {
        snprintf(line, sizeof line, "%s", status_msg);
    } else {
        snprintf(line, sizeof line, "SD:%s (%d) | GAR:%dPT | 2 SORTEIOS",
                 sd_loaded ? "OK" : "--", num_draws, guarantee);
    }
    put_clipped(1, y, line, fa);
}

static void draw_tab_escolha(int C, int R)
{
    int nf, nv, nt;
    count_selected(&nf, &nv, &nt);
    const char *hl_n[4] = { "OFF", "ULT", "FREQ", "ATRAS" };

    char s1[64], s2[64];
    snprintf(s1, sizeof s1, "DEZ:%d (%d FIX + %d VAR) GAR:%dPT", nt, nf, nv, guarantee);
    snprintf(s2, sizeof s2, "MODO:%s | DEST:%s | 6 A 15 DEZ",
             (sel_mode == SEL_FIX) ? "FIXA" : "VAR", hl_n[hl_mode]);
    put_clipped(1, 2, s1, LAP_ATTR(LAP_YELLOW | LAP_BRIGHT, LAP_BLACK));
    put_clipped(1, 3, s2, LAP_ATTR(LAP_CYAN, LAP_BLACK));

    int top = 4;
    int avail_h = R - 3 - top;
    if (avail_h < 5) avail_h = 5;
    int ch = avail_h / 5;
    if (ch < 1) ch = 1;
    int cw = (C >= 41) ? 3 : 2;
    int grid_w = 10 * (cw + 1) - 1;
    int gx = (C - grid_w) / 2;
    if (gx < 0) gx = 0;

    draw_50_grid(gx, top, cw, ch, false);

    int b1 = R - 3, b2 = R - 2;
    int bw = C / 2;
    draw_btn(0,  b1, bw,     1, (sel_mode == SEL_FIX) ? "[MODO: FIXA]" : "[MODO: VAR]",
             LAP_ATTR(LAP_BLACK, LAP_YELLOW | LAP_BRIGHT), ACT_SEL_MODE, 0);
    draw_btn(bw, b1, C - bw, 1, "[DESTAQUE]",
             LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_BLUE), ACT_CYCLE_HL, 0);

    draw_btn(0,  b2, bw,     1, "[LIMPAR]",       LAP_ATTR(LAP_WHITE, LAP_BLUE), ACT_CLEAR_GRID, 0);
    draw_btn(bw, b2, C - bw, 1, "[GERAR JOGOS >]", LAP_ATTR(LAP_BLACK, LAP_GREEN | LAP_BRIGHT), ACT_GENERATE, 0);
}

static void draw_tab_filtros(int C, int R)
{
    put_clipped(1, 2, "PREMIO:", LAP_ATTR(LAP_YELLOW | LAP_BRIGHT, LAP_BLACK));
    int gvals[4] = { 6, 5, 4, 3 };
    int gw = (C - 10) / 4;
    if (gw < 4) gw = 4;
    for (int i = 0; i < 4; i++) {
        char gl[16];
        snprintf(gl, sizeof gl, "%dPT", gvals[i]);
        bool act = (guarantee == gvals[i]);
        draw_btn(9 + i * gw, 2, gw - 1, 1, gl,
                 act ? LAP_ATTR(LAP_BLACK, LAP_GREEN | LAP_BRIGHT)
                     : LAP_ATTR(LAP_WHITE, LAP_BLUE),
                 ACT_GUARANTEE, gvals[i]);
    }

    const char *fn[FLT_COUNT] = { "PARES", "SOMA", "BAIXAS", "PRIMOS", "SEQ.MAX", "REP.ULT" };
    int y = 4;
    for (int i = 0; i < FLT_COUNT && y < R - 3; i++, y++) {
        draw_btn(1, y, 3, 1, flt[i].enabled ? "ON" : "OF",
                 flt[i].enabled ? LAP_ATTR(LAP_BLACK, LAP_GREEN | LAP_BRIGHT)
                                : LAP_ATTR(LAP_WHITE, LAP_RED),
                 ACT_FLT_TOGGLE, i);
        put_clipped(5, y, fn[i], LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_BLACK));
        char rng[24];
        if (i == FLT_SEQ) snprintf(rng, sizeof rng, "<=%d", flt[i].hi);
        else              snprintf(rng, sizeof rng, "%d..%d", flt[i].lo, flt[i].hi);
        put_clipped(14, y, rng, LAP_ATTR(LAP_CYAN | LAP_BRIGHT, LAP_BLACK));
        if (C >= 26) {
            draw_btn(C - 6, y, 2, 1, "-", LAP_ATTR(LAP_WHITE, LAP_BLUE), ACT_FLT_DEC, i);
            draw_btn(C - 3, y, 2, 1, "+", LAP_ATTR(LAP_WHITE, LAP_BLUE), ACT_FLT_INC, i);
        }
    }

    int bw = C / 2;
    draw_btn(0,  R - 3, bw,     1, "[PADRAO #3035]", LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_BLUE), ACT_FLT_PRESET, 0);
    draw_btn(bw, R - 3, C - bw, 1, "[GERAR JOGOS >]", LAP_ATTR(LAP_BLACK, LAP_GREEN | LAP_BRIGHT), ACT_GENERATE, 0);
    draw_btn(0,  R - 2, bw,     1, "[BACKTEST CSV]",  LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_MAGENTA), ACT_BACKTEST, 0);
    draw_btn(bw, R - 2, C - bw, 1, "[EXPORT .TXT]",   LAP_ATTR(LAP_BLACK, LAP_CYAN | LAP_BRIGHT), ACT_EXPORT_TXT, 0);
}

static void draw_tab_jogos(int C, int R)
{
    char sum[64];
    snprintf(sum, sizeof sum, "VOL:%d | GAR:%dPT | FILT:%d/%d",
             games_cnt, guarantee, gen_filt_ok, gen_total_cand);
    put_clipped(1, 2, sum, LAP_ATTR(LAP_GREEN | LAP_BRIGHT, LAP_BLACK));

    int top = 3, bot = R - 3;
    if (bt_done) {
        char b1[64], b2[64];
        snprintf(b1, sizeof b1, "BT(%d): MAX %dPT | >=3PT:%d vol", num_draws, bt_best, bt_games_3plus);
        snprintf(b2, sizeof b2, "6:%d 5:%d 4:%d 3:%d",
                 bt_hits[6], bt_hits[5], bt_hits[4], bt_hits[3]);
        put_clipped(1, top,     b1, LAP_ATTR(LAP_YELLOW | LAP_BRIGHT, LAP_BLACK));
        put_clipped(1, top + 1, b2, LAP_ATTR(LAP_CYAN | LAP_BRIGHT, LAP_BLACK));
        top += 2;
    }

    if (games_cnt == 0) {
        put_clipped(1, top + 1, gen_running ? "Gerando combinacoes..." : "Nenhum volante gerado.",
                    LAP_ATTR(LAP_WHITE, LAP_BLACK));
    } else {
        for (int idx = games_scroll, y = top; idx < games_cnt && y < bot; idx++, y++) {
            char line[64];
            int pos = snprintf(line, sizeof line, "J%03d:", idx + 1);
            for (int n = 1; n <= 50 && pos + 4 < (int)sizeof line; n++) {
                if (games[idx] & (1ULL << n)) {
                    pos += snprintf(line + pos, sizeof line - (size_t)pos, " %02d", n);
                }
            }
            put_clipped(1, y, line, (idx & 1) ? LAP_ATTR(LAP_WHITE, LAP_BLACK)
                                              : LAP_ATTR(LAP_CYAN | LAP_BRIGHT, LAP_BLACK));
        }
    }

    int w3 = C / 3;
    draw_btn(0,      R - 3, w3,         1, "[SOBE]",  LAP_ATTR(LAP_WHITE, LAP_BLUE), ACT_SCROLL_UP, 0);
    draw_btn(w3,     R - 3, w3,         1, "[DESCE]", LAP_ATTR(LAP_WHITE, LAP_BLUE), ACT_SCROLL_DN, 0);
    if (gen_running) {
        draw_btn(2 * w3, R - 3, C - 2 * w3, 1, "[PARAR]", LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_RED), ACT_STOP_GEN, 0);
    } else {
        draw_btn(2 * w3, R - 3, C - 2 * w3, 1, "[REGER]", LAP_ATTR(LAP_BLACK, LAP_GREEN | LAP_BRIGHT), ACT_GENERATE, 0);
    }
    int bw = C / 2;
    draw_btn(0,  R - 2, bw,     1, "[EXPORT .TXT]", LAP_ATTR(LAP_BLACK, LAP_CYAN | LAP_BRIGHT), ACT_EXPORT_TXT, 0);
    draw_btn(bw, R - 2, C - bw, 1, "[BACKTEST]",    LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_MAGENTA), ACT_BACKTEST, 0);
}

static void draw_tab_base(int C, int R)
{
    int picked = 0;
    for (int n = 1; n <= 50; n++) if (new_picks[n]) picked++;

    char h1[64], h2[64];
    snprintf(h1, sizeof h1, "CONC:%d DATA:%s", new_concurso, new_data);
    snprintf(h2, sizeof h2, "MARCADAS: %d / 6  (BASE:%d)", picked, num_draws);
    put_clipped(1, 2, h1, LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_BLACK));
    put_clipped(1, 3, h2, (picked == 6) ? LAP_ATTR(LAP_GREEN | LAP_BRIGHT, LAP_BLACK)
                                        : LAP_ATTR(LAP_YELLOW, LAP_BLACK));

    int top = 4;
    int avail_h = R - 3 - top;
    if (avail_h < 5) avail_h = 5;
    int ch = avail_h / 5;
    if (ch < 1) ch = 1;
    int cw = (C >= 41) ? 3 : 2;
    int grid_w = 10 * (cw + 1) - 1;
    int gx = (C - grid_w) / 2;
    if (gx < 0) gx = 0;
    draw_50_grid(gx, top, cw, ch, true);

    int w3 = C / 3;
    draw_btn(0,      R - 3, w3,         1, "[CONC]",   LAP_ATTR(LAP_BLACK, LAP_YELLOW | LAP_BRIGHT), ACT_EDIT_CONC, 0);
    draw_btn(w3,     R - 3, w3,         1, "[DATA]",   LAP_ATTR(LAP_BLACK, LAP_CYAN | LAP_BRIGHT),   ACT_EDIT_DATA, 0);
    draw_btn(2 * w3, R - 3, C - 2 * w3, 1, "[LIMPAR]", LAP_ATTR(LAP_WHITE, LAP_BLUE),                ACT_CLEAR_NEW, 0);

    int bw = C / 2;
    draw_btn(0,  R - 2, bw,     1, "[DESFAZ ULT]",   LAP_ATTR(LAP_WHITE | LAP_BRIGHT, LAP_RED), ACT_UNDO_LAST, 0);
    draw_btn(bw, R - 2, C - bw, 1, "[SALVAR NO SD]",
             (picked == 6) ? LAP_ATTR(LAP_BLACK, LAP_GREEN | LAP_BRIGHT) : LAP_ATTR(LAP_WHITE, LAP_BLUE),
             ACT_SAVE_DRAW, 0);
}

/* ---- Acoes ---- */
static void run_action(int act, int p)
{
    switch (act) {
    case ACT_EXIT:
        lap_exit();
        break;
    case ACT_TAB:
        if (p >= TAB_ESCOLHA && p <= TAB_BASE) { active_tab = p; games_scroll = 0; }
        break;
    case ACT_PICK_NUM:
        if (p >= 1 && p <= 50) {
            uint8_t cur = num_state[p];
            int nf, nv, nt;
            count_selected(&nf, &nv, &nt);
            if (sel_mode == SEL_FIX) {
                if (cur == SEL_FIX) num_state[p] = SEL_VAR;
                else if (nf >= MAX_FIXED) set_status("Max 5 dezenas fixas", true);
                else if (cur == SEL_NONE && nt >= MAX_POOL) set_status("Max 15 dezenas", true);
                else num_state[p] = SEL_FIX;
            } else {
                if (cur != SEL_NONE) num_state[p] = SEL_NONE;
                else if (nt >= MAX_POOL) set_status("Max 15 dezenas", true);
                else num_state[p] = SEL_VAR;
            }
        }
        break;
    case ACT_SEL_MODE:
        sel_mode = (sel_mode == SEL_VAR) ? SEL_FIX : SEL_VAR;
        break;
    case ACT_CYCLE_HL:
        hl_mode = (hl_mode + 1) % 4;
        break;
    case ACT_CLEAR_GRID:
        memset(num_state, 0, sizeof num_state);
        set_status("Grade limpa", false);
        break;
    case ACT_GENERATE:
        start_generator();
        break;
    case ACT_STOP_GEN:
        gen_stop_req = true;
        gen_running = false;
        set_status("Geracao interrompida", true);
        break;
    case ACT_GUARANTEE:
        if (p >= 3 && p <= 6) {
            guarantee = p;
            char m[48];
            snprintf(m, sizeof m, "Garantia: %d pontos", guarantee);
            set_status(m, false);
        }
        break;
    case ACT_FLT_TOGGLE:
        if (p >= 0 && p < FLT_COUNT) flt[p].enabled = !flt[p].enabled;
        break;
    case ACT_FLT_DEC:
        if (p >= 0 && p < FLT_COUNT) {
            int step = (p == FLT_SOMA) ? 5 : 1;
            flt[p].hi = clamp_int(flt[p].hi - step, flt[p].lo, 280);
        }
        break;
    case ACT_FLT_INC:
        if (p >= 0 && p < FLT_COUNT) {
            int step = (p == FLT_SOMA) ? 5 : 1;
            flt[p].hi = clamp_int(flt[p].hi + step, flt[p].lo, 285);
        }
        break;
    case ACT_FLT_PRESET:
        preset_filters_3035();
        set_status("Filtros padrao #3035 aplicados", false);
        break;
    case ACT_SCROLL_UP:
        games_scroll = clamp_int(games_scroll - 6, 0, games_cnt > 0 ? games_cnt - 1 : 0);
        break;
    case ACT_SCROLL_DN:
        games_scroll = clamp_int(games_scroll + 6, 0, games_cnt > 0 ? games_cnt - 1 : 0);
        break;
    case ACT_EXPORT_TXT:
        start_export_txt();
        break;
    case ACT_BACKTEST:
        run_backtest();
        break;
    case ACT_NEW_PICK:
        if (p >= 1 && p <= 50) {
            if (new_picks[p]) new_picks[p] = false;
            else {
                int c = 0;
                for (int n = 1; n <= 50; n++) if (new_picks[n]) c++;
                if (c >= 6) set_status("Ja ha 6 dezenas marcadas", true);
                else new_picks[p] = true;
            }
        }
        break;
    case ACT_EDIT_CONC: {
        char buf[16];
        snprintf(buf, sizeof buf, "%d", new_concurso);
        dlg_h = lap_text_input("Numero do Concurso:", buf, 8, 0);
        if (dlg_h >= 0) dlg_kind = DLG_CONC;
        break;
    }
    case ACT_EDIT_DATA:
        dlg_h = lap_text_input("Data (DD/MM/AAAA):", new_data, 12, 0);
        if (dlg_h >= 0) dlg_kind = DLG_DATA;
        break;
    case ACT_CLEAR_NEW:
        memset(new_picks, 0, sizeof new_picks);
        break;
    case ACT_SAVE_DRAW:
        save_manual_draw();
        break;
    case ACT_UNDO_LAST:
        if (num_draws > 0 && draws) {
            char q[64];
            snprintf(q, sizeof q, "Remover concurso #%d da base?", draws[num_draws - 1].concurso);
            dlg_h = lap_confirm(q);
            if (dlg_h >= 0) dlg_kind = DLG_UNDO;
        }
        break;
    case ACT_RELOAD_CSV:
        start_load_csv();
        break;
    default:
        break;
    }
}

/* ---- Callbacks LakeShark ---- */
static void enter(void)
{
    lap_hold_rotation(false);
    lap_keep_awake(true);
    draws = (draw_t *)malloc((size_t)MAX_DRAWS * sizeof(draw_t));
    num_draws = 0;
    sd_loaded = false;
    memset(num_state, 0, sizeof num_state);
    memset(new_picks, 0, sizeof new_picks);
    memset(games, 0, sizeof games);

    /* Selecao inicial sugerida: 10 dezenas para teste rapido */
    int init10[10] = { 1, 5, 11, 12, 25, 30, 34, 36, 39, 44 };
    for (int i = 0; i < 10; i++) num_state[init10[i]] = SEL_VAR;
    num_state[39] = SEL_FIX;
    num_state[11] = SEL_FIX;

    guarantee = 4;
    sel_mode = SEL_VAR;
    hl_mode = HL_LAST;
    active_tab = TAB_ESCOLHA;
    gen_running = false;
    games_cnt = 0;
    games_scroll = 0;
    bt_done = false;
    sd_op = SDOP_NONE;
    sd_job = -1;
    sd_buf = NULL;
    sd_buf_len = 0;
    sd_buf_off = 0;
    sd_chunk_len = 0;
    dlg_h = -1;
    dlg_kind = DLG_NONE;

    preset_filters_3035();
    if (draws) start_load_csv();
    else set_status("Sem RAM p/ base CSV", true);
}

static void leave(void)
{
    gen_running = false;
    if (dlg_h >= 0) {
        lap_dialog_cancel(dlg_h);
        dlg_h = -1;
    }
    sd_cleanup();
    free(draws);
    draws = NULL;
    num_draws = 0;
    lap_hold_rotation(false);
    lap_keep_awake(false);
}

static void draw(void)
{
    step_dialog();
    step_sd();
    if (gen_running) step_generator();

    if (dlg_h < 0 && active_tab == TAB_JOGOS) {
        int sw = lap_swipe();
        if (sw == LAP_SWIPE_UP)        run_action(ACT_SCROLL_DN, 0);
        else if (sw == LAP_SWIPE_DOWN) run_action(ACT_SCROLL_UP, 0);
    }

    int C = lap_cols(), R = lap_rows();
    lap_clear(LAP_ATTR(LAP_WHITE, LAP_BLACK));
    hits_cnt = 0;

    draw_header(C);
    switch (active_tab) {
    case TAB_ESCOLHA: draw_tab_escolha(C, R); break;
    case TAB_FILTROS: draw_tab_filtros(C, R); break;
    case TAB_JOGOS:   draw_tab_jogos(C, R);   break;
    case TAB_BASE:    draw_tab_base(C, R);    break;
    default:          draw_tab_escolha(C, R); break;
    }
    draw_footer(C, R);
}

static bool touch(int col, int row)
{
    if (dlg_h >= 0) return true;
    for (int i = 0; i < hits_cnt; i++) {
        if (col >= hits[i].x0 && col <= hits[i].x1 && row >= hits[i].y0 && row <= hits[i].y1) {
            lap_sound(LAP_SOUND_KEY);
            run_action(hits[i].act, hits[i].param);
            return true;
        }
    }
    return true;
}

static bool key(lap_key_t k, char ch)
{
    (void)ch;
    if (dlg_h >= 0) return true;
    if (k == LAP_KEY_BACK) {
        if (active_tab != TAB_ESCOLHA) { active_tab = TAB_ESCOLHA; return true; }
        return false;
    }
    if (k == LAP_KEY_LEFT)  { active_tab = (active_tab + 3) % 4; return true; }
    if (k == LAP_KEY_RIGHT) { active_tab = (active_tab + 1) % 4; return true; }
    if (k == LAP_KEY_UP)    { run_action(ACT_SCROLL_UP, 0); return true; }
    if (k == LAP_KEY_DOWN)  { run_action(ACT_SCROLL_DN, 0); return true; }
    if (k == LAP_KEY_ENTER) {
        if (active_tab == TAB_ESCOLHA || active_tab == TAB_FILTROS) start_generator();
        else if (active_tab == TAB_BASE) save_manual_draw();
        return true;
    }
    return true;
}

LAP_GROUP(LAP_GROUP_SYSTEM);

LAP_APP(
    .id      = "duplasena",
    .name    = "DUPLA SENA",
    .sub     = "desdobramentos e base csv",
    .version = "1.1",
    .author  = "LakeShark",
    .icon    = LAP_ICON_STAR,
    .color   = LAP_RED | LAP_BRIGHT,
    .flags   = 0,
    .enter   = enter,
    .leave   = leave,
    .draw    = draw,
    .key     = key,
    .touch   = touch
);
