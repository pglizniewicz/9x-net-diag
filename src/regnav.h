/*
 * Opens a registry key, and selects one of its values, in the Registry
 * Editor of Windows 9x (regedit.exe). The regedit of Windows 95 takes no
 * key on its command line and does not remember the last key (98 and ME
 * not checked), so the program drives the tree and the value list of its
 * window with messages.
 */
#ifndef REGNAV_H
#define REGNAV_H

#include "netdiag.h"

#define RN_OK           0   /* the key, and the value if any, are selected */
#define RN_PARTIAL      1   /* a key of the path is missing; the deepest
                             * key found is selected */
#define RN_NOVALUE      2   /* the key is selected, the value list has no
                             * such value */
#define RN_NOSTART      3   /* regedit.exe did not start or has no window */
#define RN_FAILED       4   /* the window has no tree, the messages failed,
                             * the root key of the path is not in the
                             * tree or the shared memory could not be
                             * created */

/* Shows key 'path' ("HKEY_LOCAL_MACHINE\System\...") in the Registry
 * Editor and selects the value 'name' ("" = the unnamed value, NULL =
 * none). Uses a running Registry Editor or starts one. 'reached'
 * receives the path of the deepest key selected (RN_PARTIAL), the path
 * of regedit.exe (RN_NOSTART; "" when the Windows directory is not
 * known) or the cause (RN_FAILED). Windows 9x
 * only: the messages pass pointers into memory that every Windows 9x
 * process sees at the same address. */
int regnav_show(const char *path, const char *name, char *reached, int cap);

#endif
