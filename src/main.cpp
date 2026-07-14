#include <fstream>

#include <Arduino.h>
#include "ESPAsyncWebServer.h"
#include "esp_partition.h"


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


static AsyncWebServer server(80);

void setup()
{
    Serial.begin(115200);

    Serial.println("Connecting Ethernet");
    ETH.begin(ETH_PHY_TYPE, ETH_PHY_ADDR, ETH_PHY_MDC, ETH_PHY_MDIO, ETH_PHY_POWER, ETH_CLK_MODE);
    while (!ETH.connected()){
        delay(50);
        Serial.print(".");
    }
    Serial.println("Ethernet connected");
    delay(500);
    Serial.print("Ethernet IP address: ");
    Serial.println(ETH);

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