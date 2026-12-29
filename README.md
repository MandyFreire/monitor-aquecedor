# Monitor do Aquecedor

**Primeira vez por aqui?** Comece pelo [COMECE_AQUI.md](COMECE_AQUI.md). Em cerca de 40 minutos, sem ESP32 e sem tocar no aquecedor, você vê o caminho do dado do MQTT até o OPC UA.

Monitor de aquecedor a gás com ESP32, MQTT, Node-RED e servidor OPC UA, sem furar nenhum cano.

O projeto foi pensado para responder, sem abrir o aquecedor:

- A água está saindo quente, e quanto ela esquenta entre a entrada e a saída?
- O pressurizador está ligado, e por quanto tempo?
- A pilha da ignição está ficando fraca?

As temperaturas são medidas por fora do cano, o pressurizador é detectado pela vibração e a pilha é lida por um divisor de tensão. Os dados saem por MQTT e ficam disponíveis como tags OPC UA, que um cliente como o UaExpert lê e ajusta.

```mermaid
flowchart TD
    S["Sensores"] --> E["ESP32"]
    E -->|"MQTT, Wi-Fi"| M["Mosquitto (PC)"]
    M --> N["Node-RED (PC)"]
    N -->|"OPC UA, porta 54845"| U["UaExpert ou supervisório"]
    U -.->|"escrita de parâmetros"| N
    N -.->|"comandos"| M
    M -.->|"MQTT"| E
```

## Situação atual

| Parte | Situação |
|---|---|
| Duas sondas DS18B20 | Testada com hardware |
| Wi-Fi, MQTT e Node-RED | Testada com hardware |
| Leitura e escrita por OPC UA | Testada, com leitura no UaExpert e escrita chegando ao ESP32 |
| Vibração (MPU-6050) | No código, ainda não testada com hardware |
| Tensão da pilha | No código, ainda não testada com hardware |
| Sessões, estimativas e alarmes | No código, dependem dos dois itens acima |
| Instalação no aquecedor | Ainda não feita |
| Elipse E3 | Ainda não testado |

## Segurança

- **Não abra o aquecedor e não mexa em nada do lado do gás.** A única ligação nele é nos terminais do suporte das pilhas.
- **Este projeto só monitora.** Ele não detecta vazamento de gás nem monóxido de carbono e não substitui detector, manutenção ou os dispositivos de segurança do aquecedor.
- **Use só na rede de casa.** O MQTT e o OPC UA estão sem senha e sem criptografia. Não exponha as portas 1883 e 54845 à internet.

## Sumário

1. [Ligações](#1-ligações)
2. [PC: Mosquitto e Node-RED (Windows)](#2-pc-mosquitto-e-node-red-windows)
3. [Firmware](#3-firmware)
4. [Roteiro de bancada](#4-roteiro-de-bancada-antes-de-instalar)
5. [Instalação e calibração no local](#5-instalação-e-calibração-no-local)
6. [Referência MQTT](#6-referência-mqtt)
7. [Tags OPC UA](#7-tags-opc-ua-objects--aquecedor)
8. [Problemas que apareceram](#8-problemas-que-apareceram)

## Materiais

| Item | Quantidade | Para quê |
|---|---|---|
| ESP32 DevKit (30 pinos) | 1 | Leitura dos sensores e envio por Wi-Fi |
| Sonda DS18B20 à prova d'água | 2 | Temperatura de entrada e de saída |
| Resistor de 4,7 kΩ | 1 | Pull-up do fio de dados das sondas |
| MPU-6050 | 1 | Vibração do pressurizador |
| Resistor de 100 kΩ | 2 | Divisor de tensão da pilha |
| Potenciômetro de 10 kΩ | 1 | Simular a pilha na bancada |
| Protoboard, jumpers e cabo USB de dados | | Montagem e gravação |

## Arquivos

| Arquivo | O que é |
|---|---|
| `firmware/monitor_aquecedor/monitor_aquecedor.ino` | Firmware do ESP32 |
| `firmware/monitor_aquecedor/config.exemplo.h` | Modelo do `config.h`, onde ficam Wi-Fi e IP do Mosquitto |
| `node-red/gerar_certificado.js` | Gera o certificado OPC UA e o fluxo com os caminhos do seu PC |
| `node-red/fluxo_aquecedor.json` | Fluxo do Node-RED (MQTT e servidor OPC UA) |
| `node-red/opcua_address_space.js` | Script do servidor OPC UA que já está dentro do fluxo, separado para leitura |
| `node-red/mosquitto_lan.conf` | Configuração do Mosquitto para aceitar o ESP32 pela rede |

**Versões usadas:** pacote esp32 4.0.0, PubSubClient 2.8, OneWire 2.3.8, DallasTemperature 4.1.0, Mosquitto 2.1.4, Node.js 26.15.1 e Node-RED 5.0.12, no Windows 10.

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

1. **Mosquitto:** instale pelo site oficial (mosquitto.org). A partir da versão 2.0 ele só aceita conexões locais se não houver configuração, então abra um terminal na pasta `node-red` deste projeto e use o `mosquitto_lan.conf`:

   ```
   mosquitto -c mosquitto_lan.conf -v
   ```

   Se o Mosquitto já estiver rodando como serviço do Windows, a porta 1883 estará ocupada. Nesse caso, copie as linhas do arquivo para o `mosquitto.conf` da instalação e reinicie o serviço. O arquivo deixa acesso anônimo, o que serve só para a rede de casa.
2. **Firewall do Windows:** libere a entrada na porta TCP 1883 (MQTT), só para a rede local e no perfil Particular. A 54845 (OPC UA) só precisa ser liberada se o cliente estiver em outro computador.
3. **Node-RED:** com o Node.js LTS instalado, rode `npm install -g --unsafe-perm node-red` e depois `node-red`. O editor abre em http://localhost:1880.
4. **Nó OPC UA:** na pasta `.node-red` do seu usuário, rode:

   ```
   npm install node-red-contrib-opcua-server-refresh@0.2.5 --ignore-scripts
   ```

   Depois, na pasta `node-red` deste projeto, gere o certificado e o arquivo `fluxo_local.json`:

   ```
   node gerar_certificado.js "C:\Users\SEU_USUARIO\.node-red"
   ```

   Reinicie o Node-RED no fim.
5. **Importar o fluxo:** Menu > Import > selecione `fluxo_local.json` (gerado no passo 4) > Deploy. A aba "Monitor do Aquecedor" deve mostrar o servidor como ativo e o aviso "Espaco de enderecos do Aquecedor criado".
6. **Cliente OPC UA:** no UaExpert, adicione o servidor `opc.tcp://localhost:54845/UA/NodeRED/Compact` (Security: None, anônimo). As tags ficam em Objects > Aquecedor.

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
- **Vazão (teste do balde):** abra o chuveiro como no uso normal, encha um balde por 1 minuto, meça os litros e grave em `vazao_lpm`.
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

## 8. Problemas que apareceram

| Sintoma | O que era ou o que resolveu |
|---|---|
| Só uma sonda encontrada | Conferir os fios. As duas ficam em paralelo no GPIO4, com um único resistor de 4,7 kΩ |
| O ESP32 não conecta no Wi-Fi com nome e senha certos | O nome da rede tinha apóstrofo curvo (’) e no código estava o reto ('). Copie o nome exatamente como a rede mostra |
| Wi-Fi conectado, mas `MQTT falhou (rc=-2)` | O ESP32 estava na rede de convidados, que provavelmente isola os aparelhos. Na rede principal funcionou. Vale conferir também o IP e o firewall |
| Erro ao instalar o nó OPC UA no Node 26 | O script de pós-instalação falha. Use `--ignore-scripts` e gere o certificado com `gerar_certificado.js` |
| O pacote esp32 não aparece na Arduino IDE | A causa não foi identificada. Pelo `arduino-cli`, o pacote apareceu e instalou |

## Licença

[MIT](LICENSE). Pode usar, adaptar e distribuir, mantendo o aviso de autoria.
