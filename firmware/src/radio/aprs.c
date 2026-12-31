#include "packet.h"
#include <string.h>

static bool digit(char c) { return c >= '0' && c <= '9'; }
static bool alnum_upper(char c) { return digit(c) || (c >= 'A' && c <= 'Z'); }

static int address(const char *call, uint8_t *out)
{
    unsigned n = 0, ssid = 0;
    while (alnum_upper(call[n])) ++n;
    if (!n || n > 6) return -1;
    const char *suffix = call+n;
    if (*suffix) {
        if (*suffix++ != '-' || !digit(*suffix)) return -1;
        ssid = *suffix++ - '0';
        if (digit(*suffix)) {
            if (!ssid) return -1;
            ssid = ssid*10 + *suffix++ - '0';
        }
        if (*suffix || !ssid || ssid > 15) return -1;
    }
    if (out) {
        for (unsigned i = 0; i < 6; ++i) out[i] = (i<n ? call[i] : ' ') << 1;
        out[6] = 0x60 | (ssid<<1);
    }
    return ssid;
}

bool aprs_call(const char *call) { return address(call,NULL) >= 0; }

static bool coordinate(const char *p, unsigned digits, unsigned limit)
{
    unsigned deg = 0;
    for (unsigned i = 0; i < digits; ++i) {
        if (!digit(*p)) return false;
        deg = deg*10 + *p++ - '0';
    }
    return digit(p[0]) && p[0]<'6' && digit(p[1]) && p[2]=='.' &&
           digit(p[3]) && digit(p[4]) && (deg < limit || (deg == limit && !memcmp(p,"00.00",5)));
}

bool aprs_position(const char *p)
{
    return strlen(p)==19 && coordinate(p,2,90) && (p[7]=='N'||p[7]=='S') &&
           (p[8]=='/' || p[8]=='\\' || alnum_upper(p[8])) &&
           coordinate(p+9,3,180) && (p[17]=='E'||p[17]=='W') && p[18]>='!' && p[18]<='~';
}

bool aprs_message(const char *s)
{
    size_t n = strlen(s);
    if (!n || n > APRS_TEXT) return false;
    for (; *s; ++s)
        if (*s < ' ' || *s > '~' || *s=='{' || *s=='|' || *s=='~') return false;
    return true;
}

static void symbol(PacketBits *out, bool *tone, unsigned bit)
{
    *tone ^= !bit;
    unsigned n = out->bits++;
    if (*tone) out->bytes[n/8] |= 0x80u >> (n%8);
}

static void flags(PacketBits *out, bool *tone, unsigned count)
{
    while (count--)
        for (unsigned i = 0; i < 8; ++i) symbol(out,tone,(0x7eu>>i)&1);
}

/* Unstuffed AX.25 UI without FCS. The active modem owns all framing. */
size_t aprs_ui(const PacketConfig *c, uint8_t frame[APRS_UI_MAX])
{
    address("APRS",frame);
    frame[6] |= 0x80;
    if (address(c->call,frame+7)<0) return 0;
    unsigned n = 14;
    if (!c->via[0][0] && c->via[1][0]) return 0;
    for (unsigned i=0; i<2 && c->via[i][0]; ++i) {
        if (address(c->via[i],frame+n)<0) return 0;
        n += 7;
    }
    frame[n-1] |= 1;
    frame[n++] = 3;
    frame[n++] = 0xf0;
    if (c->mode == APRS_POSITION && aprs_position(c->position)) {
        frame[n++] = '!';
        memcpy(frame+n,c->position,19);
        n += 19;
    } else if (c->mode == APRS_MESSAGE && aprs_call(c->target) && aprs_message(c->text)) {
        frame[n++] = ':';
        memset(frame+n,' ',9);
        memcpy(frame+n,c->target,strlen(c->target));
        n += 9;
        frame[n++] = ':';
        memcpy(frame+n,c->text,strlen(c->text));
        n += strlen(c->text);
    } else return 0;
    return n;
}

bool aprs_encode(const PacketConfig *c, PacketBits *out)
{
    uint8_t frame[APRS_UI_MAX+2];
    _Static_assert(sizeof frame*10 + 40*8 <= PACKET_BYTES*8, "TX bit buffer");
    *out = (PacketBits){0};
    size_t n = aprs_ui(c, frame);
    if (!n) return false;
    uint16_t fcs = packet_crc(frame,n,0xffff);
    frame[n++] = fcs;
    frame[n++] = fcs >> 8;
    unsigned ones = 0;
    bool tone = false;
    flags(out,&tone,36);
    for (unsigned i = 0; i < n*8; ++i) {
        unsigned bit = (frame[i/8] >> (i%8)) & 1;
        symbol(out,&tone,bit);
        ones = bit ? ones+1 : 0;
        if (ones == 5) {
            symbol(out,&tone,0);
            ones = 0;
        }
    }
    flags(out,&tone,4);
    return true;
}

static bool source(char *s, const uint8_t *p)
{
    unsigned n = 0;
    for (unsigned i = 0; i < 6; ++i) {
        char ch = p[i]>>1;
        if (p[i]&1) return false;
        if (ch==' ') continue;
        if (!alnum_upper(ch) || n!=i) return false;
        s[n++] = ch;
    }
    if (!n) return false;
    unsigned ssid = (p[6]>>1)&15;
    if (ssid) {
        s[n++] = '-';
        if (ssid>=10) s[n++] = '1';
        s[n++] = '0'+ssid%10;
    }
    s[n] = 0;
    return true;
}

static bool parse_mice(const uint8_t *p, unsigned i, unsigned n, PacketReport *r)
{
    if (n < i + 8u) return false;
    char lat[6];
    for (unsigned k = 0; k < 6u; ++k) {
        char ch = (char)(p[k] >> 1);
        if (ch >= '0' && ch <= '9') lat[k] = ch;
        else if (ch >= 'A' && ch <= 'J') lat[k] = (char)('0' + (ch - 'A'));
        else if (ch >= 'P' && ch <= 'Y') lat[k] = (char)('0' + (ch - 'P'));
        else if (ch == 'K' || ch == 'L' || ch == 'Z') lat[k] = ' ';
        else return false;
    }
    bool north = (p[3] >> 1) >= 'P';
    unsigned lon_off = (p[4] >> 1) >= 'P' ? 100u : 0u;
    bool west = (p[5] >> 1) >= 'P';
    if (p[i] < 28u || p[i + 1u] < 28u || p[i + 2u] < 28u) return false;
    unsigned d_lon = (unsigned)(p[i] - 28u) + lon_off;
    if (d_lon >= 180u && d_lon <= 189u) d_lon -= 80u;
    else if (d_lon >= 190u && d_lon <= 199u) d_lon -= 190u;
    unsigned m_lon = (unsigned)(p[i + 1u] - 28u);
    if (m_lon >= 60u) m_lon -= 60u;
    unsigned h_lon = (unsigned)(p[i + 2u] - 28u);
    if (d_lon > 180u || m_lon >= 60u || h_lon >= 100u) return false;

    char *dst = r->text;
    unsigned len = 0;
    dst[len++] = lat[0]; dst[len++] = lat[1];
    dst[len++] = lat[2]; dst[len++] = lat[3];
    dst[len++] = '.';
    dst[len++] = lat[4]; dst[len++] = lat[5];
    dst[len++] = north ? 'N' : 'S';
    dst[len++] = (p[i + 7u] >= '!' && p[i + 7u] <= '~') ? (char)p[i + 7u] : '/';
    dst[len++] = (char)('0' + d_lon / 100u);
    dst[len++] = (char)('0' + (d_lon / 10u) % 10u);
    dst[len++] = (char)('0' + d_lon % 10u);
    dst[len++] = (char)('0' + m_lon / 10u);
    dst[len++] = (char)('0' + m_lon % 10u);
    dst[len++] = '.';
    dst[len++] = (char)('0' + h_lon / 10u);
    dst[len++] = (char)('0' + h_lon % 10u);
    dst[len++] = west ? 'W' : 'E';
    if (p[i + 6u] >= '!' && p[i + 6u] <= '~') dst[len++] = (char)p[i + 6u];

    unsigned comment = i + 8u;
    if (comment < n && (p[comment] == '`' || p[comment] == '\'' || p[comment] == ']')) ++comment;
    if (comment < n && len + 1u < APRS_TEXT) {
        dst[len++] = ' ';
        for (unsigned j = comment; j < n && len < APRS_TEXT; ++j) {
            if (p[j] >= ' ' && p[j] <= '~') dst[len++] = (char)p[j];
        }
    }
    dst[len] = '\0';
    r->kind = APRS_POSITION;
    return true;
}

bool aprs_parse_frame(const uint8_t *p, unsigned n, PacketReport *out)
{
    if (n < 19 || (p[6]&1)) return false;
    n -= 2;
    if (packet_crc(p,n,0xffff) != (p[n] | p[n+1]<<8)) return false;
    unsigned i = 14;
    while (!(p[i-1]&1)) {
        i += 7;
        if (i > 70 || i > n) return false;
    }
    if (i+3 > n || p[i]!=3 || p[i+1]!=0xf0) return false;
    PacketReport r = {0};
    if (!source(r.from,p+7)) return false;
    i += 2;
    uint8_t type = p[i++];
    if (type==':') {
        if (n<=i+10 || p[i+9]!=':' || n-i-10>=sizeof r.text) return false;
        memcpy(r.to,p+i,9);
        for (int j=8; j>=0 && r.to[j]==' '; --j) r.to[j]=0;
        if (!aprs_call(r.to)) return false;
        i += 10;
        for (unsigned j=i; j<n; ++j) if (p[j]<' ' || p[j]>'~') return false;
        memcpy(r.text,p+i,n-i);
        r.kind = APRS_MESSAGE;
    } else if ((type=='\'' || type=='`') && parse_mice(p, i, n, &r)) {
        *out = r;
        return true;
    } else if ((type=='!' || type=='=' || type=='/' || type=='@') &&
               (type=='/' || type=='@' ? i+7+19<=n : i+19<=n)) {
        unsigned pos_at = (type=='/' || type=='@') ? i + 7u : i;
        char candidate[20] = {0};
        memcpy(candidate, p + pos_at, 19);
        if (aprs_position(candidate)) {
            memcpy(r.text, candidate, 19);
            r.kind = APRS_POSITION;
            *out = r;
            return true;
        }
        goto raw_info;
    } else {
raw_info:;
        /* Accept any other CRC-verified AX.25 UI APRS frame (compressed
         * position, status, object, telemetry, weather) with printable text. */
        unsigned out_len = 0;
        for (unsigned j = i - 1u; j < n && out_len < APRS_TEXT; ++j) {
            uint8_t ch = p[j];
            r.text[out_len++] = (ch >= ' ' && ch <= '~') ? (char)ch : '.';
        }
        if (!out_len) return false;
        r.text[out_len] = '\0';
        r.kind = APRS_LISTEN;
    }
    *out = r;
    return true;
}

bool aprs_receive(AprsDecoder *rx, bool tone, PacketReport *report)
{
    bool bit = tone == rx->previous;
    rx->previous = tone;
    unsigned ones = rx->ones;
    rx->ones = bit ? ones+1 : 0;
    if (!bit && ones==6) {
        /* The leading zero and six ones of this flag are already buffered. */
        bool ok = rx->synced && rx->bits%8==7 && aprs_parse_frame(rx->frame,rx->bits/8,report);
        rx->synced = true;
        rx->bits = 0;
        return ok;
    }
    if (rx->ones>=7 || rx->bits>=sizeof rx->frame*8) rx->synced = false;
    if (rx->synced && (bit || ones!=5)) {
        unsigned n = rx->bits++;
        if (n%8==0) rx->frame[n/8] = 0;
        rx->frame[n/8] |= bit << (n%8);
    }
    return false;
}
