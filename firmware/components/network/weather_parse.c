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
        if (cJSON_IsNumber(jtemp) && cJSON_IsNumber(jcode) && jcode->valueint >= 0 && jcode->valueint <= 99 &&
            jcode->valuedouble == (double)jcode->valueint && jtemp->valuedouble >= -100 && jtemp->valuedouble <= 70) {
            *temp_c = (float)jtemp->valuedouble;
            *wmo_code = (uint8_t)jcode->valueint;
            err = ESP_OK;
        }
    }

    cJSON_Delete(root);
    return err;
}
esp_err_t weather_parse_forecast(const char *json, weather_info_t *out)
{
    if (!json || !out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    if (weather_parse_current(json, &out->temperature_c, &out->wmo_code) != ESP_OK)
        return ESP_ERR_INVALID_RESPONSE;
    cJSON *root = cJSON_Parse(json);
    if (!root) return ESP_ERR_INVALID_RESPONSE;
    const cJSON *current = cJSON_GetObjectItemCaseSensitive(root, "current");
    const cJSON *humidity = cJSON_GetObjectItemCaseSensitive(current, "relative_humidity_2m");
    if (cJSON_IsNumber(humidity) && humidity->valuedouble >= 0 && humidity->valuedouble <= 100) {
        out->humidity_valid = true; out->humidity_percent = (float)humidity->valuedouble;
    }
    const cJSON *daily = cJSON_GetObjectItemCaseSensitive(root, "daily");
    const cJSON *dates = cJSON_GetObjectItemCaseSensitive(daily, "time");
    const cJSON *low = cJSON_GetObjectItemCaseSensitive(daily, "temperature_2m_min");
    const cJSON *high = cJSON_GetObjectItemCaseSensitive(daily, "temperature_2m_max");
    const cJSON *codes = cJSON_GetObjectItemCaseSensitive(daily, "weather_code");
    for (int i = 0; i < 3; ++i) {
        const cJSON *d = cJSON_GetArrayItem(dates, i), *l = cJSON_GetArrayItem(low, i);
        const cJSON *h = cJSON_GetArrayItem(high, i), *c = cJSON_GetArrayItem(codes, i);
        if (!cJSON_IsString(d) || strlen(d->valuestring) != 10 || !cJSON_IsNumber(l) ||
            !cJSON_IsNumber(h) || !cJSON_IsNumber(c) || c->valueint < 0 || c->valueint > 99 ||
            l->valuedouble > h->valuedouble) break;
        memcpy(out->days[i].date, d->valuestring, 11);
        out->days[i].low_c = (float)l->valuedouble; out->days[i].high_c = (float)h->valuedouble;
        out->days[i].wmo_code = (uint8_t)c->valueint; ++out->day_count;
    }
    cJSON_Delete(root); out->valid = true;
    return ESP_OK;
}
