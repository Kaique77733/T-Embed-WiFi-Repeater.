# T-Embed WiFi Repeater — protótipo de desenvolvimento v0.2

Projeto-fonte para LILYGO T-Embed CC1101 / CC1101 Plus (ESP32-S3), pensado para ser instalado como aplicativo independente no Slot 3 do Loznoc Dual-Boot.

## O que está no protótipo

- Modo Wi-Fi simultâneo AP + STA (o ESP32-S3 conecta à rede principal e cria um ponto de acesso).
- Painel web em `http://192.168.4.1` para procurar redes, informar SSID/senha e ver o estado.
- Interface de estado na tela ST7789 e leitura básica do encoder.
- Armazenamento das credenciais em NVS (`Preferences`).
- Tentativa de habilitar NAPT e repassar o DNS da rede principal aos clientes.
- Tentativa de reconexão automática da rede principal.

## ATENÇÃO: ainda não é um firmware pronto para instalar

Este pacote é código-fonte. **Não contém um `.bin` compilado.** O ambiente desta preparação não possui PlatformIO/ESP-IDF nem as dependências baixadas; portanto, não foi possível compilar nem testar na placa.

Além disso, AP + STA por si só não compartilha internet. O ESP-IDF oficial demonstra o roteador NAT usando NAPT no SoftAP e a interface Station como rota padrão. Para isso, o lwIP do firmware precisa ter IPv4 forwarding/NAPT habilitados. A chamada `esp_netif_napt_enable()` só será funcional se o framework usado no build tiver esse recurso compilado. Confira `nat_enabled: true` no endpoint `/status` e faça um teste real de navegação antes de considerar o aparelho um repetidor.

A configuração NAPT pode variar entre versões do Arduino-ESP32/ESP-IDF. Não force uma instalação no Slot 3 até compilar e validar o binário para o particionamento do seu Loznoc.

## Hardware conhecido

- ESP32-S3, Wi-Fi 2,4 GHz 802.11 b/g/n.
- LCD ST7789, 320 × 170 em orientação paisagem.
- Encoder: GPIO4/GPIO5; botão central GPIO0; botão lateral GPIO6.
- LCD: MOSI 9, SCLK 11, CS 41, DC 16, backlight 21.
- GPIO15 habilita a alimentação compartilhada de periféricos.

A versão Plus pode incluir o módulo nRF24L01; ele não é usado pelo repetidor. O CC1101 é rádio Sub-GHz e também não participa do Wi-Fi. Na variante com antena externa Wi-Fi, a antena 2,4 GHz é a usada pelo ESP32-S3.

## Dependências

- PlatformIO
- Plataforma Espressif32 / Arduino-ESP32 compatível com `esp_netif_napt_enable`
- TFT_eSPI

## Configuração inicial

1. Compile o projeto para ESP32-S3 com Flash de 16 MB e PSRAM OPI.
2. Verifique que o tamanho do aplicativo final é menor que 4,5 MiB, limite do slot Loznoc.
3. Verifique no log de build que o lwIP foi compilado com NAPT/IPv4 forwarding.
4. Instale o `.bin` de aplicativo no Slot 3 pelo Loznoc.
5. Conecte o celular ao AP `T-Embed-Repeater` (senha inicial `EmbedSetup26`).
6. Abra `http://192.168.4.1`, configure a rede principal e troque a senha do AP.
7. Só considere o NAT funcional quando `/status` informar `nat_enabled: true` **e** um cliente conectado conseguir navegar.

## Referências técnicas

- Loznoc Dual-Boot: https://loznoc.github.io/dualboot/
- Código do launcher: https://github.com/loznoc/dualboot
- Exemplo oficial Espressif SoftAP + Station + NAPT: https://github.com/espressif/esp-idf/tree/master/examples/wifi/softap_sta
- Hardware e pinagem LILYGO: https://github.com/Xinyuan-LilyGO/T-Embed-CC1101

## Segurança

Use apenas redes que você administra ou tem autorização para repetir. O painel HTTP não usa TLS; faça a configuração somente enquanto estiver conectado ao ponto de acesso protegido do próprio dispositivo. Troque a senha inicial do ponto de acesso antes de uso regular.
