/*
 * The ESP32 dongle's serial line, numbered and checked (dongle protocol 2, vendor commands 0xFC7A, 0xFC79).
 *
 * A USB-serial chip has little room, and no way to stop the ESP32: with sound going out it loses a byte of
 * what comes in now and then. Bare H4 has no way back from that: the packets after it are cut wrong, and
 * Bluedroid was handed junk or waited for an answer that was gone. So the dongle numbers its packets:
 *   data  C5 seq len_lo len_hi check <H4 packet> crc_lo crc_hi
 *   beat  C6 next_lo next_hi crc_lo crc_hi   at least five times a second: shows a lost last packet; the
 *                                        number the next packet gets, all 16 bits (seq is the low byte)
 *   boot  C7 reason 0 crc_lo crc_hi      it has just started
 * What doesn't check out is skipped, and at a gap the packets from there on are asked for again. The other
 * way needs none of this: the chip makes us wait when it is full.
 * All on the USB client task, except lx_bt_link_start.
 */
#include <string.h>
#include "lx_bt_link.h"

#define F_DATA    0xC5
#define F_BEAT    0xC6
#define F_BOOT    0xC7
#define MAX_PKT   1100
#define KEPT      127                   /* packets the dongle can send again */
#define ASK_US    60000                 /* an answer waits behind the sound on its way out: not asked for twice before */
#define GIVEUP_US 3000000

static uint8_t s_buf[5 + MAX_PKT + 2];
static int s_n;
static uint8_t s_epoch;
static uint16_t s_want;                 /* the next packet's number */
static volatile bool s_lost;            /* more is missing than the dongle keeps: nothing gets through any more */
static volatile uint8_t s_start;        /* a new epoch, taken over at the next bytes */
static const lx_bt_link_cb_t *volatile s_cb;
static volatile int64_t s_ok_us;        /* last frame that checked out */
static int64_t s_rx_us, s_ask_us, s_gap_us;     /* last bytes; last asked; waiting for a packet since (0: not) */
static uint16_t s_asked;
static lx_bt_link_count_t s_count;

static uint16_t crc16(uint16_t c, const uint8_t *p, int n)     /* CCITT, four bits at a time */
{
    static const uint16_t t[16] = { 0x0000, 0x1021, 0x2042, 0x3063, 0x4084, 0x50A5, 0x60C6, 0x70E7,
                                    0x8108, 0x9129, 0xA14A, 0xB16B, 0xC18C, 0xD1AD, 0xE1CE, 0xF1EF };
    while (n-- > 0) {
        c = (uint16_t)(c << 4) ^ t[(c >> 12) ^ (*p >> 4)];
        c = (uint16_t)(c << 4) ^ t[(c >> 12) ^ (*p++ & 0x0F)];
    }
    return c;
}

static bool crc_ok(uint8_t epoch, const uint8_t *p, int n)
{
    return crc16((uint16_t)(0xFFFF ^ (epoch << 8 | epoch)), p, n) == (p[n] | p[n + 1] << 8);
}

static void cut(int n)
{
    s_n -= n;
    memmove(s_buf, s_buf + n, s_n);
}

/* n packets are missing, from s_want on */
static void missing(int n, int64_t now)
{
    if (!s_gap_us) { s_gap_us = now; s_ask_us = 0; s_count.gaps++; }
    if (n > KEPT) s_lost = true;
    else if ((!s_ask_us || s_asked != s_want || now - s_ask_us > ASK_US) && s_cb->resend((uint8_t)s_want)) {
        s_asked = s_want;
        s_ask_us = now;
    }
}

static void parse(int64_t now)
{
    while (!s_lost) {
        int i = 0;
        while (i < s_n && s_buf[i] != F_DATA && s_buf[i] != F_BEAT && s_buf[i] != F_BOOT) i++;
        if (i) cut(i);
        if (!s_n) return;
        if (s_buf[0] == F_DATA) {
            if (s_n < 5) return;
            int len = s_buf[2] | s_buf[3] << 8;
            if (len < 3 || len > MAX_PKT || s_buf[4] != (uint8_t)(s_buf[1] ^ s_buf[2] ^ s_buf[3] ^ s_epoch ^ 0x5A)) { cut(1); continue; }
            if (s_n < 5 + len + 2) return;
            if (!crc_ok(s_epoch, s_buf, 5 + len)) { s_count.damaged++; cut(1); continue; }
            int8_t ahead = (int8_t)(s_buf[1] - (uint8_t)s_want);    /* below 0: it came before, dropped */
            s_ok_us = now;
            if (!ahead) {
                s_want++;
                s_gap_us = 0;
                s_cb->packet(s_buf + 5, len);
            } else if (ahead > 0) missing(ahead, now);
            cut(5 + len + 2);
        } else {
            if (s_n < 5) return;
            bool boot = s_buf[0] == F_BOOT;
            if (!crc_ok(boot ? 0 : s_epoch, s_buf, 3)) { cut(1); continue; }
            uint16_t v = s_buf[1] | s_buf[2] << 8, ahead = v - s_want;
            cut(5);
            if (boot) { s_cb->boot(v); continue; }
            s_ok_us = now;
            if (ahead) missing(ahead, now);
        }
    }
}

void lx_bt_link_start(uint8_t epoch, const lx_bt_link_cb_t *cb, int64_t now)
{
    s_cb = cb;
    s_ok_us = now;
    s_start = epoch;
}

void lx_bt_link_feed(const uint8_t *p, int n, int64_t now)
{
    if (s_start) {
        s_epoch = s_start;
        s_start = 0;
        s_n = 0;
        s_want = 0;
        s_gap_us = 0;
        s_lost = false;
    }
    if (!s_cb) return;
    /* A frame's bytes follow each other: when more come after a pause, the ones it still wants are lost */
    if (s_n && now - s_rx_us > 20000) { cut(1); parse(now); }
    s_rx_us = now;
    while (n > 0 && !s_lost) {
        int k = (int)sizeof(s_buf) - s_n;
        if (k > n) k = n;
        memcpy(s_buf + s_n, p, k);
        s_n += k;
        p += k;
        n -= k;
        parse(now);
    }
}

const char *lx_bt_link_trouble(int64_t now)
{
    if (s_lost) return "too much was lost at once";
    if (now - s_ok_us > GIVEUP_US) return "silent for 3 s";
    if (s_gap_us && now - s_gap_us > GIVEUP_US) return "lost bytes could not be fetched again";
    return NULL;
}

void lx_bt_link_count(lx_bt_link_count_t *o) { *o = s_count; }
