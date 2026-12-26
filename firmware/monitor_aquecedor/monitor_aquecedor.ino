/*
  Monitor do Aquecedor - ESP32 + 2x DS18B20 + MPU-6050 + tensão da pilha
  ----------------------------------------------------------------------
  O que faz:
    - Temperatura de entrada (fria) e saída (quente) por fora do cano
    - Detecta o pressurizador ligado pela vibração (MPU-6050 colado na carcaça)
    - Lê a tensão da pilha do aquecedor (divisor 100k/100k no GPIO34)
    - Registra a TENSÃO MÍNIMA nos primeiros segundos de cada uso (ignição),
      que é o indicador real de pilha fraca
    - Fecha cada "sessão" (pressurizador ligou e desligou) e publica um resumo:
      duração, litros estimados, temperaturas, energia estimada, pilha mínima
    - Publica tudo por MQTT; parâmetros ajustáveis por MQTT e salvos na flash

  Bibliotecas (Gerenciador de Bibliotecas da Arduino IDE):
    - PubSubClient (Nick O'Leary)
    - OneWire (Paul Stoffregen)
    - DallasTemperature (Miles Burton)
  Placa: "ESP32 Dev Module" (pacote esp32 da Espressif)

  Tópicos MQTT (BASE = casa/aquecedor):
    BASE/status              online/offline (retido, LWT)
    BASE/telemetria          JSON periódico
    BASE/evento/sessao       JSON ao fim de cada uso
    BASE/alarme/pilha_fraca  0/1 (retido)
    BASE/alarme/sem_aquecimento 0/1 (retido) - uso longo sem a saída esquentar
    BASE/cfg                 JSON com a configuração atual (retido)
    BASE/cmd/<parametro>     escreva aqui para ajustar (ex.: BASE/cmd/vib_on = 25)
*/

#include <WiFi.h>
#include <PubSubClient.h>
#include <Wire.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <Preferences.h>
#include <math.h>

// =================== AJUSTE AQUI ===================
// Wi-Fi, senha e IP do Mosquitto ficam no config.h (fora do repositório).
#if __has_include("config.h")
#include "config.h"
#else
#error "Copie config.exemplo.h para config.h e preencha Wi-Fi e MQTT_HOST"
#endif
#define BASE "casa/aquecedor"
// ===================================================

// Pinos (ESP32 DevKit 30 pinos)
const int PIN_ONEWIRE = 4;    // DS18B20 (dados) + resistor 4k7 para 3V3
const int PIN_SDA     = 21;   // MPU-6050 SDA
const int PIN_SCL     = 22;   // MPU-6050 SCL
const int PIN_PILHA   = 34;   // meio do divisor 100k/100k (ADC1, só entrada)
const int PIN_LED     = 2;    // LED azul da placa

const uint8_t MPU_ADDR = 0x68;

// ---------- Parâmetros ajustáveis (persistidos) ----------
struct Config {
  float vib_on        = 20.0;  // mg RMS para considerar pressurizador ligado
  float vib_off       = 10.0;  // mg RMS para considerar desligado (histerese)
  float t_on_s        = 2.0;   // tempo acima de vib_on para confirmar ligado
  float t_off_s       = 3.0;   // tempo abaixo de vib_off para confirmar desligado
  float vazao_lpm     = 8.0;   // vazão calibrada do chuveiro (L/min, teste do balde)
  float delta_aceso   = 8.0;   // saída - entrada (°C) para considerar aquecedor aceso
  float pilha_alarme  = 2.3;   // V: tensão mínima na ignição abaixo disso = pilha fraca
  float pilha_div     = 2.0;   // razão do divisor (calibre com o multímetro)
  float janela_ign_s  = 20.0;  // janela após ligar para capturar a queda da ignição
  float sem_aquec_s   = 60.0;  // uso maior que isso sem acender = alarme sem_aquecimento
  float min_sessao_s  = 10.0;  // sessões menores são ignoradas
  float telem_s       = 5.0;   // período da telemetria
  float sondas_inv    = 0.0;   // 1 = troca entrada/saída das DS18B20
  float bancada       = 1.0;   // 1 = imprime no monitor serial a cada 1 s
} cfg;

struct ParamDef { const char* nome; float* ptr; float minv; float maxv; };
ParamDef PARAMS[] = {
  {"vib_on",       &cfg.vib_on,       0.5, 2000},
  {"vib_off",      &cfg.vib_off,      0.5, 2000},
  {"t_on_s",       &cfg.t_on_s,       0.2, 60},
  {"t_off_s",      &cfg.t_off_s,      0.2, 60},
  {"vazao_lpm",    &cfg.vazao_lpm,    0.5, 40},
  {"delta_aceso",  &cfg.delta_aceso,  1,   60},
  {"pilha_alarme", &cfg.pilha_alarme, 0.5, 10},
  {"pilha_div",    &cfg.pilha_div,    1,   20},
  {"janela_ign_s", &cfg.janela_ign_s, 2,   120},
  {"sem_aquec_s",  &cfg.sem_aquec_s,  10,  1800},
  {"min_sessao_s", &cfg.min_sessao_s, 1,   600},
  {"telem_s",      &cfg.telem_s,      1,   600},
  {"sondas_inv",   &cfg.sondas_inv,   0,   1},
  {"bancada",      &cfg.bancada,      0,   1},
};
const int N_PARAMS = sizeof(PARAMS) / sizeof(PARAMS[0]);

// ---------- Objetos ----------
WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);
OneWire oneWire(PIN_ONEWIRE);
DallasTemperature sondas(&oneWire);
Preferences prefs;

DeviceAddress addr[2];
int nSondas = 0;

// ---------- Estado ----------
float tEntrada = NAN, tSaida = NAN;
float vibRms = 0;                 // mg
bool  mpuOk = false;
bool  pressurizador = false;
bool  aceso = false;
float pilhaV = NAN;               // tensão em repouso (média)
float pilhaMinUltima = NAN;       // mínima da última ignição
bool  alarmePilha = false, alarmeSemAquec = false;

// Sessão
bool     emSessao = false;
uint32_t sessaoInicio = 0;
float    sessaoPilhaMin = NAN;
bool     sessaoAcendeu = false;
float    sessaoTsaidaMax = -1000;
double   somaTin = 0, somaTout = 0; uint32_t nTemp = 0;            // todas as amostras
double   somaTinAceso = 0, somaToutAceso = 0; uint32_t nAceso = 0; // só com aquecedor aceso
bool     alarmeSemAquecSessao = false;

// Partidas do pressurizador na última hora
uint32_t partidas[64]; uint8_t partidasIdx = 0; uint8_t partidasN = 0;

// Vibração
float  magMedia = 1.0;            // média lenta da magnitude (g)
double somaQuad = 0; uint32_t nVib = 0;
uint32_t tVibJanela = 0, tUltAmostraMpu = 0;
uint32_t tAcimaDesde = 0, tAbaixoDesde = 0;

// Pilha (amostragem rápida na ignição)
float bufPilha[4] = {0}; uint8_t bufIdx = 0; bool bufCheio = false;
uint32_t tUltPilhaRapida = 0;

// Temporizadores
uint32_t tUltTemp = 0, tPedidoTemp = 0; bool tempPedida = false;
uint32_t tUltTelem = 0, tUltSerial = 0, tUltMqttTentativa = 0;

void atualizarPressurizador(uint32_t agora);

// =========================================================
// Configuração persistente
// =========================================================
void carregarConfig() {
  prefs.begin("aquec", true);
  for (int i = 0; i < N_PARAMS; i++) {
    *PARAMS[i].ptr = prefs.getFloat(PARAMS[i].nome, *PARAMS[i].ptr);
  }
  prefs.end();
}

void salvarParam(const char* nome, float v) {
  prefs.begin("aquec", false);
  prefs.putFloat(nome, v);
  prefs.end();
}

void publicarConfig() {
  if (!mqtt.connected()) return;
  String s = "{";
  for (int i = 0; i < N_PARAMS; i++) {
    if (i) s += ",";
    s += "\""; s += PARAMS[i].nome; s += "\":"; s += String(*PARAMS[i].ptr, 3);
  }
  s += "}";
  mqtt.publish(BASE "/cfg", s.c_str(), true);
}

// =========================================================
// MPU-6050 (registradores diretos, sem biblioteca)
// =========================================================
bool mpuEscrever(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(reg); Wire.write(val);
  return Wire.endTransmission() == 0;
}

bool mpuIniciar() {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x75);                       // WHO_AM_I
  if (Wire.endTransmission(false) != 0) return false;
  Wire.requestFrom((int)MPU_ADDR, 1);
  if (!Wire.available()) return false;
  uint8_t who = Wire.read();
  Serial.printf("MPU WHO_AM_I = 0x%02X %s\n", who,
                who == 0x68 ? "(ok)" : "(clone? seguindo mesmo assim)");
  bool ok = mpuEscrever(0x6B, 0x01);      // acorda, clock do giroscópio X
  ok &= mpuEscrever(0x1A, 0x01);          // DLPF ~184 Hz (deixa passar ~60 Hz do motor)
  ok &= mpuEscrever(0x1C, 0x00);          // acelerômetro ±2 g (16384 LSB/g)
  ok &= mpuEscrever(0x19, 0x00);          // divisor de amostragem
  return ok;
}

bool mpuLerG(float& ax, float& ay, float& az) {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x3B);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)MPU_ADDR, 6) != 6) return false;
  int16_t x = (Wire.read() << 8) | Wire.read();
  int16_t y = (Wire.read() << 8) | Wire.read();
  int16_t z = (Wire.read() << 8) | Wire.read();
  ax = x / 16384.0f; ay = y / 16384.0f; az = z / 16384.0f;
  return true;
}

// Amostra a ~400 Hz, tira a média lenta (gravidade) e acumula a vibração
void processarVibracao(uint32_t agora) {
  if (!mpuOk) return;
  if (micros() - tUltAmostraMpu < 2500) return;
  tUltAmostraMpu = micros();

  float ax, ay, az;
  if (!mpuLerG(ax, ay, az)) return;
  float mag = sqrtf(ax * ax + ay * ay + az * az);
  magMedia += 0.01f * (mag - magMedia);   // passa-baixa: componente estática
  float d = (mag - magMedia) * 1000.0f;   // mg
  somaQuad += (double)d * d; nVib++;

  if (agora - tVibJanela >= 500) {         // janela de 0,5 s
    vibRms = nVib ? sqrt(somaQuad / nVib) : 0;
    somaQuad = 0; nVib = 0; tVibJanela = agora;
    atualizarPressurizador(agora);
  }
}

// =========================================================
// Pressurizador e sessões
// =========================================================
void registrarPartida(uint32_t agora) {
  partidas[partidasIdx] = agora;
  partidasIdx = (partidasIdx + 1) % 64;
  if (partidasN < 64) partidasN++;
}

int partidasUltimaHora(uint32_t agora) {
  int n = 0;
  for (int i = 0; i < partidasN; i++) if (agora - partidas[i] <= 3600000UL) n++;
  return n;
}

void iniciarSessao(uint32_t agora) {
  emSessao = true;
  sessaoInicio = agora;
  sessaoPilhaMin = NAN;
  sessaoAcendeu = false;
  sessaoTsaidaMax = -1000;
  somaTin = somaTout = 0; nTemp = 0;
  somaTinAceso = somaToutAceso = 0; nAceso = 0;
  alarmeSemAquecSessao = false;
  bufIdx = 0; bufCheio = false;
  registrarPartida(agora);
  digitalWrite(PIN_LED, HIGH);
}

void publicarAlarme(const char* sub, bool v) {
  if (!mqtt.connected()) return;
  String t = String(BASE "/alarme/") + sub;
  mqtt.publish(t.c_str(), v ? "1" : "0", true);
}

void encerrarSessao(uint32_t agora) {
  emSessao = false;
  digitalWrite(PIN_LED, LOW);
  float dur = (agora - sessaoInicio) / 1000.0f;

  // A mínima só vale como "ignição" se o aquecedor acendeu nessa sessão
  if (sessaoAcendeu && !isnan(sessaoPilhaMin)) {
    pilhaMinUltima = sessaoPilhaMin;
    bool novo = pilhaMinUltima < cfg.pilha_alarme;
    if (novo != alarmePilha) { alarmePilha = novo; publicarAlarme("pilha_fraca", alarmePilha); }
  }
  if (sessaoAcendeu && alarmeSemAquec) {
    alarmeSemAquec = false; publicarAlarme("sem_aquecimento", false);
  }

  if (dur < cfg.min_sessao_s) return;

  float tinMed  = nTemp  ? somaTin / nTemp : NAN;
  float toutMed = nAceso ? somaToutAceso / nAceso : (nTemp ? somaTout / nTemp : NAN);
  float tinAc   = nAceso ? somaTinAceso / nAceso : tinMed;
  float litros  = cfg.vazao_lpm * dur / 60.0f;
  float energia = NAN;
  if (sessaoAcendeu && !isnan(toutMed) && !isnan(tinAc)) {
    energia = litros * 4.186f * (toutMed - tinAc) / 3600.0f;   // kWh (estimado)
  }

  char buf[400];
  snprintf(buf, sizeof(buf),
    "{\"tipo\":\"%s\",\"duracao_s\":%.0f,\"litros_est\":%.1f,"
    "\"t_entrada_med\":%s,\"t_saida_med\":%s,\"t_saida_max\":%s,"
    "\"energia_kwh_est\":%s,\"pilha_min_v\":%s,\"uptime_s\":%lu}",
    sessaoAcendeu ? "banho" : "agua_fria", dur, litros,
    isnan(tinAc) ? "null" : String(tinAc, 1).c_str(),
    isnan(toutMed) ? "null" : String(toutMed, 1).c_str(),
    sessaoTsaidaMax < -900 ? "null" : String(sessaoTsaidaMax, 1).c_str(),
    isnan(energia) ? "null" : String(energia, 3).c_str(),
    isnan(sessaoPilhaMin) ? "null" : String(sessaoPilhaMin, 3).c_str(),
    (unsigned long)(agora / 1000));
  if (mqtt.connected()) mqtt.publish(BASE "/evento/sessao", buf);
  Serial.printf("[SESSAO] %s\n", buf);
}

void atualizarPressurizador(uint32_t agora) {
  if (!pressurizador) {
    if (vibRms >= cfg.vib_on) {
      if (!tAcimaDesde) tAcimaDesde = agora;
      if (agora - tAcimaDesde >= cfg.t_on_s * 1000) {
        pressurizador = true; tAbaixoDesde = 0;
        iniciarSessao(agora);
      }
    } else tAcimaDesde = 0;
  } else {
    if (vibRms <= cfg.vib_off) {
      if (!tAbaixoDesde) tAbaixoDesde = agora;
      if (agora - tAbaixoDesde >= cfg.t_off_s * 1000) {
        pressurizador = false; tAcimaDesde = 0;
        encerrarSessao(agora);
      }
    } else tAbaixoDesde = 0;
  }
}

// =========================================================
// Pilha
// =========================================================
float lerPilhaV(int amostras) {
  uint32_t soma = 0;
  for (int i = 0; i < amostras; i++) soma += analogReadMilliVolts(PIN_PILHA);
  return (soma / (float)amostras) / 1000.0f * cfg.pilha_div;
}

// Durante a janela de ignição amostra a cada 5 ms (média móvel de 4) e guarda a mínima
void processarPilhaIgnicao(uint32_t agora) {
  if (!emSessao) return;
  if (agora - sessaoInicio > cfg.janela_ign_s * 1000) return;
  if (agora - tUltPilhaRapida < 5) return;
  tUltPilhaRapida = agora;
  bufPilha[bufIdx] = lerPilhaV(1);
  bufIdx = (bufIdx + 1) % 4;
  if (bufIdx == 0) bufCheio = true;
  if (!bufCheio) return;
  float m = (bufPilha[0] + bufPilha[1] + bufPilha[2] + bufPilha[3]) / 4.0f;
  if (isnan(sessaoPilhaMin) || m < sessaoPilhaMin) sessaoPilhaMin = m;
}

// =========================================================
// Temperaturas (conversão assíncrona, a cada 2 s)
// =========================================================
void iniciarSondas() {
  sondas.begin();
  sondas.setWaitForConversion(false);
  int total = sondas.getDeviceCount();
  nSondas = 0;
  for (int i = 0; i < total && nSondas < 2; i++) {
    if (sondas.getAddress(addr[nSondas], i)) {
      sondas.setResolution(addr[nSondas], 12);
      Serial.printf("DS18B20 #%d: ", nSondas);
      for (int b = 0; b < 8; b++) Serial.printf("%02X", addr[nSondas][b]);
      Serial.println();
      nSondas++;
    }
  }
  Serial.printf("%d sonda(s) encontrada(s). #0 = entrada, #1 = saida (inverta com cmd/sondas_inv).\n", nSondas);
}

void processarTemperaturas(uint32_t agora) {
  if (!tempPedida && agora - tUltTemp >= 2000) {
    sondas.requestTemperatures();
    tempPedida = true; tPedidoTemp = agora; tUltTemp = agora;
    return;
  }
  if (!tempPedida || agora - tPedidoTemp < 800) return;
  tempPedida = false;

  float t[2] = {NAN, NAN};
  for (int i = 0; i < nSondas; i++) {
    float v = sondas.getTempC(addr[i]);
    t[i] = (v == DEVICE_DISCONNECTED_C || v == 85.0f) ? NAN : v;  // 85 = leitura de power-on
  }
  bool inv = cfg.sondas_inv >= 0.5f;
  tEntrada = inv ? t[1] : t[0];
  tSaida   = inv ? t[0] : t[1];

  // Aquecedor aceso: saída bem acima da entrada (com histerese)
  if (!isnan(tEntrada) && !isnan(tSaida)) {
    float delta = tSaida - tEntrada;
    if (!aceso && emSessao && delta >= cfg.delta_aceso) aceso = true;
    else if (aceso && (delta < cfg.delta_aceso / 2 || !emSessao)) aceso = false;
  } else if (!emSessao) aceso = false;

  if (emSessao) {
    if (!isnan(tEntrada) && !isnan(tSaida)) {
      somaTin += tEntrada; somaTout += tSaida; nTemp++;
      if (aceso) { somaTinAceso += tEntrada; somaToutAceso += tSaida; nAceso++; }
    }
    if (!isnan(tSaida) && tSaida > sessaoTsaidaMax) sessaoTsaidaMax = tSaida;
    if (aceso) sessaoAcendeu = true;

    if (!sessaoAcendeu && !alarmeSemAquecSessao &&
        agora - sessaoInicio > cfg.sem_aquec_s * 1000) {
      alarmeSemAquecSessao = true;
      if (!alarmeSemAquec) { alarmeSemAquec = true; publicarAlarme("sem_aquecimento", true); }
    }
  }
}

// =========================================================
// MQTT
// =========================================================
void aoReceber(char* topic, byte* payload, unsigned int len) {
  String t(topic);
  String v; v.reserve(len);
  for (unsigned int i = 0; i < len; i++) v += (char)payload[i];
  v.trim();

  const String pref = BASE "/cmd/";
  if (!t.startsWith(pref)) return;
  String nome = t.substring(pref.length());

  if (nome == "reset_alarmes") {
    alarmePilha = false; alarmeSemAquec = false;
    publicarAlarme("pilha_fraca", false); publicarAlarme("sem_aquecimento", false);
    Serial.println("Alarmes resetados.");
    return;
  }
  if (nome == "reiniciar") { delay(200); ESP.restart(); }

  for (int i = 0; i < N_PARAMS; i++) {
    if (nome == PARAMS[i].nome) {
      float f = v.toFloat();
      if (v.length() == 0 || f < PARAMS[i].minv || f > PARAMS[i].maxv) {
        Serial.printf("cmd/%s: valor fora da faixa (%s)\n", PARAMS[i].nome, v.c_str());
        return;
      }
      *PARAMS[i].ptr = f;
      salvarParam(PARAMS[i].nome, f);
      Serial.printf("cmd/%s = %.3f (salvo)\n", PARAMS[i].nome, f);
      publicarConfig();
      return;
    }
  }
  Serial.printf("cmd desconhecido: %s\n", nome.c_str());
}

void manterMqtt(uint32_t agora) {
  if (WiFi.status() != WL_CONNECTED) return;
  if (mqtt.connected()) { mqtt.loop(); return; }
  if (agora - tUltMqttTentativa < 5000) return;
  tUltMqttTentativa = agora;

  String id = "aquecedor-" + WiFi.macAddress();
  id.replace(":", "");
  bool ok = strlen(MQTT_USER)
    ? mqtt.connect(id.c_str(), MQTT_USER, MQTT_PASS, BASE "/status", 1, true, "offline")
    : mqtt.connect(id.c_str(), BASE "/status", 1, true, "offline");
  if (!ok) { Serial.printf("MQTT falhou (rc=%d)\n", mqtt.state()); return; }

  Serial.println("MQTT conectado.");
  mqtt.publish(BASE "/status", "online", true);
  mqtt.subscribe(BASE "/cmd/#");
  publicarConfig();
  publicarAlarme("pilha_fraca", alarmePilha);
  publicarAlarme("sem_aquecimento", alarmeSemAquec);
}

String num(float v, int casas) { return isnan(v) ? String("null") : String(v, casas); }

void publicarTelemetria(uint32_t agora) {
  if (agora - tUltTelem < cfg.telem_s * 1000) return;
  tUltTelem = agora;

  if (!emSessao) pilhaV = lerPilhaV(32);   // repouso: fora da janela de ignição

  float delta = (!isnan(tEntrada) && !isnan(tSaida)) ? tSaida - tEntrada : NAN;
  String s = "{";
  s += "\"t_entrada\":" + num(tEntrada, 2);
  s += ",\"t_saida\":" + num(tSaida, 2);
  s += ",\"delta_t\":" + num(delta, 2);
  s += ",\"vib_rms_mg\":" + String(vibRms, 1);
  s += ",\"pressurizador\":" + String(pressurizador ? 1 : 0);
  s += ",\"aceso\":" + String(aceso ? 1 : 0);
  s += ",\"sessao_s\":" + String(emSessao ? (agora - sessaoInicio) / 1000 : 0);
  s += ",\"pilha_v\":" + num(pilhaV, 3);
  s += ",\"pilha_min_ignicao\":" + num(pilhaMinUltima, 3);
  s += ",\"partidas_hora\":" + String(partidasUltimaHora(agora));
  s += ",\"rssi\":" + String(WiFi.RSSI());
  s += ",\"uptime_s\":" + String(agora / 1000);
  s += ",\"mpu_ok\":" + String(mpuOk ? 1 : 0);
  s += ",\"sondas\":" + String(nSondas);
  s += "}";
  if (mqtt.connected()) mqtt.publish(BASE "/telemetria", s.c_str());
}

void imprimirBancada(uint32_t agora) {
  if (cfg.bancada < 0.5f || agora - tUltSerial < 1000) return;
  tUltSerial = agora;
  float pv = emSessao ? (bufCheio ? (bufPilha[0] + bufPilha[1] + bufPilha[2] + bufPilha[3]) / 4 : NAN)
                      : lerPilhaV(16);
  Serial.printf("vib=%6.1f mg | press=%d | aceso=%d | Tin=%6.2f | Tout=%6.2f | pilha=%.3f V | min_ign=%.3f | wifi=%d mqtt=%d\n",
                vibRms, pressurizador, aceso, tEntrada, tSaida, pv,
                emSessao ? sessaoPilhaMin : pilhaMinUltima,
                WiFi.status() == WL_CONNECTED, mqtt.connected());
}

// =========================================================
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n=== Monitor do Aquecedor ===");
  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, LOW);

  carregarConfig();

  Wire.begin(PIN_SDA, PIN_SCL, 400000);
  mpuOk = mpuIniciar();
  Serial.println(mpuOk ? "MPU-6050 ok." : "MPU-6050 NAO encontrado (confira SDA/SCL/3V3).");

  iniciarSondas();
  pinMode(PIN_PILHA, INPUT);
  pilhaV = lerPilhaV(32);

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(aoReceber);
  mqtt.setBufferSize(768);

  tVibJanela = millis();
}

void loop() {
  uint32_t agora = millis();
  processarVibracao(agora);
  processarPilhaIgnicao(agora);
  processarTemperaturas(agora);
  manterMqtt(agora);
  publicarTelemetria(agora);
  imprimirBancada(agora);
}
