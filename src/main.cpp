#include <fstream>

#include <Arduino.h>
#include "ESPAsyncWebServer.h"
#include "LittleFS.h"
#include "esp_partition.h"

#include "WiFi.h"

#if __has_include("WiFi_Credentials.h")
#include "WiFi_Credentials.h"
#else
#define WIFI_SSID
#define WIFI_PASS
#endif


#include <ETH.h>
#ifndef ETH_PHY_MDC
#define ETH_PHY_TYPE ETH_PHY_TLK110
#if CONFIG_IDF_TARGET_ESP32
#define ETH_PHY_ADDR 31
#define ETH_PHY_MDC 23
#define ETH_PHY_MDIO 18
#define ETH_PHY_POWER 17
#define ETH_CLK_MODE ETH_CLOCK_GPIO0_IN
#elif CONFIG_IDF_TARGET_ESP32P4
#define ETH_PHY_ADDR 1
#define ETH_PHY_MDC 31
#define ETH_PHY_MDIO 52
#define ETH_PHY_POWER 51
#define ETH_CLK_MODE EMAC_CLK_EXT_IN
#endif
#endif


#define LOG_EVERY 100000


static AsyncWebServer server(80);

const char* uploadPage =
  "<!DOCTYPE html><html><head><meta charset='utf-8'>"
  "<title>LittleFS Upload</title></head><body>"
  "<h2>Datei zu LittleFS hochladen</h2>"
  "<input type='file' id='file'>"
  "<button onclick='upload()'>Upload</button>"
  "<p id='status'></p>"
  "<script>"
  "async function upload(){"
    "const f=document.getElementById('file').files[0];"
    "const s=document.getElementById('status');"
    "if(!f){s.textContent='Keine Datei gewaehlt';return;}"
    "const fd=new FormData();"
    "fd.append('file',f,f.name);"
    "s.textContent='Upload laeuft...';"
    "try{"
      "const r=await fetch('/upload',{method:'POST',body:fd});"
      "const t=await r.text();"
      "s.textContent=r.ok?('OK: '+t):('Fehler '+r.status+': '+t);"
    "}catch(e){s.textContent='Netzwerkfehler: '+e;}"
  "}"
  "</script>"
  "</body></html>";

// AsyncWebServer-Upload-Callback: wird in Chunks aufgerufen
void handleUpload(AsyncWebServerRequest *request, const String &filename,
                  size_t index, uint8_t *data, size_t len, bool final) {
    std::string path = "/fs/";
    const char *fn = filename.c_str();
    if (*fn == '/') fn++;
    path += fn;

    std::ios::openmode mode = std::ios::binary;
    if (index == 0) {
        Serial.printf("Upload Start: %s\r\n", path.c_str());
    } else {
        mode |= std::ios::app;
    }

    std::ofstream file(path.c_str(), mode);
    if (!file) {
        Serial.printf("Failed to open %s\n", path.c_str());
        request->send(500, "text/plain", "Filed to get file context");
        return;
    }

    //file.seekp(index, std::ios::beg);                       // Offset = index
    file.write(reinterpret_cast<const char *>(data), len);
    file.close();

    if ((index + len) / LOG_EVERY > index / LOG_EVERY) {
        Serial.printf("Uploaded %u kB\r\n", (unsigned)(index + len)/1000);
    }

    if (final) {
        Serial.printf("Upload fertig: %u Bytes\r\n", (unsigned)(index + len));
    }
}

void setup()
{
    Serial.begin(115200);

    Serial.print("Connecting to ");
    Serial.println(WIFI_SSID);
    WiFi.mode(WIFI_MODE_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    while (WiFi.status() != WL_CONNECTED) {
        delay(500);
        Serial.print(".");
    }
    Serial.println("");
    Serial.println("WiFi connected.");
    Serial.println("WiFi IP address: ");
    Serial.println(WiFi.localIP());


    Serial.println("Connecting Ethernet");
    ETH.begin(ETH_PHY_TYPE, ETH_PHY_ADDR, ETH_PHY_MDC, ETH_PHY_MDIO, ETH_PHY_POWER, ETH_CLK_MODE);
    while (!ETH.connected()){
        delay(50);
        Serial.print(".");
    }
    Serial.println("Ethernet connected");
    delay(500);
    Serial.print("Ethernet IP address: ");
    Serial.println(ETH.localIP());
        

    LittleFS.begin(true, "/fs", 10u, "storage");

    server.on("/", HTTP_GET, [](AsyncWebServerRequest *request) {
        request->send(200, "text/html", uploadPage);
    });

    server.on("/upload", HTTP_POST,
        [](AsyncWebServerRequest *request) {
            request->send(200, "text/plain", "Upload OK");
        },
        handleUpload
    );

    server.on("/partition", HTTP_GET, [](AsyncWebServerRequest *request) {
        const AsyncWebParameter *pLabel = request->getParam("label");
        const AsyncWebParameter *pType = request->getParam("type");
        const AsyncWebParameter *pSubtype = request->getParam("subtype");
        const AsyncWebParameter *pRaw = request->getParam("raw");

        if (!pLabel && !pType && !pSubtype) {
            request->send(400, "text/plain", "Bad request: missing parameter");
            return;
        }

        esp_partition_type_t type = ESP_PARTITION_TYPE_ANY;
        esp_partition_subtype_t subtype = ESP_PARTITION_SUBTYPE_ANY;
        const char *label = nullptr;
        bool raw = true;

        if (pLabel) {
            label = pLabel->value().c_str();
        }

        if (pType) {
            type = (esp_partition_type_t)pType->value().toInt();
        }

        if (pSubtype) {
            subtype = (esp_partition_subtype_t)pSubtype->value().toInt();
        }

        if (pRaw && pRaw->value() == "false") {
            raw = false;
        }

        const esp_partition_t *partition = esp_partition_find_first(type, subtype, label);

        if (!partition) {
            request->send(404, "text/plain", "Partition not found");
            return;
        }

        AsyncWebServerResponse *response =
        request->beginChunkedResponse("application/octet-stream", [partition, raw](uint8_t *buffer, size_t maxLen, size_t index) -> size_t {
            const size_t remaining = partition->size*4 - index;
            if (!remaining) {
                return 0;
            }
            const size_t start = index % partition->size;
            const size_t len = std::min(std::min(maxLen, remaining), static_cast<size_t>(partition->size) - start);
            if (raw && esp_partition_read_raw(partition, start, buffer, len) == ESP_OK) {
                return len;
            }
            if (!raw && esp_partition_read(partition, start, buffer, len) == ESP_OK) {
                return len;
            }
            return 0;
        });

        response->addHeader("Content-Disposition", "attachment; filename=" + String(partition->label) + ".bin");
        response->setContentLength(partition->size*4);

        request->send(response);
    });

  server.begin();

  vTaskDelete(NULL);
}

void loop()
{
    delay(1);
}