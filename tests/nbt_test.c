/*
 * Host test of src/nbt.c: the packets NetDiag builds and the answers it
 * parses.
 *
 *   nbt_test                 the built-in packets only
 *   nbt_test FILE...         also packets that tests/nbtprobe.c captured
 *                            with NBTPROBE_DUMP; the kind comes from the
 *                            file name (answer-, status-, session-,
 *                            negotiate-, dns-)
 *
 * The built-in answers are written byte by byte here, not with the
 * builders of nbt.c, so that a mistake in the encoding is not repeated
 * on both sides. Their layout follows the captured answers of Samba
 * 4.x (a Synology NAS as master browser, and one with SMB1 off) and of
 * Windows 98 SE. Every packet is also parsed at every shorter length,
 * so that AddressSanitizer sees a read past a truncated packet.
 *
 * Exit code 0 when all checks pass, 1 on the first failure.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nbt.h"

static int s_checks;

#define CHECK(cond) check((cond), #cond, __LINE__)

static void check(int ok, const char *what, int line)
{
    s_checks++;
    if (!ok) {
        fprintf(stderr, "nbt_test: line %d: FAILED: %s\n", line, what);
        exit(1);
    }
}

/* --- test-side encoding (RFC 1001 14.1, first level) --- */

static int put_name(BYTE *p, const char *name, BYTE suffix, int star)
{
    BYTE raw[16];
    int i;

    memset(raw, star ? 0 : ' ', 15);
    i = (int)strlen(name);
    memcpy(raw, name, (size_t)(i < 15 ? i : 15));
    raw[15] = suffix;
    p[0] = 32;
    for (i = 0; i < 16; i++) {
        p[1 + 2 * i] = (BYTE)('A' + (raw[i] >> 4));
        p[2 + 2 * i] = (BYTE)('A' + (raw[i] & 15));
    }
    p[33] = 0;
    return 34;
}

static int put16be(BYTE *p, unsigned v)
{
    p[0] = (BYTE)(v >> 8);
    p[1] = (BYTE)v;
    return 2;
}

/* An NBNS response: header, one answer record with rdata. */
static int nbns_response(BYTE *p, unsigned trn, unsigned flags,
                         const char *name, BYTE suffix, int star,
                         unsigned type, const BYTE *rdata, int rdlen)
{
    int o = 0;

    o += put16be(p + o, trn);
    o += put16be(p + o, flags);
    o += put16be(p + o, 0);         /* qdcount */
    o += put16be(p + o, 1);         /* ancount */
    o += put16be(p + o, 0);
    o += put16be(p + o, 0);
    o += put_name(p + o, name, suffix, star);
    o += put16be(p + o, type);
    o += put16be(p + o, 1);         /* class IN */
    o += put16be(p + o, 0);         /* TTL */
    o += put16be(p + o, 0);
    o += put16be(p + o, (unsigned)rdlen);
    memcpy(p + o, rdata, (size_t)rdlen);
    return o + rdlen;
}

/* Parses p at every length below n: no result is checked, only that
 * the parsers stay inside the packet (ASan). */
static void truncations(const BYTE *p, int n)
{
    NbnsAnswer a;
    NbStatus st;
    SmbNeg neg;
    BYTE *copy;
    int i, code, rcode, an;

    for (i = 0; i < n; i++) {
        copy = (BYTE *)calloc((size_t)(i > 0 ? i : 1), 1);
        if (copy == NULL) {
            fprintf(stderr, "nbt_test: out of memory\n");
            exit(1);
        }
        memcpy(copy, p, (size_t)i);
        nbns_parse_answer(copy, i, &a);
        nbns_parse_status(copy, i, &st);
        nbt_session_parse(copy, i, &code);
        smb_parse_negotiate(copy, i, &neg);
        dns_parse(copy, i, 0x4E44, &rcode, &an);
        free(copy);
    }
}

/* --- builders --- */

static void test_builders(void)
{
    BYTE b[256], e[34];
    int n;

    n = nbns_query(b, sizeof(b), 0x1234, "office", NB_SFX_LMB, 1);
    CHECK(n == 50);
    CHECK(b[0] == 0x12 && b[1] == 0x34);
    CHECK(b[2] == 0x01 && b[3] == 0x10);        /* RD, B */
    CHECK(b[4] == 0 && b[5] == 1);               /* qdcount */
    put_name(e, "OFFICE", NB_SFX_LMB, 0);        /* upper case on the wire */
    CHECK(memcmp(b + 12, e, 34) == 0);
    CHECK(b[46] == 0 && b[47] == 0x20 && b[48] == 0 && b[49] == 1);

    n = nbns_query(b, sizeof(b), 0x1234, "SERVER", NB_SFX_SERVER, 0);
    CHECK(n == 50 && b[2] == 0x01 && b[3] == 0x00);  /* unicast: RD only */
    CHECK(nbns_query(b, 49, 1, "X", 0, 0) == 0);

    n = nbns_status_query(b, sizeof(b), 0x5151);
    CHECK(n == 50);
    put_name(e, "*", 0, 1);
    CHECK(memcmp(b + 12, e, 34) == 0);
    CHECK(b[47] == 0x21);

    n = nbt_session_request(b, sizeof(b), "NAS1", NB_SFX_SERVER,
                            "win98se");
    CHECK(n == 72);
    CHECK(b[0] == 0x81 && b[1] == 0 && b[2] == 0 && b[3] == 68);
    put_name(e, "NAS1", NB_SFX_SERVER, 0);
    CHECK(memcmp(b + 4, e, 34) == 0);
    put_name(e, "WIN98SE", 0, 0);
    CHECK(memcmp(b + 38, e, 34) == 0);

    n = smb_negotiate(b, sizeof(b), 0x0102);
    CHECK(n > 4 + 35);
    CHECK(b[0] == 0 && ((b[1] << 16) | (b[2] << 8) | b[3]) == n - 4);
    CHECK(b[4] == 0xFF && b[5] == 'S' && b[6] == 'M' && b[7] == 'B');
    CHECK(b[8] == 0x72);
    CHECK(b[4 + 26] == 0x02 && b[4 + 27] == 0x01);   /* PID, little endian */
    CHECK(b[4 + 32] == 0);                           /* word count */
    CHECK(smb_dialect_count() == 6);
    CHECK(strcmp(smb_dialect_name(5), "NT LM 0.12") == 0);
    CHECK(smb_dialect_name(6) == NULL && smb_dialect_name(-1) == NULL);
    {
        /* the byte block: 0x02 "name" 0 per dialect, in order */
        int off = 4 + 35, i, len = b[4 + 33] | (b[4 + 34] << 8);
        CHECK(off + len == n);
        for (i = 0; i < smb_dialect_count(); i++) {
            CHECK(b[off] == 0x02);
            CHECK(strcmp((const char *)b + off + 1, smb_dialect_name(i)) == 0);
            off += 2 + (int)strlen(smb_dialect_name(i));
        }
        CHECK(off == n);
    }

    n = dns_query_root(b, sizeof(b), 0x4E44);
    CHECK(n == 17);
    CHECK(b[0] == 0x4E && b[1] == 0x44 && b[2] == 0x01 && b[3] == 0x00);
    CHECK(b[12] == 0 && b[13] == 0 && b[14] == 2 && b[15] == 0 && b[16] == 1);
}

/* --- name service answers --- */

static void test_answer(void)
{
    static const BYTE rd2[] = {
        0x80, 0x00, 10, 1, 0, 102,       /* group flag set */
        0x00, 0x00, 10, 0, 2, 15
    };
    BYTE p[256], q[64];
    NbnsAnswer a;
    int n;

    n = nbns_response(p, 0x1D1D, 0x8500, "OFFICE", NB_SFX_LMB, 0, 0x20,
                      rd2, sizeof(rd2));
    CHECK(nbns_parse_answer(p, n, &a) == 1);
    CHECK(a.trn == 0x1D1D && a.rcode == 0 && a.nAddr == 2);
    CHECK(a.addr[0] == 0x0A010066UL && a.group[0] == 1);
    CHECK(a.addr[1] == 0x0A00020FUL && a.group[1] == 0);
    truncations(p, n);

    /* negative answer (NAM_ERR 3), no rdata */
    n = nbns_response(p, 0x0101, 0x8583, "NOSUCHWG", NB_SFX_LMB, 0, 0x20,
                      rd2, 0);
    CHECK(nbns_parse_answer(p, n, &a) == 1);
    CHECK(a.rcode == 3 && a.nAddr == 0);

    /* our own broadcast query that comes back is no answer */
    n = nbns_query(q, sizeof(q), 0x1D1D, "OFFICE", NB_SFX_LMB, 1);
    CHECK(nbns_parse_answer(q, n, &a) == 0);
    truncations(q, n);

    /* a status response is no name query answer */
    n = nbns_response(p, 1, 0x8400, "*", 0, 1, 0x21, rd2, 1);
    CHECK(nbns_parse_answer(p, n, &a) == 0);
}

static void test_status(void)
{
    BYTE rd[1 + 4 * 18 + 6 + 40], p[512];
    NbStatus st;
    const NbName *nm;
    char text[32];
    int n, o = 0;

    rd[o++] = 4;
    memcpy(rd + o, "REAL98         \x00\x04\x00", 18);          o += 18;
    memcpy(rd + o, "REAL98         \x20\x04\x00", 18);          o += 18;
    memcpy(rd + o, "\x01\x02__MSBROWSE__\x02\x01\x84\x00", 18); o += 18;
    memcpy(rd + o, "OFFICE         \x1D\x04\x00", 18);          o += 18;
    memcpy(rd + o, "\x00\xE0\x4C\x4B\x85\x6D", 6);              o += 6;
    memset(rd + o, 0, 40);                                      o += 40;
    n = nbns_response(p, 0x5151, 0x8400, "*", 0, 1, 0x21, rd, o);
    CHECK(nbns_parse_status(p, n, &st) == 1);
    CHECK(st.trn == 0x5151 && st.nNames == 4);
    CHECK(strcmp(st.names[0].name, "REAL98") == 0 && st.names[0].suffix == 0);
    CHECK(st.names[2].flags == 0x8400);
    CHECK(st.hasMac && st.mac[0] == 0x00 && st.mac[5] == 0x6D);
    nm = nb_find(&st, NB_SFX_SERVER, 0);
    CHECK(nm != NULL && strcmp(nm->name, "REAL98") == 0);
    /* nb_find skips the __MSBROWSE__ name */
    CHECK(nb_find(&st, NB_SFX_MSBROWSE, 1) == NULL);
    nm = nb_find(&st, NB_SFX_LMB, 0);
    CHECK(nm != NULL && strcmp(nm->name, "OFFICE") == 0);
    nb_name_text(text, sizeof(text), &st.names[2]);
    CHECK(strcmp(text, "__MSBROWSE__<01>") == 0);
    nb_name_text(text, sizeof(text), &st.names[3]);
    CHECK(strcmp(text, "OFFICE<1D>") == 0);
    truncations(p, n);

    /* a name count larger than the data: only the whole entries */
    p[n - (o - 0)] = 200;
    CHECK(nbns_parse_status(p, n, &st) == 1);
    CHECK(st.nNames == (o - 1) / 18);
}

/* --- session service and SMB --- */

/* An adapter status as NCBASTAT "*" leaves it in the buffer; header
 * values from the probes of Windows 95 RTM and Windows 98 SE
 * (tests/ncbprobe.c). */
static int put_astat(BYTE *p, BYTE major, BYTE minor, BYTE type,
                     unsigned maxSess, int count)
{
    static const BYTE mac[6] = { 0x00, 0xE0, 0x4C, 0x4B, 0x85, 0x6D };
    memset(p, 0, NB_ASTAT_HEADER);
    memcpy(p, mac, 6);
    p[6] = major;
    p[8] = type;
    p[9] = minor;
    p[54] = (BYTE)maxSess;
    p[55] = (BYTE)(maxSess >> 8);
    p[58] = (BYTE)count;
    return NB_ASTAT_HEADER;
}

static int put_nbuf(BYTE *p, const char *name, BYTE suffix, BYTE num,
                    BYTE flags)
{
    int i = (int)strlen(name);
    memset(p, ' ', 15);
    memcpy(p, name, (size_t)(i < 15 ? i : 15));
    p[15] = suffix;
    p[16] = num;
    p[17] = flags;
    return 18;
}

static void test_astat(void)
{
    BYTE b[NB_ASTAT_HEADER + 18 * 6];
    NbAstat h;
    NbStatus s;
    int n, cut;

    n = put_astat(b, 3, 0, 0xFE, 254, 5);
    n += put_nbuf(b + n, "WIN95RTM", 0x00, 1, 0x04);
    n += put_nbuf(b + n, "WORKGROUP", 0x00, 2, 0x84);
    n += put_nbuf(b + n, "WORKGROUP", 0x1D, 7, 0x04);
    n += put_nbuf(b + n, "\x01\x02__MSBROWSE__\x02", 0x01, 8, 0x84);
    n += put_nbuf(b + n, "DUPED", 0x20, 9, 0x06);   /* duplicate */
    CHECK(nb_parse_astat(b, n, &h, &s) == 1);
    CHECK(h.revMajor == 3 && h.revMinor == 0 && h.type == 0xFE);
    CHECK(h.maxSess == 254);
    CHECK(nb_transport(&h) == NB_TR_NBT);
    CHECK(s.hasMac && s.mac[0] == 0x00 && s.mac[5] == 0x6D);
    CHECK(s.nNames == 4 && h.nOther == 1);
    CHECK(strcmp(s.names[0].name, "WIN95RTM") == 0);
    CHECK(s.names[0].flags == 0);
    CHECK(s.names[1].flags == 0x8000);
    CHECK(strcmp(s.names[2].name, "WORKGROUP") == 0);
    CHECK(s.names[2].suffix == 0x1D && s.names[2].flags == 0);
    CHECK(nb_find(&s, 0x1D, 0) == &s.names[2]);
    CHECK(nb_find(&s, 0x01, 1) == NULL);         /* __MSBROWSE__ skipped */
    /* a name count beyond the buffer: only whole entries */
    CHECK(nb_parse_astat(b, NB_ASTAT_HEADER + 18 * 2 + 5, &h, &s) == 1);
    CHECK(s.nNames == 2);
    for (cut = 0; cut < n; cut++)
        CHECK(nb_parse_astat(b, cut, &h, &s) == (cut >= NB_ASTAT_HEADER));

    put_astat(b, 2, 34, 0xFF, 10, 0);
    CHECK(nb_parse_astat(b, NB_ASTAT_HEADER, &h, &s) == 1);
    CHECK(nb_transport(&h) == NB_TR_NETBEUI && s.nNames == 0);
    put_astat(b, 64, 0, 0x01, 250, 0);
    nb_parse_astat(b, NB_ASTAT_HEADER, &h, &s);
    CHECK(nb_transport(&h) == NB_TR_IPX);
    put_astat(b, 3, 0, 0xFF, 10, 0);
    nb_parse_astat(b, NB_ASTAT_HEADER, &h, &s);
    CHECK(nb_transport(&h) == NB_TR_UNKNOWN);
    CHECK(strcmp(nb_transport_name(NB_TR_IPX), "NetBIOS over IPX/SPX") == 0);
}

static void test_session(void)
{
    static const BYTE pos[] = { 0x82, 0, 0, 0 };
    static const BYTE neg[] = { 0x83, 0, 0, 1, 0x82 };
    static const BYTE ret[] = { 0x84, 0, 0, 6, 10, 0, 0, 1, 0, 139 };
    static const BYTE keep[] = { 0x85, 0, 0, 0 };
    int code;

    CHECK(nbt_session_parse(pos, 4, &code) == NBT_POSITIVE);
    CHECK(nbt_session_parse(neg, 5, &code) == NBT_NEGATIVE && code == 0x82);
    CHECK(nbt_session_parse(neg, 4, &code) == NBT_BAD);
    CHECK(nbt_session_parse(ret, sizeof(ret), &code) == NBT_RETARGET);
    CHECK(nbt_session_parse(keep, 4, &code) == NBT_BAD);
    CHECK(nbt_session_parse(pos, 0, &code) == NBT_BAD);
    CHECK(nbt_session_parse(pos, -1, &code) == NBT_BAD);
    CHECK(strstr(nbt_error_text(0x82), "not present") != NULL);
    CHECK(nbt_error_text(0x42) != NULL);
}

/* An SMB1 NEGOTIATE response in a session message. */
static int smb_response(BYTE *p, unsigned long status, int wc,
                        const BYTE *words, int byteCount)
{
    BYTE *h = p + 4;
    int n;

    memset(p, 0, 4 + 35 + 2 * wc + 2 + byteCount);
    h[0] = 0xFF; h[1] = 'S'; h[2] = 'M'; h[3] = 'B';
    h[4] = 0x72;
    h[5] = (BYTE)status; h[6] = (BYTE)(status >> 8);
    h[7] = (BYTE)(status >> 16); h[8] = (BYTE)(status >> 24);
    h[9] = 0x88;                        /* reply, case-insensitive */
    h[32] = (BYTE)wc;
    memcpy(h + 33, words, (size_t)(2 * wc));
    h[33 + 2 * wc] = (BYTE)byteCount;
    n = 33 + 2 * wc + 2 + byteCount;
    p[1] = 0;
    p[2] = (BYTE)(n >> 8);
    p[3] = (BYTE)n;
    return 4 + n;
}

static void test_negotiate(void)
{
    /* static: gcc -fanalyzer does not follow the computed length of the
     * memset in smb_response and takes the stack buffer as uninitialized */
    static BYTE p[256];
    BYTE words[34];
    SmbNeg r;
    int n;

    /* NT LM 0.12, 17 words, user-level security, encrypted passwords */
    memset(words, 0, sizeof(words));
    words[0] = 5;
    words[2] = 0x03;
    n = smb_response(p, 0, 17, words, 8);
    CHECK(smb_parse_negotiate(p, n, &r) == SMB_NEG_OK);
    CHECK(r.dialect == 5 && r.wordCount == 17);
    CHECK(r.hasSecMode && r.secMode == 0x03);
    truncations(p, n);

    /* LANMAN 2.1, 13 words, share-level */
    words[0] = 3;
    words[2] = 0x02;
    n = smb_response(p, 0, 13, words, 0);
    CHECK(smb_parse_negotiate(p, n, &r) == SMB_NEG_OK);
    CHECK(r.dialect == 3 && r.hasSecMode && r.secMode == 0x02);

    /* PC NETWORK PROGRAM 1.0: 1 word, no security mode */
    words[0] = 0;
    n = smb_response(p, 0, 1, words, 0);
    CHECK(smb_parse_negotiate(p, n, &r) == SMB_NEG_OK);
    CHECK(r.dialect == 0 && !r.hasSecMode);

    /* Samba with server min protocol above NT1: index 0xFFFF */
    words[0] = 0xFF;
    words[1] = 0xFF;
    n = smb_response(p, 0, 1, words, 0);
    CHECK(smb_parse_negotiate(p, n, &r) == SMB_NEG_NONE);
    truncations(p, n);

    /* an index past the offered list */
    words[0] = 9;
    words[1] = 0;
    n = smb_response(p, 0, 1, words, 0);
    CHECK(smb_parse_negotiate(p, n, &r) == SMB_NEG_BAD);

    /* error status (STATUS_NOT_SUPPORTED) */
    n = smb_response(p, 0xC00000BBUL, 0, words, 0);
    CHECK(smb_parse_negotiate(p, n, &r) == SMB_NEG_ERROR);
    CHECK(r.status == 0xC00000BBUL);

    /* no words, no error */
    n = smb_response(p, 0, 0, words, 0);
    CHECK(smb_parse_negotiate(p, n, &r) == SMB_NEG_BAD);

    /* an SMB2 header */
    memset(p, 0, 72);
    p[3] = 68;
    p[4] = 0xFE; p[5] = 'S'; p[6] = 'M'; p[7] = 'B';
    CHECK(smb_parse_negotiate(p, 72, &r) == SMB_NEG_SMB2);

    /* a session keep-alive is not an SMB answer */
    p[0] = 0x85;
    CHECK(smb_parse_negotiate(p, 72, &r) == SMB_NEG_BAD);
    CHECK(smb_parse_negotiate(p, 0, &r) == SMB_NEG_BAD);
}

/* --- DNS and addresses --- */

static void test_dns(void)
{
    BYTE p[64];
    int rcode, an;

    memset(p, 0, sizeof(p));
    p[0] = 0x4E; p[1] = 0x44;
    p[2] = 0x81; p[3] = 0x80;           /* response, RD, RA, NOERROR */
    p[7] = 13;
    CHECK(dns_parse(p, 12, 0x4E44, &rcode, &an) == 1);
    CHECK(rcode == 0 && an == 13);
    CHECK(dns_parse(p, 12, 0x4E45, &rcode, &an) == 0);
    p[3] = 0x82;                        /* SERVFAIL */
    CHECK(dns_parse(p, 12, 0x4E44, &rcode, &an) == 1 && rcode == 2);
    p[2] = 0x01;                        /* a query, not a response */
    CHECK(dns_parse(p, 12, 0x4E44, &rcode, &an) == 0);
    CHECK(dns_parse(p, 11, 0x4E44, &rcode, &an) == 0);
}

static void test_ip(void)
{
    char t[20];
    DWORD ip;

    ip_text(t, sizeof(t), 0x0A010001UL);
    CHECK(strcmp(t, "10.1.0.1") == 0);
    ip_text(t, sizeof(t), 0xFFFFFFFFUL);
    CHECK(strcmp(t, "255.255.255.255") == 0);
    CHECK(ip_parse("10.0.2.15", &ip) && ip == 0x0A00020FUL);
    CHECK(ip_parse("255.255.255.0", &ip) && ip == 0xFFFFFF00UL);
    CHECK(!ip_parse("10.0.2", &ip));
    CHECK(!ip_parse("10.0.2.256", &ip));
    CHECK(!ip_parse("10.0.2.15x", &ip));
    CHECK(!ip_parse("", &ip));
    CHECK(ip_broadcast(0x0A0100F2UL, 0xFFFFFF00UL) == 0x0A0100FFUL);
    CHECK(ip_broadcast(0x0A00020FUL, 0xFF000000UL) == 0x0AFFFFFFUL);
    CHECK(ip_broadcast(0x0A00020FUL, 0) == 0xFFFFFFFFUL);
}

/* The answer of a Windows computer with two cards on the LAN (WIN10PC,
 * captured 2026-12-10 from 10.1.0.103): one entry per card, the
 * autoconfiguration address of the card without a lease first. */
static void test_pick(void)
{
    static const BYTE rd[] = {
        0x60, 0x00, 169, 254, 113, 138,
        0x60, 0x00, 10, 1, 0, 103
    };
    DWORD ip[2], mask[2], rev[2];
    BYTE p[256];
    NbnsAnswer a;
    int n;

    n = nbns_response(p, 0x1254, 0x8500, "WIN10PC", NB_SFX_SERVER, 0, 0x20,
                      rd, sizeof(rd));
    CHECK(nbns_parse_answer(p, n, &a) == 1);
    CHECK(a.rcode == 0 && a.nAddr == 2);
    CHECK(a.addr[0] == 0xA9FE718AUL && a.addr[1] == 0x0A010067UL);

    /* REAL98, 10.1.0.156/24: the second address */
    ip[0] = 0x0A01009CUL;
    mask[0] = 0xFFFFFF00UL;
    CHECK(ip_pick_local(a.addr, a.nAddr, ip, mask, 1) == 1);
    /* the same addresses in the other order */
    rev[0] = a.addr[1];
    rev[1] = a.addr[0];
    CHECK(ip_pick_local(rev, 2, ip, mask, 1) == 0);
    /* an asker on autoconfiguration itself: the 169.254 address */
    ip[0] = 0xA9FE0102UL;
    mask[0] = 0xFFFF0000UL;
    CHECK(ip_pick_local(a.addr, a.nAddr, ip, mask, 1) == 0);
    /* no subnet in common, or the mask not known: the first one */
    ip[0] = 0x0A00020FUL;
    mask[0] = 0xFFFFFF00UL;
    CHECK(ip_pick_local(a.addr, a.nAddr, ip, mask, 1) == 0);
    ip[0] = 0x0A01009CUL;
    mask[0] = 0;
    CHECK(ip_pick_local(a.addr, a.nAddr, ip, mask, 1) == 0);
    /* the second own address matches */
    ip[0] = 0x0A00020FUL;
    mask[0] = 0xFFFFFF00UL;
    ip[1] = 0x0A01009CUL;
    mask[1] = 0xFFFFFF00UL;
    CHECK(ip_pick_local(a.addr, a.nAddr, ip, mask, 2) == 1);
    /* nothing to pick */
    CHECK(ip_pick_local(a.addr, 0, ip, mask, 2) == 0);
    CHECK(ip_pick_local(a.addr, a.nAddr, ip, mask, 0) == 0);
}

/* --- captured packets --- */

static int starts(const char *s, const char *prefix)
{
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

static void test_file(const char *path)
{
    const char *base = strrchr(path, '/');
    BYTE p[2048];
    NbnsAnswer a;
    NbStatus st;
    SmbNeg r;
    FILE *f;
    char t[24];
    int n, code, rcode, an, i;

    base = base != NULL ? base + 1 : path;
    f = fopen(path, "rb");
    if (f == NULL) {
        perror(path);
        exit(1);
    }
    n = (int)fread(p, 1, sizeof(p), f);
    fclose(f);
    printf("%s (%d bytes): ", base, n);
    if (starts(base, "answer-")) {
        CHECK(nbns_parse_answer(p, n, &a) == 1);
        printf("trn %04X rcode %d,", a.trn, a.rcode);
        for (i = 0; i < a.nAddr; i++) {
            ip_text(t, sizeof(t), a.addr[i]);
            printf(" %s", t);
        }
    } else if (starts(base, "status-")) {
        CHECK(nbns_parse_status(p, n, &st) == 1);
        CHECK(st.nNames > 0);
        printf("%d names,", st.nNames);
        for (i = 0; i < st.nNames; i++) {
            nb_name_text(t, sizeof(t), &st.names[i]);
            printf(" %s", t);
        }
    } else if (starts(base, "session-")) {
        i = nbt_session_parse(p, n, &code);
        CHECK(i == NBT_POSITIVE || i == NBT_NEGATIVE);
        printf(i == NBT_POSITIVE ? "positive" : "negative 0x%02X", code);
    } else if (starts(base, "negotiate-")) {
        i = smb_parse_negotiate(p, n, &r);
        CHECK(i == SMB_NEG_OK || i == SMB_NEG_NONE);
        if (i == SMB_NEG_OK)
            printf("%s, %d words, security mode 0x%02X",
                   smb_dialect_name(r.dialect), r.wordCount, r.secMode);
        else
            printf("no dialect accepted");
    } else if (starts(base, "dns-")) {
        CHECK(dns_parse(p, n, 0x4E44, &rcode, &an) == 1);
        printf("rcode %d, %d answers", rcode, an);
    } else {
        printf("unknown kind, only the truncations");
    }
    printf("\n");
    truncations(p, n);
}

int main(int argc, char **argv)
{
    int i;

    test_builders();
    test_answer();
    test_status();
    test_astat();
    test_session();
    test_negotiate();
    test_dns();
    test_ip();
    test_pick();
    for (i = 1; i < argc; i++)
        test_file(argv[i]);
    printf("nbt_test: OK, %d checks, %d captured packets\n", s_checks,
           argc - 1);
    return 0;
}
