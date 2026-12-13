/* ============================================================================
​PREVISAO 1X2 (previsao_1x2.c) - v1.3.2
​App LakeShark para LILYGO T-Display P4 (ESP32-P4 RISC-V)
​Recursos inclusos:
​Rotacao livre (Retrato e Paisagem) sem travar orientacao
​Botao SAIR sempre fixo no canto superior direito
​Aba PARTIDA dividida em 3 paginas espacosas (sem teclado fixo):
​1. GOLS    -> Confronto, Posicoes, Contexto e 4 Medias de Gols
​2. xG/MOM  -> xG/jogo, Chutes no Alvo (opc), Momento e Elenco
​3. H2H/ODD -> Confronto Direto (3 anos), 1o Gol e Odds 1/X/2 (opc)
​Teclado grande em tela cheia sob demanda (DEL, APAGAR, CANCEL, OK)
​Motor Poisson calibrado v1.3 (regressao 22%, xG/Chutes, teto +-12%,
​elenco TITULAR/CANSADO/MISTO, H2H, Odds 50/50 com alerta ! MERCADO)
​Aba ZEBRA interativa (radar automatico + 4 sinais com freio -3% fav)
​Aba HIST. com persistencia interna + exportacao CSV em /sdcard/
​100% autocontido: ASCII puro, sem %f em snprintf, sem double e sem libm
​============================================================================ */
​#include "lakeshark_app.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
​#define APP_ID          "previsao_1x2"
#define APP_VERSION     "1.3.2"
​#define MATCH_MAGIC     0x50315833u  /* "P1X3" /
#define HIST_MAGIC      0x48315833u  / "H1X3" */
#define MAX_NAME_LEN    14
#define MAX_HIST        12
#define MAX_BTNS        96
#define MAX_ZEBRA_PTS   8
#define CSV_BUF_SIZE    2048
#define CSV_PATH        "/sdcard/previsao_1x2.csv"
​/* Paleta padrao LakeShark (fundo preto + alto contraste) */
#define C_BG            LAP_BLACK
#define C_FRAME         LAP_CYAN
#define C_WHITE         (LAP_WHITE | LAP_BRIGHT)
#define C_MUTED         LAP_WHITE
#define C_CYAN          (LAP_CYAN | LAP_BRIGHT)
#define C_GREEN         (LAP_GREEN | LAP_BRIGHT)
#define C_YELLOW        (LAP_YELLOW | LAP_BRIGHT)
#define C_RED           (LAP_RED | LAP_BRIGHT)
​/* ============================================================================
​ENUMS E ESTRUTURAS DE DADOS
​============================================================================ */
​enum {
TAB_PARTIDA = 0,
TAB_PREVISAO,
TAB_ZEBRA,
TAB_HIST
};
​enum {
CTX_NORMAL = 0,
CTX_NEUTRO,
CTX_CLASSICO,
CTX_MATAMATA
};
​enum {
SQ_TITULAR = 0,
SQ_CANSADO,
SQ_MISTO
};
​enum {
FG_CASA = 0,
FG_EQUIL,
FG_FORA
};
​enum {
FLD_NONE = 0,
FLD_HOME_NAME,
FLD_AWAY_NAME,
FLD_HOME_POS,
FLD_AWAY_POS,
FLD_HOME_GF,
FLD_HOME_GA,
FLD_AWAY_GF,
FLD_AWAY_GA,
FLD_HOME_XG,
FLD_AWAY_XG,
FLD_HOME_SOT,
FLD_AWAY_SOT,
FLD_ODD1,
FLD_ODDX,
FLD_ODD2
};
​enum {
KB_MODE_TEXT = 0,
KB_MODE_INT,
KB_MODE_DEC
};
​enum {
BTN_NONE = 0,
BTN_EXIT,
BTN_TAB_SET,
​BTN_EDIT_FIELD,
BTN_STEP_DEC,
BTN_STEP_INC,
BTN_CTX_SET,
BTN_MOM_H_SET,
BTN_MOM_A_SET,
BTN_SQ_H_SET,
BTN_SQ_A_SET,
BTN_FG_SET,
BTN_H2H_H_DEC, BTN_H2H_H_INC,
BTN_H2H_D_DEC, BTN_H2H_D_INC,
BTN_H2H_A_DEC, BTN_H2H_A_INC,
​BTN_INP_LIMPAR,
BTN_INP_SET_PAGE,
BTN_INP_PREV_PAGE,
BTN_INP_NEXT_PAGE,
BTN_INP_CALC,
BTN_ODDS_CLR,
​BTN_RES_EDITAR,
BTN_RES_ZEBRA,
BTN_RES_SALVAR,
​BTN_ZEB_TOGGLE,
BTN_ZEB_CLEAR,
BTN_ZEB_BACK,
​BTN_HIST_UP,
BTN_HIST_DOWN,
BTN_HIST_CSV,
BTN_HIST_CLEAR,
​BTN_KB_CHAR,
BTN_KB_DEL,
BTN_KB_CLEAR,
BTN_KB_CANCEL,
BTN_KB_OK
};
​static const char *const K_TAB_LBL[4]   = { "PARTIDA", "PREVISAO", "ZEBRA", "HIST." };
static const char *const K_CTX_LBL[4]   = { "NORMAL", "NEUTRO", "CLASS.", "MATA" };
static const char *const K_SQUAD_LBL[3] = { "TITUL", "CANS.", "MISTO" };
static const char *const K_FG_LBL[3]    = { "CASA", "EQUIL", "FORA" };
static const char *const K_ZEBRA_LBL[4] = {
"FAV. BATEU SO FRACOS",
"AZARAO PEGOU TOPO",
"AZARAO EM REACAO",
"CONTRA-ATAQUE / TABU"
};
​/* Dados da partida (salvos via lap_settings_set) /
typedef struct {
uint32_t magic;
char home_name[MAX_NAME_LEN + 1];
char away_name[MAX_NAME_LEN + 1];
int16_t home_pos;
int16_t away_pos;
uint8_t context;
int16_t home_gf_x100;
int16_t home_ga_x100;
int16_t away_gf_x100;
int16_t away_ga_x100;
int16_t home_xg_x100;   / 0 = nao informado /
int16_t away_xg_x100;   / 0 = nao informado /
int16_t home_sot_x10;   / chutes no alvo/jogo * 10 (0 = nao informado) /
int16_t away_sot_x10;
int8_t  home_mom;       / -2 .. +2 /
int8_t  away_mom;       / -2 .. +2 /
uint8_t home_squad;
uint8_t away_squad;
uint8_t h2h_h;
uint8_t h2h_d;
uint8_t h2h_a;
uint8_t first_goal;
int16_t odd1_x100;      / <= 100 = desligado /
int16_t oddx_x100;
int16_t odd2_x100;
uint8_t zebra_flags;    / bitmask dos 4 botoes da aba ZEBRA */
uint8_t pad[3];
} match_data_t;
​typedef struct {
uint8_t h;
uint8_t a;
uint8_t pct;
} top_score_t;
​typedef struct {
int pct1;
int pctx;
int pct2;
int xg_h_x100;
int xg_a_x100;
int over25_pct;
int btts_pct;
top_score_t top3[3];
​bool used_xg;
bool used_sot;
bool used_odds;
bool mkt_div;
​bool dog_away;          /* true = visitante eh o azarao */
int  dog_win_pct;
int  dog_dc_pct;
int  zebra_score;
int  brake_pp;
int  zebra_npts;
char zebra_pts[MAX_ZEBRA_PTS][38];
​uint8_t lot_type;       /* 0 = SECO, 1 = DUPLO, 2 = TRIPLO */
char lot_lbl[24];
} pred_result_t;
​typedef struct {
char match_lbl[26];
uint8_t p1, px, p2;
uint8_t sh, sa;
char tip[16];
char tag[12];
} hist_entry_t;
​typedef struct {
uint32_t magic;
uint16_t count;
uint16_t pad;
hist_entry_t items[MAX_HIST];
} hist_store_t;
​typedef struct {
int16_t x, y, w, h;
uint8_t id;
int16_t arg;
} btn_rect_t;
​typedef struct {
bool open;
uint8_t field;
uint8_t mode;
char title[24];
char buf[20];
int len;
int max_len;
} kb_state_t;
​typedef struct {
int C, R;
uint8_t tab;
uint8_t inp_page;       /* 0 = 1.GOLS, 1 = 2.xG/MOM, 2 = 3.H2H/ODD */
match_data_t m;
pred_result_t pred;
bool pred_dirty;
hist_store_t hist;
int hist_top;
kb_state_t kb;
​btn_rect_t btns[MAX_BTNS];
int nbtns;
​uint32_t last_tap_ms;
char toast[44];
uint32_t toast_until;
​char csv_buf[CSV_BUF_SIZE];
} app_state_t;
​static app_state_t S;
​/* ============================================================================
​UTILITARIOS (ASCII PURO, SEM %f, SEM DOUBLE E SEM LIBM)
​============================================================================ */
​static int clamp_int(int v, int lo, int hi)
{
if (v < lo) return lo;
if (v > hi) return hi;
return v;
}
​static float clamp_f(float v, float lo, float hi)
{
if (v < lo) return lo;
if (v > hi) return hi;
return v;
}
​static float abs_f(float v)
{
return (v < 0.0f) ? -v : v;
}
​static int parse_int(const char *s)
{
int val = 0;
if (!s) return 0;
for (const char *p = s; *p; p++) {
if (*p >= '0' && *p <= '9') {
if (val < 100000) val = val * 10 + (*p - '0');
}
}
return val;
}
​/* Exponencial propria em float (evita dependencia de libm no ESP32-P4)
​Usa reducao por potencias de e e serie de Taylor de ordem 7. */
static float fast_expf(float x)
{
if (x < -18.0f) return 0.0f;
if (x >  18.0f) return 65659969.0f;
​bool neg = false;
if (x < 0.0f) {
neg = true;
x = -x;
}
​int k = (int)x;
float r = x - (float)k;
​float term = 1.0f;
float sum  = 1.0f;
for (int i = 1; i <= 7; i++) {
term = term * r / (float)i;
sum += term;
}
​float ek = 1.0f;
for (int i = 0; i < k; i++) {
ek *= 2.71828183f;
}
​float res = sum * ek;
return neg ? (1.0f / res) : res;
}
​static void fmt_x100(char *out, size_t cap, int v)
{
if (v < 0) v = 0;
snprintf(out, cap, "%d.%02d", v / 100, v % 100);
}
​static void fmt_x10(char *out, size_t cap, int v)
{
if (v < 0) v = 0;
snprintf(out, cap, "%d.%d", v / 10, v % 10);
}
​/* Converte string decimal (ex: "2.67" ou "1,5") para inteiro escalado */
static int parse_scaled(const char *s, int scale)
{
int whole = 0;
int frac  = 0;
int fmul  = scale;
bool in_frac = false;
​if (!s) return 0;
for (const char *p = s; *p; p++) {
if (*p == '.' || *p == ',') {
if (!in_frac) in_frac = true;
continue;
}
if (*p >= '0' && *p <= '9') {
int d = *p - '0';
if (!in_frac) {
if (whole < 999) whole = whole * 10 + d;
} else if (fmul > 1) {
fmul /= 10;
frac += d * fmul;
}
}
}
return whole * scale + frac;
}
​static bool is_landscape(void)
{
int cw = 1, ch = 1;
lap_cell_px(&cw, &ch);
return (lap_cols() * cw > lap_rows() * ch);
}
​static void show_toast(const char *msg)
{
snprintf(S.toast, sizeof(S.toast), "%s", msg ? msg : "");
S.toast_until = lap_millis() + 1800u;
}
​/* Saida padrao LakeShark: se o seu SDK usar lap_request_exit(), troque aqui */
static void request_exit_app(void)
{
lap_exit();
}
​/* ============================================================================
​PERSISTENCIA (CONFIGURACAO, HISTORICO E EXPORTACAO CSV NO SD)
​============================================================================ */
​static void set_default_match(bool clear_all)
{
memset(&S.m, 0, sizeof(S.m));
S.m.magic = MATCH_MAGIC;
if (clear_all) {
snprintf(S.m.home_name, sizeof(S.m.home_name), "CASA");
snprintf(S.m.away_name, sizeof(S.m.away_name), "FORA");
S.m.home_pos     = 0;
S.m.away_pos     = 0;
S.m.context      = CTX_NORMAL;
S.m.home_gf_x100 = 140;
S.m.home_ga_x100 = 100;
S.m.away_gf_x100 = 100;
S.m.away_ga_x100 = 140;
S.m.home_xg_x100 = 0;
S.m.away_xg_x100 = 0;
S.m.home_sot_x10 = 0;
S.m.away_sot_x10 = 0;
S.m.home_mom     = 0;
S.m.away_mom     = 0;
S.m.home_squad   = SQ_TITULAR;
S.m.away_squad   = SQ_TITULAR;
S.m.h2h_h        = 0;
S.m.h2h_d        = 0;
S.m.h2h_a        = 0;
S.m.first_goal   = FG_EQUIL;
S.m.odd1_x100    = 0;
S.m.oddx_x100    = 0;
S.m.odd2_x100    = 0;
S.m.zebra_flags  = 0;
} else {
/* Exemplo inicial real: Genk x OH Leuven */
snprintf(S.m.home_name, sizeof(S.m.home_name), "GENK");
snprintf(S.m.away_name, sizeof(S.m.away_name), "OH LEUVEN");
S.m.home_pos     = 7;
S.m.away_pos     = 14;
S.m.context      = CTX_NORMAL;
S.m.home_gf_x100 = 267;
S.m.home_ga_x100 = 67;
S.m.away_gf_x100 = 67;
S.m.away_ga_x100 = 167;
S.m.home_xg_x100 = 175;
S.m.away_xg_x100 = 105;
S.m.home_sot_x10 = 48;
S.m.away_sot_x10 = 39;
S.m.home_mom     = 2;
S.m.away_mom     = -1;
S.m.home_squad   = SQ_TITULAR;
S.m.away_squad   = SQ_TITULAR;
S.m.h2h_h        = 4;
S.m.h2h_d        = 1;
S.m.h2h_a        = 2;
S.m.first_goal   = FG_CASA;
S.m.odd1_x100    = 157;
S.m.oddx_x100    = 450;
S.m.odd2_x100    = 500;
S.m.zebra_flags  = 0;
}
S.pred_dirty = true;
}
​static void save_prefs(void)
{
S.m.magic = MATCH_MAGIC;
lap_settings_set("match", &S.m, sizeof(S.m));
}
​static void save_hist_store(void)
{
S.hist.magic = HIST_MAGIC;
lap_settings_set("hist", &S.hist, sizeof(S.hist));
}
​static void load_prefs(void)
{
match_data_t tmp;
if (lap_settings_get("match", &tmp, sizeof(tmp)) == (int)sizeof(tmp) &&
tmp.magic == MATCH_MAGIC) {
S.m = tmp;
S.m.home_name[MAX_NAME_LEN] = '\0';
S.m.away_name[MAX_NAME_LEN] = '\0';
if (S.m.context > CTX_MATAMATA) S.m.context = CTX_NORMAL;
if (S.m.home_squad > SQ_MISTO)  S.m.home_squad = SQ_TITULAR;
if (S.m.away_squad > SQ_MISTO)  S.m.away_squad = SQ_TITULAR;
if (S.m.first_goal > FG_FORA)   S.m.first_goal = FG_EQUIL;
S.m.home_mom = (int8_t)clamp_int(S.m.home_mom, -2, 2);
S.m.away_mom = (int8_t)clamp_int(S.m.away_mom, -2, 2);
} else {
set_default_match(false);
}
​hist_store_t htmp;
if (lap_settings_get("hist", &htmp, sizeof(htmp)) == (int)sizeof(htmp) &&
htmp.magic == HIST_MAGIC && htmp.count <= MAX_HIST) {
S.hist = htmp;
} else {
memset(&S.hist, 0, sizeof(S.hist));
S.hist.magic = HIST_MAGIC;
}
S.pred_dirty = true;
}
​static bool export_all_hist_csv(void)
{
int pos = snprintf(S.csv_buf, sizeof(S.csv_buf),
"Partida;P1;PX;P2;Placar;Palpite;Modo\n");
if (pos < 0) pos = 0;
​for (int i = 0; i < (int)S.hist.count && pos < (int)sizeof(S.csv_buf) - 1; i++) {
const hist_entry_t *e = &S.hist.items[i];
int n = snprintf(S.csv_buf + pos, sizeof(S.csv_buf) - (size_t)pos,
"%s;%u;%u;%u;%ux%u;%s;%s\n",
e->match_lbl, (unsigned)e->p1, (unsigned)e->px, (unsigned)e->p2,
(unsigned)e->sh, (unsigned)e->sa, e->tip, e->tag);
if (n <= 0) break;
if (pos + n >= (int)sizeof(S.csv_buf)) {
pos = (int)sizeof(S.csv_buf) - 1;
break;
}
pos += n;
}
​return (lap_sd_write(CSV_PATH, 0u, S.csv_buf, (uint32_t)pos) >= 0);
}
​/* ============================================================================
​MOTOR ESTATISTICO v1.3 (POISSON + REGRESSAO + xG/CHUTES + ODDS + ZEBRA)
​============================================================================ */
​static void add_zebra_pt(pred_result_t *r, const char *txt)
{
if (r->zebra_npts >= MAX_ZEBRA_PTS) return;
snprintf(r->zebra_pts[r->zebra_npts], sizeof(r->zebra_pts[0]), "%s", txt);
r->zebra_npts++;
}
​static void compute_prediction(void)
{
const match_data_t *m = &S.m;
pred_result_t *r = &S.pred;
memset(r, 0, sizeof(*r));
​/* 1. Medias base com regressao de 22% a media da liga (1.45 casa / 1.05 fora) */
float h_gf = (float)m->home_gf_x100 * 0.01f;
float h_ga = (float)m->home_ga_x100 * 0.01f;
float a_gf = (float)m->away_gf_x100 * 0.01f;
float a_ga = (float)m->away_ga_x100 * 0.01f;
​float r_hgf = 0.78f * h_gf + 0.22f * 1.45f;
float r_hga = 0.78f * h_ga + 0.22f * 1.05f;
float r_agf = 0.78f * a_gf + 0.22f * 1.05f;
float r_aga = 0.78f * a_ga + 0.22f * 1.45f;
​float lam_h = (r_hgf + r_aga) * 0.5f;
float lam_a = (r_agf + r_hga) * 0.5f;
​/* 2. Mistura opcional de xG/jogo e Chutes no Alvo */
float h_xg  = (float)m->home_xg_x100 * 0.01f;
float a_xg  = (float)m->away_xg_x100 * 0.01f;
float h_sot = (float)m->home_sot_x10 * 0.1f;
float a_sot = (float)m->away_sot_x10 * 0.1f;
​r->used_xg  = (m->home_xg_x100 >= 10 && m->away_xg_x100 >= 10);
r->used_sot = (m->home_sot_x10 >= 2  && m->away_sot_x10 >= 2);
​if (r->used_xg) {
lam_h = 0.60f * lam_h + 0.40f * h_xg;
lam_a = 0.60f * lam_a + 0.40f * a_xg;
}
if (r->used_sot) {
float sot_gh = clamp_f(h_sot * 0.30f, 0.35f, 3.20f);
float sot_ga = clamp_f(a_sot * 0.30f, 0.35f, 3.20f);
float w_sot  = r->used_xg ? 0.15f : 0.30f;
lam_h = (1.0f - w_sot) * lam_h + w_sot * sot_gh;
lam_a = (1.0f - w_sot) * lam_a + w_sot * sot_ga;
}
​/* 3. Bonus combinados sob teto rigido anti-empilhamento (+-12%) */
float bh = 0.0f;
float ba = 0.0f;
​if (m->context == CTX_NEUTRO)        { bh -= 0.07f; ba += 0.07f; }
else if (m->context == CTX_CLASSICO) { bh -= 0.03f; ba += 0.03f; }
​bh += 0.04f * (float)m->home_mom - 0.02f * (float)m->away_mom;
ba += 0.04f * (float)m->away_mom - 0.02f * (float)m->home_mom;
​if (m->home_pos > 0 && m->away_pos > 0) {
int diff = clamp_int((int)m->away_pos - (int)m->home_pos, -16, 16);
bh += (float)diff * 0.0035f;
ba -= (float)diff * 0.0035f;
}
​if (m->first_goal == FG_CASA)      { bh += 0.03f; ba -= 0.02f; }
else if (m->first_goal == FG_FORA) { bh -= 0.02f; ba += 0.03f; }
​bh = clamp_f(bh, -0.12f, 0.12f);
ba = clamp_f(ba, -0.12f, 0.12f);
​lam_h *= (1.0f + bh);
lam_a *= (1.0f + ba);
​/* 4. Fator de Elenco / Foco e Mata-Mata aplicados por fora */
static const float k_att[3] = { 1.00f, 0.90f, 0.78f };
static const float k_def[3] = { 1.00f, 1.08f, 1.18f };
lam_h *= k_att[m->home_squad] * k_def[m->away_squad];
lam_a *= k_att[m->away_squad] * k_def[m->home_squad];
​if (m->context == CTX_MATAMATA) {
lam_h *= 0.92f;
lam_a *= 0.92f;
}
​lam_h = clamp_f(lam_h, 0.18f, 4.20f);
lam_a = clamp_f(lam_a, 0.18f, 4.20f);
​r->xg_h_x100 = (int)(lam_h * 100.0f + 0.5f);
r->xg_a_x100 = (int)(lam_a * 100.0f + 0.5f);
​/* 5. Distribuicao de Poisson (placares 0..7 x 0..7) */
float ph[8], pa[8];
float eh = fast_expf(-lam_h);
float ea = fast_expf(-lam_a);
float pow_h = 1.0f, pow_a = 1.0f, fac = 1.0f;
for (int k = 0; k < 8; k++) {
if (k > 0) {
pow_h *= lam_h;
pow_a *= lam_a;
fac   *= (float)k;
}
ph[k] = eh * pow_h / fac;
pa[k] = ea * pow_a / fac;
}
​float p1 = 0.0f, px = 0.0f, p2 = 0.0f;
float over25 = 0.0f, btts = 0.0f;
float best_p[3] = { -1.0f, -1.0f, -1.0f };
​for (int i = 0; i < 8; i++) {
for (int j = 0; j < 8; j++) {
float p = ph[i] * pa[j];
if (i > j) p1 += p;
else if (i == j) px += p;
else p2 += p;
​if (i + j >= 3) over25 += p;
if (i >= 1 && j >= 1) btts += p;
​/* Insercao ordenada no Top 3 placares */
for (int t = 0; t < 3; t++) {
if (p > best_p[t]) {
for (int s = 2; s > t; s--) {
best_p[s]   = best_p[s - 1];
r->top3[s]  = r->top3[s - 1];
}
best_p[t]      = p;
r->top3[t].h   = (uint8_t)i;
r->top3[t].a   = (uint8_t)j;
r->top3[t].pct = (uint8_t)clamp_int((int)(p * 100.0f + 0.5f), 0, 99);
break;
}
}
}
}
​float sp = p1 + px + p2;
if (sp > 0.0001f) {
p1 /= sp; px /= sp; p2 /= sp;
} else {
p1 = 0.34f; px = 0.32f; p2 = 0.34f;
}
​/* 6. Retrospecto H2H (peso 12% quando soma >= 3 jogos) */
int htot = (int)m->h2h_h + (int)m->h2h_d + (int)m->h2h_a;
if (htot >= 3) {
float den = (float)htot + 1.5f;
float h1  = ((float)m->h2h_h + 0.5f) / den;
float hx  = ((float)m->h2h_d + 0.5f) / den;
float h2  = ((float)m->h2h_a + 0.5f) / den;
p1 = 0.88f * p1 + 0.12f * h1;
px = 0.88f * px + 0.12f * hx;
p2 = 0.88f * p2 + 0.12f * h2;
}
​/* 7. Combinacao opcional com Odds de Mercado (50% Estat + 50% Mercado) */
float stat_p1 = p1, stat_p2 = p2;
float mkt_p1 = 0.0f, mkt_px = 0.0f, mkt_p2 = 0.0f;
​if (m->odd1_x100 > 100 && m->oddx_x100 > 100 && m->odd2_x100 > 100) {
float inv1 = 100.0f / (float)m->odd1_x100;
float invx = 100.0f / (float)m->oddx_x100;
float inv2 = 100.0f / (float)m->odd2_x100;
float ov   = inv1 + invx + inv2;
if (ov > 0.001f) {
mkt_p1 = inv1 / ov;
mkt_px = invx / ov;
mkt_p2 = inv2 / ov;
r->used_odds = true;
if (abs_f(stat_p1 - mkt_p1) >= 0.12f || abs_f(stat_p2 - mkt_p2) >= 0.12f) {
r->mkt_div = true;
}
p1 = 0.50f * p1 + 0.50f * mkt_p1;
px = 0.50f * px + 0.50f * mkt_px;
p2 = 0.50f * p2 + 0.50f * mkt_p2;
}
}
​/* 8. Aba ZEBRA interativa: aplica freio de -3% por sinal no favorito */
r->dog_away = (p1 >= p2);
​int zflags = 0;
for (int i = 0; i < 4; i++) {
if (m->zebra_flags & (1u << i)) zflags++;
}
if (zflags > 0) {
float br = 0.03f * (float)zflags;
if (r->dog_away) {
if (p1 - br < 0.15f) br = clamp_f(p1 - 0.15f, 0.0f, br);
p1 -= br;
px += br * 0.5f;
p2 += br * 0.5f;
} else {
if (p2 - br < 0.15f) br = clamp_f(p2 - 0.15f, 0.0f, br);
p2 -= br;
px += br * 0.5f;
p1 += br * 0.5f;
}
r->brake_pp = (int)(br * 100.0f + 0.5f);
}
​r->pct1 = clamp_int((int)(p1 * 100.0f + 0.5f), 0, 100);
r->pctx = clamp_int((int)(px * 100.0f + 0.5f), 0, 100);
r->pct2 = 100 - r->pct1 - r->pctx;
if (r->pct2 < 0) {
r->pct2 = 0;
r->pctx = clamp_int(100 - r->pct1, 0, 100);
}
​r->over25_pct = clamp_int((int)(over25 * 100.0f + 0.5f), 0, 100);
r->btts_pct   = clamp_int((int)(btts   * 100.0f + 0.5f), 0, 100);
​r->dog_win_pct = r->dog_away ? r->pct2 : r->pct1;
r->dog_dc_pct  = clamp_int(r->pctx + r->dog_win_pct, 0, 100);
​/* 9. Radar automatico de argumentos a favor do azarao */
int zscore = zflags;
uint8_t fav_sq = r->dog_away ? m->home_squad : m->away_squad;
float fav_gf   = r->dog_away ? h_gf : a_gf;
float fav_ga   = r->dog_away ? h_ga : a_ga;
float fav_xg   = r->dog_away ? h_xg : a_xg;
float fav_sot  = r->dog_away ? h_sot : a_sot;
float dog_gf   = r->dog_away ? a_gf : h_gf;
float dog_xg   = r->dog_away ? a_xg : h_xg;
float dog_lam  = r->dog_away ? lam_a : lam_h;
int   fav_mom  = r->dog_away ? (int)m->home_mom : (int)m->away_mom;
int   dog_mom  = r->dog_away ? (int)m->away_mom : (int)m->home_mom;
​if (fav_sq == SQ_MISTO) {
zscore += 2;
add_zebra_pt(r, "Fav. com time MISTO/poupando");
} else if (fav_sq == SQ_CANSADO) {
zscore += 2;
add_zebra_pt(r, "Fav. desgastado/desfalcado");
}
​if (r->used_xg && (fav_gf - fav_xg) >= 0.45f) {
zscore += 2;
add_zebra_pt(r, "Fav. marca bem acima do xG");
} else if (r->used_sot && (fav_gf - fav_sot * 0.30f) >= 0.50f) {
zscore += 2;
add_zebra_pt(r, "Fav. converte acima dos chutes");
}
​if (r->used_xg && (dog_xg - dog_gf) >= 0.30f) {
zscore += 1;
add_zebra_pt(r, "Azarao cria mais xG que gols");
}
​if (r->used_odds) {
float md = r->dog_away ? mkt_p2 : mkt_p1;
float sd = r->dog_away ? stat_p2 : stat_p1;
if (md >= sd + 0.04f) {
zscore += 2;
add_zebra_pt(r, "Odds veem mais chance de zebra");
}
}
​if (fav_ga >= 1.00f || dog_lam >= 0.85f) {
zscore += 1;
add_zebra_pt(r, "Defesa do fav. cede chances");
}
​if (htot >= 3) {
int dnp = (r->dog_away ? (int)m->h2h_a : (int)m->h2h_h) + (int)m->h2h_d;
if (dnp * 100 >= htot * 35) {
char hb[38];
snprintf(hb, sizeof(hb), "H2H: pontuou em %d de %d jogos", dnp, htot);
zscore += 1;
add_zebra_pt(r, hb);
}
}
​if (dog_mom >= 0 || fav_mom <= 0) {
zscore += 1;
add_zebra_pt(r, "Momento nao garante jogo facil");
}
​if (m->context != CTX_NORMAL) {
zscore += 1;
add_zebra_pt(r, "Contexto nivela o confronto");
}
​if (m->home_pos > 0 && m->away_pos > 0) {
int pdiff = (int)m->home_pos - (int)m->away_pos;
if (pdiff < 0) pdiff = -pdiff;
if (pdiff <= 5) {
zscore += 1;
add_zebra_pt(r, "Times proximos na tabela");
}
}
​r->zebra_score = zscore;
​/* 10. Sugestao automatica da Loteca (SECO / DUPLO / TRIPLO) */
int pv[3]  = { r->pct1, r->pctx, r->pct2 };
int idx[3] = { 0, 1, 2 };
for (int i = 0; i < 2; i++) {
for (int j = i + 1; j < 3; j++) {
if (pv[idx[j]] > pv[idx[i]]) {
int tmp = idx[i]; idx[i] = idx[j]; idx[j] = tmp;
}
}
}
​static const char *const k_col_name[3] = { "COL 1", "EMPATE", "COL 2" };
static const char k_col_ch[3] = { '1', 'X', '2' };
​int top1 = pv[idx[0]];
int top2 = pv[idx[1]];
if (top1 >= 58 && (top1 - top2) >= 20) {
r->lot_type = 0;
snprintf(r->lot_lbl, sizeof(r->lot_lbl), "SECO: %s", k_col_name[idx[0]]);
} else if (top1 + top2 >= 76) {
int a = idx[0], b = idx[1];
if (a > b) { int tmp = a; a = b; b = tmp; }
r->lot_type = 1;
snprintf(r->lot_lbl, sizeof(r->lot_lbl), "DUPLO: %c%c", k_col_ch[a], k_col_ch[b]);
} else {
r->lot_type = 2;
snprintf(r->lot_lbl, sizeof(r->lot_lbl), "TRIPLO: 1 X 2");
}
​S.pred_dirty = false;
}
​/* ============================================================================
​PRIMITIVAS DE DESENHO E HITBOXES
​============================================================================ */
​static void add_btn(int x, int y, int w, int h, uint8_t id, int arg)
{
if (w <= 0 || h <= 0 || S.nbtns >= MAX_BTNS) return;
btn_rect_t *b = &S.btns[S.nbtns++];
b->x   = (int16_t)x;
b->y   = (int16_t)y;
b->w   = (int16_t)w;
b->h   = (int16_t)h;
b->id  = id;
b->arg = (int16_t)arg;
}
​static void put_clip(int x, int y, int w, const char *s, uint8_t attr)
{
if (!s || w <= 0 || y < 0 || y >= S.R || x >= S.C) return;
if (x < 0) {
int skip = -x;
int sl = (int)strlen(s);
if (sl <= skip) return;
s += skip;
w -= skip;
x = 0;
}
if (x + w > S.C) w = S.C - x;
if (w <= 0) return;
​char tmp[96];
if (w >= (int)sizeof(tmp)) w = (int)sizeof(tmp) - 1;
snprintf(tmp, sizeof(tmp), "%.*s", w, s);
lap_put_str(x, y, tmp, attr);
}
​static void put_center(int x, int y, int w, const char *s, uint8_t attr)
{
if (!s || w <= 0) return;
int len = (int)strlen(s);
if (len > w) len = w;
put_clip(x + (w - len) / 2, y, len, s, attr);
}
​static void draw_pill(int x, int y, int w, int h, uint8_t id, int arg,
const char *lbl, uint8_t fg, uint8_t bg)
{
if (w <= 0 || h <= 0) return;
uint8_t attr = LAP_ATTR(fg, bg);
lap_fill(x, y, w, h, ' ', attr);
put_center(x, y + (h - 1) / 2, w, lbl, attr);
if (id != BTN_NONE) add_btn(x, y, w, h, id, arg);
}
​static void draw_meter_bar(int x, int y, int w, int pct, uint8_t bg_col)
{
if (w <= 0 || y < 0 || y >= S.R) return;
pct = clamp_int(pct, 0, 100);
int fill = (w * pct + 50) / 100;
if (fill > 0) {
lap_fill(x, y, fill, 1, ' ', LAP_ATTR(LAP_BLACK, bg_col));
}
if (fill < w) {
lap_fill(x + fill, y, w - fill, 1, '-', LAP_ATTR(LAP_BLUE, C_BG));
}
}
​static void draw_header(int C)
{
uint8_t hdr = LAP_ATTR(LAP_BLACK, LAP_CYAN);
lap_fill(0, 0, C, 1, ' ', hdr);
put_clip(1, 0, C - 8, "PREVISAO 1X2 v" APP_VERSION, hdr);
/* Botao SAIR sempre fixo no canto superior direito */
draw_pill(C - 6, 0, 6, 1, BTN_EXIT, 0, "SAIR", C_WHITE, LAP_RED);
}
​static int draw_tabs(int C, bool land)
{
int th = land ? 1 : 2;
int x = 1;
int tot = C - 2;
for (int i = 0; i < 4; i++) {
int sw = (1 + tot - x) / (4 - i);
int bw = sw - ((i < 3) ? 1 : 0);
bool act = (S.tab == (uint8_t)i);
uint8_t bg = act ? ((i == TAB_ZEBRA) ? LAP_YELLOW : LAP_CYAN) : LAP_BLUE;
uint8_t fg = act ? LAP_BLACK : ((i == TAB_ZEBRA && S.m.zebra_flags) ? C_YELLOW : C_WHITE);
draw_pill(x, 1, bw, th, BTN_TAB_SET, i, K_TAB_LBL[i], fg, bg);
x += sw;
}
return 1 + th;
}
​/* ============================================================================
​TECLADO GRANDE LAKESHARK EM TELA CHEIA (SOB DEMANDA)
​============================================================================ */
​static void open_kb_field(uint8_t field)
{
memset(&S.kb, 0, sizeof(S.kb));
S.kb.open  = true;
S.kb.field = field;
​switch (field) {
case FLD_HOME_NAME:
S.kb.mode = KB_MODE_TEXT; S.kb.max_len = MAX_NAME_LEN;
snprintf(S.kb.title, sizeof(S.kb.title), "MANDANTE (CASA)");
snprintf(S.kb.buf, sizeof(S.kb.buf), "%s", S.m.home_name);
break;
case FLD_AWAY_NAME:
S.kb.mode = KB_MODE_TEXT; S.kb.max_len = MAX_NAME_LEN;
snprintf(S.kb.title, sizeof(S.kb.title), "VISITANTE (FORA)");
snprintf(S.kb.buf, sizeof(S.kb.buf), "%s", S.m.away_name);
break;
case FLD_HOME_POS:
S.kb.mode = KB_MODE_INT; S.kb.max_len = 2;
snprintf(S.kb.title, sizeof(S.kb.title), "POSICAO MANDANTE");
if (S.m.home_pos > 0) snprintf(S.kb.buf, sizeof(S.kb.buf), "%d", S.m.home_pos);
break;
case FLD_AWAY_POS:
S.kb.mode = KB_MODE_INT; S.kb.max_len = 2;
snprintf(S.kb.title, sizeof(S.kb.title), "POSICAO VISITANTE");
if (S.m.away_pos > 0) snprintf(S.kb.buf, sizeof(S.kb.buf), "%d", S.m.away_pos);
break;
case FLD_HOME_GF:
S.kb.mode = KB_MODE_DEC; S.kb.max_len = 5;
snprintf(S.kb.title, sizeof(S.kb.title), "CASA MARCA / JOGO");
fmt_x100(S.kb.buf, sizeof(S.kb.buf), S.m.home_gf_x100);
break;
case FLD_HOME_GA:
S.kb.mode = KB_MODE_DEC; S.kb.max_len = 5;
snprintf(S.kb.title, sizeof(S.kb.title), "CASA SOFRE / JOGO");
fmt_x100(S.kb.buf, sizeof(S.kb.buf), S.m.home_ga_x100);
break;
case FLD_AWAY_GF:
S.kb.mode = KB_MODE_DEC; S.kb.max_len = 5;
snprintf(S.kb.title, sizeof(S.kb.title), "FORA MARCA / JOGO");
fmt_x100(S.kb.buf, sizeof(S.kb.buf), S.m.away_gf_x100);
break;
case FLD_AWAY_GA:
S.kb.mode = KB_MODE_DEC; S.kb.max_len = 5;
snprintf(S.kb.title, sizeof(S.kb.title), "FORA SOFRE / JOGO");
fmt_x100(S.kb.buf, sizeof(S.kb.buf), S.m.away_ga_x100);
break;
case FLD_HOME_XG:
S.kb.mode = KB_MODE_DEC; S.kb.max_len = 5;
snprintf(S.kb.title, sizeof(S.kb.title), "CASA xG / JOGO (0=OFF)");
if (S.m.home_xg_x100 > 0) fmt_x100(S.kb.buf, sizeof(S.kb.buf), S.m.home_xg_x100);
break;
case FLD_AWAY_XG:
S.kb.mode = KB_MODE_DEC; S.kb.max_len = 5;
snprintf(S.kb.title, sizeof(S.kb.title), "FORA xG / JOGO (0=OFF)");
if (S.m.away_xg_x100 > 0) fmt_x100(S.kb.buf, sizeof(S.kb.buf), S.m.away_xg_x100);
break;
case FLD_HOME_SOT:
S.kb.mode = KB_MODE_DEC; S.kb.max_len = 5;
snprintf(S.kb.title, sizeof(S.kb.title), "CASA CHUTES ALVO (0=OFF)");
if (S.m.home_sot_x10 > 0) fmt_x10(S.kb.buf, sizeof(S.kb.buf), S.m.home_sot_x10);
break;
case FLD_AWAY_SOT:
S.kb.mode = KB_MODE_DEC; S.kb.max_len = 5;
snprintf(S.kb.title, sizeof(S.kb.title), "FORA CHUTES ALVO (0=OFF)");
if (S.m.away_sot_x10 > 0) fmt_x10(S.kb.buf, sizeof(S.kb.buf), S.m.away_sot_x10);
break;
case FLD_ODD1:
S.kb.mode = KB_MODE_DEC; S.kb.max_len = 5;
snprintf(S.kb.title, sizeof(S.kb.title), "ODD 1 - CASA (0=OFF)");
if (S.m.odd1_x100 > 100) fmt_x100(S.kb.buf, sizeof(S.kb.buf), S.m.odd1_x100);
break;
case FLD_ODDX:
S.kb.mode = KB_MODE_DEC; S.kb.max_len = 5;
snprintf(S.kb.title, sizeof(S.kb.title), "ODD X - EMPATE (0=OFF)");
if (S.m.oddx_x100 > 100) fmt_x100(S.kb.buf, sizeof(S.kb.buf), S.m.oddx_x100);
break;
case FLD_ODD2:
S.kb.mode = KB_MODE_DEC; S.kb.max_len = 5;
snprintf(S.kb.title, sizeof(S.kb.title), "ODD 2 - FORA (0=OFF)");
if (S.m.odd2_x100 > 100) fmt_x100(S.kb.buf, sizeof(S.kb.buf), S.m.odd2_x100);
break;
default:
S.kb.open = false;
return;
}
​S.kb.len = (int)strlen(S.kb.buf);
}
​static void kb_confirm(void)
{
int v;
switch (S.kb.field) {
case FLD_HOME_NAME:
if (S.kb.len > 0) snprintf(S.m.home_name, sizeof(S.m.home_name), "%s", S.kb.buf);
break;
case FLD_AWAY_NAME:
if (S.kb.len > 0) snprintf(S.m.away_name, sizeof(S.m.away_name), "%s", S.kb.buf);
break;
case FLD_HOME_POS:
S.m.home_pos = (int16_t)clamp_int(parse_int(S.kb.buf), 0, 30);
break;
case FLD_AWAY_POS:
S.m.away_pos = (int16_t)clamp_int(parse_int(S.kb.buf), 0, 30);
break;
case FLD_HOME_GF:
S.m.home_gf_x100 = (int16_t)clamp_int(parse_scaled(S.kb.buf, 100), 0, 600);
break;
case FLD_HOME_GA:
S.m.home_ga_x100 = (int16_t)clamp_int(parse_scaled(S.kb.buf, 100), 0, 600);
break;
case FLD_AWAY_GF:
S.m.away_gf_x100 = (int16_t)clamp_int(parse_scaled(S.kb.buf, 100), 0, 600);
break;
case FLD_AWAY_GA:
S.m.away_ga_x100 = (int16_t)clamp_int(parse_scaled(S.kb.buf, 100), 0, 600);
break;
case FLD_HOME_XG:
S.m.home_xg_x100 = (int16_t)clamp_int(parse_scaled(S.kb.buf, 100), 0, 500);
break;
case FLD_AWAY_XG:
S.m.away_xg_x100 = (int16_t)clamp_int(parse_scaled(S.kb.buf, 100), 0, 500);
break;
case FLD_HOME_SOT:
S.m.home_sot_x10 = (int16_t)clamp_int(parse_scaled(S.kb.buf, 10), 0, 200);
break;
case FLD_AWAY_SOT:
S.m.away_sot_x10 = (int16_t)clamp_int(parse_scaled(S.kb.buf, 10), 0, 200);
break;
case FLD_ODD1:
v = parse_scaled(S.kb.buf, 100);
S.m.odd1_x100 = (int16_t)((v <= 100) ? 0 : clamp_int(v, 101, 5000));
break;
case FLD_ODDX:
v = parse_scaled(S.kb.buf, 100);
S.m.oddx_x100 = (int16_t)((v <= 100) ? 0 : clamp_int(v, 101, 5000));
break;
case FLD_ODD2:
v = parse_scaled(S.kb.buf, 100);
S.m.odd2_x100 = (int16_t)((v <= 100) ? 0 : clamp_int(v, 101, 5000));
break;
default:
break;
}
​S.kb.open = false;
S.pred_dirty = true;
save_prefs();
}
​static void kb_push_char(char ch)
{
if (S.kb.len >= S.kb.max_len) return;
if (S.kb.mode == KB_MODE_DEC && ch == '.') {
for (int i = 0; i < S.kb.len; i++) {
if (S.kb.buf[i] == '.') return;
}
}
if (S.kb.mode == KB_MODE_INT && (ch < '0' || ch > '9')) return;
S.kb.buf[S.kb.len++] = ch;
S.kb.buf[S.kb.len] = '\0';
}
​static void draw_kb_overlay(bool land)
{
lap_clear(LAP_ATTR(C_WHITE, C_BG));
draw_header(S.C);
​/* Caixa de exibicao do valor digitado */
int disp_h = (S.R >= 22) ? 4 : 3;
lap_box(1, 1, S.C - 2, disp_h, S.kb.title, LAP_ATTR(C_CYAN, C_BG));
char dbuf[24];
snprintf(dbuf, sizeof(dbuf), "%s_", S.kb.buf);
put_center(2, 1 + disp_h / 2, S.C - 4, dbuf, LAP_ATTR(C_WHITE, C_BG));
​int act_h  = (S.R >= 20) ? 3 : 2;
int grid_y = 1 + disp_h;
int grid_h = S.R - grid_y - act_h;
if (grid_h < 4) grid_h = 4;
​if (S.kb.mode == KB_MODE_TEXT) {
static const char k_alpha[28] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ ";
int cols = land ? 9 : 5;
int rows = (27 + cols - 1) / cols;
int idx  = 0;
for (int r = 0; r < rows; r++) {
int ry = grid_y + (r * grid_h) / rows;
int rh = (grid_y + ((r + 1) * grid_h) / rows) - ry;
if (rh > 1 && r + 1 < rows) rh--;
int cx = 1;
for (int c = 0; c < cols && idx < 27; c++, idx++) {
int cw = (1 + (S.C - 2) - cx) / (cols - c);
int bw = cw - ((c + 1 < cols) ? 1 : 0);
char lb[4];
if (k_alpha[idx] == ' ') snprintf(lb, sizeof(lb), "SPC");
else { lb[0] = k_alpha[idx]; lb[1] = '\0'; }
draw_pill(cx, ry, bw, rh, BTN_KB_CHAR, (int)k_alpha[idx], lb, C_WHITE, LAP_BLUE);
cx += cw;
}
}
} else {
static const char k_num[12] = {
'7','8','9',
'4','5','6',
'1','2','3',
'.','0',' '
};
int cols = land ? 4 : 3;
int rows = land ? 3 : 4;
int idx  = 0;
for (int r = 0; r < rows; r++) {
int ry = grid_y + (r * grid_h) / rows;
int rh = (grid_y + ((r + 1) * grid_h) / rows) - ry;
if (rh > 1 && r + 1 < rows) rh--;
int cx = 1;
for (int c = 0; c < cols && idx < 12; c++, idx++) {
int cw = (1 + (S.C - 2) - cx) / (cols - c);
int bw = cw - ((c + 1 < cols) ? 1 : 0);
char ch = k_num[idx];
if (ch == ' ' || (ch == '.' && S.kb.mode == KB_MODE_INT)) {
cx += cw;
continue;
}
uint8_t attr = LAP_ATTR(C_WHITE, LAP_BLUE);
lap_fill(cx, ry, bw, rh, ' ', attr);
if (rh >= 5 && bw >= 5 && ch >= '0' && ch <= '9') {
lap_big_char(cx + (bw - 3) / 2, ry + (rh - 5) / 2, ch, attr);
} else {
char lb[2] = { ch, '\0' };
put_center(cx, ry + (rh - 1) / 2, bw, lb, attr);
}
add_btn(cx, ry, bw, rh, BTN_KB_CHAR, (int)ch);
cx += cw;
}
}
}
​/* Rodape fixo LakeShark: DEL | APAGAR | CANCEL | OK */
int ay = S.R - act_h;
int ax = 1;
int tot = S.C - 2;
static const char *const k_albl[4] = { "DEL", "APAGAR", "CANCEL", "OK" };
static const uint8_t k_aid[4]  = { BTN_KB_DEL, BTN_KB_CLEAR, BTN_KB_CANCEL, BTN_KB_OK };
static const uint8_t k_abg[4]  = { LAP_YELLOW, LAP_RED, LAP_BLUE, LAP_GREEN };
static const uint8_t k_afg[4]  = { LAP_BLACK, C_WHITE, C_WHITE, LAP_BLACK };
​for (int i = 0; i < 4; i++) {
int sw = (1 + tot - ax) / (4 - i);
int bw = sw - ((i < 3) ? 1 : 0);
draw_pill(ax, ay, bw, act_h, k_aid[i], 0, k_albl[i], k_afg[i], k_abg[i]);
ax += sw;
}
}
​/* ============================================================================
​ABA 1: PARTIDA (3 PAGINAS ESPACOSAS, ZERO APERTO E ZERO TECLADO FIXO)
​============================================================================ */
​static void draw_num_row(int x, int y, int w, int rh, const char *lbl,
int field, int val, bool dec1, bool optional_zero, uint8_t fg)
{
int lw = (w >= 24) ? 10 : ((w >= 18) ? 7 : 5);
put_clip(x, y + rh / 2, lw, lbl, LAP_ATTR(C_MUTED, C_BG));
​int rx = x + lw;
int rw = w - lw;
int bw = (rw >= 14) ? 4 : ((rw >= 11) ? 3 : 2);
int vw = rw - 2 * bw;
if (vw < 4) vw = 4;
​char vbuf[10];
if (optional_zero && val <= 0) snprintf(vbuf, sizeof(vbuf), "--");
else if (dec1) fmt_x10(vbuf, sizeof(vbuf), val);
else           fmt_x100(vbuf, sizeof(vbuf), val);
​draw_pill(rx, y, bw, rh, BTN_STEP_DEC, field, "-", C_WHITE, LAP_BLUE);
draw_pill(rx + bw, y, vw, rh, BTN_EDIT_FIELD, field, vbuf, fg, C_BG);
draw_pill(rx + bw + vw, y, rw - bw - vw, rh, BTN_STEP_INC, field, "+", C_WHITE, LAP_BLUE);
}
​static void draw_box_match(int x, int y, int w, int h)
{
lap_box(x, y, w, h, "CONFRONTO & TABELA", LAP_ATTR(C_FRAME, C_BG));
int ix = x + 1, iw = w - 2, iy = y + 1, ih = h - 2;
if (ih < 3) return;
​int pw  = (iw >= 20) ? 5 : 4;
int lw  = (iw >= 20) ? 5 : 4;
int rh  = (ih >= 9) ? 2 : 1;
int gap = (ih >= 8) ? 1 : 0;
​char pbuf[8];
/* Mandante + Posicao */
put_clip(ix, iy + rh / 2, lw, "CASA", LAP_ATTR(C_CYAN, C_BG));
draw_pill(ix + lw, iy, iw - lw - pw - 1, rh, BTN_EDIT_FIELD, FLD_HOME_NAME,
S.m.home_name, C_CYAN, LAP_BLUE);
if (S.m.home_pos > 0) snprintf(pbuf, sizeof(pbuf), "#%d", S.m.home_pos);
else snprintf(pbuf, sizeof(pbuf), "#-");
draw_pill(ix + iw - pw, iy, pw, rh, BTN_EDIT_FIELD, FLD_HOME_POS, pbuf, LAP_BLACK, LAP_CYAN);
​/* Visitante + Posicao */
int ry = iy + rh + gap;
if (ry < y + h - 1) {
put_clip(ix, ry + rh / 2, lw, "FORA", LAP_ATTR(C_YELLOW, C_BG));
draw_pill(ix + lw, ry, iw - lw - pw - 1, rh, BTN_EDIT_FIELD, FLD_AWAY_NAME,
S.m.away_name, C_YELLOW, LAP_BLUE);
if (S.m.away_pos > 0) snprintf(pbuf, sizeof(pbuf), "#%d", S.m.away_pos);
else snprintf(pbuf, sizeof(pbuf), "#-");
draw_pill(ix + iw - pw, ry, pw, rh, BTN_EDIT_FIELD, FLD_AWAY_POS, pbuf, LAP_BLACK, LAP_YELLOW);
}
​/* Contexto / Mando */
int cy = ry + rh + gap;
if (cy < y + h - 1) {
int ch = ((cy + 1) < (y + h - 1) && ih >= 7) ? 2 : 1;
int cx = ix;
for (int i = 0; i < 4; i++) {
int cw = (ix + iw - cx) / (4 - i);
int cbw = cw - ((i < 3) ? 1 : 0);
bool act = (S.m.context == (uint8_t)i);
draw_pill(cx, cy, cbw, ch, BTN_CTX_SET, i, K_CTX_LBL[i],
act ? LAP_BLACK : C_MUTED, act ? LAP_CYAN : LAP_BLUE);
cx += cw;
}
}
}
​static void draw_box_goals(int x, int y, int w, int h)
{
lap_box(x, y, w, h, "MEDIAS DE GOLS (LIGA)", LAP_ATTR(C_FRAME, C_BG));
int ix = x + 1, iw = w - 2, iy = y + 1, ih = h - 2;
if (ih < 4) return;
​int rh   = (ih >= 11) ? 2 : 1;
int step = (ih >= 11) ? 3 : ((ih >= 7) ? 2 : 1);
int sy   = iy + (ih - (3 * step + rh)) / 2;
if (sy < iy) sy = iy;
​draw_num_row(ix, sy + 0 * step, iw, rh, "CASA MARCA", FLD_HOME_GF, S.m.home_gf_x100, false, false, C_CYAN);
draw_num_row(ix, sy + 1 * step, iw, rh, "CASA SOFRE", FLD_HOME_GA, S.m.home_ga_x100, false, false, C_CYAN);
draw_num_row(ix, sy + 2 * step, iw, rh, "FORA MARCA", FLD_AWAY_GF, S.m.away_gf_x100, false, false, C_YELLOW);
draw_num_row(ix, sy + 3 * step, iw, rh, "FORA SOFRE", FLD_AWAY_GA, S.m.away_ga_x100, false, false, C_YELLOW);
}
​static void draw_box_xg_sot(int x, int y, int w, int h)
{
lap_box(x, y, w, h, "xG & CHUTES NO ALVO (OPC)", LAP_ATTR(C_GREEN, C_BG));
int ix = x + 1, iw = w - 2, iy = y + 1, ih = h - 2;
if (ih < 4) return;
​int rh   = (ih >= 11) ? 2 : 1;
int step = (ih >= 11) ? 3 : ((ih >= 7) ? 2 : 1);
int sy   = iy + (ih - (3 * step + rh)) / 2;
if (sy < iy) sy = iy;
​draw_num_row(ix, sy + 0 * step, iw, rh, "CASA xG/JG", FLD_HOME_XG,  S.m.home_xg_x100, false, true, C_GREEN);
draw_num_row(ix, sy + 1 * step, iw, rh, "CASA CHUT.", FLD_HOME_SOT, S.m.home_sot_x10, true,  true, C_CYAN);
draw_num_row(ix, sy + 2 * step, iw, rh, "FORA xG/JG", FLD_AWAY_XG,  S.m.away_xg_x100, false, true, C_GREEN);
draw_num_row(ix, sy + 3 * step, iw, rh, "FORA CHUT.", FLD_AWAY_SOT, S.m.away_sot_x10, true,  true, C_YELLOW);
}
​static void draw_box_form(int x, int y, int w, int h)
{
lap_box(x, y, w, h, "MOMENTO & ELENCO", LAP_ATTR(C_FRAME, C_BG));
int ix = x + 1, iw = w - 2, iy = y + 1, ih = h - 2;
if (ih < 4) return;
​int lw   = 6;
int rh   = (ih >= 11) ? 2 : 1;
int step = (ih >= 11) ? 3 : ((ih >= 7) ? 2 : 1);
int sy   = iy + (ih - (3 * step + rh)) / 2;
if (sy < iy) sy = iy;
​/* Momento Casa e Fora (-2..+2) */
for (int side = 0; side < 2; side++) {
int ry = sy + side * step;
if (ry >= y + h - 1) break;
put_clip(ix, ry + rh / 2, lw, side ? "MOM F" : "MOM C",
LAP_ATTR(side ? C_YELLOW : C_CYAN, C_BG));
int px  = ix + lw;
int cur = side ? S.m.away_mom : S.m.home_mom;
int bid = side ? BTN_MOM_A_SET : BTN_MOM_H_SET;
for (int v = -2; v <= 2; v++) {
int k  = v + 2;
int bw = (ix + iw - px) / (5 - k);
int w1 = bw - ((k < 4) ? 1 : 0);
bool act = (cur == v);
uint8_t bg = !act ? LAP_BLUE : ((v > 0) ? LAP_GREEN : ((v < 0) ? LAP_RED : LAP_CYAN));
uint8_t fg = !act ? C_MUTED : ((bg == LAP_RED) ? C_WHITE : LAP_BLACK);
char lb[4];
snprintf(lb, sizeof(lb), "%s%d", (v > 0) ? "+" : "", v);
draw_pill(px, ry, w1, rh, (uint8_t)bid, v, lb, fg, bg);
px += bw;
}
}
​/* Elenco Casa e Fora (TITULAR / CANSADO / MISTO) */
for (int side = 0; side < 2; side++) {
int ry = sy + (2 + side) * step;
if (ry >= y + h - 1) break;
put_clip(ix, ry + rh / 2, lw, side ? "ELN F" : "ELN C",
LAP_ATTR(side ? C_YELLOW : C_CYAN, C_BG));
int px = ix + lw;
uint8_t cur = side ? S.m.away_squad : S.m.home_squad;
int bid = side ? BTN_SQ_A_SET : BTN_SQ_H_SET;
for (int i = 0; i < 3; i++) {
int bw = (ix + iw - px) / (3 - i);
int w1 = bw - ((i < 2) ? 1 : 0);
bool act = (cur == (uint8_t)i);
uint8_t bg = !act ? LAP_BLUE : ((i == 0) ? LAP_GREEN : ((i == 1) ? LAP_YELLOW : LAP_RED));
uint8_t fg = !act ? C_MUTED : ((bg == LAP_RED) ? C_WHITE : LAP_BLACK);
draw_pill(px, ry, w1, rh, (uint8_t)bid, i, K_SQUAD_LBL[i], fg, bg);
px += bw;
}
}
}
​static void draw_box_h2h_fg(int x, int y, int w, int h)
{
lap_box(x, y, w, h, "H2H (3 ANOS) & 1o GOL", LAP_ATTR(C_FRAME, C_BG));
int ix = x + 1, iw = w - 2, iy = y + 1, ih = h - 2;
if (ih < 4) return;
​int rh   = (ih >= 11) ? 2 : 1;
int step = (ih >= 11) ? 3 : ((ih >= 7) ? 2 : 1);
int sy   = iy + (ih - (3 * step + rh)) / 2;
if (sy < iy) sy = iy;
​int vals[3] = { S.m.h2h_h, S.m.h2h_d, S.m.h2h_a };
const char *lbls[3] = { "VIT. CASA", "EMPATES", "VIT. FORA" };
uint8_t fgs[3]  = { C_CYAN, C_WHITE, C_YELLOW };
uint8_t decs[3] = { BTN_H2H_H_DEC, BTN_H2H_D_DEC, BTN_H2H_A_DEC };
uint8_t incs[3] = { BTN_H2H_H_INC, BTN_H2H_D_INC, BTN_H2H_A_INC };
​int lw = (iw >= 22) ? 10 : 6;
int rx = ix + lw;
int rw = iw - lw;
int bw = (rw >= 12) ? 4 : 3;
int vw = rw - 2 * bw;
if (vw < 3) vw = 3;
​for (int i = 0; i < 3; i++) {
int ry = sy + i * step;
if (ry >= y + h - 1) break;
char tb[8];
snprintf(tb, sizeof(tb), "%d", vals[i]);
put_clip(ix, ry + rh / 2, lw, lbls[i], LAP_ATTR(C_MUTED, C_BG));
draw_pill(rx, ry, bw, rh, decs[i], 0, "-", C_WHITE, LAP_BLUE);
put_center(rx + bw, ry + rh / 2, vw, tb, LAP_ATTR(fgs[i], C_BG));
draw_pill(rx + bw + vw, ry, rw - bw - vw, rh, incs[i], 0, "+", C_WHITE, LAP_BLUE);
}
​int fy = sy + 3 * step;
if (fy < y + h - 1) {
put_clip(ix, fy + rh / 2, 6, "1oGOL", LAP_ATTR(C_MUTED, C_BG));
int gx = ix + 6;
for (int i = 0; i < 3; i++) {
int sw = (ix + iw - gx) / (3 - i);
int uw = sw - ((i < 2) ? 1 : 0);
bool act = (S.m.first_goal == (uint8_t)i);
draw_pill(gx, fy, uw, rh, BTN_FG_SET, i, K_FG_LBL[i],
act ? LAP_BLACK : C_MUTED, act ? LAP_CYAN : LAP_BLUE);
gx += sw;
}
}
}
​static void draw_box_odds(int x, int y, int w, int h)
{
bool active = (S.m.odd1_x100 > 100 && S.m.oddx_x100 > 100 && S.m.odd2_x100 > 100);
lap_box(x, y, w, h, "ODDS DE MERCADO (OPC)", LAP_ATTR(active ? C_GREEN : C_FRAME, C_BG));
int ix = x + 1, iw = w - 2, iy = y + 1, ih = h - 2;
if (ih < 3) return;
​put_center(ix, iy, iw,
active ? "ATIVO: 50% ESTAT + 50% ODDS" : "DESLIGADO (100% ESTATISTICO)",
LAP_ATTR(active ? C_GREEN : C_MUTED, C_BG));
​int ov[3] = { S.m.odd1_x100, S.m.oddx_x100, S.m.odd2_x100 };
int fl[3] = { FLD_ODD1, FLD_ODDX, FLD_ODD2 };
const char *pf[3] = { "1:", "X:", "2:" };
uint8_t bg_on[3] = { LAP_GREEN, LAP_CYAN, LAP_YELLOW };
​int oy = iy + ((ih >= 6) ? 2 : 1);
int oh = (ih >= 7) ? 3 : ((ih >= 5) ? 2 : 1);
int gx = ix;
for (int i = 0; i < 3; i++) {
int sw = (ix + iw - gx) / (3 - i);
int uw = sw - ((i < 2) ? 1 : 0);
char ob[12];
if (ov[i] > 100) {
char num[8];
fmt_x100(num, sizeof(num), ov[i]);
snprintf(ob, sizeof(ob), "%s%s", pf[i], num);
} else {
snprintf(ob, sizeof(ob), "%s---", pf[i]);
}
bool on = (ov[i] > 100);
draw_pill(gx, oy, uw, oh, BTN_EDIT_FIELD, fl[i], ob,
on ? LAP_BLACK : C_WHITE, on ? bg_on[i] : LAP_BLUE);
gx += sw;
}
​int cy = y + h - 2;
if (cy > oy + oh - 1) {
draw_pill(ix, cy, iw, 1, BTN_ODDS_CLR, 0, "ZERAR ODDS (SO ESTAT.)", C_MUTED, LAP_BLUE);
}
}
​static void draw_tab_partida(int top_y, bool land)
{
int body_h = S.R - top_y;
if (body_h < 8) return;
​/* Sub-barra de 3 paginas: 1.GOLS | 2.xG/MOM | 3.H2H/ODD */
static const char *const k_plbl[3] = { "1.GOLS", "2.xG/MOM", "3.H2H/ODD" };
int px = 1;
int pw_tot = S.C - 2;
for (int i = 0; i < 3; i++) {
int sw = (1 + pw_tot - px) / (3 - i);
int bw = sw - ((i < 2) ? 1 : 0);
bool act = (S.inp_page == (uint8_t)i);
draw_pill(px, top_y, bw, 1, BTN_INP_SET_PAGE, i, k_plbl[i],
act ? LAP_BLACK : C_MUTED, act ? LAP_YELLOW : LAP_BLUE);
px += sw;
}
​int content_y = top_y + 1;
int act_h     = (body_h >= 16) ? 3 : 2;
int content_h = S.R - content_y - act_h;
if (content_h < 6) return;
​if (land) {
int lx = 1;
int lw = (S.C - 3) / 2;
int rx = lx + lw + 1;
int rw = S.C - 1 - rx;
​if (S.inp_page == 0) {
draw_box_match(lx, content_y, lw, content_h);
draw_box_goals(rx, content_y, rw, content_h);
} else if (S.inp_page == 1) {
draw_box_xg_sot(lx, content_y, lw, content_h);
draw_box_form(rx, content_y, rw, content_h);
} else {
draw_box_h2h_fg(lx, content_y, lw, content_h);
draw_box_odds(rx, content_y, rw, content_h);
}
} else {
int h1 = (content_h * 46) / 100;
if (S.inp_page == 1) h1 = content_h / 2;
else if (S.inp_page == 2) h1 = (content_h * 55) / 100;
if (h1 < 5) h1 = 5;
int h2 = content_h - h1;
​if (S.inp_page == 0) {
draw_box_match(1, content_y, S.C - 2, h1);
draw_box_goals(1, content_y + h1, S.C - 2, h2);
} else if (S.inp_page == 1) {
draw_box_xg_sot(1, content_y, S.C - 2, h1);
draw_box_form(1, content_y + h1, S.C - 2, h2);
} else {
draw_box_h2h_fg(1, content_y, S.C - 2, h1);
draw_box_odds(1, content_y + h1, S.C - 2, h2);
}
}
​int ay = content_y + content_h;
int w1 = (S.C - 4) / 3;
int w2 = w1;
int w3 = (S.C - 2) - w1 - w2 - 2;
​if (S.inp_page == 0) {
draw_pill(1, ay, w1, act_h, BTN_INP_LIMPAR, 0, "LIMPAR", C_WHITE, LAP_BLUE);
draw_pill(1 + w1 + 1, ay, w2, act_h, BTN_INP_NEXT_PAGE, 0, "PG 2/3>", LAP_BLACK, LAP_YELLOW);
draw_pill(1 + w1 + w2 + 2, ay, w3, act_h, BTN_INP_CALC, 0, "CALCULAR", LAP_BLACK, LAP_GREEN);
} else if (S.inp_page == 1) {
draw_pill(1, ay, w1, act_h, BTN_INP_PREV_PAGE, 0, "<PG 1/3", C_WHITE, LAP_BLUE);
draw_pill(1 + w1 + 1, ay, w2, act_h, BTN_INP_NEXT_PAGE, 0, "PG 3/3>", LAP_BLACK, LAP_YELLOW);
draw_pill(1 + w1 + w2 + 2, ay, w3, act_h, BTN_INP_CALC, 0, "CALCULAR", LAP_BLACK, LAP_GREEN);
} else {
draw_pill(1, ay, w1, act_h, BTN_INP_PREV_PAGE, 0, "<PG 2/3", C_WHITE, LAP_BLUE);
draw_pill(1 + w1 + 1, ay, w2, act_h, BTN_INP_LIMPAR, 0, "LIMPAR", C_WHITE, LAP_BLUE);
draw_pill(1 + w1 + w2 + 2, ay, w3, act_h, BTN_INP_CALC, 0, "CALC >>", LAP_BLACK, LAP_GREEN);
}
}
​/* ============================================================================
​ABA 2: PREVISAO (PROBABILIDADES 1X2, xG, TOP 3 PLACARES E LOTECA)
​============================================================================ */
​static void draw_box_probs(int x, int y, int w, int h)
{
const pred_result_t *r = &S.pred;
lap_box(x, y, w, h, "PROBABILIDADES 1 X 2", LAP_ATTR(C_FRAME, C_BG));
int ix = x + 1, iw = w - 2, iy = y + 1, ih = h - 2;
if (ih < 5) return;
​char hdr[48], tag[28];
int tpos = 0;
tag[0] = '\0';
if (r->used_xg && tpos < 22)   tpos += snprintf(tag + tpos, sizeof(tag) - (size_t)tpos, "+xG ");
if (r->used_sot && tpos < 22)  tpos += snprintf(tag + tpos, sizeof(tag) - (size_t)tpos, "+CH ");
if (r->used_odds && tpos < 22) tpos += snprintf(tag + tpos, sizeof(tag) - (size_t)tpos, "+OD ");
if (r->brake_pp > 0 && tpos < 22) {
tpos += snprintf(tag + tpos, sizeof(tag) - (size_t)tpos, "-%d%%Z", r->brake_pp);
}
if (tpos == 0) snprintf(tag, sizeof(tag), "ESTAT");
​int tlen = (int)strlen(tag);
if (tlen > iw) tlen = iw;
snprintf(hdr, sizeof(hdr), "%s x %s", S.m.home_name, S.m.away_name);
if (iw - tlen - 1 > 0) {
put_clip(ix, iy, iw - tlen - 1, hdr, LAP_ATTR(C_WHITE, C_BG));
}
put_clip(ix + iw - tlen, iy, tlen, tag, LAP_ATTR(C_GREEN, C_BG));
​int cy = iy + 1;
if (r->mkt_div && cy < y + h - 4) {
lap_fill(ix, cy, iw, 1, ' ', LAP_ATTR(LAP_BLACK, LAP_YELLOW));
put_center(ix, cy, iw, "! MERCADO DIVERGE >=12pp", LAP_ATTR(LAP_BLACK, LAP_YELLOW));
cy++;
}
​int pcts[3] = { r->pct1, r->pctx, r->pct2 };
const char *names[3] = { "1 CASA", "X EMP.", "2 FORA" };
uint8_t fg_cols[3] = { C_CYAN, C_MUTED, C_YELLOW };
uint8_t bg_cols[3] = { LAP_CYAN, LAP_WHITE, LAP_YELLOW };
​bool two_row = (y + h - 2 - cy) >= 7;
for (int i = 0; i < 3; i++) {
if (cy >= y + h - 1) break;
char lb[20];
snprintf(lb, sizeof(lb), "%s %3d%%", names[i], pcts[i]);
if (two_row) {
put_clip(ix, cy, iw, lb, LAP_ATTR(fg_cols[i], C_BG));
if (cy + 1 < y + h - 1) draw_meter_bar(ix, cy + 1, iw, pcts[i], bg_cols[i]);
cy += 2;
} else {
put_clip(ix, cy, 12, lb, LAP_ATTR(fg_cols[i], C_BG));
if (iw > 13) draw_meter_bar(ix + 12, cy, iw - 12, pcts[i], bg_cols[i]);
cy++;
}
}
​int fy = y + h - 2;
if (fy >= cy) {
char xgh[8], xga[8], xb[40];
fmt_x100(xgh, sizeof(xgh), r->xg_h_x100);
fmt_x100(xga, sizeof(xga), r->xg_a_x100);
snprintf(xb, sizeof(xb), "xG: %s x %s  [%s]", xgh, xga, K_CTX_LBL[S.m.context]);
put_center(ix, fy, iw, xb, LAP_ATTR(C_MUTED, C_BG));
}
}
​static void draw_box_loteca(int x, int y, int w, int h)
{
const pred_result_t *r = &S.pred;
uint8_t fcol = (r->lot_type == 0) ? C_GREEN : ((r->lot_type == 1) ? C_YELLOW : C_RED);
lap_box(x, y, w, h, "PALPITE LOTECA & GOLS", LAP_ATTR(fcol, C_BG));
int ix = x + 1, iw = w - 2, iy = y + 1, ih = h - 2;
if (ih < 4) return;
​uint8_t lbg = (r->lot_type == 0) ? LAP_GREEN : ((r->lot_type == 1) ? LAP_YELLOW : LAP_RED);
uint8_t lfg = (r->lot_type == 2) ? C_WHITE : LAP_BLACK;
int bh = (ih >= 7) ? 3 : 2;
draw_pill(ix, iy, iw, bh, BTN_NONE, 0, r->lot_lbl, lfg, lbg);
​int ty = iy + bh + ((ih >= 8) ? 1 : 0);
if (ty < y + h - 1) {
char sb[40];
snprintf(sb, sizeof(sb), "TOP: %ux%u(%u%%) %ux%u(%u%%) %ux%u(%u%%)",
(unsigned)r->top3[0].h, (unsigned)r->top3[0].a, (unsigned)r->top3[0].pct,
(unsigned)r->top3[1].h, (unsigned)r->top3[1].a, (unsigned)r->top3[1].pct,
(unsigned)r->top3[2].h, (unsigned)r->top3[2].a, (unsigned)r->top3[2].pct);
put_center(ix, ty, iw, sb, LAP_ATTR(C_WHITE, C_BG));
}
​int gy = y + h - 2;
if (gy > ty) {
char gb[40];
snprintf(gb, sizeof(gb), "+2.5 GOLS: %d%%   AMBAS: %d%%", r->over25_pct, r->btts_pct);
put_center(ix, gy, iw, gb, LAP_ATTR(C_CYAN, C_BG));
}
}
​static void draw_tab_previsao(int top_y, bool land)
{
if (S.pred_dirty) compute_prediction();
int body_h = S.R - top_y;
if (body_h < 8) return;
​int act_h = (body_h >= 15) ? 3 : 2;
int ch    = body_h - act_h;
​if (land) {
int lw = (S.C - 3) / 2;
int rx = 1 + lw + 1;
int rw = S.C - 1 - rx;
draw_box_probs(1, top_y, lw, ch);
draw_box_loteca(rx, top_y, rw, ch);
} else {
int h1 = (ch * 56) / 100;
if (h1 < 7) h1 = 7;
int h2 = ch - h1;
draw_box_probs(1, top_y, S.C - 2, h1);
draw_box_loteca(1, top_y + h1, S.C - 2, h2);
}
​int ay = top_y + ch;
int w1 = (S.C - 4) / 3;
int w2 = w1;
int w3 = (S.C - 2) - w1 - w2 - 2;
char zlbl[14];
snprintf(zlbl, sizeof(zlbl), "ZEBRA (%d)", S.pred.zebra_score);
draw_pill(1, ay, w1, act_h, BTN_RES_EDITAR, 0, "< EDITAR", C_WHITE, LAP_BLUE);
draw_pill(1 + w1 + 1, ay, w2, act_h, BTN_RES_ZEBRA, 0, zlbl, LAP_BLACK, LAP_YELLOW);
draw_pill(1 + w1 + w2 + 2, ay, w3, act_h, BTN_RES_SALVAR, 0, "SALVAR", LAP_BLACK, LAP_CYAN);
}
​/* ============================================================================
​ABA 3: ZEBRA (RADAR PRO-AZARAO + 4 BOTOES INTERATIVOS -3% FAV)
​============================================================================ */
​static void draw_box_zebra_radar(int x, int y, int w, int h)
{
const pred_result_t *r = &S.pred;
lap_box(x, y, w, h, "RADAR DE ZEBRA", LAP_ATTR(C_YELLOW, C_BG));
int ix = x + 1, iw = w - 2, iy = y + 1, ih = h - 2;
if (ih < 4) return;
​const char *dname = r->dog_away ? S.m.away_name : S.m.home_name;
const char *dcol  = r->dog_away ? "COL 2" : "COL 1";
const char *dclbl = r->dog_away ? "X2" : "1X";
​char l1[40], l2[40], l3[40];
snprintf(l1, sizeof(l1), "AZARAO: %s (%s)", dname, dcol);
put_center(ix, iy, iw, l1, LAP_ATTR(C_YELLOW, C_BG));
​snprintf(l2, sizeof(l2), "VIT:%d%% | NAO PERDE(%s):%d%%", r->dog_win_pct, dclbl, r->dog_dc_pct);
put_center(ix, iy + 1, iw, l2, LAP_ATTR(C_WHITE, C_BG));
​const char *lvl = (r->zebra_score >= 6) ? "ALTO" : ((r->zebra_score >= 3) ? "MODERADO" : "BAIXO");
uint8_t lbg = (r->zebra_score >= 6) ? LAP_RED : ((r->zebra_score >= 3) ? LAP_YELLOW : LAP_GREEN);
uint8_t lfg = (r->zebra_score >= 6) ? C_WHITE : LAP_BLACK;
if (r->brake_pp > 0) snprintf(l3, sizeof(l3), "RISCO %s (%dpts) -%d%%FAV", lvl, r->zebra_score, r->brake_pp);
else                 snprintf(l3, sizeof(l3), "RISCO %s (%d pts)", lvl, r->zebra_score);
draw_pill(ix, iy + 2, iw, 1, BTN_NONE, 0, l3, lfg, lbg);
​int py = iy + 4;
if (r->zebra_npts == 0) {
if (py < y + h - 1) put_clip(ix, py, iw, "Nenhum sinal automatico forte.", LAP_ATTR(C_MUTED, C_BG));
} else {
for (int i = 0; i < r->zebra_npts && py < y + h - 1; i++, py++) {
char pb[42];
snprintf(pb, sizeof(pb), "+ %s", r->zebra_pts[i]);
put_clip(ix, py, iw, pb, LAP_ATTR(C_CYAN, C_BG));
}
}
}
​static void draw_box_zebra_btns(int x, int y, int w, int h)
{
lap_box(x, y, w, h, "SINAIS EXTRAS (-3% FAV)", LAP_ATTR(C_YELLOW, C_BG));
int ix = x + 1, iw = w - 2, iy = y + 1, ih = h - 2;
if (ih < 4) return;
​int rh   = (ih >= 11) ? 2 : 1;
int step = (ih >= 11) ? 3 : ((ih >= 7) ? 2 : 1);
int sy   = iy + (ih - (3 * step + rh)) / 2;
if (sy < iy) sy = iy;
​for (int i = 0; i < 4; i++) {
int ry = sy + i * step;
if (ry >= y + h - 1) break;
bool on = (S.m.zebra_flags & (1u << i)) != 0;
char lb[30];
snprintf(lb, sizeof(lb), "[%c] %s", on ? 'X' : ' ', K_ZEBRA_LBL[i]);
draw_pill(ix, ry, iw, rh, BTN_ZEB_TOGGLE, i, lb,
on ? LAP_BLACK : C_MUTED, on ? LAP_YELLOW : LAP_BLUE);
}
}
​static void draw_tab_zebra(int top_y, bool land)
{
if (S.pred_dirty) compute_prediction();
int body_h = S.R - top_y;
if (body_h < 8) return;
​int act_h = (body_h >= 15) ? 3 : 2;
int ch    = body_h - act_h;
​if (land) {
int lw = (S.C - 3) / 2;
int rx = 1 + lw + 1;
int rw = S.C - 1 - rx;
draw_box_zebra_radar(1, top_y, lw, ch);
draw_box_zebra_btns(rx, top_y, rw, ch);
} else {
int h1 = (ch * 54) / 100;
if (h1 < 6) h1 = 6;
int h2 = ch - h1;
draw_box_zebra_radar(1, top_y, S.C - 2, h1);
draw_box_zebra_btns(1, top_y + h1, S.C - 2, h2);
}
​int ay = top_y + ch;
int w1 = (S.C - 3) / 2;
int w2 = (S.C - 2) - w1 - 1;
draw_pill(1, ay, w1, act_h, BTN_ZEB_CLEAR, 0, "ZERAR SINAIS", C_WHITE, LAP_BLUE);
draw_pill(1 + w1 + 1, ay, w2, act_h, BTN_ZEB_BACK, 0, "VER PREVISAO", LAP_BLACK, LAP_GREEN);
}
​/* ============================================================================
​ABA 4: HISTORICO SALVO + EXPORTACAO CSV
​============================================================================ */
​static void draw_tab_hist(int top_y, bool land)
{
(void)land;
int body_h = S.R - top_y;
if (body_h < 8) return;
​int act_h = (body_h >= 15) ? 3 : 2;
int bh    = body_h - act_h;
​char title[28];
snprintf(title, sizeof(title), "HISTORICO (%u/%d)", (unsigned)S.hist.count, MAX_HIST);
lap_box(1, top_y, S.C - 2, bh, title, LAP_ATTR(C_FRAME, C_BG));
​int ix = 2, iw = S.C - 4, iy = top_y + 1, ih = bh - 2;
int vis = ih / 3;
if (vis < 1) vis = 1;
​if (S.hist_top > (int)S.hist.count - vis) S.hist_top = (int)S.hist.count - vis;
if (S.hist_top < 0) S.hist_top = 0;
​if (S.hist.count == 0) {
put_center(ix, iy + ih / 2, iw, "Nenhuma analise salva ainda.", LAP_ATTR(C_MUTED, C_BG));
} else {
for (int k = 0; k < vis; k++) {
int idx = S.hist_top + k;
if (idx >= (int)S.hist.count) break;
const hist_entry_t *e = &S.hist.items[idx];
int ry = iy + k * 3;
if (ry + 1 >= top_y + bh - 1) break;
​int tiplen = (int)strlen(e->tip);
if (tiplen > iw) tiplen = iw;
if (iw - tiplen - 1 > 0) {
put_clip(ix, ry, iw - tiplen - 1, e->match_lbl, LAP_ATTR(C_WHITE, C_BG));
}
put_clip(ix + iw - tiplen, ry, tiplen, e->tip, LAP_ATTR(C_YELLOW, C_BG));
​char l2[48];
snprintf(l2, sizeof(l2), "1:%u%% X:%u%% 2:%u%% | %ux%u [%s]",
(unsigned)e->p1, (unsigned)e->px, (unsigned)e->p2,
(unsigned)e->sh, (unsigned)e->sa, e->tag);
put_clip(ix, ry + 1, iw, l2, LAP_ATTR(C_CYAN, C_BG));
if (ry + 2 < top_y + bh - 1) lap_hline(ix, ry + 2, iw, '-', LAP_ATTR(LAP_BLUE, C_BG));
}
}
​int ay = top_y + bh;
int ax = 1;
int tot = S.C - 2;
static const char *const k_hlbl[4] = { "SOBE", "DESCE", "CSV SD", "LIMPAR" };
static const uint8_t k_hid[4]  = { BTN_HIST_UP, BTN_HIST_DOWN, BTN_HIST_CSV, BTN_HIST_CLEAR };
static const uint8_t k_hbg[4]  = { LAP_BLUE, LAP_BLUE, LAP_GREEN, LAP_RED };
static const uint8_t k_hfg[4]  = { C_WHITE, C_WHITE, LAP_BLACK, C_WHITE };
​for (int i = 0; i < 4; i++) {
int sw = (1 + tot - ax) / (4 - i);
int bw = sw - ((i < 3) ? 1 : 0);
draw_pill(ax, ay, bw, act_h, k_hid[i], 0, k_hlbl[i], k_hfg[i], k_hbg[i]);
ax += sw;
}
}
​/* ============================================================================
​ACOES E EVENTOS (TOQUE E TECLAS FISICAS)
​============================================================================ */
​static void step_field(int field, int dir)
{
switch (field) {
case FLD_HOME_GF:  S.m.home_gf_x100 = (int16_t)clamp_int(S.m.home_gf_x100 + dir * 10, 0, 600); break;
case FLD_HOME_GA:  S.m.home_ga_x100 = (int16_t)clamp_int(S.m.home_ga_x100 + dir * 10, 0, 600); break;
case FLD_AWAY_GF:  S.m.away_gf_x100 = (int16_t)clamp_int(S.m.away_gf_x100 + dir * 10, 0, 600); break;
case FLD_AWAY_GA:  S.m.away_ga_x100 = (int16_t)clamp_int(S.m.away_ga_x100 + dir * 10, 0, 600); break;
case FLD_HOME_XG:  S.m.home_xg_x100 = (int16_t)clamp_int(S.m.home_xg_x100 + dir * 10, 0, 500); break;
case FLD_AWAY_XG:  S.m.away_xg_x100 = (int16_t)clamp_int(S.m.away_xg_x100 + dir * 10, 0, 500); break;
case FLD_HOME_SOT: S.m.home_sot_x10 = (int16_t)clamp_int(S.m.home_sot_x10 + dir * 5,  0, 200); break;
case FLD_AWAY_SOT: S.m.away_sot_x10 = (int16_t)clamp_int(S.m.away_sot_x10 + dir * 5,  0, 200); break;
default: return;
}
S.pred_dirty = true;
save_prefs();
}
​static void save_current_to_history(void)
{
if (S.pred_dirty) compute_prediction();
​hist_entry_t e;
memset(&e, 0, sizeof(e));
snprintf(e.match_lbl, sizeof(e.match_lbl), "%.10s x %.10s", S.m.home_name, S.m.away_name);
e.p1 = (uint8_t)S.pred.pct1;
e.px = (uint8_t)S.pred.pctx;
e.p2 = (uint8_t)S.pred.pct2;
e.sh = S.pred.top3[0].h;
e.sa = S.pred.top3[0].a;
snprintf(e.tip, sizeof(e.tip), "%s", S.pred.lot_lbl);
​int pos = 0;
char tb[12];
tb[0] = '\0';
if (S.pred.used_xg || S.pred.used_sot) {
pos += snprintf(tb + pos, sizeof(tb) - (size_t)pos, "xG");
}
if (S.pred.used_odds && pos < 9) {
pos += snprintf(tb + pos, sizeof(tb) - (size_t)pos, "%sOD", pos ? "+" : "");
}
if (S.pred.brake_pp > 0 && pos < 9) {
pos += snprintf(tb + pos, sizeof(tb) - (size_t)pos, "%sZB", pos ? "+" : "");
}
if (pos == 0) snprintf(tb, sizeof(tb), "EST");
snprintf(e.tag, sizeof(e.tag), "%s", tb);
​int shift = (S.hist.count < MAX_HIST) ? (int)S.hist.count : (MAX_HIST - 1);
for (int i = shift; i > 0; i--) {
S.hist.items[i] = S.hist.items[i - 1];
}
S.hist.items[0] = e;
if (S.hist.count < MAX_HIST) S.hist.count++;
S.hist_top = 0;
​save_hist_store();
if (export_all_hist_csv()) show_toast("Salvo no Historico + SD CSV!");
else                       show_toast("Salvo no Historico (SD ausente)");
}
​static bool handle_btn(const btn_rect_t *b)
{
if (b->id == BTN_EXIT) {
save_prefs();
request_exit_app();
return true;
}
​/* Eventos do teclado grande sob demanda */
if (S.kb.open) {
if (b->id == BTN_KB_CHAR)   { kb_push_char((char)b->arg); return true; }
if (b->id == BTN_KB_DEL)    { if (S.kb.len > 0) S.kb.buf[--S.kb.len] = '\0'; return true; }
if (b->id == BTN_KB_CLEAR)  { S.kb.len = 0; S.kb.buf[0] = '\0'; return true; }
if (b->id == BTN_KB_CANCEL) { S.kb.open = false; return true; }
if (b->id == BTN_KB_OK)     { kb_confirm(); return true; }
return true;
}
​/* Navegacao de abas */
if (b->id == BTN_TAB_SET) {
S.tab = (uint8_t)clamp_int(b->arg, 0, 3);
if (S.tab == TAB_PREVISAO || S.tab == TAB_ZEBRA) compute_prediction();
return true;
}
​/* Aba PARTIDA */
if (b->id == BTN_EDIT_FIELD)    { open_kb_field((uint8_t)b->arg); return true; }
if (b->id == BTN_STEP_DEC)      { step_field(b->arg, -1); return true; }
if (b->id == BTN_STEP_INC)      { step_field(b->arg, +1); return true; }
if (b->id == BTN_CTX_SET)       { S.m.context = (uint8_t)clamp_int(b->arg, 0, 3); S.pred_dirty = true; save_prefs(); return true; }
if (b->id == BTN_MOM_H_SET)     { S.m.home_mom = (int8_t)clamp_int(b->arg, -2, 2); S.pred_dirty = true; save_prefs(); return true; }
if (b->id == BTN_MOM_A_SET)     { S.m.away_mom = (int8_t)clamp_int(b->arg, -2, 2); S.pred_dirty = true; save_prefs(); return true; }
if (b->id == BTN_SQ_H_SET)      { S.m.home_squad = (uint8_t)clamp_int(b->arg, 0, 2); S.pred_dirty = true; save_prefs(); return true; }
if (b->id == BTN_SQ_A_SET)      { S.m.away_squad = (uint8_t)clamp_int(b->arg, 0, 2); S.pred_dirty = true; save_prefs(); return true; }
if (b->id == BTN_FG_SET)        { S.m.first_goal = (uint8_t)clamp_int(b->arg, 0, 2); S.pred_dirty = true; save_prefs(); return true; }
​if (b->id == BTN_H2H_H_DEC)     { if (S.m.h2h_h > 0) S.m.h2h_h--; S.pred_dirty = true; save_prefs(); return true; }
if (b->id == BTN_H2H_H_INC)     { if (S.m.h2h_h < 25) S.m.h2h_h++; S.pred_dirty = true; save_prefs(); return true; }
if (b->id == BTN_H2H_D_DEC)     { if (S.m.h2h_d > 0) S.m.h2h_d--; S.pred_dirty = true; save_prefs(); return true; }
if (b->id == BTN_H2H_D_INC)     { if (S.m.h2h_d < 25) S.m.h2h_d++; S.pred_dirty = true; save_prefs(); return true; }
if (b->id == BTN_H2H_A_DEC)     { if (S.m.h2h_a > 0) S.m.h2h_a--; S.pred_dirty = true; save_prefs(); return true; }
if (b->id == BTN_H2H_A_INC)     { if (S.m.h2h_a < 25) S.m.h2h_a++; S.pred_dirty = true; save_prefs(); return true; }
​if (b->id == BTN_INP_LIMPAR)    { set_default_match(true); save_prefs(); show_toast("Partida limpa!"); return true; }
if (b->id == BTN_INP_SET_PAGE)  { S.inp_page = (uint8_t)clamp_int(b->arg, 0, 2); return true; }
if (b->id == BTN_INP_PREV_PAGE) { if (S.inp_page > 0) S.inp_page--; return true; }
if (b->id == BTN_INP_NEXT_PAGE) { if (S.inp_page < 2) S.inp_page++; return true; }
if (b->id == BTN_INP_CALC)      { compute_prediction(); S.tab = TAB_PREVISAO; return true; }
if (b->id == BTN_ODDS_CLR) {
S.m.odd1_x100 = 0; S.m.oddx_x100 = 0; S.m.odd2_x100 = 0;
S.pred_dirty = true;
save_prefs();
show_toast("Odds zeradas (100% estatistico)");
return true;
}
​/* Aba PREVISAO */
if (b->id == BTN_RES_EDITAR)    { S.tab = TAB_PARTIDA; return true; }
if (b->id == BTN_RES_ZEBRA)     { compute_prediction(); S.tab = TAB_ZEBRA; return true; }
if (b->id == BTN_RES_SALVAR)    { save_current_to_history(); return true; }
​/* Aba ZEBRA */
if (b->id == BTN_ZEB_TOGGLE) {
int bit = clamp_int(b->arg, 0, 3);
S.m.zebra_flags ^= (uint8_t)(1u << bit);
S.pred_dirty = true;
save_prefs();
compute_prediction();
return true;
}
if (b->id == BTN_ZEB_CLEAR) {
S.m.zebra_flags = 0;
S.pred_dirty = true;
save_prefs();
compute_prediction();
show_toast("Sinais extras zerados");
return true;
}
if (b->id == BTN_ZEB_BACK) {
compute_prediction();
S.tab = TAB_PREVISAO;
return true;
}
​/* Aba HIST. */
if (b->id == BTN_HIST_UP)       { if (S.hist_top > 0) S.hist_top--; return true; }
if (b->id == BTN_HIST_DOWN)     { if (S.hist_top + 1 < (int)S.hist.count) S.hist_top++; return true; }
if (b->id == BTN_HIST_CSV) {
if (export_all_hist_csv()) show_toast("Exportado: /sdcard/previsao_1x2.csv");
else                       show_toast("Erro: cartao SD nao montado");
return true;
}
if (b->id == BTN_HIST_CLEAR) {
S.hist.count = 0;
S.hist_top = 0;
save_hist_store();
show_toast("Historico limpo");
return true;
}
​return false;
}
​/* ============================================================================
​CICLO DE VIDA DO APP LAKESHARK
​============================================================================ */
​static void app_enter(void)
{
memset(&S, 0, sizeof(S));
load_prefs();
compute_prediction();
lap_hold_rotation(false);
}
​static void app_leave(void)
{
save_prefs();
lap_hold_rotation(false);
}
​static void app_draw(void)
{
S.C = lap_cols();
S.R = lap_rows();
S.nbtns = 0;
​bool land = is_landscape();
​if (S.kb.open) {
draw_kb_overlay(land);
return;
}
​lap_clear(LAP_ATTR(C_WHITE, C_BG));
draw_header(S.C);
int top_y = draw_tabs(S.C, land);
​if (S.tab == TAB_PARTIDA)       draw_tab_partida(top_y, land);
else if (S.tab == TAB_PREVISAO) draw_tab_previsao(top_y, land);
else if (S.tab == TAB_ZEBRA)    draw_tab_zebra(top_y, land);
else                            draw_tab_hist(top_y, land);
​if (S.toast[0] && (int32_t)(S.toast_until - lap_millis()) > 0) {
int ty = S.R - 1;
lap_fill(1, ty, S.C - 2, 1, ' ', LAP_ATTR(LAP_BLACK, LAP_YELLOW));
put_center(1, ty, S.C - 2, S.toast, LAP_ATTR(LAP_BLACK, LAP_YELLOW));
}
}
​static bool app_touch(int col, int row)
{
uint32_t now = lap_millis();
if (now - S.last_tap_ms < 160u) return true;
​for (int i = S.nbtns - 1; i >= 0; i--) {
const btn_rect_t *b = &S.btns[i];
if (col >= b->x && col < b->x + b->w && row >= b->y && row < b->y + b->h) {
S.last_tap_ms = now;
return handle_btn(b);
}
}
return true;
}
​static bool app_key(lap_key_t key, char ch)
{
if (S.kb.open) {
if (key == LAP_KEY_BACK || ch == 27) { S.kb.open = false; return true; }
if (key == LAP_KEY_ENTER) { kb_confirm(); return true; }
if (ch == '\b' || ch == 127) {
if (S.kb.len > 0) S.kb.buf[--S.kb.len] = '\0';
return true;
}
if (ch >= 32 && ch <= 126) {
if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
kb_push_char(ch);
return true;
}
return true;
}
​if (key == LAP_KEY_BACK || ch == 27) {
save_prefs();
return false; /* Devolve ao menu principal do LakeShark */
}
if (key == LAP_KEY_LEFT && S.tab > 0) {
S.tab--;
S.pred_dirty = true;
return true;
}
if (key == LAP_KEY_RIGHT && S.tab < 3) {
S.tab++;
S.pred_dirty = true;
return true;
}
if (S.tab == TAB_PARTIDA && key == LAP_KEY_UP && S.inp_page > 0) {
S.inp_page--;
return true;
}
if (S.tab == TAB_PARTIDA && key == LAP_KEY_DOWN && S.inp_page < 2) {
S.inp_page++;
return true;
}
if (key == LAP_KEY_ENTER) {
compute_prediction();
S.tab = TAB_PREVISAO;
return true;
}
return false;
}
​/* Icone 20x18 (1X2 estilizado) para o menu do LakeShark */
LAP_ICON_PX("....................",
".bbbbbbbbbbbbbbbbbb.",
".b................b.",
".b..ff..e..e..fff.b.",
".b...f..e..e....f.b.",
".b...f...ee...fff.b.",
".b...f..e..e..f...b.",
".b..fff.e..e..fff.b.",
".b................b.",
".b..aaaaaaaaaaaa..b.",
".b..aaaaaaaaa.....b.",
".b................b.",
".b..eeeeeeeee.....b.",
".b..eeeee.........b.",
".b................b.",
".b..cccccccc......b.",
".bbbbbbbbbbbbbbbbbb.",
"....................");
​LAP_APP(
.id      = APP_ID,
.name    = "Previsao 1X2",
.sub     = "Poisson, xG, Odds e Zebra",
.version = APP_VERSION,
.author  = "LakeShark",
.icon    = 0,
.color   = LAP_CYAN,
.flags   = 0,
.enter   = app_enter,
.leave   = app_leave,
.draw    = app_draw,
.key     = app_key,
.touch   = app_touch
);
