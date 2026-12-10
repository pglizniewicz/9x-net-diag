/*
 * NetBIOS name service, session service, SMB1 NEGOTIATE and DNS
 * packets. See nbt.h.
 */
#include "nbt.h"

static void put16(BYTE *p, WORD v)
{
    p[0] = (BYTE)(v >> 8);
    p[1] = (BYTE)v;
}

static WORD get16(const BYTE *p)
{
    return (WORD)((p[0] << 8) | p[1]);
}

static DWORD get32(const BYTE *p)
{
    return ((DWORD)p[0] << 24) | ((DWORD)p[1] << 16) | ((DWORD)p[2] << 8)
         | (DWORD)p[3];
}

static WORD le16(const BYTE *p)
{
    return (WORD)(p[0] | (p[1] << 8));
}

static DWORD le32(const BYTE *p)
{
    return (DWORD)p[0] | ((DWORD)p[1] << 8) | ((DWORD)p[2] << 16)
         | ((DWORD)p[3] << 24);
}

void nb_raw_name(BYTE *dst, const char *name, BYTE suffix, BYTE starFill)
{
    int i, star = name[0] == '*' && name[1] == 0;
    char c;

    for (i = 0; i < NB_NAME_LEN; i++) {
        c = name[i];
        if (c == 0) {
            for (; i < NB_NAME_LEN; i++)
                dst[i] = star ? starFill : ' ';
            break;
        }
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        dst[i] = (BYTE)c;
    }
    dst[NB_NAME_LEN] = suffix;
}

/* First-level encoding (RFC 1001 14.1): 0x20, 32 letters, 0x00. The
 * name is upper-cased and padded with blanks, "*" with zero bytes. */
static void nb_encode(BYTE *dst, const char *name, BYTE suffix)
{
    BYTE raw[16];
    int i;

    nb_raw_name(raw, name, suffix, 0);
    dst[0] = 0x20;
    for (i = 0; i < 16; i++) {
        dst[1 + 2 * i] = (BYTE)('A' + (raw[i] >> 4));
        dst[2 + 2 * i] = (BYTE)('A' + (raw[i] & 0x0F));
    }
    dst[33] = 0;
}

static int nbns_packet(BYTE *buf, int cap, WORD trn, WORD flags,
                       const char *name, BYTE suffix, WORD qtype)
{
    if (cap < 50)
        return 0;
    mem_zero(buf, 50);
    put16(buf, trn);
    put16(buf + 2, flags);
    put16(buf + 4, 1);          /* QDCOUNT */
    nb_encode(buf + 12, name, suffix);
    put16(buf + 46, qtype);
    put16(buf + 48, 1);         /* class IN */
    return 50;
}

int nbns_query(BYTE *buf, int cap, WORD trn, const char *name, BYTE suffix,
               int broadcast)
{
    /* RD, and B for a broadcast */
    return nbns_packet(buf, cap, trn, (WORD)(broadcast ? 0x0110 : 0x0100),
                       name, suffix, 0x0020);
}

int nbns_status_query(BYTE *buf, int cap, WORD trn)
{
    return nbns_packet(buf, cap, trn, 0x0000, "*", 0, 0x0021);
}

/* Skips a domain name (labels or a compression pointer) at off; returns
 * the offset after it, -1 when it runs past n. */
static int skip_name(const BYTE *p, int n, int off)
{
    int len;

    while (off < n) {
        len = p[off];
        if ((len & 0xC0) == 0xC0)
            return off + 2 <= n ? off + 2 : -1;
        if (len == 0)
            return off + 1;
        off += 1 + len;
    }
    return -1;
}

/* Header checks of a name service response; returns the offset of the
 * first answer record and its rdata, or -1. */
static int nbns_answer_rr(const BYTE *p, int n, WORD qtype, int *rdlen)
{
    int off, i, qd;
    WORD flags;

    if (n < 12)
        return -1;
    flags = get16(p + 2);
    if (!(flags & 0x8000) || ((flags >> 11) & 0x0F) != 0)
        return -1;
    qd = get16(p + 4);
    off = 12;
    for (i = 0; i < qd; i++) {
        off = skip_name(p, n, off);
        if (off < 0 || off + 4 > n)
            return -1;
        off += 4;
    }
    if (get16(p + 6) == 0)
        return (flags & 0x0F) != 0 ? -2 : -1;   /* negative: no answer */
    off = skip_name(p, n, off);
    if (off < 0 || off + 10 > n || get16(p + off) != qtype)
        return -1;
    *rdlen = get16(p + off + 8);
    off += 10;
    if (off + *rdlen > n)
        return -1;
    return off;
}

int nbns_parse_answer(const BYTE *p, int n, NbnsAnswer *a)
{
    int off, rdlen = 0, i;

    mem_zero(a, sizeof(*a));
    off = nbns_answer_rr(p, n, 0x0020, &rdlen);
    if (off == -1)
        return 0;
    a->trn = get16(p);
    a->rcode = get16(p + 2) & 0x0F;
    if (off < 0)
        return 1;
    for (i = 0; i + 6 <= rdlen && a->nAddr < NB_MAX_ADDR; i += 6) {
        a->group[a->nAddr] = (get16(p + off + i) & 0x8000) != 0;
        a->addr[a->nAddr++] = get32(p + off + i + 2);
    }
    return 1;
}

int nbns_parse_status(const BYTE *p, int n, NbStatus *s)
{
    int off, rdlen = 0, count, i, j;
    const BYTE *e;

    mem_zero(s, sizeof(*s));
    off = nbns_answer_rr(p, n, 0x0021, &rdlen);
    if (off < 0 || rdlen < 1)
        return 0;
    s->trn = get16(p);
    count = p[off];
    if (1 + count * 18 > rdlen)
        count = (rdlen - 1) / 18;
    for (i = 0; i < count && s->nNames < NB_MAX_NAMES; i++) {
        e = p + off + 1 + i * 18;
        for (j = 0; j < NB_NAME_LEN; j++)
            s->names[s->nNames].name[j] = (char)e[j];
        s->names[s->nNames].name[NB_NAME_LEN] = 0;
        for (j = NB_NAME_LEN - 1; j >= 0 && s->names[s->nNames].name[j] == ' ';
             j--)
            s->names[s->nNames].name[j] = 0;
        s->names[s->nNames].suffix = e[15];
        s->names[s->nNames].flags = get16(e + 16);
        s->nNames++;
    }
    if (1 + count * 18 + 6 <= rdlen) {
        mem_copy(s->mac, p + off + 1 + count * 18, 6);
        s->hasMac = 1;
    }
    return 1;
}

int nb_parse_astat(const BYTE *p, int n, NbAstat *h, NbStatus *s)
{
    const BYTE *e;
    int count, i, j;

    mem_zero(h, sizeof(*h));
    mem_zero(s, sizeof(*s));
    if (n < NB_ASTAT_HEADER)
        return 0;
    mem_copy(s->mac, p, 6);
    s->hasMac = 1;
    h->revMajor = p[6];
    h->type = p[8];
    h->revMinor = p[9];
    h->maxSess = le16(p + 54);
    count = le16(p + 58);
    if (count > (n - NB_ASTAT_HEADER) / 18)
        count = (n - NB_ASTAT_HEADER) / 18;
    for (i = 0; i < count; i++) {
        e = p + NB_ASTAT_HEADER + i * 18;
        if ((e[17] & 0x07) != 0x04 || s->nNames >= NB_MAX_NAMES) {
            h->nOther++;
            continue;
        }
        for (j = 0; j < NB_NAME_LEN; j++)
            s->names[s->nNames].name[j] = (char)e[j];
        s->names[s->nNames].name[NB_NAME_LEN] = 0;
        for (j = NB_NAME_LEN - 1; j >= 0 && s->names[s->nNames].name[j] == ' ';
             j--)
            s->names[s->nNames].name[j] = 0;
        s->names[s->nNames].suffix = e[15];
        s->names[s->nNames].flags = (WORD)(e[17] & 0x80 ? 0x8000 : 0);
        s->nNames++;
    }
    return 1;
}

int nb_transport(const NbAstat *h)
{
    if (h->revMajor == 3 && h->type == 0xFE)
        return NB_TR_NBT;
    if (h->revMajor == 2 && h->type == 0xFF)
        return NB_TR_NETBEUI;
    if (h->revMajor == 64 && h->type == 0x01)
        return NB_TR_IPX;
    return NB_TR_UNKNOWN;
}

const char *nb_transport_name(int transport)
{
    switch (transport) {
    case NB_TR_NBT:     return "NetBIOS over TCP/IP";
    case NB_TR_NETBEUI: return "NetBEUI";
    case NB_TR_IPX:     return "NetBIOS over IPX/SPX";
    default:            return "unknown transport";
    }
}

void nb_name_text(char *dst, int cap, const NbName *nm)
{
    char name[NB_NAME_LEN + 1];
    int i;

    if (s_findi(nm->name, "__MSBROWSE__") != NULL) {
        s_fmt(dst, cap, "__MSBROWSE__<%02X>", nm->suffix);
        return;
    }
    for (i = 0; i < NB_NAME_LEN && nm->name[i]; i++)
        name[i] = (BYTE)nm->name[i] < 0x20 || (BYTE)nm->name[i] > 0x7E
                  ? '.' : nm->name[i];
    name[i] = 0;
    s_fmt(dst, cap, "%s<%02X>", (LPSTR)name, nm->suffix);
}

const NbName *nb_find(const NbStatus *s, BYTE suffix, int group)
{
    int i;

    for (i = 0; i < s->nNames; i++) {
        if (s->names[i].suffix == suffix
            && ((s->names[i].flags & 0x8000) != 0) == (group != 0)
            && s_findi(s->names[i].name, "__MSBROWSE__") == NULL)
            return &s->names[i];
    }
    return NULL;
}

int nbt_session_request(BYTE *buf, int cap, const char *called,
                        BYTE calledSuffix, const char *calling)
{
    if (cap < 72)
        return 0;
    buf[0] = 0x81;
    buf[1] = 0;
    put16(buf + 2, 68);
    nb_encode(buf + 4, called, calledSuffix);
    nb_encode(buf + 38, calling, NB_SFX_WORKSTATION);
    return 72;
}

int nbt_session_parse(const BYTE *p, int n, int *code)
{
    *code = 0;
    if (n < 4)
        return NBT_BAD;
    if (p[0] == 0x82)
        return NBT_POSITIVE;
    if (p[0] == 0x83 && n >= 5) {
        *code = p[4];
        return NBT_NEGATIVE;
    }
    if (p[0] == 0x84)
        return NBT_RETARGET;
    return NBT_BAD;
}

const char *nbt_error_text(int code)
{
    switch (code) {
    case 0x80: return "not listening on called name";
    case 0x81: return "not listening for calling name";
    case 0x82: return "called name not present";
    case 0x83: return "called name present, but insufficient resources";
    case 0x8F: return "unspecified error";
    default:   return "unknown error";
    }
}

/* The dialects of the Windows 98 SE redirector (VREDIR), in its order. */
static const char *const s_dialects[] = {
    "PC NETWORK PROGRAM 1.0",
    "MICROSOFT NETWORKS 3.0",
    "DOS LM1.2X002",
    "DOS LANMAN2.1",
    "Windows for Workgroups 3.1a",
    "NT LM 0.12"
};

const char *smb_dialect_name(int index)
{
    if (index < 0 || index >= (int)SI_COUNTOF(s_dialects))
        return NULL;
    return s_dialects[index];
}

int smb_dialect_count(void)
{
    return (int)SI_COUNTOF(s_dialects);
}

int smb_negotiate(BYTE *buf, int cap, WORD pid)
{
    int i, len, off = 4 + 32 + 3;

    for (i = 0; i < (int)SI_COUNTOF(s_dialects); i++)
        off += 2 + s_len(s_dialects[i]);
    if (cap < off)
        return 0;
    mem_zero(buf, (DWORD)off);
    buf[4] = 0xFF;
    buf[5] = 'S';
    buf[6] = 'M';
    buf[7] = 'B';
    buf[8] = 0x72;              /* SMB_COM_NEGOTIATE */
    buf[4 + 9] = 0x18;          /* flags: case-insensitive, canonical */
    buf[4 + 10] = 0x01;         /* flags2: long names allowed */
    buf[4 + 26] = (BYTE)pid;
    buf[4 + 27] = (BYTE)(pid >> 8);
    buf[4 + 30] = 1;            /* MID */
    off = 4 + 32;
    buf[off++] = 0;             /* word count */
    len = 0;
    for (i = 0; i < (int)SI_COUNTOF(s_dialects); i++)
        len += 2 + s_len(s_dialects[i]);
    buf[off++] = (BYTE)len;
    buf[off++] = (BYTE)(len >> 8);
    for (i = 0; i < (int)SI_COUNTOF(s_dialects); i++) {
        buf[off++] = 0x02;
        mem_copy(buf + off, s_dialects[i], (DWORD)s_len(s_dialects[i]) + 1);
        off += s_len(s_dialects[i]) + 1;
    }
    /* session message header: type 0, 17-bit length */
    buf[0] = 0;
    buf[1] = (BYTE)(((off - 4) >> 16) & 1);
    put16(buf + 2, (WORD)(off - 4));
    return off;
}

int smb_parse_negotiate(const BYTE *p, int n, SmbNeg *r)
{
    const BYTE *h;
    WORD idx;

    mem_zero(r, sizeof(*r));
    r->dialect = -1;
    r->result = SMB_NEG_BAD;
    if (n < 4 + 4 || p[0] != 0)
        return r->result;
    h = p + 4;
    n -= 4;
    if (h[0] == 0xFE && h[1] == 'S' && h[2] == 'M' && h[3] == 'B') {
        r->result = SMB_NEG_SMB2;
        return r->result;
    }
    if (n < 35 || h[0] != 0xFF || h[1] != 'S' || h[2] != 'M' || h[3] != 'B'
        || h[4] != 0x72)
        return r->result;
    r->status = le32(h + 5);
    r->wordCount = h[32];
    if (r->status != 0) {
        r->result = SMB_NEG_ERROR;
        return r->result;
    }
    if (r->wordCount < 1) {
        r->result = SMB_NEG_BAD;
        return r->result;
    }
    idx = le16(h + 33);
    if (idx == 0xFFFF) {
        r->result = SMB_NEG_NONE;
        return r->result;
    }
    if (idx >= SI_COUNTOF(s_dialects))
        return r->result;
    r->dialect = idx;
    /* NT LM 0.12 (17 words) and LANMAN (13 words): SecurityMode next */
    if (r->wordCount >= 13 && n >= 36) {
        r->secMode = h[35];
        r->hasSecMode = 1;
    }
    r->result = SMB_NEG_OK;
    return r->result;
}

int dns_query_root(BYTE *buf, int cap, WORD id)
{
    if (cap < 17)
        return 0;
    mem_zero(buf, 17);
    put16(buf, id);
    put16(buf + 2, 0x0100);     /* RD */
    put16(buf + 4, 1);
    buf[12] = 0;                /* root */
    put16(buf + 13, 2);         /* NS */
    put16(buf + 15, 1);         /* IN */
    return 17;
}

int dns_parse(const BYTE *p, int n, WORD id, int *rcode, int *ancount)
{
    if (n < 12 || get16(p) != id || !(p[2] & 0x80))
        return 0;
    *rcode = p[3] & 0x0F;
    *ancount = get16(p + 6);
    return 1;
}

void ip_text(char *dst, int cap, DWORD ip)
{
    s_fmt(dst, cap, "%u.%u.%u.%u", (UINT)(ip >> 24) & 0xFF,
          (UINT)(ip >> 16) & 0xFF, (UINT)(ip >> 8) & 0xFF, (UINT)ip & 0xFF);
}

int ip_parse(const char *s, DWORD *ip)
{
    DWORD v = 0, part;
    int dots = 0, digits;

    while (*s == ' ')
        s++;
    for (;;) {
        part = 0;
        digits = 0;
        while (*s >= '0' && *s <= '9' && digits < 4) {
            part = part * 10 + (DWORD)(*s - '0');
            s++;
            digits++;
        }
        if (digits == 0 || part > 255)
            return 0;
        v = (v << 8) | part;
        if (dots == 3)
            break;
        if (*s != '.')
            return 0;
        s++;
        dots++;
    }
    while (*s == ' ')
        s++;
    if (*s != 0)
        return 0;
    *ip = v;
    return 1;
}

DWORD ip_broadcast(DWORD ip, DWORD mask)
{
    return ((ip & mask) | ~mask) & 0xFFFFFFFFUL;
}

int ip_pick_local(const DWORD *addr, int n, const DWORD *ip,
                  const DWORD *mask, int nIf)
{
    int i, j;

    for (i = 0; i < n; i++)
        for (j = 0; j < nIf; j++)
            if (mask[j] != 0 && ip[j] != 0
                && (addr[i] & mask[j]) == (ip[j] & mask[j]))
                return i;
    return 0;
}
