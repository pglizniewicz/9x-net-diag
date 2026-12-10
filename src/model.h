/*
 * In-memory data model shared by the UI and the text report.
 *
 * A Record is an ordered list of (page, key, value) rows. Strings live in
 * one growable block and rows refer to them by offset, so growing the
 * block never invalidates a row. A Node is one entry of the device tree
 * (card, subsystem, or a grouping folder) and owns one Record.
 */
#ifndef MODEL_H
#define MODEL_H

#include "strutil.h"

/* Pages: one property page in the UI and one report section each. */
typedef enum {
    PG_GENERAL,     /* adapter or component: its Enum key, devnode */
    PG_DRIVER,      /* adapter or component: its class key */
    PG_BINDINGS,    /* adapter or component: what it is bound to */
    PG_TCPIP,       /* TCP/IP of an adapter: configuration and lease */
    PG_CHECK,       /* one check: what was looked at and the hint */
    PG_BROWSING,    /* workgroup, master browser, browse list */
    PG_SYSTEM,
    PG__N
} Page;

typedef enum {
    NK_ROOT,
    NK_GROUP,       /* folder without data ("Other components") */
    NK_ADAPTER,     /* Enum key of class Net */
    NK_PROTOCOL,    /* Enum\Network key of class NetTrans */
    NK_CLIENT,      /* class NetClient */
    NK_SERVICE,     /* class NetService */
    NK_CHECK,       /* one check of the Diagnosis page */
    NK_STATION,     /* a computer of the browse list (Computers page);
                     * its rows are on page PG_CHECK */
    NK__N
} NodeKind;

/* Result of a check (Node.state of an NK_CHECK node). */
typedef enum {
    ST_NOTRUN,
    ST_RUNNING,
    ST_OK,
    ST_INFO,        /* nothing wrong, but nothing to show either */
    ST_WARN,
    ST_ERROR,
    ST__N
} CheckState;

/* The checks, in the order of the Diagnosis page. */
typedef enum {
    CK_ADAPTER,
    CK_IP,
    CK_PROTOCOLS,
    CK_BROWSER,
    CK_GATEWAY,
    CK_DNS,
    CK_WINS,
    CK__N
} CheckId;

/* Source of a row (KV.flags): the row shows a value of the registry,
 * names a key, or was read from a file. The icon of the row and its
 * context menu depend on it. */
#define RS_NONE     0
#define RS_KEY      1       /* the row names a key */
#define RS_SZ       2       /* REG_SZ value */
#define RS_BIN      3       /* value of another type (REG_BINARY,
                             * REG_DWORD, ...) */
#define RS_FILE     4       /* read from a file (version resource, VxD
                             * header) or names one */
#define RS_INI      5       /* a line of a text file: an INI line
                             * (ini_line) or a line number
                             * (file_line) */

typedef struct {
    WORD  page;
    WORD  flags;    /* RS_* */
    DWORD key;      /* offset into Record.str */
    DWORD val;      /* offset into Record.str */
    DWORD src;      /* offset into Record.str of the key or file path
                     * and, after its terminator, the value name or the
                     * INI line (rec_setsrc); used when flags is not
                     * RS_NONE */
} KV;

typedef struct {
    char  *str;
    DWORD  strUsed;
    DWORD  strCap;
    KV    *kv;
    DWORD  n;
    DWORD  cap;
    int    lastOk;      /* 1 = the last rec_add stored its row */
} Record;

void        rec_init(Record *r);
void        rec_free(Record *r);
void        rec_add(Record *r, int page, const char *key, const char *val);
void        rec_addf(Record *r, int page, const char *key, const char *fmt, ...);
void        rec_addu(Record *r, int page, const char *key, DWORD v);
void        rec_addhex(Record *r, int page, const char *key, DWORD v);
void        rec_addflags(Record *r, int page, const char *key, DWORD v,
                         const FlagName *tbl);
void        rec_addenum(Record *r, int page, const char *key, DWORD v,
                        const FlagName *tbl);
void        rec_addna(Record *r, int page, const char *key, const char *reason);
void        rec_append(Record *dst, const Record *src);  /* all rows of src */
/* Removes the rows of one page. The strings stay in the block until
 * rec_free; the Record keeps its address, so pointers to it stay valid.
 * The rows after a removed one move down: their indexes shrink, so a
 * list that keeps row indexes (lv_fill) must be filled again. Until the
 * next rec_add, rec_setsrc does nothing. */
void        rec_drop_page(Record *r, int page);
DWORD       rec_count(const Record *r);
int         rec_page(const Record *r, DWORD i);
const char *rec_key(const Record *r, DWORD i);
const char *rec_val(const Record *r, DWORD i);
int         rec_haspage(const Record *r, int page);
const char *rec_find(const Record *r, int page, const char *key);
/* Sets the source of the last row added: kind is an RS_* value. For a
 * registry source, path is the full key path with the root name
 * ("HKEY_LOCAL_MACHINE\Enum\..."), name is the value name ("" = the
 * unnamed value; ignored for RS_KEY). For RS_FILE, path is the full
 * file path and name is ignored. For RS_INI, path is the full path of
 * the INI file and name the line (ini_line). Does
 * nothing when the last rec_add failed or the record is empty. */
void        rec_setsrc(Record *r, int kind, const char *path,
                       const char *name);
/* Sets the same source on rows first to the last one. */
void        rec_setsrc_from(Record *r, DWORD first, int kind,
                            const char *path, const char *name);
int         rec_srckind(const Record *r, DWORD i);  /* RS_* */
const char *rec_srckey(const Record *r, DWORD i);   /* "" = no source */
const char *rec_srcname(const Record *r, DWORD i);  /* "" = unnamed */
/* Writes the name of an RS_INI source: line 'index' (0 = the first)
 * among the lines 'key=...' of section 'section' as "[section]key=index",
 * or the section header as "[section]" when key is "". A section name
 * has no "]" and a key no "=". */
void        ini_line(char *dst, int cap, const char *section,
                     const char *key, int index);
/* Writes the name of an RS_INI source for line n (1 = the first) of a
 * file without sections: "#n". */
void        file_line(char *dst, int cap, int n);

typedef struct Node {
    int          kind;          /* NodeKind */
    int          state;         /* check: CheckState */
    DWORD        devnode;       /* adapter: 0 = no devnode */
    int          absent;        /* adapter: 1 = no devnode in Config
                                 * Manager (not present or disabled); the
                                 * tree draws it ghosted */
    int          isVirtual;     /* adapter: Dial-Up Adapter and the like */
    char         rkey[160];     /* stable report path component */
    char         name[128];     /* tree label; check: its title */
    char         result[160];   /* check: the Result column */
    char         enumKey[160];  /* path below HKLM\Enum ("PCI\...") or
                                 * Enum\Network ("MSTCP\0001") */
    Record       rec;
    struct Node *parent;
    struct Node *child;
    struct Node *last;
    struct Node *next;
    void        *hItem;         /* HTREEITEM, UI only */
} Node;

Node *node_new(Node *parent, int kind, const char *rkey, const char *name);
void  node_free(Node *n);                       /* n and its subtree */
void  node_detach(Node *n);
void  node_append(Node *parent, Node *n);

typedef struct {
    Node   *root;       /* adapters with their components below */
    Node   *checks;     /* NK_CHECK nodes, CheckId order */
    Node   *check[CK__N];
    Node   *stations;   /* NK_STATION nodes, browse list order */
    Record  sys;        /* [System] section, page PG_SYSTEM */
    Record  browse;     /* [Browsing] section, page PG_BROWSING */
    /* the report header: when and where the checks ran */
    char    generated[24];  /* "YYYY-MM-DD hh:mm:ss" */
    char    computer[64];
    char    program[48];    /* "NetDiag 26.1" */
    int     loaded;         /* 1 = read from a report file (report_parse) */
} Model;

Model *model_new(void);
void   model_free(Model *m);
int    model_nstations(const Model *m);
Node  *model_station(const Model *m, int i);     /* NULL out of range */

/* Sets the state and the Result text of a check. */
void  check_set(Node *c, int state, const char *fmt, ...);
/* Puts the row "Result=<state>: <result>" in front of the rows of a
 * check or computer, for its Details sheet. */
void  check_result_row(Node *c);

/* Report path of a node: the rkeys from the top, " / " between them. */
void report_node_path(const Node *n, char *dst, int cap);
const char *page_report_name(int page);         /* stable ASCII section name */
const char *state_name(int state);              /* "OK", "Warning", ... */
/* The reverse of page_report_name and state_name: -1 = no match. */
int         page_parse(const char *name);
int         state_parse(const char *name);
/* Report name of a node kind ("adapter", "protocol", ...) and back. */
const char *kind_report_name(int kind);
int         kind_parse(const char *name);

#endif
