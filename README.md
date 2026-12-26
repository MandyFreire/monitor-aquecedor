# Monitor do Aquecedor (ESP32 + MQTT + OPC UA)

Mede a temperatura de entrada e de saída do aquecedor por fora do cano, detecta o pressurizador ligado pela vibração, acompanha a pilha do aquecedor (inclusive a queda na ignição) e expõe tudo por MQTT e por um servidor OPC UA no Node-RED. Nenhum cano é furado.

```
ESP32 --MQTT--> Mosquitto (PC) --> Node-RED --OPC UA (porta 54845)--> UaExpert / Elipse E3
                                         ^                                   |
                                         +---- escrita OPC UA vira MQTT cmd -+
```

## Situação atual

- **Já testado com hardware real:** duas DS18B20, Wi-Fi, MQTT, Node-RED, leitura e escrita por OPC UA (UaExpert).
- **Ainda não testado com hardware:** MPU-6050 (vibração), divisor da pilha e tudo que depende deles (sessões, estimativas e alarmes).
- Ainda não instalado no aquecedor. O Elipse E3 também não foi testado.

## Conteúdo

| Arquivo | O que é |
|---|---|
| `firmware/monitor_aquecedor/monitor_aquecedor.ino` | Firmware do ESP32 (Arduino IDE) |
| `firmware/monitor_aquecedor/config.exemplo.h` | Modelo do `config.h`, onde ficam Wi-Fi e IP do Mosquitto |
| `node-red/gerar_certificado.js` | Gera o certificado OPC UA e o fluxo com os caminhos do seu PC |
| `node-red/fluxo_aquecedor.json` | Fluxo para importar no Node-RED (MQTT + servidor OPC UA) |
| `node-red/opcua_address_space.js` | O mesmo script do servidor OPC UA, separado para leitura |
| `node-red/mosquitto_lan.conf` | Configuração do Mosquitto para aceitar o ESP32 pela rede |

## 1. Ligações

| ESP32 | Liga em |
|---|---|
| 3V3 | VCC do MPU-6050, fio de alimentação das duas DS18B20, uma ponta do resistor 4k7 |
| GND | GND do MPU-6050, GND das duas DS18B20, resistor de baixo do divisor, negativo da pilha |
| GPIO4 | Dados das duas DS18B20 (em paralelo) + outra ponta do 4k7 |
| GPIO21 | SDA do MPU-6050 |
| GPIO22 | SCL do MPU-6050 |
| GPIO34 | Meio do divisor: positivo da pilha → 100k → GPIO34 → 100k → GND |

- Nas DS18B20 à prova d'água, as cores costumam ser vermelho (VDD), preto (GND) e amarelo (dados). Confira na embalagem, porque há variações.
- As duas sondas ficam no mesmo fio de dados. O firmware trata a primeira encontrada como entrada e a segunda como saída. Se ficar invertido, mande `1` em `casa/aquecedor/cmd/sondas_inv`.
- O divisor consome cerca de 15 µA da pilha do aquecedor (3 V / 200 kΩ), pouco perto da capacidade de uma pilha grande.
- Opcional: um capacitor de 100 nF entre GPIO34 e GND deixa a leitura da pilha mais estável.

## 2. PC: Mosquitto e Node-RED (Windows)

1. **Mosquitto:** instale pelo site oficial (mosquitto.org). A partir da versão 2.0 ele só aceita conexões locais se não houver configuração, então use o `mosquitto_lan.conf`:
   `mosquitto -c mosquitto_lan.conf -v`
   O arquivo deixa acesso anônimo, o que serve só para a rede de casa.
2. **Firewall do Windows:** libere a entrada nas portas TCP 1883 (MQTT) e 54845 (OPC UA, se for acessar de outro computador).
3. **Node-RED:** com o Node.js LTS instalado, rode `npm install -g --unsafe-perm node-red` e depois `node-red`. O editor abre em http://localhost:1880.
4. **Nó OPC UA:** na pasta `.node-red`, rode `npm install node-red-contrib-opcua-server-refresh@0.2.5 --ignore-scripts` (no Node 26 a instalação normal falhou). Depois, na pasta `node-red` deste projeto, rode `node gerar_certificado.js "<caminho da pasta .node-red>"` e reinicie o Node-RED. O script cria o certificado e o arquivo `fluxo_local.json`.
5. **Importar o fluxo:** Menu > Import > selecione `fluxo_local.json` (gerado no passo 4) > Deploy. A aba "Monitor do Aquecedor" deve mostrar o servidor como ativo e o aviso "Espaco de enderecos do Aquecedor criado".
6. **Cliente OPC UA:** no UaExpert, adicione o servidor `opc.tcp://localhost:54845` (Security: None, anônimo). As tags ficam em Objects > Aquecedor.

Os contadores `Banhos_Contador` e `Litros_Acumulados` ficam na memória do Node-RED e zeram quando ele reinicia. Para mantê-los, ative o armazenamento `localfilesystem` em `contextStorage` no `settings.js`.

## 3. Firmware

1. Arduino IDE > Preferências > URLs adicionais: `https://espressif.github.io/arduino-esp32/package_esp32_index.json`. Depois, Gerenciador de Placas > instale "esp32" (Espressif).
2. Gerenciador de Bibliotecas: **PubSubClient** (Nick O'Leary), **OneWire** (Paul Stoffregen), **DallasTemperature** (Miles Burton).
3. Copie `config.exemplo.h` para `config.h`, na mesma pasta, e preencha Wi-Fi, senha e o IP do PC (`MQTT_HOST`). O `config.h` está no `.gitignore`.
4. Placa "ESP32 Dev Module", monitor serial em 115200. Use um cabo USB de dados (cabo só de carga não grava).

## 4. Roteiro de bancada (antes de instalar)

O modo bancada vem ligado (`bancada = 1`) e imprime uma linha por segundo no monitor serial.

1. **Boot:** confira "MPU-6050 ok", "2 sonda(s) encontrada(s)" e "MQTT conectado".
2. **Temperaturas:** coloque uma sonda em água quente e a outra em água fria. Veja se `Tin` e `Tout` estão no lugar certo. Se estiverem trocadas, use `sondas_inv`.
3. **Vibração:** com o MPU parado, anote o `vib` de repouso. Cole o MPU num celular vibrando e anote o valor. Ajuste `vib_on` um pouco abaixo do valor vibrando e `vib_off` um pouco acima do repouso.
4. **Pilha simulada:** ligue as pontas do potenciômetro de 10k em 3V3 e GND e o cursor no lugar do positivo da pilha (topo do divisor). Gire e veja `pilha` acompanhar.
5. **Cenário completo de banho:**
   - Faça "vibrar" (sessão começa e o LED azul acende).
   - Mergulhe a sonda de saída na água quente para ela passar `delta_aceso` (8 °C) acima da de entrada. O status passa a `aceso=1`.
   - Nos primeiros 20 s, gire o potenciômetro para baixo e volte. É a "queda na ignição".
   - Pare a vibração. Em `casa/aquecedor/evento/sessao` sai o resumo com `tipo: banho` e `pilha_min_v`. Se a mínima ficou abaixo de `pilha_alarme`, `alarme/pilha_fraca` vai para 1.
6. **OPC UA:** no UaExpert, escreva um valor em `Configuracao/vazao_lpm` e confira no monitor serial a linha `cmd/vazao_lpm = ... (salvo)`.

## 5. Instalação e calibração no local

- **MPU-6050:** fita dupla-face firme na carcaça do pressurizador. A orientação não importa, porque o firmware usa a magnitude da aceleração. Refaça o ajuste de `vib_on` e `vib_off` com o pressurizador real.
- **Sondas:** abraçadeira no cano, a mais perto possível do aquecedor, coberta com isolante de tubo. Como medem a superfície do cano, leem um pouco abaixo da água. A energia calculada é uma estimativa.
- **Vazão (teste do balde):** abra o chuveiro como vocês costumam usar, encha um balde por 1 minuto, meça os litros e grave em `vazao_lpm`.
- **Divisor da pilha:** meça a pilha com o multímetro e compare com `pilha_v`. Novo `pilha_div` = `pilha_div` atual × (tensão do multímetro / tensão lida).
- **Limite da pilha:** o padrão de 2,3 V considera duas pilhas (3 V). Confira quantas pilhas o aquecedor usa e ajuste `pilha_alarme`. O melhor ajuste vem de observar a `pilha_min_ignicao` com pilhas novas e acompanhar a queda nas semanas seguintes.
- **Água fria:** se o pressurizador também atende torneiras de água fria, essas sessões saem como `tipo: agua_fria`. O alarme `sem_aquecimento` só aparece quando o uso passa de `sem_aquec_s` (60 s) sem a saída esquentar, e se apaga sozinho na próxima vez que o aquecedor acender.
- Depois de instalado, desligue o modo bancada: `casa/aquecedor/cmd/bancada` = `0`.

## 6. Referência MQTT

| Tópico | Conteúdo |
|---|---|
| `casa/aquecedor/status` | `online` / `offline` (retido, LWT) |
| `casa/aquecedor/telemetria` | JSON: t_entrada, t_saida, delta_t, vib_rms_mg, pressurizador, aceso, sessao_s, pilha_v, pilha_min_ignicao, partidas_hora, rssi, uptime_s, mpu_ok, sondas |
| `casa/aquecedor/evento/sessao` | JSON ao fim de cada uso: tipo, duracao_s, litros_est, t_entrada_med, t_saida_med, t_saida_max, energia_kwh_est, pilha_min_v |
| `casa/aquecedor/alarme/pilha_fraca` | `0` / `1` (retido) |
| `casa/aquecedor/alarme/sem_aquecimento` | `0` / `1` (retido) |
| `casa/aquecedor/cfg` | JSON com todos os parâmetros (retido) |
| `casa/aquecedor/cmd/<parametro>` | Escreva um número para ajustar. Também aceita `reset_alarmes` e `reiniciar` |

Parâmetros (salvos na flash do ESP32):

| Parâmetro | Padrão | Função |
|---|---|---|
| vib_on / vib_off | 20 / 10 mg | Limiares de vibração para ligado / desligado |
| t_on_s / t_off_s | 2 / 3 s | Tempo para confirmar ligado / desligado |
| vazao_lpm | 8 L/min | Vazão calibrada do chuveiro |
| delta_aceso | 8 °C | Saída menos entrada para considerar o aquecedor aceso |
| pilha_alarme | 2,3 V | Mínima na ignição abaixo disso ativa o alarme de pilha fraca |
| pilha_div | 2,0 | Razão do divisor (calibração) |
| janela_ign_s | 20 s | Janela após ligar em que a mínima é capturada |
| sem_aquec_s | 60 s | Uso sem aquecer além disso ativa o alarme |
| min_sessao_s | 10 s | Usos mais curtos não geram evento |
| telem_s | 5 s | Período da telemetria |
| sondas_inv | 0 | 1 troca entrada e saída |
| bancada | 1 | 1 imprime no serial a cada segundo |

## 7. Tags OPC UA (Objects > Aquecedor)

- **Medicoes:** Online, T_Entrada, T_Saida, Delta_T, Vibracao_mg, Pressurizador, Aceso, Sessao_s, Pilha_V, Pilha_Min_Ignicao_V, Partidas_Hora, RSSI
- **UltimaSessao:** Tipo, Duracao_s, Litros_Est, T_Entrada_Med, T_Saida_Med, T_Saida_Max, Energia_kWh_Est, Pilha_Min_V, Banhos_Contador, Litros_Acumulados
- **Alarmes:** Pilha_Fraca, Sem_Aquecimento
- **Configuracao (graváveis):** todos os parâmetros da tabela acima, mais Reset_Alarmes (escreva `true`)

NodeIds no formato `ns=1;s=Aquecedor.<Nome>`, por exemplo `ns=1;s=Aquecedor.T_Saida`. O servidor está sem segurança e com acesso anônimo, adequado só para a rede de casa.

## Segurança

Não abra o aquecedor e não mexa em nada do lado do gás. A única ligação nele é nos terminais do suporte das pilhas.
