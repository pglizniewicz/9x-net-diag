/*
 * Windows 9x registry: network adapters (Class=Net below HKLM\Enum),
 * network components (HKLM\Enum\Network), their bindings and devnodes,
 * the TCP/IP settings of each adapter, the computer name, workgroup and
 * primary logon. Fills NetData and the adapter tree of the Model.
 */
#ifndef NETREG_H
#define NETREG_H

#include "netdata.h"

void netreg_collect(NetData *nd, Model *m);
/* 1 = the adapter works: present, no problem, not disabled. Without
 * Config Manager data (only outside Windows 9x) its state is unknown and
 * it counts as working. */
int nr_adapter_ok(const NetData *nd, const NdAdapter *a);
/* Text of a Config Manager problem code (CM_PROB_*). */
const char *nr_problem_text(DWORD problem);

#endif
