/*
 * Text report: writing the Model as text and reading it back.
 *
 * The format is meant for diff between machines and for reading back
 * into NetDiag (report_parse), which then shows what the computer of
 * the report showed:
 *  - lines 1-5 are the only ones that change between two runs on the same
 *    machine (format, time of the run, computer name, program version);
 *  - one "[Section]" header per node and page, then "key=value" lines;
 *  - first the [Checks] summary, then [Check / <name>] with the details
 *    and hint of each check, [Browsing], the [Computers] summary with a
 *    [Computer / <name>] section per computer, [System], the [Tree] of
 *    adapters and components ("path=kind flags name") and the pages of
 *    each node in tree order, then the Page enum;
 *  - CRLF line ends, no tabs, no pointers or handles.
 * A key ends at the first "=": the writer turns "=" in keys and section
 * names into ":" and control characters into blanks, so that every row
 * stays one line (rec_add already keeps a line break as "\n"). Format 1 had
 * no [Computers] and no [Tree]; report_parse reads it and takes the
 * tree from the section paths.
 *
 * No Win32 call here: the host test (tests/report_test.c) builds and
 * reads reports with this file. File and clipboard: repfile.c.
 */
#include "report.h"

#define RP_FMT_MAX      2       /* the newest format report_parse reads */
#define RP_SEP          " / "
#define RP_SEPLEN       3

/* Appends s with control characters as blanks and, when key is set,
 * "=" as ":". */
static void add_clean(TextBuf *tb, const char *s, int key)
{
    char tmp[128];
    int n = 0;

    for (; *s; s++) {
        char c = *s;
        if ((BYTE)c < 0x20 || c == 0x7F)
            c = ' ';
        else if (key && c == '=')
            c = ':';
        tmp[n++] = c;
        if (n == (int)sizeof(tmp) - 1) {
            tmp[n] = 0;
            tb_add(tb, tmp);
            n = 0;
        }
    }
    tmp[n] = 0;
    tb_add(tb, tmp);
}

static void add_row(TextBuf *tb, const char *key, const char *val)
{
    add_clean(tb, key, 1);
    tb_add(tb, "=");
    add_clean(tb, val, 0);
    tb_add(tb, "\r\n");
}

static void add_header(TextBuf *tb, const char *a, const char *b)
{
    tb_line(tb, "");
    tb_add(tb, "[");
    add_clean(tb, a, 1);
    if (b != NULL) {
        tb_add(tb, RP_SEP);
        add_clean(tb, b, 1);
    }
    tb_line(tb, "]");
}

static void add_record_page(TextBuf *tb, const Record *r, int page)
{
    DWORD i;
    for (i = 0; i < rec_count(r); i++) {
        if (rec_page(r, i) == page)
            add_row(tb, rec_key(r, i), rec_val(r, i));
    }
}

/* "Name=State: result" */
static void add_summary(TextBuf *tb, const Node *n)
{
    char v[200];

    s_fmt(v, sizeof(v), "%s: %s", (LPSTR)state_name(n->state),
          (LPSTR)n->result);
    add_row(tb, n->name, v);
}

static void add_tree(TextBuf *tb, const Node *n)
{
    const Node *c;
    char path[512], v[200];

    if (n->kind != NK_ROOT) {
        report_node_path(n, path, sizeof(path));
        s_fmt(v, sizeof(v), "%s %s%s%s %s", (LPSTR)kind_report_name(n->kind),
              (LPSTR)(n->absent || n->isVirtual ? "" : "-"),
              (LPSTR)(n->absent ? "a" : ""), (LPSTR)(n->isVirtual ? "v" : ""),
              (LPSTR)n->name);
        add_row(tb, path, v);
    }
    for (c = n->child; c != NULL; c = c->next)
        add_tree(tb, c);
}

static void add_node(TextBuf *tb, const Node *n)
{
    const Node *c;
    char path[512];
    int page;

    if (n->kind != NK_ROOT) {
        report_node_path(n, path, sizeof(path));
        for (page = 0; page < PG__N; page++) {
            if (!rec_haspage(&n->rec, page))
                continue;
            add_header(tb, path, page_report_name(page));
            add_record_page(tb, &n->rec, page);
        }
    }
    for (c = n->child; c != NULL; c = c->next)
        add_node(tb, c);
}

void report_build(const Model *m, TextBuf *tb)
{
    const Node *c;
    int i;

    tb_line(tb, "NetDiag report " SI_REPORT_FMT);
    add_row(tb, "Generated", m->generated);
    add_row(tb, "Computer", m->computer);
    add_row(tb, "Program", m->program);
    tb_line(tb, "----");
    tb_line(tb, "[Checks]");
    for (i = 0; i < CK__N; i++)
        add_summary(tb, m->check[i]);
    for (i = 0; i < CK__N; i++) {
        add_header(tb, "Check", m->check[i]->name);
        add_record_page(tb, &m->check[i]->rec, PG_CHECK);
    }
    add_header(tb, "Browsing", NULL);
    add_record_page(tb, &m->browse, PG_BROWSING);
    add_header(tb, "Computers", NULL);
    for (c = m->stations->child; c != NULL; c = c->next)
        add_summary(tb, c);
    for (c = m->stations->child; c != NULL; c = c->next) {
        add_header(tb, "Computer", c->name);
        add_record_page(tb, &c->rec, PG_CHECK);
    }
    add_header(tb, "System", NULL);
    add_record_page(tb, &m->sys, PG_SYSTEM);
    add_header(tb, "Tree", NULL);
    add_tree(tb, m->root);
    add_node(tb, m->root);
}

/* --- reading --- */

/* What the rows of the current section belong to. */
typedef enum {
    SEC_NONE,       /* unknown section: rows are skipped */
    SEC_HEADER,     /* the lines before "----" */
    SEC_CHECKS,
    SEC_COMPUTERS,
    SEC_TREE,
    SEC_RECORD      /* rows go to rec, page */
} Section;

typedef struct {
    Model    *m;
    int       fmt;
    int       sec;
    Record   *rec;
    int       page;
    /* path of every node of the tree read so far, same index as node */
    char    **path;
    Node    **node;
    int       n;
    int       cap;
    int       nomem;
} Reader;

static int is_sep(const char *p)
{
    return p[0] == ' ' && p[1] == '/' && p[2] == ' ';
}

/* The last " / " in s, NULL = none. */
static char *last_sep(char *s)
{
    char *p, *last = NULL;

    for (p = s; *p; p++)
        if (is_sep(p))
            last = p;
    return last;
}

static Node *find_path(const Reader *rd, const char *path)
{
    int i;

    for (i = rd->n - 1; i >= 0; i--)
        if (s_eqi(rd->path[i], path))
            return rd->node[i];
    return NULL;
}

static char *dup_n(const char *s, int n)
{
    char *d = (char *)mem_alloc((DWORD)n + 1);

    if (d != NULL) {
        mem_copy(d, s, (DWORD)n);
        d[n] = 0;
    }
    return d;
}

/* Keeps a copy of path for node n. */
static int remember(Reader *rd, const char *path, Node *n)
{
    char *copy;

    if (rd->n == rd->cap) {
        int cap = rd->cap ? rd->cap * 2 : 64;
        char **p = (char **)mem_realloc(rd->path, (DWORD)cap * sizeof(char *));
        Node **q;

        if (p == NULL)
            return 0;
        rd->path = p;
        q = (Node **)mem_realloc(rd->node, (DWORD)cap * sizeof(Node *));
        if (q == NULL)
            return 0;
        rd->node = q;
        rd->cap = cap;
    }
    copy = dup_n(path, s_len(path));
    if (copy == NULL)
        return 0;
    rd->path[rd->n] = copy;
    rd->node[rd->n] = n;
    rd->n++;
    return 1;
}

/* The node of path, made with its parents when the report has no
 * [Tree] line for it (format 1). */
static Node *node_at(Reader *rd, char *path, int kind, const char *name)
{
    Node *n = find_path(rd, path), *parent = rd->m->root;
    const char *sep;
    char *ppath;

    if (n != NULL)
        return n;
    sep = last_sep(path);
    if (sep != NULL) {
        ppath = dup_n(path, (int)(sep - path));
        if (ppath == NULL) {
            rd->nomem = 1;
            return NULL;
        }
        parent = node_at(rd, ppath, NK_GROUP, NULL);
        mem_free(ppath);
        if (parent == NULL)
            return NULL;
    }
    n = node_new(parent, kind, sep != NULL ? sep + RP_SEPLEN : path,
                 name != NULL && name[0] ? name : NULL);
    if (n == NULL || !remember(rd, path, n)) {
        rd->nomem = 1;
        return NULL;
    }
    return n;
}

static Node *find_child(const Node *parent, const char *name)
{
    Node *c;

    for (c = parent->child; c != NULL; c = c->next)
        if (s_eqi(c->name, name))
            return c;
    return NULL;
}

/* "State: result" into a check or computer node. */
static void set_summary(Node *n, const char *v)
{
    const char *p;
    char state[24];
    int st, len;

    for (p = v; *p && !(p[0] == ':' && p[1] == ' '); p++)
        ;
    len = (int)(p - v) + 1;
    s_cpy(state, v, len < (int)sizeof(state) ? len : (int)sizeof(state));
    st = state_parse(state);
    n->state = st >= 0 ? st : ST_INFO;
    s_cpy(n->result, *p ? p + 2 : "", sizeof(n->result));
}

/* "kind flags name" of a [Tree] row. */
static void tree_row(Reader *rd, char *path, char *v)
{
    char *flags = v, *name;
    int kind;
    Node *n;

    while (*flags && *flags != ' ')
        flags++;
    if (*flags)
        *flags++ = 0;
    name = flags;
    while (*name && *name != ' ')
        name++;
    if (*name)
        *name++ = 0;
    kind = kind_parse(v);
    if (kind < 0 || kind == NK_ROOT)
        kind = NK_GROUP;
    n = node_at(rd, path, kind, name);
    if (n == NULL)
        return;
    n->absent = s_findi(flags, "a") != NULL;
    n->isVirtual = s_findi(flags, "v") != NULL;
}

static void section(Reader *rd, char *name)
{
    char *sep = last_sep(name);
    Node *n;
    int i, page;

    rd->sec = SEC_NONE;
    rd->rec = NULL;
    if (s_eqi(name, "Checks")) {
        rd->sec = SEC_CHECKS;
    } else if (s_eqi(name, "Computers")) {
        rd->sec = SEC_COMPUTERS;
    } else if (s_eqi(name, "Tree")) {
        rd->sec = SEC_TREE;
    } else if (s_eqi(name, "Browsing")) {
        rd->sec = SEC_RECORD;
        rd->rec = &rd->m->browse;
        rd->page = PG_BROWSING;
    } else if (s_eqi(name, "System")) {
        rd->sec = SEC_RECORD;
        rd->rec = &rd->m->sys;
        rd->page = PG_SYSTEM;
    } else if (sep != NULL) {
        *sep = 0;
        sep += RP_SEPLEN;
        if (s_eqi(name, "Check")) {
            for (i = 0; i < CK__N; i++)
                if (s_eqi(rd->m->check[i]->name, sep)) {
                    rd->sec = SEC_RECORD;
                    rd->rec = &rd->m->check[i]->rec;
                    rd->page = PG_CHECK;
                }
            return;
        }
        if (s_eqi(name, "Computer")) {
            n = find_child(rd->m->stations, sep);
            if (n == NULL)
                n = node_new(rd->m->stations, NK_STATION, sep, sep);
            if (n == NULL) {
                rd->nomem = 1;
                return;
            }
            rd->sec = SEC_RECORD;
            rd->rec = &n->rec;
            rd->page = PG_CHECK;
            return;
        }
        page = page_parse(sep);
        if (page < 0 || name[0] == 0)
            return;
        n = node_at(rd, name, NK_GROUP, NULL);
        if (n == NULL)
            return;
        rd->sec = SEC_RECORD;
        rd->rec = &n->rec;
        rd->page = page;
    }
}

static void row(Reader *rd, char *key, char *v)
{
    Model *m = rd->m;
    Node *n;
    int i;

    switch (rd->sec) {
    case SEC_HEADER:
        if (s_eqi(key, "Generated"))
            s_cpy(m->generated, v, sizeof(m->generated));
        else if (s_eqi(key, "Computer"))
            s_cpy(m->computer, v, sizeof(m->computer));
        else if (s_eqi(key, "Program"))
            s_cpy(m->program, v, sizeof(m->program));
        break;
    case SEC_CHECKS:
        for (i = 0; i < CK__N; i++)
            if (s_eqi(m->check[i]->name, key))
                set_summary(m->check[i], v);
        break;
    case SEC_COMPUTERS:
        n = find_child(m->stations, key);
        if (n == NULL)
            n = node_new(m->stations, NK_STATION, key, key);
        if (n == NULL)
            rd->nomem = 1;
        else
            set_summary(n, v);
        break;
    case SEC_TREE:
        tree_row(rd, key, v);
        break;
    case SEC_RECORD:
        rec_add(rd->rec, rd->page, key, v);
        if (!rd->rec->lastOk)
            rd->nomem = 1;
        break;
    default:
        break;
    }
}

/* A node that only the section paths of a format 1 report made: its
 * kind and label from the rows of its General page. */
static void guess_kind(Node *n)
{
    const char *cls, *desc;
    Node *c;

    for (c = n->child; c != NULL; c = c->next)
        guess_kind(c);
    if (n->kind != NK_GROUP)
        return;
    cls = rec_find(&n->rec, PG_GENERAL, "Enum.Class");
    if (cls == NULL)
        return;
    if (s_eqi(cls, "Net"))
        n->kind = NK_ADAPTER;
    else if (s_eqi(cls, "NetTrans"))
        n->kind = NK_PROTOCOL;
    else if (s_eqi(cls, "NetClient"))
        n->kind = NK_CLIENT;
    else if (s_eqi(cls, "NetService"))
        n->kind = NK_SERVICE;
    desc = rec_find(&n->rec, PG_GENERAL, "Enum.DeviceDesc");
    if (desc != NULL && desc[0])
        s_cpy(n->name, desc, sizeof(n->name));
}

/* After a run the Details of the Master browser check have the
 * Browsing rows on a page of their own (browse_verdict copies them
 * before the Computers page adds its row); the report writes them once,
 * in [Browsing]. */
static void browse_page(Model *m)
{
    Record *dst = &m->check[CK_BROWSER]->rec;
    DWORD i;

    for (i = 0; i < rec_count(&m->browse); i++)
        if (!s_eqi(rec_key(&m->browse, i), "Computers"))
            rec_add(dst, PG_BROWSING, rec_key(&m->browse, i),
                    rec_val(&m->browse, i));
}

static int parse_fmt(const char *line)
{
    const char *p;
    int v = 0;

    if (!s_starti(line, "NetDiag report "))
        return -1;
    p = line + 15;
    if (*p < '0' || *p > '9')
        return -1;
    while (*p >= '0' && *p <= '9' && v < 1000)
        v = v * 10 + (*p++ - '0');
    return *p == 0 ? v : -1;
}

int report_parse(Model *m, const char *text, DWORD len)
{
    Reader rd;
    char *buf, *p, *line, *eq;
    const char *end;
    int first = 1, i, r = RP_OK;

    buf = (char *)mem_alloc(len + 1);
    if (buf == NULL)
        return RP_NOMEM;
    mem_copy(buf, text, len);
    buf[len] = 0;
    mem_zero(&rd, sizeof(rd));
    rd.m = m;
    rd.sec = SEC_HEADER;
    end = buf + len;
    for (p = buf; p < end && r == RP_OK && !rd.nomem; ) {
        line = p;
        while (p < end && *p != '\r' && *p != '\n' && *p != 0)
            p++;
        if (p < end && *p == '\r' && p + 1 < end && p[1] == '\n')
            *p++ = 0;
        if (p < end)
            *p++ = 0;
        if (first) {
            first = 0;
            rd.fmt = parse_fmt(line);
            if (rd.fmt < 1)
                r = RP_NOTREPORT;
            else if (rd.fmt > RP_FMT_MAX)
                r = RP_NEWER;
            continue;
        }
        if (rd.sec == SEC_HEADER && s_eqi(line, "----")) {
            rd.sec = SEC_NONE;
            continue;
        }
        if (line[0] == '[' && line[s_len(line) - 1] == ']'
            && s_findi(line, "=") == NULL) {
            line[s_len(line) - 1] = 0;
            section(&rd, line + 1);
            continue;
        }
        eq = (char *)s_findi(line, "=");
        if (eq == NULL)
            continue;
        *eq = 0;
        row(&rd, line, eq + 1);
    }
    if (first)
        r = RP_NOTREPORT;
    if (r == RP_OK && rd.nomem)
        r = RP_NOMEM;
    if (r == RP_OK) {
        guess_kind(m->root);
        browse_page(m);
        m->loaded = 1;
    }
    for (i = 0; i < rd.n; i++)
        mem_free(rd.path[i]);
    mem_free(rd.path);
    mem_free(rd.node);
    mem_free(buf);
    return r;
}
