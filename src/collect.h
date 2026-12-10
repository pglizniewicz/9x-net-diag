/*
 * One run of all checks (checks.c). The UI runs it in a worker thread
 * and shows each check as it ends; /report runs it in the main thread.
 */
#ifndef COLLECT_H
#define COLLECT_H

#include "model.h"

/* Called when a check starts (ended = 0) and when it has ended
 * (ended = 1); id is a CheckId. Runs in the thread of collect_run. After
 * the call with ended = 1 collect_run does not touch the node of that
 * check again, so another thread may read it from then on; before, only
 * its name is stable. */
typedef void (*CollectProgress)(void *ctx, int id, int ended);
/* After the checks, id CK__N + i stands for computer i of the Computers
 * page (station.h). The station nodes are all made before the first such
 * call and keep their names; their state, result and rows belong to the
 * worker until the call with ended = 1. */

/* Asks the user a question of the run (COLLECT_ASK_*); returns 1 for
 * yes, 0 for no. Called in the thread of collect_run, which waits for
 * the answer. NULL = nobody to ask: the answer is no. */
typedef int (*CollectAsk)(void *ctx, int question);
/* List the shares of the computers? WNetOpenEnum logs on to each one
 * with the Windows logon of this computer (station.c). */
#define COLLECT_ASK_SHARES  1

/* Who decides whether the shares are listed (station.c). */
#define COLLECT_SHARES_UI   0   /* the remembered answer, else ask */
#define COLLECT_SHARES_YES  1   /* /report /shares */
#define COLLECT_SHARES_NO   2   /* /report without /shares */

Model *collect_new(void);       /* all checks ST_NOTRUN, no computers */
/* shares: COLLECT_SHARES_*; cb and ask get ctx; either may be NULL. */
void   collect_run(Model *m, int shares, CollectProgress cb, CollectAsk ask,
                   void *ctx);

#endif
