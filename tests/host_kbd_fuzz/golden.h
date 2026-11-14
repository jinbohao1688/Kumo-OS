#ifndef GOLDEN_H
#define GOLDEN_H

/* Directed vectors with hard-coded expectations.  No reference model is
 * consulted: every expected ASCII byte, modifier value and parser state is
 * written out literally, so a shared bug in the model cannot hide here. */
void run_golden_tests(void);

#endif
