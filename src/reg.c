/*
 * Registry helpers: reading values and dumping keys into Records. Only
 * KEY_READ access is used. See reg.h.
 */
#include "reg.h"

static BYTE s_data[RG_DATA + 2];

const BYTE *reg_data(void)
{
    return s_data;
}

LONG reg_open(HKEY root, const char *path, HKEY *k)
{
    return RegOpenKeyExA(root, path, 0, KEY_READ, k);
}

int reg_subkey(HKEY k, DWORD i, char *name, DWORD cap)
{
    DWORD len = cap;
    name[0] = 0;
    if (RegEnumKeyExA(k, i, name, &len, NULL, NULL, NULL, NULL)
        != ERROR_SUCCESS)
        return 0;
    name[cap - 1] = 0;
    return 1;
}

/* REG_SZ or REG_EXPAND_SZ value (not expanded); "" when it is missing,
 * too long or of another type. */
int reg_sz(HKEY k, const char *name, char *dst, int cap)
{
    DWORD type = 0, len = (DWORD)(cap - 1);

    mem_zero(dst, (DWORD)cap);
    if (RegQueryValueExA(k, name, NULL, &type, (BYTE *)dst, &len)
            != ERROR_SUCCESS
        || (type != REG_SZ && type != REG_EXPAND_SZ)) {
        dst[0] = 0;
        return 0;
    }
    dst[cap - 1] = 0;
    return 1;
}

/* REG_DWORD, or REG_BINARY of 4 bytes (the Windows 9x DevNode values). */
int reg_dword(HKEY k, const char *name, DWORD *out)
{
    BYTE b[4];
    DWORD type = 0, len = sizeof(b);

    if (RegQueryValueExA(k, name, NULL, &type, b, &len) != ERROR_SUCCESS
        || len != 4 || (type != REG_DWORD && type != REG_BINARY))
        return 0;
    *out = (DWORD)b[0] | ((DWORD)b[1] << 8) | ((DWORD)b[2] << 16)
         | ((DWORD)b[3] << 24);
    return 1;
}

/* REG_BINARY value into s_data; returns its size, 0 = missing. */
DWORD reg_bin(HKEY k, const char *name)
{
    DWORD type = 0, len = RG_DATA;

    if (RegQueryValueExA(k, name, NULL, &type, s_data, &len)
            != ERROR_SUCCESS || type != REG_BINARY)
        return 0;
    return len;
}

static void add_value(Record *r, int page, const char *key, DWORD type,
                      BYTE *data, DWORD len)
{
    char hex[RG_BINMAX * 3 + 1];
    DWORD i, v;

    if (len > RG_DATA)
        len = RG_DATA;
    switch (type) {
    case REG_SZ:
    case REG_EXPAND_SZ:
        data[len] = 0;
        rec_add(r, page, key, (const char *)data);
        return;
    case REG_MULTI_SZ:
        /* "a|b|c": the inner terminators become '|'. */
        while (len > 0 && data[len - 1] == 0)
            len--;
        for (i = 0; i < len; i++) {
            if (data[i] == 0)
                data[i] = '|';
        }
        data[len] = 0;
        rec_add(r, page, key, (const char *)data);
        return;
    }
    v = len == 4 ? (DWORD)data[0] | ((DWORD)data[1] << 8)
                   | ((DWORD)data[2] << 16) | ((DWORD)data[3] << 24) : 0;
    if (type == REG_DWORD && len == 4) {
        rec_addf(r, page, key, "%lu (0x%08lX)", v, v);
        return;
    }
    s_hexbytes(hex, sizeof(hex), data, len < RG_BINMAX ? len : RG_BINMAX);
    if (len > RG_BINMAX)
        rec_addf(r, page, key, "%s (%lu bytes, type %lu)", (LPSTR)hex, len,
                 type);
    else if (type == REG_BINARY && len == 4)
        rec_addf(r, page, key, "%s (0x%08lX)", (LPSTR)hex, v);
    else if (type == REG_BINARY)
        rec_add(r, page, key, len ? hex : "(empty)");
    else
        rec_addf(r, page, key, "%s (type %lu)", (LPSTR)hex, type);
}

/* RS_* kind of a value of this type. The Windows 95 Registry Editor
 * shows only REG_SZ as a string; the other types get its binary icon. */
int reg_src_kind(DWORD type)
{
    return type == REG_SZ ? RS_SZ : RS_BIN;
}

/* All values of k as rows "<prefix><name>"; the unnamed value is
 * "(default)". path is the full path of k, the registry source of the
 * rows. Returns the number of values. */
int reg_dump(HKEY k, const char *path, Record *r, int page,
                    const char *prefix)
{
    char name[RG_NAME], key[RG_NAME + 200];
    DWORD i, nlen, dlen, type;
    LONG rc;
    int n = 0;

    for (i = 0; i < RG_DUMP_MAX; i++) {
        name[0] = 0;
        nlen = sizeof(name);
        dlen = RG_DATA;
        type = 0;
        rc = RegEnumValueA(k, i, name, &nlen, NULL, &type, s_data, &dlen);
        if (rc == ERROR_NO_MORE_ITEMS)
            break;
        name[sizeof(name) - 1] = 0;
        s_fmt(key, sizeof(key), "%s%s", (LPSTR)prefix,
              (LPSTR)(name[0] ? name : "(default)"));
        if (rc == ERROR_MORE_DATA) {
            rec_addna(r, page, key, "value too long");
        } else if (rc != ERROR_SUCCESS) {
            /* the name is not known to be valid: the source is the key */
            rec_addf(r, page, key, "n/a (RegEnumValueA error %ld)", rc);
            rec_setsrc(r, RS_KEY, path, NULL);
            n++;
            break;
        } else {
            add_value(r, page, key, type, s_data, dlen);
        }
        rec_setsrc(r, reg_src_kind(type), path, name);
        n++;
    }
    if (i == RG_DUMP_MAX) {
        s_fmt(key, sizeof(key), "%s(more)", (LPSTR)prefix);
        rec_addf(r, page, key, "more values not shown (the first %d read)",
                 RG_DUMP_MAX);
        rec_setsrc(r, RS_KEY, path, NULL);
    }
    return n;
}

/* Values of k and of its subkeys down to depth levels, as rows
 * "<prefix><subkey>\<name>", until the record reaches 'stop' rows. */
void reg_dump_tree(HKEY k, const char *path, Record *r, int page,
                          const char *prefix, int depth, DWORD stop)
{
    char sub[RG_NAME], pfx[RG_NAME + 200], cpath[RG_PATH];
    HKEY c;
    DWORD i;

    reg_dump(k, path, r, page, prefix);
    if (depth <= 0)
        return;
    for (i = 0; reg_subkey(k, i, sub, sizeof(sub)); i++) {
        if (rec_count(r) >= stop) {
            s_fmt(pfx, sizeof(pfx), "%s(more)", (LPSTR)prefix);
            rec_add(r, page, pfx, "more values not shown");
            return;
        }
        s_fmt(pfx, sizeof(pfx), "%s%s\\", (LPSTR)prefix, (LPSTR)sub);
        s_fmt(cpath, sizeof(cpath), "%s\\%s", (LPSTR)path, (LPSTR)sub);
        if (reg_open(k, sub, &c) == ERROR_SUCCESS) {
            reg_dump_tree(c, cpath, r, page, pfx, depth - 1, stop);
            RegCloseKey(c);
        }
    }
}


int reg_value_name(HKEY k, DWORD i, char *name, DWORD cap)
{
    DWORD len = cap;

    name[0] = 0;
    if (RegEnumValueA(k, i, name, &len, NULL, NULL, NULL, NULL)
        != ERROR_SUCCESS)
        return 0;
    name[cap - 1] = 0;
    return 1;
}
