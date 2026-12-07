/*
 * 天气接口 JSON 解析（network 组件内部模块）
 */
#include "weather_parse.h"

#include <string.h>

#include "cJSON.h"

esp_err_t weather_parse_geocode(const char *json, float *lat, float *lon,
                                char *name, size_t name_cap)
{
    if (json == NULL || lat == NULL || lon == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    cJSON *root = cJSON_Parse(json);
    if (root == NULL) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    esp_err_t err = ESP_FAIL;
    const cJSON *results = cJSON_GetObjectItemCaseSensitive(root, "results");
    if (cJSON_IsArray(results) && cJSON_GetArraySize(results) > 0) {
        const cJSON *first = cJSON_GetArrayItem(results, 0);
        const cJSON *jlat = cJSON_GetObjectItemCaseSensitive(first, "latitude");
        const cJSON *jlon = cJSON_GetObjectItemCaseSensitive(first, "longitude");
        if (cJSON_IsNumber(jlat) && cJSON_IsNumber(jlon)) {
            *lat = (float)jlat->valuedouble;
            *lon = (float)jlon->valuedouble;
            if (name != NULL && name_cap > 0) {
                name[0] = '\0';
                const cJSON *jname = cJSON_GetObjectItemCaseSensitive(first, "name");
                if (cJSON_IsString(jname) && jname->valuestring != NULL) {
                    strncpy(name, jname->valuestring, name_cap - 1);
                    name[name_cap - 1] = '\0';
                }
            }
            err = ESP_OK;
        }
    }

    cJSON_Delete(root);
    return err;
}

esp_err_t weather_parse_current(const char *json, float *temp_c, uint8_t *wmo_code)
{
    if (json == NULL || temp_c == NULL || wmo_code == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    cJSON *root = cJSON_Parse(json);
    if (root == NULL) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    esp_err_t err = ESP_FAIL;
    const cJSON *current = cJSON_GetObjectItemCaseSensitive(root, "current");
    if (cJSON_IsObject(current)) {
        const cJSON *jtemp = cJSON_GetObjectItemCaseSensitive(current, "temperature_2m");
        const cJSON *jcode = cJSON_GetObjectItemCaseSensitive(current, "weather_code");
        if (cJSON_IsNumber(jtemp) && cJSON_IsNumber(jcode)) {
            *temp_c = (float)jtemp->valuedouble;
            *wmo_code = (uint8_t)jcode->valueint;
            err = ESP_OK;
        }
    }

    cJSON_Delete(root);
    return err;
}