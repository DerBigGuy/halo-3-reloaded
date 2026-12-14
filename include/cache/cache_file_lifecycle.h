#ifndef CACHE_CACHE_FILE_LIFECYCLE_H
#define CACHE_CACHE_FILE_LIFECYCLE_H

#if !defined(_XBOX) || defined(__clang__)
#include "platform/map_data.h"

void cache_files_windows_stop_copying();
void cache_files_windows_dispose_files();
#endif

#endif
