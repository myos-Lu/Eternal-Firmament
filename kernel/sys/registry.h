#ifndef REGISTRY_H
#define REGISTRY_H

#include "efk.h"

#define REG_TYPE_NONE 0
#define REG_TYPE_STR  1
#define REG_TYPE_INT  2

#define REG_MAX  64
#define REG_PLEN 48
#define REG_NLEN 24
#define REG_SLEN 64

struct reg_view {
    char path[REG_PLEN];
    char name[REG_NLEN];
    int type;
    int num;
    char str[REG_SLEN];
};

int reg_init(void);
int reg_count(void);
int reg_view_at(int i, struct reg_view *out);

int reg_type(const char *path, const char *name);
int reg_get_int(const char *path, const char *name, int def);
const char *reg_get_str(const char *path, const char *name, const char *def);

int reg_set_int(const char *path, const char *name, int v);
int reg_set_str(const char *path, const char *name, const char *v);
int reg_del(const char *path, const char *name);

int reg_save(void);
int reg_load(void);

#endif