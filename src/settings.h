/*
 * The settings NetDiag keeps: HKEY_CURRENT_USER\Software\NetDiag. The
 * only registry writes of the program; everything else is read-only.
 *
 *   ListShares  REG_DWORD  1 = list the shares of the computers without
 *                          asking, 0 = never list them; no value = ask
 *                          before the share lists of each run. The
 *                          window only: /report lists the shares with
 *                          /shares and never reads this value
 */
#ifndef SETTINGS_H
#define SETTINGS_H

#include "netdiag.h"

#define SET_KEY         "Software\\NetDiag"
#define SET_KEY_TEXT    "HKEY_CURRENT_USER\\Software\\NetDiag"
#define SET_SHARES      "ListShares"

#define SET_ASK         (-1)

/* 1, 0 or SET_ASK. */
int  set_shares(void);
/* Stores 1 or 0; SET_ASK deletes the value. Returns 1 on success. */
int  set_shares_put(int v);

#endif
