/* SPDX-License-Identifier: GPL-3.0-only */
/* FM-1 TOUR, phase 1: the gig. Hold GLO + SAVE for 1 s: the screen becomes a stage (a beach bar at sunset, a DJ booth,
 * a crowd) while SLOOP keeps working underneath: play, mute and unmute tracks (GLO + keys), punch in FX (FX + keys),
 * sweep the DJ filter (GLO + KNOB 1). The crowd reacts to what you really play, read from SLOOP's own state:
 *   - the tempo inside the venue's range, several tracks sounding: the hype builds, beat by beat;
 *   - a DROP: thin it down to one track or none for 2+ beats, then bring 3+ back: a big jump;
 *   - filter sweeps and punch-in FX keep it moving; the same thing for 12 beats: BORED, the hype falls;
 *   - REQUESTS every 16 beats (ECHO! FILTER! DROP IT! CRUSH!): do it within 8 beats for a bonus.
 * A gig is 64 beats once the song plays; then 1 to 5 stars (the average hype). GLO + SAVE again: back to SLOOP.
 * Everything is drawn by code (no images): ~4 KB. */

#define T_FRAME_MS 66u                       /* ~15 frames a second: SLOOP's UI keeps the rest of the time */
#define T_BAND_Y 116u                        /* the animated band: the booth and the crowd, rows 116 .. 239 */
#define T_BAND_H 124u
#define T_GIG_BEATS 64u
enum { RQ_NONE, RQ_DROP, RQ_ECHO, RQ_FILTER, RQ_CRUSH, RQ_COUNT };
static const char *const T_REQ[RQ_COUNT] = {"", "DROP IT!", "ECHO!", "FILTER!", "CRUSH!"};

static uint8_t tour_on;
static struct {
    uint32_t last_frame, beat_seen, beats, hype_sum;
    int32_t hype;                            /* 0 .. 100 */
    uint32_t sig, since_change;              /* what the mix looks like; beats since it last changed */
    uint32_t thin_beats;                     /* beats in a row with one track or none: a breakdown */
    uint8_t req, req_left, done, stars, started;
    uint32_t jump_until, say_until;
    const char *say;
    uint32_t shown;                          /* the HUD as last drawn (a hash) */
} tg;

static uint32_t t_tri(uint32_t x, uint32_t p) { uint32_t m = x % p; return m < p / 2u ? m : p - m; }
static uint32_t t_hash(uint32_t x, uint32_t y) { uint32_t h = x * 374761393u + y * 668265263u; h = (h ^ (h >> 13)) * 1274126177u; return h ^ (h >> 16); }

/* ---- what is playing */
static uint32_t t_active(void)                                            /* tracks you can hear */
{
    uint32_t i, n = 0;
    for (i = 0; i < NTRK; i++)
        if (!trk_silent(&trk[i]))
            n++;
    return song.playing ? n : 0u;
}
static int t_in_range(void) { return song.g[G_BPM] >= 88 && song.g[G_BPM] <= 112; }   /* the beach bar's tempo */

/* ---- the venue: a beach bar at sunset, by code */
static uint16_t t_scene(uint32_t x, uint32_t y, uint32_t beat)
{
    int32_t dx = (int32_t)x - 176, dy = (int32_t)y - 70;
    if (y < 92u) {                                                        /* sky, a striped sun, string lights */
        uint32_t wire = 62u + t_tri(x, 40u) / 4u;                         /* a sagging string of lights */
        if (y == wire && (x % 20u) >= 3u)
            return RGB(40, 24, 40);
        if (y >= wire && y <= wire + 2u && (x % 20u) < 3u)
            return ((x / 20u + beat) & 1u) ? RGB(255, 230, 120) : RGB(255, 140, 60);   /* bulbs, blinking on the beat */
        if (dx * dx + dy * dy < 20 * 20 && !(y > 66u && (y % 4u) < 1u))
            return y < 68u ? RGB(255, 230, 130) : RGB(255, 160, 80);
        return y < 40u ? RGB(70, 40, 110) : y < 60u ? RGB(170, 70, 120) : y < 76u ? RGB(240, 110, 90) : RGB(252, 170, 100);
    }
    if (y < 104u)                                                         /* the sea */
        return ((x + y * 7u) % 23u) < 2u ? RGB(255, 190, 120) : RGB(40, 70, 120);
    if (x < 40u || x > 200u) {                                            /* palms at the sides: fronds, trunks */
        uint32_t px = x < 40u ? x : 240u - x;
        int32_t fx = (int32_t)px - 14, fy = (int32_t)y - 108;
        if (y < 124u && fy > -10 && (fx * fx / 3 + fy * fy * 2 < 90 + (int32_t)((px * 7u) % 5u) * 20) && (px + y) % 3u)
            return (px + y) % 5u ? RGB(40, 110, 60) : RGB(70, 150, 80);
        if (px > 11u && px < 18u && y >= 112u)
            return (y % 6u) == 0u ? RGB(90, 60, 40) : RGB(64, 40, 30);
    }
    if (y >= 150u && y < 178u && x >= 62u && x < 178u)                   /* the wooden stage */
        return y < 153u ? RGB(150, 100, 60) : (x % 16u) == 0u || (y % 7u) == 0u ? RGB(80, 52, 32) : RGB(120, 80, 48);
    return RGB(220, 170, 110);                                            /* sand */
}

/* the DJ (a placeholder drawn by code until the PixelLab DJ arrives: cap, head, headphones, shirt, arms up on the beat
 * when the crowd is hyped), 2x */
static void t_px2(int32_t x, int32_t y, uint16_t c)
{
    int32_t a, b;
    for (b = 0; b < 2; b++)
        for (a = 0; a < 2; a++)
            if (y + b >= 0 && y + b < (int32_t)T_BAND_H && x + a >= 0 && x + a < 240)
                cv_px[(y + b) * 240 + x + a] = swap16(c);
}
static void t_dj(uint32_t phase, int hype_hi)
{
    int32_t x, y, by = 0 - (int32_t)(phase & 1u) * 2;                      /* bobs on the beat */
    for (y = 0; y < 18; y++)
        for (x = -6; x <= 6; x++) {
            uint16_t c = 0;
            if (y < 3 && x > -5 && x < 6) c = RGB(40, 40, 50);            /* cap */
            else if (y < 3 && x == 6) c = RGB(40, 40, 50);                /* its peak */
            else if (y < 9 && x > -4 && x < 5) c = (x == -4 || x == 4) ? RGB(30, 30, 36) : (y == 5 && x == 2) ? RGB(30, 20, 20)
                                                                                                          : RGB(200, 140, 100);
            else if (y >= 9 && x > -6 && x < 7) c = RGB(40, 110, 160);    /* shirt */
            if (c)
                t_px2(120 + x * 2, 2 + by + y * 2, c);
        }
    for (y = 0; y < 8; y++) {                                             /* arms: up on the beat when it is hyped */
        int32_t up = hype_hi && (phase & 1u), ay = up ? 2 + by + 18 - y * 2 : 2 + by + 20 + y, lx = 106 - (up ? 0 : y), rx = 134 + (up ? 0 : y);
        t_px2(lx, ay, RGB(200, 140, 100));
        t_px2(rx, ay, RGB(200, 140, 100));
    }
}

/* the booth: a table with a little FM-1 on it, lights on its front pulsing with the beat */
static void t_booth(uint32_t phase)
{
    int32_t x, y;
    for (y = 36; y < 56; y++)
        for (x = 72; x < 168; x++) {
            uint16_t c = y < 41 ? RGB(30, 30, 40) : RGB(50, 44, 60);
            if (y >= 44 && y < 54 && (x % 10) < 4)
                c = ((uint32_t)(x / 10) + phase) % 3u == 0u ? RGB(255, 80, 160) : RGB(80, 220, 255);
            if (y < 39 && x >= 108 && x < 132)
                c = RGB(220, 220, 228);                                   /* the FM-1 */
            cv_px[y * 240 + x] = swap16(c);
        }
    for (y = 32; y < 36; y++)
        for (x = 108; x < 132; x++)
            cv_px[y * 240 + x] = swap16((x % 4) == 0 ? RGB(30, 30, 30) : RGB(236, 236, 240));
}

/* the crowd: more people the more hyped, bouncing on the beat, hands up above 70 */
static void t_crowd(uint32_t now, uint32_t beat_ms)
{
    static const uint16_t SHIRT[6] = {0xF8A0, 0x07FF, 0xFFE0, 0xF81F, 0x87E0, 0xFC60};
    uint32_t n = 5u + (uint32_t)tg.hype / 7u, i, ph = beat_ms ? (now % beat_ms) * 8u / beat_ms : 0u;
    int32_t amp = 1 + tg.hype / 25 + (now < tg.jump_until ? 6 : 0);
    for (i = 0; i < n && i < 24u; i++) {
        int32_t row = (int32_t)(i % 2u), cx = 12 + (int32_t)((i * 37u + row * 19u) % 216u), base = 108 + row * 16;
        int32_t bob = (int32_t)((ph + i) % 8u < 4u ? (ph + i) % 4u : 3u - (ph + i) % 4u) * amp / 3;
        int32_t x, y, top = base - 30 - bob;
        uint16_t skin = (i % 3u) == 0u ? RGB(140, 90, 60) : (i % 3u) == 1u ? RGB(220, 170, 120) : RGB(180, 120, 80);
        for (y = 0; y < 32; y++)
            for (x = -6; x <= 6; x++) {
                int32_t yy = top + y, xx = cx + x;
                uint16_t c = 0;
                if (y < 8 && x > -4 && x < 4) c = y < 2 ? RGB(40, 28, 24) : skin;   /* hair, head */
                else if (y >= 8 && y < 21 && x > -6 && x < 6) c = SHIRT[(i + row) % 6u];   /* body */
                else if (y >= 21 && (x < -1 || x > 1) && x > -5 && x < 5) c = RGB(40, 40, 60);   /* legs */
                if (c && yy >= 0 && yy < (int32_t)T_BAND_H && xx >= 0 && xx < 240)
                    cv_px[yy * 240 + xx] = swap16(c);
            }
        if (tg.hype > 70)                                                 /* hands up */
            for (y = 0; y < 10; y++) {
                int32_t yy = top - y + 6;
                if (yy >= 0 && yy < (int32_t)T_BAND_H) {
                    if (cx - 7 >= 0) cv_px[yy * 240 + cx - 7] = cv_px[yy * 240 + cx - 6] = swap16(skin);
                    if (cx + 7 < 240) cv_px[yy * 240 + cx + 7] = cv_px[yy * 240 + cx + 6] = swap16(skin);
                }
            }
    }
}

/* the top: venue, hype bar, beats left or the stars, a request or a message */
static void t_hud(void)
{
    char b[24];
    uint32_t i, x, y, left = tg.beats >= T_GIG_BEATS ? 0u : T_GIG_BEATS - tg.beats;
    cv_begin(240, 34, RGB(24, 16, 40));
    cv_text(4, 0, &FONT_S, "CABO BEACH BAR", RGB(255, 200, 120));
    for (y = 20; y < 30u; y++)                                            /* the hype bar */
        for (x = 0; x < 150u; x++) {
            uint32_t f = (uint32_t)tg.hype * 150u / 100u;
            cv_px[y * 240u + 4u + x] = swap16(y == 20u || y == 29u || x == 0u || x == 149u ? RGB(250, 230, 170)
                                             : x < f ? (tg.hype > 70 ? RGB(255, 80, 160) : RGB(255, 190, 60)) : RGB(60, 30, 50));
        }
    cv_text(158, 18, &FONT_S, "HYPE", RGB(240, 230, 220));
    if (tg.done) {
        for (i = 0; i < 5u; i++)
            b[i] = i < tg.stars ? '*' : '.';
        b[5] = 0;
        cv_text(196, 0, &FONT_S, b, RGB(255, 220, 80));
    } else if (tg.started) {
        b[0] = (char)('0' + left / 10u);
        b[1] = (char)('0' + left % 10u);
        b[2] = 0;
        cv_text(220, 0, &FONT_S, b, RGB(240, 230, 220));
    }
    cv_blit(0, 0);
    cv_begin(240, 20, RGB(24, 16, 40));                                   /* the request / message line */
    {
        const char *m = tg.say ? tg.say : tg.req ? T_REQ[tg.req] : !tg.started ? "PRESS PLAY TO START" : 0;
        if (m)
            cv_text(120 - text_w(&FONT_S, m) / 2, 2, &FONT_S, m, tg.say ? RGB(255, 240, 200) : RGB(120, 255, 200));
    }
    cv_blit(0, 34);
}

static void t_static(void)
{
    uint32_t x, y;
    cv_begin(240, 62, 0);                                                 /* the sky and the sea above the band */
    for (y = 0; y < 62u; y++)
        for (x = 0; x < 240u; x++)
            cv_px[y * 240u + x] = swap16(t_scene(x, 54u + y, 0));
    cv_blit(0, 54);
}

static void t_say(const char *m, uint32_t now, uint32_t ms) { tg.say = m; tg.say_until = now + ms; }

/* once a beat: the crowd's reaction to what is playing */
static void t_beat(uint32_t now)
{
    uint32_t act = t_active(), sig;
    int32_t h = 0;
    int filt = song.g[G_FILT] > 20 || song.g[G_FILT] < -20, fx = punch.cur >= 0;
    if (!tg.started) {
        if (!song.playing)
            return;
        tg.started = 1;
        t_say("LET'S GO!", now, 1200u);
    }
    if (tg.done)
        return;
    tg.beats++;
    sig = act | (uint32_t)song.solo << 4 | (uint32_t)(punch.cur + 1) << 8 | (uint32_t)(song.g[G_FILT] / 16 + 8) << 16;
    for (h = 0; h < (int32_t)NTRK; h++)
        sig ^= (uint32_t)trk[h].p[P_MUTE] << (24 + h);
    if (sig != tg.sig) {
        tg.sig = sig;
        tg.since_change = 0;
    } else {
        tg.since_change++;
    }
    h = 0;
    if (act >= 2u) h += 1;
    if (act >= 3u) h += 1;
    if (tg.hype > 60) h -= 1;                                             /* a hyped crowd cools unless you feed it */
    if (!act && song.playing) h -= 1;
    h += t_in_range() ? 1 : -2;
    if (filt) h += 1;
    if (fx) h += 1;
    if (tg.thin_beats >= 2u && act >= 3u) {                               /* the drop */
        h += 20;
        tg.jump_until = now + 900u;
        t_say("DROP!", now, 900u);
        if (tg.req == RQ_DROP) {
            tg.req = RQ_NONE;
            h += 15;
        }
    }
    tg.thin_beats = act <= 1u ? tg.thin_beats + 1u : 0u;
    if (tg.since_change >= 12u) {
        h -= 6;
        if (tg.since_change == 12u)
            t_say("BORED...", now, 900u);
    }
    if (tg.req) {                                                         /* a request: 8 beats to deliver */
        int ok = (tg.req == RQ_ECHO && punch.cur == PX_ECHO) || (tg.req == RQ_FILTER && filt) ||
                 (tg.req == RQ_CRUSH && punch.cur == PX_CRUSH);
        if (ok) {
            h += 15;
            tg.req = RQ_NONE;
            t_say("NAILED IT!", now, 900u);
        } else if (--tg.req_left == 0u) {
            h -= 5;
            tg.req = RQ_NONE;
            t_say("MISSED IT", now, 900u);
        }
    } else if (tg.beats % 16u == 8u) {
        tg.req = (uint8_t)(1u + t_hash(tg.beats, now) % (RQ_COUNT - 1u));
        tg.req_left = 8;
    }
    tg.hype += h;
    tg.hype = tg.hype < 0 ? 0 : tg.hype > 100 ? 100 : tg.hype;
    tg.hype_sum += (uint32_t)tg.hype;
    if (tg.beats >= T_GIG_BEATS) {                                        /* the end of the set */
        uint32_t avg = tg.hype_sum / T_GIG_BEATS;
        tg.done = 1;
        tg.req = RQ_NONE;
        tg.stars = (uint8_t)(avg >= 80u ? 5u : avg >= 65u ? 4u : avg >= 50u ? 3u : avg >= 35u ? 2u : 1u);
        t_say(tg.stars >= 3u ? "ENCORE! GIG DONE" : "TOUGH CROWD", now, 60000u);
    }
}

/* main loop, instead of ui_draw while the gig is on (SLOOP's input keeps running) */
static void tour_frame(void)
{
    uint32_t now = fm1_ms, x, y, beat_ms, hsh;
    if (now - tg.last_frame < T_FRAME_MS)
        return;
    tg.last_frame = now;
    beat_ms = 60000u / (uint32_t)(song.g[G_BPM] > 0 ? song.g[G_BPM] : 90);
    if (clk_beat != tg.beat_seen) {
        tg.beat_seen = clk_beat;
        t_beat(now);
    }
    if (tg.say && now > tg.say_until)
        tg.say = 0;
    hsh = (uint32_t)tg.hype ^ tg.beats << 8 ^ (uint32_t)tg.req << 16 ^ (uint32_t)(uintptr_t)tg.say ^ tg.done << 20 ^ tg.started << 21;
    if (hsh != tg.shown) {
        tg.shown = hsh;
        t_hud();
    }
    cv_begin(240, T_BAND_H, 0);
    for (y = 0; y < T_BAND_H; y++)
        for (x = 0; x < 240u; x++)
            cv_px[y * 240u + x] = swap16(t_scene(x, T_BAND_Y + y, tg.beats));
    t_dj(tg.beats, tg.hype > 70);
    t_booth(tg.beats);
    t_crowd(now, song.playing ? beat_ms : 0u);
    cv_blit(0, T_BAND_Y);
}

/* GLO + SAVE held 1 s: the gig on, or back to SLOOP */
static void tour_poll(void)
{
    static uint32_t t0;
    static uint8_t armed = 1;
    uint32_t both = (1u << panel.btn[B_GLO]) | (1u << panel.btn[B_SAVE]);
    if ((fm1_in.buttons & both) != both) {
        t0 = fm1_ms;
        armed = 1;
        return;
    }
    if (armed && fm1_ms - t0 >= 1000u) {
        armed = 0;                                                        /* (once per hold) */
        tour_on = (uint8_t)!tour_on;
        lcd_fill(0, 0, 240, 240, RGB(24, 16, 40));
        if (tour_on) {
            memset(&tg, 0, sizeof tg);
            tg.hype = 20;
            tg.shown = 0xFFFFFFFFu;
            tg.beat_seen = clk_beat;
            t_static();
        } else {
            ui.force = 1;
        }
    }
}
