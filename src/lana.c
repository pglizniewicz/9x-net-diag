/*
 * The NetBIOS interface. See lana.h.
 */
#include "lana.h"
#include "netapi.h"

#define ASTAT_BUF   (NB_ASTAT_HEADER + 18 * 64)
#define POLL_MS     50
#define CANCEL_MS   2000

/* One asynchronous command: the NCB and its buffer stay allocated while
 * Windows may still write to them. */
typedef struct {
    NCB  ncb;
    BYTE buf[ASTAT_BUF];
} Pending;

/* The last command that did not complete after its cancel. */
static Pending *s_orphan;

static int nb_call(NCB *n)
{
    UCHAR r = g_net.Netbios(n);
    return r != NRC_GOODRET ? r : n->ncb_retcode;
}

int lana_read(LanaInfo *l, int cap, int *enumRc)
{
    static BYTE buf[ASTAT_BUF];
    LANA_ENUM le;
    NCB n;
    int i, count;

    *enumRc = NRC_GOODRET;
    if (g_net.Netbios == NULL)
        return -1;
    mem_zero(&n, sizeof(n));
    mem_zero(&le, sizeof(le));
    n.ncb_command = NCBENUM;
    n.ncb_buffer = (PUCHAR)&le;
    n.ncb_length = sizeof(le);
    *enumRc = nb_call(&n);
    if (*enumRc != NRC_GOODRET)
        return -2;
    count = le.length < cap ? le.length : cap;
    for (i = 0; i < count; i++) {
        mem_zero(&l[i], sizeof(l[i]));
        l[i].num = le.lana[i];
        mem_zero(&n, sizeof(n));
        mem_zero(buf, sizeof(buf));
        n.ncb_command = NCBASTAT;
        n.ncb_lana_num = le.lana[i];
        nb_raw_name(n.ncb_callname, "*", ' ', ' ');
        n.ncb_buffer = buf;
        n.ncb_length = sizeof(buf);
        l[i].rc = nb_call(&n);
        /* VNBT leaves ncb_length at 0: parse the whole buffer, the name
         * count bounds it */
        if (l[i].rc == NRC_GOODRET || l[i].rc == NRC_INCOMP) {
            nb_parse_astat(buf, sizeof(buf), &l[i].hdr, &l[i].st);
            l[i].transport = nb_transport(&l[i].hdr);
        }
    }
    return count;
}

int lana_status(BYTE lana, const char *name, BYTE suffix, DWORD ms,
                NbAstat *h, NbStatus *st)
{
    Pending *p;
    NCB c;
    DWORD start;
    int rc;

    mem_zero(h, sizeof(*h));
    mem_zero(st, sizeof(*st));
    if (g_net.Netbios == NULL)
        return NRC_SYSTEM;
    p = (Pending *)mem_alloc(sizeof(*p));
    if (p == NULL)
        return NRC_NORESOURCES;
    p->ncb.ncb_command = NCBASTAT | ASYNCH;
    p->ncb.ncb_lana_num = lana;
    nb_raw_name(p->ncb.ncb_callname, name, suffix, ' ');
    p->ncb.ncb_buffer = p->buf;
    p->ncb.ncb_length = sizeof(p->buf);
    rc = g_net.Netbios(&p->ncb);
    if (rc != NRC_GOODRET) {
        mem_free(p);
        return rc;
    }
    start = GetTickCount();
    while (p->ncb.ncb_cmd_cplt == NRC_PENDING
           && GetTickCount() - start < ms)
        Sleep(POLL_MS);
    if (p->ncb.ncb_cmd_cplt == NRC_PENDING) {
        mem_zero(&c, sizeof(c));
        c.ncb_command = NCBCANCEL;
        c.ncb_lana_num = lana;
        c.ncb_buffer = (PUCHAR)&p->ncb;
        g_net.Netbios(&c);
        start = GetTickCount();
        while (p->ncb.ncb_cmd_cplt == NRC_PENDING
               && GetTickCount() - start < CANCEL_MS)
            Sleep(POLL_MS);
        /* still pending: Windows owns the block; leave it allocated */
        if (p->ncb.ncb_cmd_cplt == NRC_PENDING) {
            s_orphan = p;
            return LANA_TIMEOUT;
        }
        mem_free(p);
        return LANA_TIMEOUT;
    }
    rc = p->ncb.ncb_cmd_cplt;
    if (rc == NRC_GOODRET || rc == NRC_INCOMP) {
        nb_parse_astat(p->buf, sizeof(p->buf), h, st);
        rc = NRC_GOODRET;
    }
    mem_free(p);
    return rc;
}

int lana_has_unique(const NbStatus *st, const char *name, BYTE suffix)
{
    int i;

    for (i = 0; i < st->nNames; i++)
        if (st->names[i].suffix == suffix
            && (st->names[i].flags & 0x8000) == 0
            && s_eqi(st->names[i].name, name))
            return 1;
    return 0;
}

const char *lana_rc_text(int rc)
{
    switch (rc) {
    case NRC_GOODRET:     return "OK";
    case NRC_CMDTMO:      return "no answer";
    case NRC_ILLCMD:      return "command not supported";
    case NRC_BRIDGE:      return "invalid LANA";
    case NRC_ENVNOTDEF:   return "LANA not reset";
    case NRC_NORESOURCES: return "no resources";
    case NRC_SYSTEM:      return "system error";
    case NRC_CMDCAN:      return "cancelled";
    case LANA_TIMEOUT:    return "no completion in time";
    default:              return "error";
    }
}

int lana_is_dialup(const BYTE *mac)
{
    return mac[0] == 0x44 && mac[1] == 0x45 && mac[2] == 0x53
           && mac[3] == 0x54;
}
