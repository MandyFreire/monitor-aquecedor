// Copie este arquivo para "config.h" (na mesma pasta) e preencha.
// O config.h está no .gitignore e não deve ser publicado.
#pragma once

const char* WIFI_SSID     = "NOME_DA_REDE";     // só redes de 2,4 GHz
const char* WIFI_PASSWORD = "SENHA_DA_REDE";
const char* MQTT_HOST     = "192.168.0.10";     // IP do PC/Raspberry com o Mosquitto
const uint16_t MQTT_PORT  = 1883;
const char* MQTT_USER     = "";                 // vazio = sem usuário
const char* MQTT_PASS     = "";
