#ifndef SYSCALL_H
#define SYSCALL_H

#include "efk.h"

#define SYS_WRITE              1
#define SYS_GET_VERSION        2
#define SYS_MARK_INTERACTIVE   3
#define SYS_SLEEP              4
#define SYS_READ_KEY          31
#define SYS_EXIT              60

void syscall_handler(struct regs *r);

#endif
