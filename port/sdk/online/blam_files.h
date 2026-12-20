#pragma once

#define BLAM_PAGE_SIZE 12

typedef struct {
    char id[37], name[64], author[64], description[512], date[32];
    unsigned int size, type, slot, map, engine, seconds;
    unsigned long long share, unique;
} blam_file;

static inline int blam_film(const blam_file *file)
{
    return file->type == 11 || file->type == 12;
}

static inline unsigned blam_size_limit(const blam_file *file)
{
    return (blam_film(file) ? 16u : 2u) * 1024 * 1024;
}

typedef struct {
    unsigned int count, pages, total;
    blam_file files[BLAM_PAGE_SIZE];
} blam_page;

// Called by the Guide worker, outside the Guide lock.
int blam_fetch(unsigned int category, unsigned int page, const char *search, blam_page *out);

typedef struct {
    unsigned char *data;
    unsigned int size, capacity;
} blam_payload;

int blam_download(const blam_file *file, blam_payload *out);
void blam_release(blam_payload *payload);
int blam_prepare_film(const blam_file *file, blam_payload *payload);
