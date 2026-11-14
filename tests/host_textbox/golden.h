#ifndef TEXTBOX_GOLDEN_H
#define TEXTBOX_GOLDEN_H

/* Directed textbox vectors with hard-coded expectations.  Every expected
 * buffer, length, caret, scroll and drop count is written as a literal;
 * no reference model is consulted, so a shared implementation/oracle bug
 * cannot hide here. */
void run_textbox_golden_tests(void);

#endif
