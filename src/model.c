#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "model.h"
#include "transfer.h"

static cJSON *model;

static cJSON *load_file(const char *path) {
    FILE *f = fopen(path, "r");
    if(f == NULL) return NULL;

    // Merging may make the data larger than what fits in a message
    const size_t max_len = 2*TRANSFER_MAX_LEN;
    char *buff = malloc(max_len + 1);
    cJSON *json = NULL;
    if(buff) {
        buff[fread(buff, 1, max_len, f)] = '\0';
        json = cJSON_Parse(buff);
        free(buff);
    }
    fclose(f);

    if(!cJSON_IsObject(json)) {
        cJSON_Delete(json);
        return NULL;
    }
    return json;
}

static void temp_path(const char *path, char *out, size_t len) {
    snprintf(out, len, "%s.new", path);
}

void model_load(const char *path) {
    cJSON_Delete(model);
    model = load_file(path);
    if(model == NULL) {
        // The power was lost right before the rename in model_save()
        char tmp[32];
        temp_path(path, tmp, sizeof(tmp));
        model = load_file(tmp);
    }
    if(model == NULL) model = cJSON_CreateObject();
}

bool model_is_news(const char *json) {
    cJSON *update = cJSON_Parse(json);
    bool is_news = false;
    if(cJSON_IsObject(update)) {
        const cJSON *item;
        cJSON_ArrayForEach(item, update) {
            if(strcmp(item->string, "timestamp") == 0) continue;
            const cJSON *old = cJSON_GetObjectItemCaseSensitive(model, item->string);
            is_news = is_news || !old || !cJSON_Compare(old, item, true);
        }
    }
    cJSON_Delete(update);
    return is_news;
}

model_result_t model_merge(const char *json, int64_t *timestamp) {
    *timestamp = 0;
    cJSON *update = cJSON_Parse(json);
    if(!cJSON_IsObject(update)) {
        cJSON_Delete(update);
        return MODEL_INVALID;
    }

    cJSON *time = cJSON_DetachItemFromObjectCaseSensitive(update, "timestamp");
    *timestamp = cJSON_GetFixed(time, 0);
    cJSON_Delete(time);

    bool changed = false;
    while(update->child) {
        cJSON *item = cJSON_DetachItemViaPointer(update, update->child);
        cJSON *old = cJSON_GetObjectItemCaseSensitive(model, item->string);
        if(old && cJSON_Compare(old, item, true)) {
            cJSON_Delete(item);
            continue;
        }
        if(old) cJSON_ReplaceItemViaPointer(model, old, item);
        else    cJSON_AddItemToObject(model, item->string, item);
        changed = true;
    }
    cJSON_Delete(update);
    return changed ? MODEL_UPDATED : MODEL_UNCHANGED;
}

bool model_save(const char *path) {
    char tmp[32];
    temp_path(path, tmp, sizeof(tmp));

    // Large enough for most, so that it doesn't have to grow several times
    char *text = cJSON_PrintBuffered(model, 4096, false);
    if(text == NULL) return false;

    bool ok = false;
    FILE *f = fopen(tmp, "w");
    if(f) {
        const size_t len = strlen(text);
        ok = fwrite(text, 1, len, f) == len;
        ok = (fclose(f) == 0) && ok;
    }
    cJSON_free(text);
    if(!ok) return false;

    // SPIFFS can't rename over an existing file
    remove(path);
    return rename(tmp, path) == 0;
}

const cJSON *model_get(void) {
    return model;
}
