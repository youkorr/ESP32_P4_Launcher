/* SPDX-License-Identifier: MIT
 * Opt-in alternate executable. Keep the public .papp path and load only one
 * backend, never both FAST images. No PAPP ABI change. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
static inline bool ortho_backend_path(const char *path,char *out,size_t cap){
    if(!path||!out||!cap)return false;
    size_t n=strlen(path);
    if(n<6||strcmp(path+n-5,".papp")!=0)return false;
    int r=snprintf(out,cap,"%s.ortho",path);
    return r>=0&&(size_t)r<cap;
}
static inline bool ortho_backend_match(const char *id,const char *ver,const char *other_id,const char *other_ver){
    return id&&ver&&other_id&&other_ver&&id[0]&&ver[0]&&!strcmp(id,other_id)&&!strcmp(ver,other_ver);
}
