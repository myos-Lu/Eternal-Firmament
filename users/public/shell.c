#include "efk.h"
#include "keyboard.h"

static int str_eq(const char *a, const char *b) {
    while (*a && *b && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static int prompt_visible = 0;

static void shell_prompt(void) {
    if (!prompt_visible) {
        serial_write("ef> ");
        prompt_visible = 1;
    }
}

static void shell_execute(const char *cmd) {
    while (*cmd == ' ') cmd++;

    if (str_eq(cmd, "ef -v")) {
        serial_write("Eternal Firmament OS v0.1\r\n");
    } else if (str_eq(cmd, "help") || str_eq(cmd, "\\h")) {
        serial_write("Available commands:\r\n");
        serial_write("  ef -v      Show system version\r\n");
        serial_write("  help       Show this help\r\n");
        serial_write("  \\h        Alias for help\r\n");
    } else {
        serial_write("Unknown command.\r\n");
    }
}

static char shell_read_key(void) {
    while (1) {
        uint64_t c;
        __asm__ volatile ("int $0x80" : "=a"(c) : "a"((uint64_t)31) : "memory");
        if (c != 0) return (char)c;
    }
}

void shell_task(void) {
    char cmd[128];
    int pos = 0;

    shell_prompt();

    while (1) {
        char c = shell_read_key();
        if (c == 0) continue;

        if (c == '\n' || c == '\r') {
            if (pos > 0) {
                cmd[pos] = '\0';
                serial_write("\r\n");
                shell_execute(cmd);
                pos = 0;
                prompt_visible = 0;
                shell_prompt();
            } else {
                serial_write("\r\n");
                prompt_visible = 0;
                shell_prompt();
            }
        } else if (c == '\b') {
            if (pos > 0) {
                pos--;
                serial_write("\b \b");
            }
        } else if (pos < 127) {
            cmd[pos++] = c;
            char tmp[2];
            tmp[0] = c;
            tmp[1] = '\0';
            serial_write(tmp);
        }
    }
}
