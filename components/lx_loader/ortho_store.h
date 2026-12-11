/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define ORTHO_STORE_KART_ID "giltal.spacekarting"
#define ORTHO_STORE_KART_VERSION "0.2.1"
static inline bool ortho_store_karting(bool enabled,const char *id,const char *version){
    return enabled && id && version && !strcmp(id,ORTHO_STORE_KART_ID) && !strcmp(version,ORTHO_STORE_KART_VERSION);
}
typedef struct {FILE *file; const uint8_t *data; size_t size,pos;} ortho_image_reader_t;
/* Bounded flash reader or ordinary file; no extra image allocation. */
static inline size_t ortho_image_read(ortho_image_reader_t *r,void *dst,size_t bytes){
    if(!bytes)return 0;
    if(r->file)return fread(dst,1,bytes,r->file);
    if(!r->data||!dst||r->pos>r->size||bytes>r->size-r->pos)return 0;
    memcpy(dst,r->data+r->pos,bytes);r->pos+=bytes;return bytes;
}
