/*
 * Registry helpers: values, subkeys and dumps of whole keys into the
 * rows of a Record, with the key and value as the source of each row.
 */
#ifndef REG_H
#define REG_H

#include "model.h"

#define RG_NAME         256     /* value and key name buffer */
#define RG_DATA         4096    /* value data buffer */
#define RG_BINMAX       64      /* binary data shown in hex */
#define RG_PATH         512     /* full key path with the root name */
#define RG_DUMP_MAX     1000    /* values of one key */

#define RG_HKLM         "HKEY_LOCAL_MACHINE"
#define RG_CMENUM       "HKEY_DYN_DATA\\Config Manager\\Enum"

LONG  reg_open(HKEY root, const char *path, HKEY *k);
int   reg_subkey(HKEY k, DWORD i, char *name, DWORD cap);
int   reg_value_name(HKEY k, DWORD i, char *name, DWORD cap);
/* REG_SZ or REG_EXPAND_SZ value; "" and 0 when it is missing, too long
 * or of another type. */
int   reg_sz(HKEY k, const char *name, char *dst, int cap);
/* REG_DWORD, or REG_BINARY of 4 bytes (the Windows 9x DevNode values). */
int   reg_dword(HKEY k, const char *name, DWORD *out);
/* REG_BINARY value into the buffer of reg_data(); returns its size, 0 =
 * missing. The buffer holds it until the next reg_bin or reg_dump. */
DWORD reg_bin(HKEY k, const char *name);
const BYTE *reg_data(void);
int   reg_src_kind(DWORD type);         /* RS_SZ or RS_BIN */
/* All values of k as rows "<prefix><name>" with their source. Returns
 * the number of values. */
int   reg_dump(HKEY k, const char *path, Record *r, int page,
               const char *prefix);
/* The same for k and its subkeys down to depth levels, until r has
 * 'stop' rows. */
void  reg_dump_tree(HKEY k, const char *path, Record *r, int page,
                    const char *prefix, int depth, DWORD stop);

#endif
