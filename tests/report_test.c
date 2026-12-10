/*
 * Host test of the report text (src/report.c): a model written, read
 * back and written again gives the same text and the same fields; every
 * truncated report is read without a memory error; the reports named on
 * the command line (format 1 and 2, from the VMs) are read, a report of
 * the current format is written again byte for byte, and writing what
 * was read is stable.
 *
 *   build/host/report_test [report.txt ...]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "report.h"

static int s_checks, s_failed;

static void check(int ok, const char *what, int line)
{
    s_checks++;
    if (!ok) {
        s_failed++;
        printf("FAIL line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x) != 0, #x, __LINE__)

static Node *add(Node *parent, int kind, const char *rkey, const char *name)
{
    Node *n = node_new(parent, kind, rkey, name);

    if (n == NULL) {
        printf("out of memory\n");
        exit(2);
    }
    return n;
}

/* A model with every kind of section and the characters that the writer
 * has to change. */
static Model *sample(void)
{
    Model *m = model_new();
    Node *ad, *tcp, *cl, *grp, *st;

    if (m == NULL)
        exit(2);
    s_cpy(m->generated, "2026-12-09 21:41:23", sizeof(m->generated));
    s_cpy(m->computer, "WIN98SE", sizeof(m->computer));
    s_cpy(m->program, "NetDiag 0.1", sizeof(m->program));
    check_set(m->check[CK_ADAPTER], ST_OK, "Realtek RTL8029(AS)");
    check_set(m->check[CK_BROWSER], ST_WARN, "No master: %s", "WORKGROUP<1D>");
    check_set(m->check[CK_WINS], ST_INFO, "");
    rec_add(&m->check[CK_ADAPTER]->rec, PG_CHECK, "Result", "OK: x");
    rec_add(&m->check[CK_BROWSER]->rec, PG_CHECK, "Hint",
            "line\r\nbreak\ttab");
    rec_add(&m->browse, PG_BROWSING, "LANA[6]", "NetBEUI, a=b (rev 2.34)");
    rec_add(&m->browse, PG_BROWSING, "Key=with=equals", "v");
    rec_add(&m->sys, PG_SYSTEM, "OS", "Windows 98 SE");
    rec_add(&m->sys, PG_SYSTEM, "[Bracket]", "]");

    ad = add(m->root, NK_ADAPTER, "PCI\\VEN_10EC&DEV_8029\\BUS_00",
             "Realtek RTL8029(AS)");
    rec_add(&ad->rec, PG_GENERAL, "Enum.Class", "Net");
    rec_add(&ad->rec, PG_TCPIP, "IPAddress", "10.0.2.15");
    tcp = add(ad, NK_PROTOCOL, "MSTCP\\0001", "TCP/IP");
    rec_add(&tcp->rec, PG_DRIVER, "DriverDesc", "TCP/IP");
    cl = add(tcp, NK_CLIENT, "VREDIR\\0000", "Client for Microsoft Networks");
    rec_add(&cl->rec, PG_BINDINGS, "VSERVER\\0015", "");
    ad = add(m->root, NK_ADAPTER, "Root\\Net\\0000", "Dial-Up Adapter");
    ad->isVirtual = 1;
    ad->absent = 1;
    grp = add(m->root, NK_GROUP, "Other", "Other components");
    add(grp, NK_SERVICE, "VSERVER\\0000", "File and printer sharing");

    st = add(m->stations, NK_STATION, "WIN95RTM", "WIN95RTM");
    check_set(st, ST_OK, "10.0.9.53, NT LM 0.12");
    rec_add(&st->rec, PG_CHECK, "TCPIP.Address", "10.0.9.53");
    st = add(m->stations, NK_STATION, "OLDPC", "OLDPC");
    check_set(st, ST_ERROR, "No answer on any transport");
    return m;
}

static void build(const Model *m, TextBuf *tb)
{
    tb_init(tb);
    report_build(m, tb);
    if (tb->p == NULL) {
        printf("out of memory\n");
        exit(2);
    }
}

static int count(const Node *n)
{
    const Node *c;
    int k = 0;

    for (c = n->child; c != NULL; c = c->next)
        k += 1 + count(c);
    return k;
}

static void test_round_trip(void)
{
    Model *a = sample(), *b = model_new();
    TextBuf ta, tb;
    const Node *ad, *n;

    build(a, &ta);
    CHECK(b != NULL);
    CHECK(report_parse(b, ta.p, ta.len) == RP_OK);
    CHECK(b->loaded);
    CHECK(s_eqi(b->generated, "2026-12-09 21:41:23"));
    CHECK(s_eqi(b->computer, "WIN98SE"));
    CHECK(s_eqi(b->program, "NetDiag 0.1"));
    CHECK(b->check[CK_ADAPTER]->state == ST_OK);
    CHECK(s_eqi(b->check[CK_ADAPTER]->result, "Realtek RTL8029(AS)"));
    CHECK(b->check[CK_BROWSER]->state == ST_WARN);
    CHECK(s_eqi(b->check[CK_BROWSER]->result, "No master: WORKGROUP<1D>"));
    CHECK(b->check[CK_WINS]->state == ST_INFO);
    CHECK(b->check[CK_WINS]->result[0] == 0);
    CHECK(b->check[CK_DNS]->state == ST_NOTRUN);
    /* rec_add keeps a line break as "\n" */
    CHECK(s_eqi(rec_find(&b->check[CK_BROWSER]->rec, PG_CHECK, "Hint"),
                "line\\nbreak tab"));
    CHECK(s_eqi(rec_find(&b->browse, PG_BROWSING, "LANA[6]"),
                "NetBEUI, a=b (rev 2.34)"));
    CHECK(s_eqi(rec_find(&b->browse, PG_BROWSING, "Key:with:equals"), "v"));
    CHECK(s_eqi(rec_find(&b->sys, PG_SYSTEM, "[Bracket]"), "]"));
    CHECK(count(b->root) == 6);
    /* the Browsing rows on a page of the Master browser check */
    CHECK(s_eqi(rec_find(&b->check[CK_BROWSER]->rec, PG_BROWSING,
                         "LANA[6]"), "NetBEUI, a=b (rev 2.34)"));
    CHECK(!rec_haspage(&b->check[CK_DNS]->rec, PG_BROWSING));
    ad = b->root->child;
    CHECK(ad != NULL && ad->kind == NK_ADAPTER);
    CHECK(ad != NULL && s_eqi(ad->name, "Realtek RTL8029(AS)"));
    CHECK(ad != NULL && !ad->absent && !ad->isVirtual);
    CHECK(ad != NULL && s_eqi(rec_find(&ad->rec, PG_TCPIP, "IPAddress"),
                              "10.0.2.15"));
    n = ad != NULL ? ad->child : NULL;
    CHECK(n != NULL && n->kind == NK_PROTOCOL && s_eqi(n->name, "TCP/IP"));
    n = n != NULL ? n->child : NULL;
    CHECK(n != NULL && n->kind == NK_CLIENT
          && s_eqi(n->rkey, "VREDIR\\0000")
          && rec_haspage(&n->rec, PG_BINDINGS));
    n = ad != NULL ? ad->next : NULL;
    CHECK(n != NULL && n->absent && n->isVirtual
          && s_eqi(n->name, "Dial-Up Adapter"));
    n = n != NULL ? n->next : NULL;
    CHECK(n != NULL && n->kind == NK_GROUP && n->child != NULL
          && n->child->kind == NK_SERVICE);
    CHECK(model_nstations(b) == 2);
    n = model_station(b, 0);
    CHECK(n != NULL && n->kind == NK_STATION && n->state == ST_OK
          && s_eqi(rec_find(&n->rec, PG_CHECK, "TCPIP.Address"),
                   "10.0.9.53"));
    n = model_station(b, 1);
    CHECK(n != NULL && n->state == ST_ERROR && s_eqi(n->name, "OLDPC"));
    CHECK(model_station(b, 2) == NULL);

    build(b, &tb);
    CHECK(ta.len == tb.len && memcmp(ta.p, tb.p, ta.len) == 0);
    if (ta.len != tb.len || memcmp(ta.p, tb.p, ta.len) != 0)
        printf("--- written ---\n%s--- read and written ---\n%s", ta.p, tb.p);
    tb_free(&tb);
    model_free(b);

    /* LF line ends read the same */
    {
        char *lf = (char *)malloc(ta.len + 1);
        DWORD i, k = 0;

        if (lf == NULL)
            exit(2);
        for (i = 0; i < ta.len; i++)
            if (ta.p[i] != '\r')
                lf[k++] = ta.p[i];
        b = model_new();
        CHECK(report_parse(b, lf, k) == RP_OK);
        build(b, &tb);
        CHECK(ta.len == tb.len && memcmp(ta.p, tb.p, ta.len) == 0);
        tb_free(&tb);
        model_free(b);
        free(lf);
    }

    /* every truncation */
    {
        DWORD len;
        int r;

        for (len = 0; len <= ta.len; len++) {
            b = model_new();
            r = report_parse(b, ta.p, len);
            if (len < 16)
                CHECK(r == RP_NOTREPORT);
            else
                CHECK(r == RP_OK);
            model_free(b);
        }
    }
    tb_free(&ta);
    model_free(a);
}

static void test_bad(void)
{
    static const char *const bad[] = {
        "", "hello", "NetDiag report", "NetDiag report x", "NetDiag report 0",
        "NetDiag report 1x"
    };
    static const char odd[] = "NetDiag report 1\nx=y\n----\nz=1\n"
        "[A / B / C / General]\nEnum.Class=NetTrans\n[Check / Nope]\nk=v\n"
        "[ / General]\nq=1\n";
    Model *m;
    unsigned i;

    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        m = model_new();
        CHECK(report_parse(m, bad[i], (DWORD)strlen(bad[i])) == RP_NOTREPORT);
        CHECK(!m->loaded);
        model_free(m);
    }
    m = model_new();
    CHECK(report_parse(m, "NetDiag report 3\r\n", 18) == RP_NEWER);
    model_free(m);
    /* a section path deeper than its tree, rows before any section, an
     * unknown check and an empty path */
    m = model_new();
    CHECK(report_parse(m, odd, (DWORD)strlen(odd)) == RP_OK);
    CHECK(count(m->root) == 3);
    CHECK(m->root->child != NULL && m->root->child->child != NULL
          && m->root->child->child->child != NULL
          && m->root->child->child->child->kind == NK_PROTOCOL);
    model_free(m);
}

static char *read_file(const char *path, DWORD *len)
{
    FILE *f = fopen(path, "rb");
    char *p;
    long n;

    if (f == NULL)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    p = (char *)malloc((size_t)n + 1);
    if (p != NULL && fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    *len = (DWORD)n;
    return p;
}

/* A report of a VM: read, written, read and written again. */
static void test_file(const char *path)
{
    Model *a = model_new(), *b = model_new();
    TextBuf ta, tb;
    DWORD len;
    char *p = read_file(path, &len);
    int r;

    if (p == NULL || a == NULL || b == NULL) {
        printf("%s: cannot read\n", path);
        s_failed++;
        free(p);
        model_free(a);
        model_free(b);
        return;
    }
    r = report_parse(a, p, len);
    if (r == RP_NOTREPORT) {
        /* not every .txt of a cache directory is a report */
        printf("%s: not a report, skipped\n", path);
    } else {
        CHECK(r == RP_OK);
        CHECK(a->check[CK_ADAPTER]->state >= ST_OK);
        /* on Windows NT (Wine) the adapters are not read */
        if (a->check[CK_ADAPTER]->state != ST_INFO)
            CHECK(a->root->child != NULL
                  && a->root->child->kind == NK_ADAPTER);
        build(a, &ta);
        /* a report of this format is written again as it was */
        if (len >= 18 && memcmp(p, "NetDiag report " SI_REPORT_FMT "\r\n",
                                18) == 0) {
            CHECK(ta.len == len && memcmp(ta.p, p, len) == 0);
            if (ta.len != len || memcmp(ta.p, p, len) != 0)
                printf("%s: first write differs from the file\n", path);
        }
        CHECK(report_parse(b, ta.p, ta.len) == RP_OK);
        build(b, &tb);
        CHECK(ta.len == tb.len && memcmp(ta.p, tb.p, ta.len) == 0);
        if (ta.len != tb.len || memcmp(ta.p, tb.p, ta.len) != 0)
            printf("%s: second write differs\n", path);
        tb_free(&ta);
        tb_free(&tb);
    }
    free(p);
    model_free(a);
    model_free(b);
}

int main(int argc, char **argv)
{
    int i;

    test_round_trip();
    test_bad();
    for (i = 1; i < argc; i++)
        test_file(argv[i]);
    printf("report_test: %d checks, %d failed, %d reports\n", s_checks,
           s_failed, argc - 1);
    return s_failed ? 1 : 0;
}
