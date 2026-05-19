#ifndef CACHE_H
#define CACHE_H

#include <stddef.h>

struct CacheMeta {
	char *key;
	char *value;
	size_t size;
	struct CacheMeta *prev;
	struct CacheMeta *next;
	struct CacheMeta *hh_next;
	unsigned hh_bucket;
};

int cache_init(void);
void cache_free(void);
char *cache_get(const char *key);
void cache_put(const char *key, const char *value);
int cache_save(void);

#endif
