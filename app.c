/* SPDX-License-Identifier: MPL-2.0 */
/* MPETEST: a one-oscillator synth that shows whether an MPE / MPE+ controller (an Osmose) gets through to the FM-1.
 *
 *   press      (channel pressure)  -> volume
 *   aftertouch (CC74)              -> brightness: the oscillator goes from a sine to a sawtooth
 *   bend       (pitch bend)        -> pitch
 * Each MIDI channel is one voice. No envelope, filter or effects: what you hear is what the key sends.
 *
 * Pages (SEL, or turn SELECT; HOME: the first): KEY, CHECK, LOG.   PLAY: start the test again.   REC: hold the log.
 * K1 the bend range   K2 CC87 used or ignored (MPE+'s fine bits)   K3 smoothing   K4 USB port: device or host */
#include "fastmath.h"
#include "mpe_in.h"

#define FS 44100.0f
#define NV 17                            /* 16 MIDI channels, and the FM-1's own keys */
#define LOCAL 16

/* ---------------------------------------------------------------------------------------- settings --- */
static const uint8_t RANGES[] = {0, 1, 2, 12, 24, 48, 96};          /* 0: AUTO, what the controller says, else 48 */
static const uint8_t SMOOTH[] = {0, 2, 5, 10, 20, 50};              /* ms */
static struct { uint8_t range, use87, smooth, host; } set = {0, 1, 2, 0};

/* ------------------------------------------------------------------------------------------- MIDI --- */
static mpe_t M;                          /* written by the audio interrupt; the screen reads it */
static struct { uint8_t on, note, vel, prs; } own;                  /* the FM-1's own keys: the last one pressed */
#define LOGN 64u
static struct { uint32_t pkt; uint8_t port; } lg[LOGN];
static volatile uint32_t lg_w, midi_count;
static volatile uint8_t lg_hold, retest_req, last_port;

static void midi_in(void)                /* audio interrupt */
{
    uint32_t pkt;
    int port;
    if (retest_req) {
        mpe_test_restart(&M);
        retest_req = 0;
    }
    M.use87 = set.use87;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu;
        if (st < 0x80u || st >= 0xF0u) continue;                    /* clock, active sensing */
        mpe_in(&M, (int)st, (int)(pkt >> 16 & 0x7Fu), (int)(pkt >> 24 & 0x7Fu));
        midi_count++;
        last_port = (uint8_t)port;
        if (!lg_hold) {
            lg[lg_w % LOGN].pkt = pkt;
            lg[lg_w % LOGN].port = (uint8_t)port;
            lg_w++;
        }
    }
    if (plat_usb_lost()) mpe_all_off(&M);
}

/* ------------------------------------------------------------------------------------------ sound --- */
static struct { float ph, amp, bright, semi; uint8_t was_on; } V[NV];

static int bend_range(void) { return set.range ? RANGES[set.range] : M.range; }
static float bend_semi(int ch)           /* semitones, the Master's added for a Member */
{
    float b = (float)M.c[ch].bend * (1.0f / (float)MPE_BEND1);
    if (ch == 0) return b * (float)M.master_range;
    return b * (float)bend_range() + (float)M.c[0].bend * (1.0f / (float)MPE_BEND1) * (float)M.master_range;
}
static float blep(float t, float dt)     /* the sawtooth's step, rounded (PolyBLEP) */
{
    if (t < dt) { t = t / dt; return t + t - t * t - 1.0f; }
    if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
    return 0.0f;
}

static void voice(int v, float *mix, uint32_t n)
{
    int on, note;
    float amp, bright, semi, k, inc, a = V[v].amp, b = V[v].bright, ph = V[v].ph;
    uint32_t i;
    if (v == LOCAL) {
        on = own.on; note = own.note; semi = (float)note;
        amp = (float)own.vel * (1.0f / 127.0f);
        bright = (float)own.prs * (1.0f / 127.0f);
    } else {
        const mpe_ch_t *c = &M.c[v];
        on = c->on; note = c->note; semi = (float)note + bend_semi(v);
        /* no pressure has ever come (a plain keyboard, or a fault to be found): velocity, so that it still sounds */
        amp = v && M.press_max ? (float)c->press * (1.0f / (float)MPE_MAX14) : (float)c->vel * (1.0f / 127.0f);
        bright = (float)c->timbre * (1.0f / (float)MPE_MAX14);
    }
    amp *= amp;                          /* the ear's scale, nearly */
    if (!on) {
        amp = 0.0f;
        semi = V[v].semi;                /* the release keeps its pitch */
        bright = b;
        if (a < 0.0001f) { V[v].amp = 0.0f; V[v].was_on = 0; return; }
    } else if (!V[v].was_on) {           /* a new note does not glide from the last one */
        if (a < 0.0001f) { ph = 0.0f; b = bright; }
        V[v].semi = semi;
        V[v].was_on = 1;
    }
    /* smoothing: a block's glide for the pitch, K3's time (at least 1 ms, against clicks) for the rest */
    {
        float ms = set.smooth ? (float)SMOOTH[set.smooth] : 1.0f;
        k = 1.0f - fm_expf(-1.0f / (ms * 0.001f * FS));
        if (on) {
            float kb = set.smooth ? 1.0f - fm_expf(-(float)n / (ms * 0.001f * FS)) : 1.0f;
            V[v].semi += (semi - V[v].semi) * kb;
        }
    }
    inc = 440.0f / FS * fm_exp2f((V[v].semi - 69.0f) * (1.0f / 12.0f));
    if (inc > 0.45f) inc = 0.45f;
    for (i = 0; i < n; i++) {
        float s, w;
        a += (amp - a) * k;
        b += (bright - b) * k;
        s = fm_sin_turns(ph);
        w = 2.0f * ph - 1.0f - blep(ph, inc);
        mix[i] += (s + (w * 0.7f - s) * b) * a;
        ph += inc;
        if (ph >= 1.0f) ph -= 1.0f;
    }
    V[v].amp = a; V[v].bright = b; V[v].ph = ph;
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    static float mix[APP_BLOCK], gain_now;
    float gain = (float)master_q12 * (7000000.0f / 4096.0f);
    uint32_t i;
    int v;
    midi_in();
    for (i = 0; i < n; i++) mix[i] = 0.0f;
    for (v = 0; v < NV; v++) voice(v, mix, n);
    for (i = 0; i < n; i++) {
        int32_t s;
        gain_now += (gain - gain_now) * 0.004f;
        s = (int32_t)(fm_tanhf(mix[i] * 0.35f) * gain_now);
        lr[2 * i] = s;
        lr[2 * i + 1] = s;
    }
}

void app_panic(void)
{
    int v;
    mpe_all_off(&M);
    own.on = 0;
    for (v = 0; v < NV; v++) V[v].amp = 0.0f;
}
void app_init(void) { mpe_reset(&M); }

/* ------------------------------------------------------------------------------------------- text --- */
static void cat(char *d, const char *s) { while (*d) d++; while (*s) *d++ = *s++; *d = 0; }
static void catn(char *d, int32_t v)
{
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    while (*d) d++;
    if (v < 0) *d++ = '-';
    do { t[n++] = (char)('0' + u % 10u); u /= 10u; } while (u);
    while (n) *d++ = t[--n];
    *d = 0;
}
static void cat_semi(char *d, float s)   /* +1.25 */
{
    int32_t c = (int32_t)(s * 100.0f + (s < 0.0f ? -0.5f : 0.5f)), a = c < 0 ? -c : c;
    char t[3];
    cat(d, c < 0 ? "-" : "+");
    catn(d, a / 100);
    cat(d, ".");
    t[0] = (char)('0' + a / 10 % 10); t[1] = (char)('0' + a % 10); t[2] = 0;
    cat(d, t);
}
static void cat_note(char *d, int note)
{
    static const char *const N[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    cat(d, N[note % 12]);
    catn(d, note / 12 - 1);
}
static void cat_hex(char *d, uint32_t b)
{
    static const char H[] = "0123456789ABCDEF";
    char t[3];
    t[0] = H[b >> 4 & 15u]; t[1] = H[b & 15u]; t[2] = 0;
    cat(d, t);
}

/* --------------------------------------------------------------------------------------------- UI --- */
enum { PG_KEY, PG_CHECK, PG_LOG, NPG };
static struct {
    char msg[2][24];
    uint32_t msg_until, keys, btn, drawn, rate_t, rate_n, rate;
    uint8_t page, own_key, dirty;
} ui;
#define C_OK RGB(80, 220, 120)
#define C_BAD RGB(255, 90, 70)
#define C_PRS RGB(255, 184, 70)
#define C_TMB RGB(120, 210, 255)
#define C_BND RGB(205, 150, 255)

void app_say(const char *a, const char *b)
{
    int i;
    char t[48];
    for (i = 0; i < 23 && a && a[i]; i++) ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 23 && b && b[i]; i++) ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1300u;
    ui.dirty = 1;
    if (ann_on()) {
        t[0] = 0;
        cat(t, ui.msg[0]); cat(t, " "); cat(t, ui.msg[1]);
        ann_say(t, 0, ANN_NOW);
    }
}

static const char *verdict_text(int v, const char **what)
{
    switch (v) {
    case V_WAIT: *what = "Play a key on the Osmose"; return "WAITING FOR NOTES";
    case V_CH1: *what = "Osmose: Ext MIDI > config > mpe"; return "NOT MPE: ALL ON CH 1";
    case V_DOUBLED: *what = "Two Osmose ports arrive: use one"; return "EACH NOTE COMES TWICE";
    case V_SHARED: *what = "One channel got two notes at once"; return "NOTES SHARE A CHANNEL";
    case V_MPE: *what = "7-bit press and CC74: no CC87 came"; return "MPE WORKS";
    case V_MPE_PLUS: *what = "CC87 adds the fine bits"; return "MPE+ WORKS";
    default: break;
    }
    if (!mpe_moved(&M)) *what = "Now wiggle a key sideways";
    else if (!M.press_max) *what = "Now press a key slowly";
    else if (!M.timbre_max) *what = "Now push deep into the key";
    else if (M.chord < 2) *what = "Now hold two keys at once";
    else *what = "Now let go";
    return "SO FAR SO GOOD";
}
static uint16_t verdict_colour(int v) { return v >= V_MPE ? C_OK : v == V_CH1 || v == V_DOUBLED || v == V_SHARED ? C_BAD : C_HI; }

static void step(uint8_t *v, int32_t e, int32_t top) { *v = (uint8_t)clamp((int32_t)*v + e, 0, top); }
static void set_text(int k, char *t)
{
    t[0] = 0;
    switch (k) {
    case 0: if (set.range) { cat(t, "+-"); catn(t, RANGES[set.range]); } else cat(t, "AUTO"); break;
    case 1: cat(t, set.use87 ? "USED" : "IGNORED"); break;
    case 2: if (set.smooth) { catn(t, SMOOTH[set.smooth]); cat(t, " MS"); } else cat(t, "OFF"); break;
    default: cat(t, !set.host ? "DEVICE" : plat_usb_host_state() == USBH_CONNECTED ? "HOST OK" : "HOST..."); break;
    }
}
static const char *const SETN[4] = {"BEND", "CC87", "SMOOTH", "USB"};

static void page_to(int p) { ui.page = (uint8_t)((p + NPG) % NPG); ui.dirty = 1; }
static void input(void)
{
    uint32_t keys, btn = plat_buttons(), hit = btn & ~ui.btn, k;
    int32_t e;
    char t[16];
    touch_poll();
    keys = touch_keys();
    for (k = 0; k < NKEYS; k++) {        /* the FM-1's own keys: the sound works, with or without MIDI */
        uint32_t bit = 1u << k;
        if ((keys & bit) && !(ui.keys & bit)) {
            own.on = 0;
            own.note = (uint8_t)(53u + k); own.vel = touch_vel(k); own.prs = 0;
            own.on = 1;
            ui.own_key = (uint8_t)k;
        } else if (!(keys & bit) && (ui.keys & bit) && k == ui.own_key) {
            own.on = 0;
        }
    }
    if (own.on) own.prs = touch_pressure(ui.own_key);
    if (hit >> B_SEL & 1u) page_to(ui.page + 1);
    if (hit >> B_HOME & 1u) page_to(PG_KEY);
    if (hit >> B_PLAY & 1u) { retest_req = 1; app_say("TEST", "RESTARTED"); }
    if (hit >> B_REC & 1u) { lg_hold = !lg_hold; app_say("LOG", lg_hold ? "HELD" : "RUNNING"); }
    if ((e = plat_enc(EN_SELECT)) != 0) page_to(ui.page + (e > 0 ? 1 : -1));
    for (k = 0; k < 4u; k++) {
        if ((e = plat_enc(EN_K1 + (int)k)) == 0) continue;
        if (k == 0) step(&set.range, e, (int32_t)sizeof RANGES - 1);
        else if (k == 1) set.use87 = e > 0;
        else if (k == 2) step(&set.smooth, e, (int32_t)sizeof SMOOTH - 1);
        else if (set.host != (e > 0)) { set.host = e > 0; plat_usb_host(set.host); }
        set_text((int)k, t);
        app_say(SETN[k], t);
    }
    ui.keys = keys;
    ui.btn = btn;
    plat_glow(1);
    plat_leds(btn | (lg_hold ? 1u << B_REC : 0u), keys);
}
void app_input_only(void) { input(); }

static void text_r(int32_t x, int32_t y, const felucca_font_t *f, const char *s, uint16_t c) { cv_text(x - text_w(f, s), y, f, s, c); }

/* a value's row: its name, its bar, its number */
static void bar(int32_t y, const char *name, const char *msg, const char *val, float v, int bipolar, uint16_t col)
{
    int32_t w = (int32_t)(fm_clampf(v, -1.0f, 1.0f) * (bipolar ? 114.0f : 228.0f));
    cv_text(6, y, &FONT_XS, name, col);
    cv_text(6 + text_w(&FONT_XS, name) + 6, y, &FONT_XS, msg, C_GRAY);
    text_r(234, y, &FONT_XS, val, C_WHITE);
    cv_rect(6, y + 15, 228, 10, C_LINE);
    if (bipolar) {
        if (w >= 0) cv_rect(120, y + 15, w, 10, col);
        else cv_rect(120 + w, y + 15, -w, 10, col);
        cv_rect(120, y + 13, 1, 14, C_WHITE);
    } else {
        cv_rect(6, y + 15, w, 10, col);
    }
}

static void draw_key(void)
{
    const mpe_ch_t *c = &M.c[M.focus];
    char t[32];
    int i;
    float s = bend_semi(M.focus);
    cv_begin(240, 128, C_BLACK);
    t[0] = 0;
    if (midi_count) cat_note(t, c->note); else cat(t, "--");
    cv_text(6, 0, &FONT_B, t, c->on ? C_WHITE : C_DIM);
    t[0] = 0;
    cat(t, "CH "); catn(t, M.focus + 1); cat(t, "   VEL "); catn(t, c->vel); cat(t, "   REL "); catn(t, c->rel);
    text_r(234, 4, &FONT_XS, t, C_GRAY);
    t[0] = 0; catn(t, c->press); cat(t, " / 16256");
    bar(26, "PRESS", "volume", t, (float)c->press / (float)MPE_MAX14, 0, C_PRS);
    t[0] = 0; catn(t, c->timbre); cat(t, " / 16256");
    bar(60, "AFTERTOUCH", "CC74, brightness", t, (float)c->timbre / (float)MPE_MAX14, 0, C_TMB);
    /* the bar is a whole tone each way: an Osmose bends by about a semitone unless told otherwise */
    t[0] = 0; cat_semi(t, s); cat(t, " semi");
    bar(94, "BEND", "", t, s * 0.5f, 1, C_BND);
    cv_blit(0, 28);
    /* the sixteen channels: press, aftertouch and bend of each, bright while its note sounds */
    cv_begin(240, 44, C_BLACK);
    for (i = 0; i < 16; i++) {
        const mpe_ch_t *q = &M.c[i];
        int32_t x = 5 + i * 14 + (i > 0 ? 6 : 0), h = q->press * 26 / MPE_MAX14, g = q->timbre * 26 / MPE_MAX14;
        int32_t b = clamp((int32_t)(bend_semi(i) * 3.0f), -6, 6);
        cv_rect(x, 0, 12, 26, C_LINE);
        cv_rect(x, 26 - h, 6, h, q->on ? C_PRS : C_DIM);
        cv_rect(x + 6, 26 - g, 6, g, q->on ? C_TMB : C_DIM);
        cv_rect(x + 5 + b, 28, 2, 4, q->on ? C_BND : C_DIM);
        t[0] = 0;
        catn(t, i + 1);
        cv_text(x + 6 - text_w(&FONT_XS, t) / 2, 32, &FONT_XS, t, q->on ? C_WHITE : C_DIM);
    }
    cv_blit(0, 160);
}

static void check(int row, const char *name, int state, const char *val)    /* 1 seen, 0 not yet, -1 wrong */
{
    int32_t y = row * 19;
    cv_rect(6, y + 3, 9, 9, state > 0 ? C_OK : state < 0 ? C_BAD : C_LINE);
    cv_text(22, y, &FONT_XS, name, state ? C_WHITE : C_GRAY);
    text_r(234, y, &FONT_XS, val, state < 0 ? C_BAD : state ? C_HI : C_DIM);
}
static void draw_check(void)
{
    char t[40];
    cv_begin(240, 134, C_BLACK);
    t[0] = 0; catn(t, (int32_t)M.n[K_NOTE]); cat(t, " on, "); catn(t, (int32_t)M.n[K_OFF]); cat(t, " off");
    if (M.ch1_notes) { cat(t, ", ch1 "); catn(t, (int32_t)M.ch1_notes); }
    check(0, "Notes", M.n[K_NOTE] ? 1 : M.ch1_notes ? -1 : 0, t);
    t[0] = 0;
    if (M.doubled) { catn(t, (int32_t)M.doubled); cat(t, " doubled"); }
    else if (M.shared) { catn(t, (int32_t)M.shared); cat(t, " shared"); }
    else { catn(t, M.chord); cat(t, " at once"); }
    check(1, "A channel each", M.doubled || M.shared ? -1 : M.chord >= 2, t);
    t[0] = 0; catn(t, (int32_t)M.n[K_BEND]); cat(t, " msgs");
    check(2, "Bend", mpe_moved(&M), t);
    t[0] = 0; cat(t, "max "); catn(t, M.press_max * 100 / MPE_MAX14); cat(t, "%");
    check(3, "Press (ch pressure)", M.press_max > 0, t);
    t[0] = 0; cat(t, "max "); catn(t, M.timbre_max * 100 / MPE_MAX14); cat(t, "%");
    check(4, "Aftertouch (CC74)", M.timbre_max > 0, t);
    t[0] = 0;
    if (M.n[K_CC87]) {
        cat(t, "B "); catn(t, (int32_t)M.used87[0]); cat(t, " P "); catn(t, (int32_t)M.used87[1]);
        cat(t, " A "); catn(t, (int32_t)M.used87[2]);
        if (M.stray87) { cat(t, " ?"); catn(t, (int32_t)M.stray87); }
    } else {
        cat(t, "none: plain MPE");
    }
    check(5, "MPE+ (CC87)", M.n[K_CC87] > 0, t);
    t[0] = 0; cat(t, "+-"); catn(t, bend_range());
    cat(t, set.range ? " set by K1" : M.range_told ? " from the Osmose" : " assumed");
    check(6, "Bend range", 1, t);
    cv_blit(0, 68);
}

static void draw_log(void)
{
    static const char *const P[NPORTS] = {"USB", "BLE", "TRS"};
    uint32_t w = lg_w, i;
    char t[48];
    cv_begin(240, 134, C_BLACK);
    for (i = 0; i < 8u && i < w; i++) {
        uint32_t p = lg[(w - 1u - i) % LOGN].pkt, st = p >> 8 & 0xFFu, d1 = p >> 16 & 0x7Fu, d2 = p >> 24 & 0x7Fu;
        int32_t y = 118 - (int32_t)i * 16;
        uint16_t c = C_WHITE;
        t[0] = 0;
        cat_hex(t, st); cat(t, " "); cat_hex(t, d1);
        if ((st & 0xF0u) != 0xD0u && (st & 0xF0u) != 0xC0u) { cat(t, " "); cat_hex(t, d2); }
        cv_text(6, y, &FONT_XS, P[lg[(w - 1u - i) % LOGN].port % NPORTS], C_DIM);
        cv_text(40, y, &FONT_XS, t, C_GRAY);
        t[0] = 0;
        cat(t, "CH "); catn(t, (int32_t)(st & 15u) + 1);
        cv_text(100, y, &FONT_XS, t, C_GRAY);
        t[0] = 0;
        switch (st & 0xF0u) {
        case 0x90: cat(t, d2 ? "NOTE ON " : "NOTE OFF "); cat_note(t, (int)d1); break;
        case 0x80: cat(t, "NOTE OFF "); cat_note(t, (int)d1); c = C_GRAY; break;
        case 0xD0: cat(t, "PRESS "); catn(t, (int32_t)d1); c = C_PRS; break;
        case 0xE0: cat(t, "BEND "); catn(t, (int32_t)(d1 | d2 << 7) - 8192); c = C_BND; break;
        case 0xB0:
            cat(t, "CC"); catn(t, (int32_t)d1); cat(t, " "); catn(t, (int32_t)d2);
            if (d1 == 74u) c = C_TMB;
            else if (d1 == 87u) { cat(t, " fine"); c = C_OK; }
            break;
        case 0xA0: cat(t, "POLY AT "); catn(t, (int32_t)d2); break;
        default: cat(t, "PROGRAM "); catn(t, (int32_t)d1); break;
        }
        cv_text(142, y, &FONT_XS, t, c);
    }
    if (!w) cv_text(6, 56, &FONT_XS, "No MIDI yet", C_DIM);
    cv_blit(0, 68);
}

static void draw(void)
{
    static const char *const PN[NPG] = {"KEY", "CHECK", "LOG"};
    static const char *const P[NPORTS] = {"USB", "BLE", "TRS"};
    char t[32];
    const char *what;
    int v = mpe_verdict(&M), k;
    uint32_t now = plat_ms();
    cv_begin(240, 26, C_BLACK);
    if (now < ui.msg_until) {
        int32_t x = cv_text(6, 2, &FONT_B, ui.msg[0], C_WHITE);
        cv_text(x + 8, 2, &FONT_B, ui.msg[1], C_HI);
    } else {
        cv_text(6, 2, &FONT_B, PN[ui.page], C_WHITE);
        t[0] = 0;
        if (midi_count) { cat(t, P[last_port % NPORTS]); cat(t, "  "); catn(t, (int32_t)ui.rate); cat(t, " msg/s"); }
        else cat(t, "NO MIDI");
        text_r(234, 6, &FONT_XS, t, midi_count ? C_HI : C_BAD);
    }
    cv_blit(0, 0);
    if (ui.page == PG_KEY) {
        draw_key();
    } else {
        const char *head = verdict_text(v, &what);
        cv_begin(240, 40, C_BLACK);
        cv_text(6, 0, &FONT_B, head, verdict_colour(v));
        cv_text(6, 22, &FONT_XS, what, C_WHITE);
        cv_blit(0, 28);
        if (ui.page == PG_CHECK) draw_check(); else draw_log();
    }
    cv_begin(240, 34, C_BLACK);
    cv_rect(0, 0, 240, 1, C_LINE);
    for (k = 0; k < 4; k++) {
        cv_text(6 + k * 59, 4, &FONT_XS, SETN[k], C_GRAY);
        set_text(k, t);
        cv_text(6 + k * 59, 18, &FONT_XS, t, C_HI);
    }
    cv_blit(0, 206);
}

void app_ui_init(void)
{
    palette_set(2);                      /* cyan */
    touch_on(1);
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.dirty = 1;
}

void app_frame(void)
{
    static uint32_t seen;
    static int page_was = -1;
    uint32_t now = plat_ms();
    input();
    ann_tick(now);
    if (now - ui.rate_t >= 500u) {       /* messages a second */
        uint32_t c = midi_count, r = (c - ui.rate_n) * 1000u / (now - ui.rate_t);
        if (r != ui.rate) ui.dirty = 1;
        ui.rate = r; ui.rate_n = c; ui.rate_t = now;
    }
    if (ui.msg_until && now >= ui.msg_until) { ui.msg_until = 0; ui.dirty = 1; }
    if (midi_count != seen) { seen = midi_count; ui.dirty = 1; }
    if (page_was != ui.page) { page_was = ui.page; lcd_fill(0, 0, 240, 240, C_BLACK); ui.dirty = 1; }
    if (ui.dirty && now - ui.drawn >= 33u) {        /* 30 a second at most */
        ui.dirty = 0;
        ui.drawn = now;
        draw();
    }
}

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    const mpe_ch_t *c = &M.c[M.focus];
    if (!strcmp(what, "verdict")) *got = mpe_verdict(&M);
    else if (!strcmp(what, "page")) *got = ui.page;
    else if (!strcmp(what, "ch")) *got = M.focus + 1;
    else if (!strcmp(what, "press")) *got = c->press;
    else if (!strcmp(what, "timbre")) *got = c->timbre;
    else if (!strcmp(what, "cents")) { float s = bend_semi(M.focus) * 100.0f; *got = (int)(s + (s < 0.0f ? -0.5f : 0.5f)); }
    else if (!strcmp(what, "range")) *got = bend_range();
    else if (!strcmp(what, "chord")) *got = M.chord;
    else if (!strcmp(what, "own")) *got = own.on;
    else if (!strcmp(what, "sounding")) { int v; *got = 0; for (v = 0; v < NV; v++) *got += V[v].amp > 0.001f; }
    else return 0;
    return 1;
}
#endif
