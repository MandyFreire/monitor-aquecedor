# Comece aqui

Primeira vez por aqui? Calma, você não precisa entender o projeto inteiro para ver ele funcionando. São três níveis, e o primeiro não precisa de nenhuma peça.

| Nível | Tempo | Precisa de | O que você vê |
|---|---|---|---|
| 1. Só o computador | 40 min | Mosquitto, Node.js e UaExpert | Uma leitura inventada por você chegando como tag OPC UA |
| 2. Na bancada | Uma tarde | ESP32, sensores e protoboard | Temperatura e vibração de verdade, sem aquecedor |
| 3. No aquecedor | Depois da bancada | O kit montado e testado | O aquecedor da casa monitorado |

**Antes de tudo:** não abra o aquecedor e não mexa em nada do lado do gás. Este projeto só observa. Leia a seção de [Segurança](README.md#segurança) antes do nível 3, que ainda não foi feito nem por aqui.

**Quem é quem**

| Peça | Papel |
|---|---|
| ESP32 | Lê os sensores e publica os valores |
| Mosquitto | O correio: recebe as mensagens MQTT e entrega a quem pediu |
| Node-RED | Recebe as mensagens e as transforma em tags |
| UaExpert | Mostra as tags, como faria um supervisório |

## Nível 1. Só o computador

Os passos são para Windows.

1. Baixe o projeto. Quem usa Git faz `git clone https://github.com/MandyFreire/monitor-aquecedor.git`. Quem não usa clica em **Code** e depois em **Download ZIP** aqui no GitHub, e descompacta.
2. Siga a [seção 2 do README](README.md#2-pc-mosquitto-e-node-red-windows) para instalar o Mosquitto e o Node-RED, importar o fluxo e conectar o UaExpert. Pode pular a parte do firewall: ela só serve para o ESP32.
3. Agora finja que é o ESP32. Crie um arquivo `leitura.json` com este conteúdo:

   ```json
   {"t_entrada": 22.5, "t_saida": 41.0, "delta_t": 18.5, "vib_rms_mg": 35, "pressurizador": 1, "aceso": 1, "sessao_s": 120, "pilha_v": 2.9, "pilha_min_ignicao": 2.7}
   ```

4. Abra um terminal na pasta desse arquivo e publique:

   ```
   mosquitto_pub -h localhost -t casa/aquecedor/telemetria -f leitura.json
   ```

No UaExpert, em **Objects > Aquecedor > Medicoes**, `T_Saida` passa a 41 e `Pressurizador` a verdadeiro. Mude os números no arquivo e publique de novo.

**Agora o caminho de volta.** Em outro terminal, deixe rodando:

```
mosquitto_sub -h localhost -v -t "casa/aquecedor/cmd/#"
```

No UaExpert, escreva um valor em `Configuracao/vazao_lpm`. A mensagem que apareceria no ESP32 aparece no seu terminal.

## Nível 2. Na bancada

1. Separe os [materiais](README.md#materiais) e monte as [ligações](README.md#1-ligações).
2. Copie `config.exemplo.h` para `config.h`, preencha o Wi-Fi e o IP do computador e [grave o firmware](README.md#3-firmware). O `config.h` fica fora do Git.
3. Libere a porta 1883 no firewall do Windows, só para a rede local.
4. Siga o [roteiro de bancada](README.md#4-roteiro-de-bancada-antes-de-instalar). Um copo de água quente e um celular vibrando fazem o papel do aquecedor.

Comece só com as duas sondas de temperatura. É a parte já testada com hardware.

## Nível 3. No aquecedor

Só depois que a bancada funcionar. O passo a passo está em [Instalação e calibração no local](README.md#5-instalação-e-calibração-no-local).

## Deu ruim?

| Sintoma | O que fazer |
|---|---|
| `mosquitto_pub` não é reconhecido | Use o caminho completo, que costuma ser `"C:\Program Files\mosquitto\mosquitto_pub.exe"`. No PowerShell, coloque `&` antes das aspas |
| Porta 1883 em uso | O Mosquitto já está rodando como serviço do Windows. Para o nível 1, pode usar esse mesmo |
| Os valores não mudam no UaExpert | Confira no Node-RED se o nó MQTT mostra "connected" e se o nome do tópico está certo |
| O ESP32 não conecta | Veja [Problemas que apareceram](README.md#8-problemas-que-apareceram) |

## Por onde seguir

- [README.md](README.md), com as ligações, os tópicos MQTT e todas as tags
- [`node-red/opcua_address_space.js`](node-red/opcua_address_space.js), como as tags são criadas
- [`firmware/monitor_aquecedor/monitor_aquecedor.ino`](firmware/monitor_aquecedor/monitor_aquecedor.ino), o programa do ESP32
