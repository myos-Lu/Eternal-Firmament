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
#define SYS_OPEN              10
#define SYS_CLOSE             11
#define SYS_READ              12
#define SYS_WRITE_FILE        13
#define SYS_LSEEK             14
#define SYS_FSTAT             15
#define SYS_READDIR           16
#define SYS_MKDIR             17
#define SYS_UNLINK            18
#define SYS_SYNC              19
#define SYS_CHDIR             20
#define SYS_GETCWD            21
#define SYS_FSINFO            22
#define SYS_RENAME            23
#define SYS_RMDIR             24
#define SYS_NETINFO           25
#define SYS_PING              26
#define SYS_ASTINFO           27
#define SYS_ASTPING           28
#define SYS_DNS               29
#define SYS_UDP               30
#define SYS_HTTP              33
#define SYS_TIME              34
#define SYS_GUI               36
#define SYS_LANG              37
#define SYS_POWEROFF          38

struct net_info {
    uint8_t mac[6];
    uint8_t up;
    uint8_t pad;
    uint32_t ip;
    uint32_t gw;
};
#define SYS_READ_KEY          31
#define SYS_EXIT              60

void syscall_handler(struct regs *r);

#endif
