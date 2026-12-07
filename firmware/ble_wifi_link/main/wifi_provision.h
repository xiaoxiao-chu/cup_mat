#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct {
    bool connected;
    char ssid[33];
    char ip[16];
} wifi_provision_state_t;

typedef void (*wifi_provision_notify_t)(uint32_t session, const char *stage,
    const char *ssid, const char *ip, int error, const char *message);

esp_err_t wifi_provision_init(wifi_provision_notify_t notify);
esp_err_t wifi_provision_submit(const char *ssid, const char *password, uint32_t session);
wifi_provision_state_t wifi_provision_state(void);
