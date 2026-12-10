/*
 * Record and Node storage. See model.h.
 */
#include "model.h"

void rec_init(Record *r)
{
    mem_zero(r, sizeof(*r));
}

void rec_free(Record *r)
{
    mem_free(r->str);
    mem_free(r->kv);
    rec_init(r);
}

/* Appends s to the string block. Control characters are replaced so a
 * value never breaks a report line: CR and LF become the two characters
 * "\n", other control characters become a space. Returns the offset, or
 * (DWORD)-1 when out of memory. */
static DWORD rec_str(Record *r, const char *s)
{
    DWORD need = 1, off;
    const char *p;
    char *d;

    if (s == NULL)
        s = "";
    for (p = s; *p; p++)
        need += (*p == '\r' || *p == '\n') ? 2 : 1;
    if (r->strUsed + need > r->strCap) {
        DWORD cap = r->strCap ? r->strCap : 512;
        char *blk;
        while (r->strUsed + need > cap)
            cap *= 2;
        blk = (char *)mem_realloc(r->str, cap);
        if (blk == NULL)
            return (DWORD)-1;
        r->str = blk;
        r->strCap = cap;
    }
    off = r->strUsed;
    d = r->str + off;
    for (p = s; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '\r' || c == '\n') {
            /* CRLF pairs collapse into one escape */
            if (c == '\r' && p[1] == '\n')
                p++;
            *d++ = '\\';
            *d++ = 'n';
        } else if (c < 0x20) {
            *d++ = ' ';
        } else {
            *d++ = (char)c;
        }
    }
    *d++ = 0;
    r->strUsed = (DWORD)(d - r->str);
    return off;
}

void rec_add(Record *r, int page, const char *key, const char *val)
{
    DWORD k, v;
    r->lastOk = 0;
    if (r->n == r->cap) {
        DWORD cap = r->cap ? r->cap * 2 : 16;
        KV *kv = (KV *)mem_realloc(r->kv, cap * sizeof(KV));
        if (kv == NULL)
            return;
        r->kv = kv;
        r->cap = cap;
    }
    k = rec_str(r, key);
    v = rec_str(r, val);
    if (k == (DWORD)-1 || v == (DWORD)-1)
        return;
    r->kv[r->n].page = (WORD)page;
    r->kv[r->n].flags = RS_NONE;
    r->kv[r->n].key = k;
    r->kv[r->n].val = v;
    r->kv[r->n].src = 0;
    r->n++;
    r->lastOk = 1;
}

void rec_setsrc_from(Record *r, DWORD first, int kind, const char *path,
                     const char *name)
{
    DWORD p, n, i;

    if (first >= r->n)
        return;
    /* The value name follows the path in the string block; the rows
     * share one copy. */
    p = rec_str(r, path);
    n = rec_str(r, kind == RS_KEY || kind == RS_FILE ? "" : name);
    if (p == (DWORD)-1 || n == (DWORD)-1)
        return;
    for (i = first; i < r->n; i++) {
        r->kv[i].flags = (WORD)kind;
        r->kv[i].src = p;
    }
}

void rec_setsrc(Record *r, int kind, const char *path, const char *name)
{
    if (r->lastOk && r->n > 0)
        rec_setsrc_from(r, r->n - 1, kind, path, name);
}

void ini_line(char *dst, int cap, const char *section, const char *key,
              int index)
{
    if (key[0])
        s_fmt(dst, cap, "[%s]%s=%d", (LPSTR)section, (LPSTR)key, index);
    else
        s_fmt(dst, cap, "[%s]", (LPSTR)section);
}

void file_line(char *dst, int cap, int n)
{
    s_fmt(dst, cap, "#%d", n);
}

void rec_addf(Record *r, int page, const char *key, const char *fmt, ...)
{
    char tmp[SI_FMT_MAX];
    va_list ap;
    va_start(ap, fmt);
    s_vfmt(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    rec_add(r, page, key, tmp);
}

void rec_addu(Record *r, int page, const char *key, DWORD v)
{
    rec_addf(r, page, key, "%lu", v);
}

void rec_addhex(Record *r, int page, const char *key, DWORD v)
{
    rec_addf(r, page, key, "0x%08lX", v);
}

void rec_addflags(Record *r, int page, const char *key, DWORD v,
                  const FlagName *tbl)
{
    char tmp[SI_FMT_MAX];
    s_flags(tmp, sizeof(tmp), v, tbl);
    rec_add(r, page, key, tmp);
}

void rec_addenum(Record *r, int page, const char *key, DWORD v,
                 const FlagName *tbl)
{
    char tmp[SI_FMT_MAX];
    s_enumhex(tmp, sizeof(tmp), v, tbl);
    rec_add(r, page, key, tmp);
}

void rec_addna(Record *r, int page, const char *key, const char *reason)
{
    if (reason && *reason)
        rec_addf(r, page, key, "n/a (%s)", reason);
    else
        rec_add(r, page, key, "n/a");
}

void rec_append(Record *dst, const Record *src)
{
    DWORD i;
    for (i = 0; i < src->n; i++) {
        rec_add(dst, rec_page(src, i), rec_key(src, i), rec_val(src, i));
        if (rec_srckind(src, i) != RS_NONE)
            rec_setsrc(dst, rec_srckind(src, i), rec_srckey(src, i),
                       rec_srcname(src, i));
    }
}

void rec_drop_page(Record *r, int page)
{
    DWORD i, n = 0;
    for (i = 0; i < r->n; i++) {
        if (r->kv[i].page != page)
            r->kv[n++] = r->kv[i];
    }
    r->n = n;
    r->lastOk = 0;
}

DWORD rec_count(const Record *r)
{
    return r->n;
}

int rec_page(const Record *r, DWORD i)
{
    return r->kv[i].page;
}

const char *rec_key(const Record *r, DWORD i)
{
    return r->str + r->kv[i].key;
}

const char *rec_val(const Record *r, DWORD i)
{
    return r->str + r->kv[i].val;
}

int rec_srckind(const Record *r, DWORD i)
{
    return r->kv[i].flags;
}

const char *rec_srckey(const Record *r, DWORD i)
{
    return r->kv[i].flags == RS_NONE ? "" : r->str + r->kv[i].src;
}

const char *rec_srcname(const Record *r, DWORD i)
{
    const char *p = rec_srckey(r, i);
    return r->kv[i].flags == RS_NONE ? "" : p + s_len(p) + 1;
}

int rec_haspage(const Record *r, int page)
{
    DWORD i;
    for (i = 0; i < r->n; i++) {
        if (r->kv[i].page == page)
            return 1;
    }
    return 0;
}

const char *rec_find(const Record *r, int page, const char *key)
{
    DWORD i;
    for (i = 0; i < r->n; i++) {
        if (r->kv[i].page == page && s_eqi(rec_key(r, i), key))
            return rec_val(r, i);
    }
    return NULL;
}

Node *node_new(Node *parent, int kind, const char *rkey, const char *name)
{
    Node *n = (Node *)mem_alloc(sizeof(Node));
    if (n == NULL)
        return NULL;
    n->kind = kind;
    s_cpy(n->rkey, rkey, sizeof(n->rkey));
    s_cpy(n->name, name ? name : rkey, sizeof(n->name));
    rec_init(&n->rec);
    if (parent != NULL)
        node_append(parent, n);
    return n;
}

void node_free(Node *n)
{
    Node *c, *next;
    if (n == NULL)
        return;
    for (c = n->child; c != NULL; c = next) {
        next = c->next;
        node_free(c);
    }
    rec_free(&n->rec);
    mem_free(n);
}

void node_detach(Node *n)
{
    Node *p = n->parent, *c, *prev = NULL;
    if (p == NULL)
        return;
    for (c = p->child; c != NULL; prev = c, c = c->next) {
        if (c == n) {
            if (prev)
                prev->next = n->next;
            else
                p->child = n->next;
            if (p->last == n)
                p->last = prev;
            break;
        }
    }
    n->parent = NULL;
    n->next = NULL;
}

void node_append(Node *parent, Node *n)
{
    if (n->parent != NULL)
        node_detach(n);
    n->parent = parent;
    n->next = NULL;
    if (parent->last)
        parent->last->next = n;
    else
        parent->child = n;
    parent->last = n;
}

static const char *const s_checkName[CK__N] = {
    "Network adapter", "IP address", "Protocols", "Master browser",
    "Gateway", "DNS", "WINS"
};

Model *model_new(void)
{
    Model *m = (Model *)mem_alloc(sizeof(Model));
    int i;

    if (m == NULL)
        return NULL;
    rec_init(&m->sys);
    rec_init(&m->browse);
    m->root = node_new(NULL, NK_ROOT, "Root", "Root");
    m->checks = node_new(NULL, NK_ROOT, "Checks", "Checks");
    m->stations = node_new(NULL, NK_ROOT, "Computers", "Computers");
    if (m->root == NULL || m->checks == NULL || m->stations == NULL) {
        model_free(m);
        return NULL;
    }
    for (i = 0; i < CK__N; i++) {
        m->check[i] = node_new(m->checks, NK_CHECK, s_checkName[i],
                               s_checkName[i]);
        if (m->check[i] == NULL) {
            model_free(m);
            return NULL;
        }
    }
    return m;
}

void model_free(Model *m)
{
    if (m == NULL)
        return;
    if (m->root != NULL)
        node_free(m->root);
    if (m->checks != NULL)
        node_free(m->checks);
    if (m->stations != NULL)
        node_free(m->stations);
    rec_free(&m->sys);
    rec_free(&m->browse);
    mem_free(m);
}

void check_result_row(Node *c)
{
    Record r;

    rec_init(&r);
    rec_addf(&r, PG_CHECK, "Result", "%s: %s", (LPSTR)state_name(c->state),
             (LPSTR)c->result);
    rec_append(&r, &c->rec);
    rec_free(&c->rec);
    rec_init(&c->rec);
    rec_append(&c->rec, &r);
    rec_free(&r);
}

int model_nstations(const Model *m)
{
    const Node *c;
    int n = 0;

    for (c = m->stations->child; c != NULL; c = c->next)
        n++;
    return n;
}

Node *model_station(const Model *m, int i)
{
    Node *c;

    for (c = m->stations->child; c != NULL && i > 0; c = c->next)
        i--;
    return i == 0 ? c : NULL;
}

void check_set(Node *c, int state, const char *fmt, ...)
{
    va_list ap;

    c->state = state;
    va_start(ap, fmt);
    s_vfmt(c->result, sizeof(c->result), fmt, ap);
    va_end(ap);
}

void report_node_path(const Node *n, char *dst, int cap)
{
    const Node *chain[16];
    int depth = 0, i;

    dst[0] = 0;
    for (; n != NULL && n->kind != NK_ROOT && depth < 16; n = n->parent)
        chain[depth++] = n;
    for (i = depth - 1; i >= 0; i--) {
        s_cat(dst, chain[i]->rkey, cap);
        if (i > 0)
            s_cat(dst, " / ", cap);
    }
}

static const char *const s_pageName[PG__N] = {
    "General", "Driver", "Bindings", "TCP/IP", "Check", "Browsing",
    "System"
};

static const char *const s_stateName[ST__N] = {
    "Not run", "Running", "OK", "Info", "Warning", "Error"
};

static const char *const s_kindName[NK__N] = {
    "root", "group", "adapter", "protocol", "client", "service", "check",
    "computer"
};

static int find_name(const char *const *names, int n, const char *name)
{
    int i;

    for (i = 0; i < n; i++)
        if (s_eqi(names[i], name))
            return i;
    return -1;
}

const char *page_report_name(int page)
{
    if (page < 0 || page >= PG__N)
        return "Unknown";
    return s_pageName[page];
}

const char *state_name(int state)
{
    if (state < 0 || state >= ST__N)
        return "Unknown";
    return s_stateName[state];
}

const char *kind_report_name(int kind)
{
    if (kind < 0 || kind >= NK__N)
        return "unknown";
    return s_kindName[kind];
}

int page_parse(const char *name)
{
    return find_name(s_pageName, PG__N, name);
}

int state_parse(const char *name)
{
    return find_name(s_stateName, ST__N, name);
}

int kind_parse(const char *name)
{
    return find_name(s_kindName, NK__N, name);
}
