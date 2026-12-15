#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <TFT_eSPI.h>
#include <esp_netif.h>
#include <esp_wifi.h>

// LILYGO T-Embed CC1101 / CC1101 Plus pin map from the manufacturer's repository.
static constexpr int PIN_PWR_EN = 15;
static constexpr int PIN_ENC_A = 4;
static constexpr int PIN_ENC_B = 5;
static constexpr int PIN_ENC_KEY = 0; // also BOOT
static constexpr int PIN_USER_KEY = 6;
static constexpr int PIN_LCD_BL = 21;

static const char *AP_SSID_DEFAULT = "T-Embed-Repeater";
static const char *AP_PASS_DEFAULT = "EmbedSetup26"; // troque no primeiro acesso
static const IPAddress AP_IP(192, 168, 4, 1);
static const IPAddress AP_GW(192, 168, 4, 1);
static const IPAddress AP_MASK(255, 255, 255, 0);

TFT_eSPI tft;
WebServer server(80);
Preferences prefs;

String upstreamSsid;
String upstreamPass;
String apSsid;
String apPass;
String lastStatus = "Aguardando configuracao";
bool naptEnabled = false;
unsigned long lastReconnectAttempt = 0;
unsigned long lastDraw = 0;
unsigned long lastUi = 0;
int menuIndex = 0;
int lastA = HIGH;
int lastB = HIGH;
bool lastKey = HIGH;

const char PAGE[] PROGMEM = R"HTML(
<!doctype html><html lang="pt-br"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>T-Embed Repeater</title>
<style>body{font:16px system-ui;background:#101820;color:#edf2f7;margin:0;padding:20px}main{max-width:560px;margin:auto}section{background:#1d2a35;border-radius:14px;padding:18px;margin:14px 0}h1{font-size:24px}label{display:block;margin:12px 0 5px}input{box-sizing:border-box;width:100%;padding:12px;border-radius:8px;border:1px solid #52616d;background:#0d151c;color:white}button{padding:12px 16px;border:0;border-radius:8px;background:#28a56a;color:#06140d;font-weight:700;margin:8px 5px 0 0}small,.muted{color:#aab7c4}.status{font-size:14px;white-space:pre-wrap}</style></head><body><main><h1> T-Embed WiFi Repeater</h1><p class="muted">Painel local de configuracao</p>
<section><h2>Estado</h2><div id="status" class="status">Carregando...</div><button onclick="refresh()">Atualizar</button><button onclick="scan()">Buscar redes</button><div id="nets"></div></section>
<section><h2>Rede de origem</h2><form method="post" action="/save"><label>Nome da rede (SSID)</label><input name="ssid" maxlength="32" required><label>Senha da rede</label><input name="pass" type="password" maxlength="63"><h2>Rede criada pelo T-Embed</h2><label>Nome da nova rede</label><input name="apssid" maxlength="32"><label>Senha da nova rede (min. 8 caracteres)</label><input name="appass" type="password" minlength="8" maxlength="63"><button type="submit">Salvar e conectar</button></form></section>
<p class="muted">Acesse http://192.168.4.1 enquanto estiver conectado ao Wi-Fi T-Embed-Repeater.</p></main>
<script>async function refresh(){let r=await fetch('/status');let j=await r.json();document.getElementById('status').textContent=JSON.stringify(j,null,2)}async function scan(){let e=document.getElementById('nets');e.textContent='Procurando...';let r=await fetch('/scan');let j=await r.json();e.innerHTML='';j.networks.forEach(n=>{let b=document.createElement('button');b.textContent=n.ssid+' ('+n.rssi+' dBm)';b.onclick=()=>document.querySelector('[name=ssid]').value=n.ssid;e.appendChild(b)})}refresh();setInterval(refresh,5000)</script></body></html>
)HTML";

String jsonEscape(const String &s) {
  String out; out.reserve(s.length() + 8);
  for (size_t i=0;i<s.length();i++) { char c=s[i]; if(c=='"'||c=='\\') out+='\\'; if(c=='\n') { out += "\\n"; continue; } out += c; }
  return out;
}

void drawScreen() {
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  tft.drawString("T-EMBED REPEATER", 8, 5, 2);
  tft.drawFastHLine(8, 25, 304, TFT_DARKGREY);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString(WiFi.status() == WL_CONNECTED ? "UPLINK: CONECTADO" : "UPLINK: AGUARDANDO", 8, 32, 2);
  tft.drawString("Rede: " + (upstreamSsid.length() ? upstreamSsid : String("nao configurada")), 8, 53, 2);
  tft.drawString("Sinal: " + String(WiFi.status()==WL_CONNECTED ? WiFi.RSSI() : 0) + " dBm", 8, 74, 2);
  tft.drawString("AP: " + apSsid, 8, 95, 2);
  tft.drawString("Clientes: " + String(WiFi.softAPgetStationNum()), 8, 116, 2);
  tft.setTextColor(naptEnabled ? TFT_GREEN : TFT_ORANGE, TFT_BLACK);
  tft.drawString(naptEnabled ? "NAT: ATIVO" : "NAT: NAO CONFIRMADO", 8, 137, 2);
  tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  tft.drawString("Painel: 192.168.4.1", 176, 155, 1);
}

void tryEnableNat() {
  naptEnabled = false;
#if defined(CONFIG_LWIP_IPV4_NAPT) && CONFIG_LWIP_IPV4_NAPT
  esp_netif_t *apNetif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  esp_netif_t *staNetif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  if (!apNetif || !staNetif) {
    lastStatus = "Interfaces Wi-Fi nao encontradas para NAT.";
    return;
  }

  // O STA deve ser a rota padrao para a internet.
  esp_netif_set_default_netif(staNetif);

  // Entrega aos clientes do AP o DNS recebido da rede principal.
  esp_netif_dns_info_t dns = {};
  if (esp_netif_get_dns_info(staNetif, ESP_NETIF_DNS_MAIN, &dns) == ESP_OK) {
    esp_netif_dhcps_stop(apNetif);
    esp_netif_dhcps_option(apNetif, ESP_NETIF_OP_SET,
                           ESP_NETIF_DOMAIN_NAME_SERVER, &dns, sizeof(dns));
    esp_netif_dhcps_start(apNetif);
  }

  if (esp_netif_napt_enable(apNetif) == ESP_OK) {
    naptEnabled = true;
    lastStatus = "NAT habilitado. Teste a internet em um cliente conectado ao AP.";
  } else {
    lastStatus = "Falha ao habilitar NAPT no AP.";
  }
#else
  lastStatus = "Este pacote Arduino nao confirma NAPT habilitado no lwIP. Nao e repetidor funcional ainda.";
#endif
}

void startAccessPoint() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAPConfig(AP_IP, AP_GW, AP_MASK);
  bool ok = WiFi.softAP(apSsid.c_str(), apPass.c_str(), 1, false, 4);
  Serial.printf("AP %s: %s\n", apSsid.c_str(), ok ? "iniciado" : "falhou");
}

void connectUpstream() {
  if (upstreamSsid.isEmpty()) { lastStatus = "Configure a rede de origem no painel web."; return; }
  lastStatus = "Conectando a rede de origem...";
  WiFi.begin(upstreamSsid.c_str(), upstreamPass.c_str());
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 18000) {
    delay(250);
    yield();
  }
  if (WiFi.status() == WL_CONNECTED) {
    lastStatus = "Conectado. IP de origem: " + WiFi.localIP().toString();
    tryEnableNat();
  } else lastStatus = "Falha ao conectar. Verifique SSID e senha.";
}

void handleStatus() {
  String s = "{";
  s += "\"upstream_connected\":" + String(WiFi.status()==WL_CONNECTED ? "true":"false");
  s += ",\"upstream_ssid\":\"" + jsonEscape(upstreamSsid) + "\"";
  s += ",\"rssi_dbm\":" + String(WiFi.status()==WL_CONNECTED ? WiFi.RSSI() : 0);
  s += ",\"upstream_ip\":\"" + WiFi.localIP().toString() + "\"";
  s += ",\"ap_ssid\":\"" + jsonEscape(apSsid) + "\"";
  s += ",\"ap_ip\":\"192.168.4.1\"";
  s += ",\"clients\":" + String(WiFi.softAPgetStationNum());
  s += ",\"nat_enabled\":" + String(naptEnabled ? "true":"false");
  s += ",\"message\":\"" + jsonEscape(lastStatus) + "\"}";
  server.send(200, "application/json", s);
}

void handleScan() {
  int count = WiFi.scanNetworks(false, true);
  String out = "{\"networks\":[";
  for (int i=0;i<count;i++) {
    if (i) out += ",";
    out += "{\"ssid\":\"" + jsonEscape(WiFi.SSID(i)) + "\",\"rssi\":" + String(WiFi.RSSI(i)) + ",\"secure\":" + String(WiFi.encryptionType(i)==WIFI_AUTH_OPEN ? "false":"true") + "}";
  }
  out += "]}";
  WiFi.scanDelete();
  server.send(200, "application/json", out);
}

void handleSave() {
  String ssid = server.arg("ssid");
  String pass = server.arg("pass");
  String newApSsid = server.arg("apssid");
  String newApPass = server.arg("appass");
  if (ssid.length() == 0 || (newApPass.length() && newApPass.length() < 8)) {
    server.send(400, "text/plain", "SSID obrigatorio; senha do AP precisa ter ao menos 8 caracteres."); return;
  }
  upstreamSsid = ssid; upstreamPass = pass;
  if (newApSsid.length()) apSsid = newApSsid;
  if (newApPass.length()) apPass = newApPass;
  prefs.putString("sta_ssid", upstreamSsid); prefs.putString("sta_pass", upstreamPass);
  prefs.putString("ap_ssid", apSsid); prefs.putString("ap_pass", apPass);
  server.send(200, "text/html", "<meta charset='utf-8'><h2>Configuracao salva.</h2><p>O equipamento vai reiniciar.</p>");
  delay(700); ESP.restart();
}

void setupWeb() {
  server.on("/", HTTP_GET, [](){ server.send_P(200, "text/html", PAGE); });
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/scan", HTTP_GET, handleScan);
  server.on("/save", HTTP_POST, handleSave);
  server.onNotFound([](){ server.send(404, "text/plain", "Nao encontrado"); });
  server.begin();
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_PWR_EN, OUTPUT); digitalWrite(PIN_PWR_EN, HIGH);
  pinMode(PIN_LCD_BL, OUTPUT); digitalWrite(PIN_LCD_BL, HIGH);
  pinMode(PIN_ENC_A, INPUT_PULLUP); pinMode(PIN_ENC_B, INPUT_PULLUP);
  pinMode(PIN_ENC_KEY, INPUT_PULLUP); pinMode(PIN_USER_KEY, INPUT_PULLUP);
  tft.init(); tft.setRotation(1); tft.fillScreen(TFT_BLACK);
  prefs.begin("t-embed-rpt", false);
  upstreamSsid = prefs.getString("sta_ssid", "");
  upstreamPass = prefs.getString("sta_pass", "");
  apSsid = prefs.getString("ap_ssid", AP_SSID_DEFAULT);
  apPass = prefs.getString("ap_pass", AP_PASS_DEFAULT);
  startAccessPoint();
  setupWeb();
  drawScreen();
  if (upstreamSsid.length()) connectUpstream();
  drawScreen();
}

void loop() {
  server.handleClient();
  int a = digitalRead(PIN_ENC_A), b = digitalRead(PIN_ENC_B);
  if (a != lastA && a == LOW) { menuIndex = (menuIndex + (b != a ? 1 : 2)) % 3; drawScreen(); }
  lastA = a; lastB = b;
  bool key = digitalRead(PIN_ENC_KEY);
  if (lastKey == HIGH && key == LOW) {
    if (menuIndex == 0) { WiFi.disconnect(); connectUpstream(); }
    else if (menuIndex == 1) { handleScan(); lastStatus = "Busca de redes executada pelo painel web."; }
    else { lastStatus = "Painel de configuracao: http://192.168.4.1"; }
    drawScreen();
  }
  lastKey = key;
  if (WiFi.status() == WL_CONNECTED && !naptEnabled) tryEnableNat();
  if (WiFi.status() != WL_CONNECTED && upstreamSsid.length() && millis() - lastReconnectAttempt > 15000) {
    lastReconnectAttempt = millis();
    WiFi.begin(upstreamSsid.c_str(), upstreamPass.c_str());
    lastStatus = "Tentando reconectar a rede principal...";
  }
  if (millis() - lastUi > 2000) { lastUi = millis(); drawScreen(); }
  delay(5);
}
