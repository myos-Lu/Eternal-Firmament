#ifndef SYSCALL_H
#define SYSCALL_H

#include "efk.h"

#define SYS_WRITE              1
#define SYS_GET_VERSION        2
#define SYS_MARK_INTERACTIVE   3
#define SYS_SLEEP              4
#define SYS_TICKS              5
#define SYS_MEMINFO            6
#define SYS_PS                 7
#define SYS_REBOOT             8
#define SYS_STAT               9
#define SYS_READ_KEY          31
#define SYS_EXIT              60

void syscall_handler(struct regs *r);

#endif
