#ifndef I18N_H
#define I18N_H

#include "efk.h"

#define LANG_ZH 0
#define LANG_EN 1

enum i18n_key {
    I_DESK = 0,
    I_SHELL,
    I_SYSTEM,
    I_TOOLBOX,
    I_REG,
    I_GAME,
    I_TICKS,
    I_MOUSE,
    I_NET,
    I_NET_UP,
    I_NET_OFF,
    I_CRYPTO,
    I_DRAG,
    I_P_PERF,
    I_P_TASK,
    I_P_DISK,
    I_P_NET,
    I_P_SYS,
    I_P_TIME,
    I_P_CALC,
    I_BOOT_TITLE,
    I_BOOT_SUB,
    I_BOOT_ZH,
    I_BOOT_EN,
    I_BOOT_HINT,
    I_BOOT_NOTE,
    I_BOOT_AUTO,
    I_COUNT
};

int i18n_lang(void);
void i18n_set_lang(int l);
const char *tr(int key);
const char *i18n_dock_default(void);

int i18n_load(void);
void i18n_save(int l);
int i18n_first_boot(void);
void i18n_welcome(void);

#endif
