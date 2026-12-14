HUD_PRIMS = r'''int64_t hud_t_fill, hud_t_shade, hud_t_text;
typedef uint32_t u32_alias __attribute__((may_alias));

/* The race HUD in two parts. The side bars never touch the 3D view and hardly change from one
   frame to the next, so they are drawn at the layout's own size into s_hud, then copied to the
   frame doubled, and only where they differ from what that frame buffer already holds. What lies
   over the 3D view changes with it, so it is drawn doubled straight into the frame, as before.
   Every primitive draws its part into each: the picture is the same as drawing it all doubled. */
#if HD != 2
#error "the bars are copied two pixels to a 32-bit word"
#endif
static uint16_t *s_hud;                 /* W x H: the race HUD at the layout's size */
static uint16_t *s_had[2];              /* the bars as each frame buffer holds them */
static const uint16_t *s_had_px[2];     /* which frame buffer each is; NULL: unknown */
static bool s_bars;                     /* inside hud_race: bars to s_hud */

/* anything else drew over the bars (title, lobby, results): copy them whole next time */
void hud_invalidate(void) { s_had_px[0] = s_had_px[1] = NULL; }

static void fill_raw(uint16_t *b, int st, int cx0, int cx1, int ch, int x, int y, int w, int h, uint16_t col)
{
    int x1 = x + w, y1 = y + h;
    if (x < cx0)
        x = cx0;
    if (y < 0)
        y = 0;
    if (x1 > cx1)
        x1 = cx1;
    if (y1 > ch)
        y1 = ch;
    uint32_t c2 = col | (uint32_t)col << 16;
    for (int j = y; j < y1; j++) {
        uint16_t *r = b + j * st;
        int i = x;
        if ((i & 1) && i < x1)
            r[i++] = col;
        for (; i + 1 < x1; i += 2)
            *(u32_alias *)(r + i) = c2;
        if (i < x1)
            r[i] = col;
    }
}

/* keep/8 of each channel, two RGB565 pixels at once */
static inline uint32_t shade2(uint32_t v, int keep)
{
    uint32_t o = 0;
    if (keep & 4)
        o += (v >> 1) & 0x7BEF7BEFu;
    if (keep & 2)
        o += (v >> 2) & 0x39E739E7u;
    if (keep & 1)
        o += (v >> 3) & 0x18E318E3u;
    return o;
}

static void shade_raw(uint16_t *b, int st, int cx0, int cx1, int ch, int x0, int y0, int x1, int y1, int keep)
{
    if (x0 < cx0)
        x0 = cx0;
    if (y0 < 0)
        y0 = 0;
    if (x1 > cx1)
        x1 = cx1;
    if (y1 > ch)
        y1 = ch;
    for (int y = y0; y < y1; y++) {
        uint16_t *r = b + y * st;
        int x = x0;
        if ((x & 1) && x < x1) {
            r[x] = (uint16_t)shade2(r[x], keep);
            x++;
        }
        for (; x + 1 < x1; x += 2) {
            u32_alias *p = (u32_alias *)(r + x);
            *p = shade2(*p, keep);
        }
        if (x < x1)
            r[x] = (uint16_t)shade2(r[x], keep);
    }
}

void text_at(uint16_t *px, int x, int y, const char *s, uint16_t col, int scale)
{
    int64_t t0 = papp_time_us();
    if (s_bars) {
        e3d_text_fast(s_hud, W, W, H, x + 1, y + 1, s, 0x0000, scale);
        e3d_text_fast(s_hud, W, W, H, x, y, s, col, scale);
        uint16_t *m = px + HD * VX;
        e3d_text_fast(m, FBW, HD * VW, FBH, HD * (x - VX) + HD, HD * y + HD, s, 0x0000, HD * scale);
        e3d_text_fast(m, FBW, HD * VW, FBH, HD * (x - VX), HD * y, s, col, HD * scale);
    } else {
        e3d_text_fast(px, FBW, FBW, FBH, HD * x + HD, HD * y + HD, s, 0x0000, HD * scale);
        e3d_text_fast(px, FBW, FBW, FBH, HD * x, HD * y, s, col, HD * scale);
    }
    hud_t_text += papp_time_us() - t0;
}
int text_w(const char *s, int scale) { return (int)strlen(s) * 6 * scale - scale; }
void text_c(uint16_t *px, int y, const char *s, uint16_t col, int scale)
{
    text_at(px, (W - text_w(s, scale)) / 2, y, s, col, scale);
}
void text_r(uint16_t *px, int xr, int y, const char *s, uint16_t col, int scale)
{
    text_at(px, xr - text_w(s, scale), y, s, col, scale);
}

void fill(uint16_t *px, int x, int y, int w, int h, uint16_t col)
{
    int64_t t0 = papp_time_us();
    if (s_bars) {
        fill_raw(s_hud, W, 0, W, H, x, y, w, h, col);
        fill_raw(px, FBW, HD * VX, HD * VR, FBH, HD * x, HD * y, HD * w, HD * h, col);
    } else
        fill_raw(px, FBW, 0, FBW, FBH, HD * x, HD * y, HD * w, HD * h, col);
    hud_t_fill += papp_time_us() - t0;
}

void shade_box(uint16_t *px, int x0, int y0, int x1, int y1, int keep)
{
    if (keep >= 8)
        return;
    int64_t t0 = papp_time_us();
    if (s_bars) {
        shade_raw(s_hud, W, 0, W, H, x0, y0, x1, y1, keep);
        shade_raw(px, FBW, HD * VX, HD * VR, FBH, HD * x0, HD * y0, HD * x1, HD * y1, keep);
    } else
        shade_raw(px, FBW, 0, FBW, FBH, HD * x0, HD * y0, HD * x1, HD * y1, keep);
    hud_t_shade += papp_time_us() - t0;
}

'''

HUD_RACE = r'''
/* the bars: drawn into s_hud, then copied doubled where this frame buffer differs */
void hud_race(uint16_t *px, const hud_t *hu)
{
    const int BW = W - VW;   /* both bars, side by side, in s_had */
    if (!s_hud) {
        s_hud = papp_alloc(sizeof(uint16_t) * W * H, PAPP_MEM_LARGE, 64);
        s_had[0] = papp_alloc(sizeof(uint16_t) * BW * H, PAPP_MEM_LARGE, 64);
        s_had[1] = papp_alloc(sizeof(uint16_t) * BW * H, PAPP_MEM_LARGE, 64);
    }
    if (!s_hud || !s_had[0] || !s_had[1]) {
        hud_race_draw(px, hu);
        return;
    }
    s_bars = true;
    hud_race_draw(px, hu);
    s_bars = false;
    int k = s_had_px[0] == px ? 0 : s_had_px[1] == px ? 1 : -1;
    bool all = k < 0;
    if (all) {
        k = s_had_px[0] == NULL ? 0 : 1;
        s_had_px[k] = px;
    }
    int64_t t0 = papp_time_us();
    uint16_t *had = s_had[k];
    for (int y = 0; y < H; y++) {
        const uint16_t *src = s_hud + y * W;
        uint16_t *h = had + y * BW;
        u32_alias *d0 = (u32_alias *)(px + HD * y * FBW), *d1 = (u32_alias *)(px + (HD * y + 1) * FBW);
        for (int x = 0; x < W; x++) {
            if (x == VX)
                x = VR;
            int j = x < VX ? x : VX + x - VR;
            uint16_t c = src[x];
            if (all || h[j] != c) {
                h[j] = c;
                uint32_t v = c * 0x10001u;
                d0[x] = v;
                d1[x] = v;
            }
        }
    }
    hud_t_fill += papp_time_us() - t0;
}
'''

def hud_bars(DST):
    p = DST / "hud.c"
    s = p.read_text()
    a = s.index("int64_t hud_t_fill, hud_t_shade, hud_t_text;")
    b = s.index("void frame_box(uint16_t *px, int x, int y, int w, int h, uint16_t col)")
    s = s[:a] + HUD_PRIMS + s[b:]
    old = "void hud_race(uint16_t *px, const hud_t *hu)\n{"
    if s.count(old) != 1:
        raise SystemExit("hud.c: hud_race not found once")
    s = s.replace(old, "static void hud_race_draw(uint16_t *px, const hud_t *hu)\n{")
    s = s.rstrip("\n") + "\n" + HUD_RACE
    p.write_text(s)
    m = DST / "main.c"
    t = m.read_text()
    for a, b in (
        ("extern int64_t hud_t_fill, hud_t_shade, hud_t_text;",
         "extern int64_t hud_t_fill, hud_t_shade, hud_t_text;\nvoid hud_invalidate(void);"),
        ("        else if (g_state == ST_LOBBY) {\n            draw_lobby(px);",
         "        else if (g_state == ST_LOBBY) {\n            draw_lobby(px);\n            hud_invalidate();"),
        ("            if (human_done && g_done_t > 1.5f)\n                draw_results(px);",
         "            if (human_done && g_done_t > 1.5f) {\n                draw_results(px);\n                hud_invalidate();\n            }"),
        ("            fill(px, VR, 0, W - VR, H, 0);\n        } else if (g_state == ST_TITLE)\n            draw_title(px);",
         "            fill(px, VR, 0, W - VR, H, 0);\n            hud_invalidate();\n        } else if (g_state == ST_TITLE) {\n            draw_title(px);\n            hud_invalidate();\n        }"),
    ):
        if t.count(a) != 1:
            raise SystemExit(f"main.c: {t.count(a)} matches for {a!r}")
        t = t.replace(a, b)
    m.write_text(t)
