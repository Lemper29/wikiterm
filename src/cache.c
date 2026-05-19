#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "cache.h"
#include "cJSON.h"

#define FILE_PATH_DEFAULT "wiki_cache.json"
static const char *file_path = FILE_PATH_DEFAULT;

static struct CacheMeta *list_head;
static struct CacheMeta *list_tail;

static size_t hash_bucket_count = 1024;
static struct CacheMeta **hash_buckets;

static unsigned fnv1a_u32(const char *s)
{
	uint32_t h = 2166136261u;
	for (; *s; ++s)
		h = (h ^ (unsigned char)*s) * 16777619u;
	return h;
}

static void hash_init(void)
{
	if (hash_buckets)
		return;
	hash_buckets = calloc(hash_bucket_count, sizeof(struct CacheMeta *));
	if (!hash_buckets)
		exit(1);
}

static struct CacheMeta *hash_find(const char *key)
{
	unsigned h = fnv1a_u32(key) % hash_bucket_count;
	for (struct CacheMeta *p = hash_buckets[h]; p; p = p->hh_next)
		if (strcmp(p->key, key) == 0)
			return p;
	return NULL;
}

static void hash_put(struct CacheMeta *m)
{
	unsigned h = fnv1a_u32(m->key) % hash_bucket_count;
	m->hh_next = hash_buckets[h];
	m->hh_bucket = h;
	hash_buckets[h] = m;
}

static void hash_remove(struct CacheMeta *m)
{
	unsigned h = m->hh_bucket;
	struct CacheMeta **pp = &hash_buckets[h];
	while (*pp) {
		if (*pp == m) {
			*pp = m->hh_next;
			break;
		}
		pp = &(*pp)->hh_next;
	}
	m->hh_next = NULL;
}

static char *strdup_or_die(const char *s)
{
	if (!s)
		return NULL;
	size_t n = strlen(s) + 1;
	char *p = malloc(n);
	if (!p)
		exit(1);
	memcpy(p, s, n);
	return p;
}

static char *json_escape(const char *s)
{
	if (!s)
		return strdup("");
	
	size_t len = strlen(s);
	size_t escaped_len = len + 1;
	for (size_t i = 0; i < len; i++) {
		if (s[i] == '"' || s[i] == '\\' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')
			escaped_len++;
	}
	
	char *result = malloc(escaped_len);
	if (!result)
		return NULL;
	
	size_t j = 0;
	for (size_t i = 0; i < len; i++) {
		switch (s[i]) {
			case '"':  result[j++] = '\\'; result[j++] = '"'; break;
			case '\\': result[j++] = '\\'; result[j++] = '\\'; break;
			case '\n': result[j++] = '\\'; result[j++] = 'n'; break;
			case '\r': result[j++] = '\\'; result[j++] = 'r'; break;
			case '\t': result[j++] = '\\'; result[j++] = 't'; break;
			default:   result[j++] = s[i]; break;
		}
	}
	result[j] = '\0';
	return result;
}

static char *json_unescape(const char *s)
{
	if (!s)
		return NULL;
	
	size_t len = strlen(s);
	char *result = malloc(len + 1);
	if (!result)
		return NULL;
	
	size_t j = 0;
	for (size_t i = 0; i < len; i++) {
		if (s[i] == '\\' && i + 1 < len) {
			switch (s[i + 1]) {
				case 'n': result[j++] = '\n'; i++; break;
				case 'r': result[j++] = '\r'; i++; break;
				case 't': result[j++] = '\t'; i++; break;
				case '"': result[j++] = '"'; i++; break;
				case '\\': result[j++] = '\\'; i++; break;
				default: result[j++] = s[i]; break;
			}
		} else {
			result[j++] = s[i];
		}
	}
	result[j] = '\0';
	return result;
}

int cache_init(void)
{
	hash_init();
	
	FILE *f = fopen(file_path, "r");
	if (!f)
		return 0;
	
	char line[5 * 1024 * 1024];
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\n")] = 0;
		if (strlen(line) == 0)
			continue;
		
		cJSON *json = cJSON_Parse(line);
		if (!json)
			continue;
		
		cJSON *title = cJSON_GetObjectItem(json, "title");
		cJSON *extract = cJSON_GetObjectItem(json, "extract");
		
		if (!cJSON_IsString(title) || !cJSON_IsString(extract)) {
			cJSON_Delete(json);
			continue;
		}
		
		char *value = json_unescape(extract->valuestring);
		if (!value) {
			cJSON_Delete(json);
			continue;
		}
		
		struct CacheMeta *existing = hash_find(title->valuestring);
		if (existing) {
			free(existing->value);
			existing->value = value;
			existing->size = strlen(value);
		} else {
			struct CacheMeta *m = malloc(sizeof(*m));
			if (m) {
				m->key = strdup_or_die(title->valuestring);
				m->value = value;
				m->size = strlen(value);
				m->prev = list_tail;
				m->next = NULL;
				m->hh_next = NULL;
				
				if (list_tail)
					list_tail->next = m;
				else
					list_head = m;
				list_tail = m;
				hash_put(m);
			} else {
				free(value);
			}
		}
		cJSON_Delete(json);
	}
	fclose(f);
	return 1;
}

void cache_free(void)
{
	struct CacheMeta *p = list_head;
	while (p) {
		struct CacheMeta *n = p->next;
		free(p->key);
		free(p->value);
		free(p);
		p = n;
	}
	list_head = list_tail = NULL;
	free(hash_buckets);
	hash_buckets = NULL;
}

char *cache_get(const char *key)
{
	struct CacheMeta *m = hash_find(key);
	return m ? m->value : NULL;
}

void cache_put(const char *key, const char *value)
{
	hash_init();
	
	struct CacheMeta *m = hash_find(key);
	if (m) {
		free(m->value);
		m->value = strdup_or_die(value);
		m->size = strlen(m->value);
		return;
	}
	
	m = malloc(sizeof(*m));
	if (!m)
		return;
	
	m->key = strdup_or_die(key);
	m->value = strdup_or_die(value);
	m->size = strlen(m->value);
	m->prev = list_tail;
	m->next = NULL;
	m->hh_next = NULL;
	
	if (list_tail)
		list_tail->next = m;
	else
		list_head = m;
	list_tail = m;
	hash_put(m);
}

int cache_save(void)
{
	FILE *f = fopen(file_path, "w");
	if (!f)
		return 0;
	
	for (struct CacheMeta *p = list_head; p; p = p->next) {
		char *escaped_key = json_escape(p->key);
		char *escaped_value = json_escape(p->value);
		
		if (escaped_key && escaped_value) {
			fprintf(f, "{\"title\":\"%s\",\"extract\":\"%s\"}\n", escaped_key, escaped_value);
		}
		
		free(escaped_key);
		free(escaped_value);
	}
	
	fclose(f);
	return 1;
}
