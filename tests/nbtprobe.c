/*
 * Host tool (Linux, POSIX sockets): the master browser steps of NetDiag
 * with the packet code of src/nbt.c, against a real network.
 *
 *   nbtprobe WORKGROUP BCAST        name query WORKGROUP<1D> to BCAST,
 *                                   node status, session and NEGOTIATE
 *                                   to each answer
 *   nbtprobe -h IP NAME             session to NAME<20> at IP + NEGOTIATE
 *   nbtprobe -d DNSIP               root NS query
 *
 * With NBTPROBE_DUMP=<dir> every packet received is also written to
 * <dir>/<kind>-<n>.bin (kind: answer, status, session, negotiate, dns);
 * nbt_test reads such files (make hosttest PACKETS=<dir>). They hold the
 * names and MAC addresses of the LAN: keep them out of the repository.
 *
 * Not shipped; for checking nbt.c on the LAN before the Windows build.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include "nbt.h"

static void dump(const char *kind, const BYTE *p, int n)
{
    const char *dir = getenv("NBTPROBE_DUMP");
    char path[512];
    FILE *f;
    int seq = 0;

    if (dir == NULL || n <= 0)
        return;
    /* the first free number: runs add to the files of earlier runs */
    do {
        snprintf(path, sizeof(path), "%s/%s-%d.bin", dir, kind, ++seq);
        f = fopen(path, "rb");
        if (f != NULL)
            fclose(f);
    } while (f != NULL);
    f = fopen(path, "wb");
    if (f == NULL) {
        perror(path);
        return;
    }
    fwrite(p, 1, (size_t)n, f);
    fclose(f);
}

static int udp_ask(DWORD to, int port, const BYTE *q, int qn, BYTE *ans,
                   int cap, int bcast, int (*accept)(const BYTE *, int, void *),
                   void *ctx, int ms, const char *kind)
{
    struct sockaddr_in a;
    struct pollfd pf;
    int s = socket(AF_INET, SOCK_DGRAM, 0), on = 1, n, got = 0;

    if (s < 0)
        return -1;
    if (bcast)
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    a.sin_addr.s_addr = htonl((uint32_t)to);
    if (sendto(s, q, (size_t)qn, 0, (struct sockaddr *)&a, sizeof(a)) < 0) {
        perror("sendto");
        close(s);
        return -1;
    }
    pf.fd = s;
    pf.events = POLLIN;
    while (poll(&pf, 1, ms) > 0) {
        n = (int)recv(s, ans, (size_t)cap, 0);
        if (n > 0 && accept(ans, n, ctx)) {
            dump(kind, ans, n);
            got++;
        }
    }
    close(s);
    return got;
}

static int on_answer(const BYTE *p, int n, void *ctx)
{
    NbnsAnswer a;
    char ip[20];
    int i;

    (void)ctx;
    if (!nbns_parse_answer(p, n, &a))
        return 0;
    printf("answer trn=%u rcode=%d:", a.trn, a.rcode);
    for (i = 0; i < a.nAddr; i++) {
        ip_text(ip, sizeof(ip), a.addr[i]);
        printf(" %s%s", ip, a.group[i] ? "(group)" : "");
        ((DWORD *)ctx)[0]++;
        ((DWORD *)ctx)[(((DWORD *)ctx)[0])] = a.addr[i];
    }
    printf("\n");
    return 1;
}

static NbStatus g_status;

static int on_status(const BYTE *p, int n, void *ctx)
{
    char t[40];
    int i;

    (void)ctx;
    if (!nbns_parse_status(p, n, &g_status))
        return 0;
    for (i = 0; i < g_status.nNames; i++) {
        nb_name_text(t, sizeof(t), &g_status.names[i]);
        printf("  %-22s %s\n", t, g_status.names[i].flags & 0x8000 ? "group" : "unique");
    }
    if (g_status.hasMac)
        printf("  MAC %02X-%02X-%02X-%02X-%02X-%02X\n", g_status.mac[0],
               g_status.mac[1], g_status.mac[2], g_status.mac[3],
               g_status.mac[4], g_status.mac[5]);
    return 1;
}

static int on_dns(const BYTE *p, int n, void *ctx)
{
    int rcode, an;
    if (!dns_parse(p, n, 0x4E44, &rcode, &an))
        return 0;
    printf("DNS answer rcode=%d ancount=%d\n", rcode, an);
    (void)ctx;
    return 1;
}

static int recv_msg(int s, BYTE *buf, int cap)
{
    struct pollfd pf;
    int got = 0, n, want = 4;

    pf.fd = s;
    pf.events = POLLIN;
    while (got < want) {
        if (poll(&pf, 1, 3000) <= 0)
            return -1;
        n = (int)recv(s, buf + got, (size_t)(cap - got), 0);
        if (n <= 0)
            return got > 0 ? got : -2;
        got += n;
        if (got >= 4)
            want = 4 + (((buf[1] & 1) << 16) | (buf[2] << 8) | buf[3]);
        if (want > cap)
            want = cap;
    }
    return got;
}

static void session(DWORD ip, const char *name)
{
    struct sockaddr_in a;
    BYTE buf[2048];
    SmbNeg neg;
    char t[20];
    int s, n, code;

    ip_text(t, sizeof(t), ip);
    s = socket(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(NB_PORT_SSN);
    a.sin_addr.s_addr = htonl((uint32_t)ip);
    if (connect(s, (struct sockaddr *)&a, sizeof(a)) < 0) {
        printf("  %s:139 connect: %s\n", t, strerror(errno));
        close(s);
        return;
    }
    n = nbt_session_request(buf, sizeof(buf), name, NB_SFX_SERVER, "NBTPROBE");
    send(s, buf, (size_t)n, 0);
    n = recv_msg(s, buf, sizeof(buf));
    dump("session", buf, n);
    switch (nbt_session_parse(buf, n, &code)) {
    case NBT_POSITIVE:
        printf("  session to %s<20>: accepted\n", name);
        break;
    case NBT_NEGATIVE:
        printf("  session to %s<20>: refused 0x%02X %s\n", name, code,
               nbt_error_text(code));
        close(s);
        return;
    default:
        printf("  session: bad answer (%d bytes)\n", n);
        close(s);
        return;
    }
    n = smb_negotiate(buf, sizeof(buf), 0x1234);
    send(s, buf, (size_t)n, 0);
    n = recv_msg(s, buf, sizeof(buf));
    dump("negotiate", buf, n);
    printf("  NEGOTIATE: %d bytes, ", n);
    switch (smb_parse_negotiate(buf, n, &neg)) {
    case SMB_NEG_OK:
        printf("dialect %d %s", neg.dialect, smb_dialect_name(neg.dialect));
        if (neg.hasSecMode)
            printf(", security mode 0x%02X", neg.secMode);
        printf("\n");
        break;
    case SMB_NEG_NONE:
        printf("no dialect accepted (0xFFFF)\n");
        break;
    case SMB_NEG_ERROR:
        printf("error status 0x%08lX\n", neg.status);
        break;
    case SMB_NEG_SMB2:
        printf("SMB2 answer\n");
        break;
    default:
        printf("not an SMB answer\n");
        break;
    }
    close(s);
}

int main(int argc, char **argv)
{
    BYTE q[64], ans[1500];
    DWORD found[NB_MAX_ADDR * 4 + 1], dst;
    const NbName *srv;
    char t[20];
    int n, i;

    if (argc == 4 && strcmp(argv[1], "-h") == 0 && ip_parse(argv[2], &dst)) {
        session(dst, argv[3]);
        return 0;
    }
    if (argc == 3 && strcmp(argv[1], "-d") == 0 && ip_parse(argv[2], &dst)) {
        n = dns_query_root(q, sizeof(q), 0x4E44);
        if (udp_ask(dst, DNS_PORT, q, n, ans, sizeof(ans), 0, on_dns, NULL, 2000,
                    "dns") <= 0)
            printf("no DNS answer\n");
        return 0;
    }
    if (argc != 3 || !ip_parse(argv[2], &dst)) {
        fprintf(stderr, "usage: nbtprobe WORKGROUP BCAST | -h IP NAME | -d DNSIP\n");
        return 1;
    }
    memset(found, 0, sizeof(found));
    n = nbns_query(q, sizeof(q), 0x1D1D, argv[1], NB_SFX_LMB, 1);
    if (udp_ask(dst, NB_PORT_NS, q, n, ans, sizeof(ans), 1, on_answer, found,
                1500, "answer") <= 0) {
        printf("no answer to %s<1D>\n", argv[1]);
        return 0;
    }
    for (i = 1; i <= (int)found[0]; i++) {
        ip_text(t, sizeof(t), found[i]);
        printf("node status of %s:\n", t);
        n = nbns_status_query(q, sizeof(q), 0x5151);
        if (udp_ask(found[i], NB_PORT_NS, q, n, ans, sizeof(ans), 0,
                    on_status, NULL, 1500, "status") <= 0) {
            printf("  no answer\n");
            continue;
        }
        srv = nb_find(&g_status, NB_SFX_SERVER, 0);
        if (srv == NULL) {
            printf("  no <20> name\n");
            continue;
        }
        session(found[i], srv->name);
    }
    return 0;
}
