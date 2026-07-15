#include <fstream>

#include <Arduino.h>
#include "ESPAsyncWebServer.h"
#include "esp_partition.h"
#include <esp_log.h>
#include <esp32-hal-log.h>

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

int64_t first_chunk_time;
int64_t chunk_time_sum;
int32_t chunk_counter;

void logChunkTime(int64_t chunk_start_us, bool last){
    int64_t chunk_end_us = esp_timer_get_time();
    int64_t chunk_diff = chunk_end_us - chunk_start_us;
    // including this log, which is excecuted every chunk, the 'weight' / excecution time of each chunk increases by factor 5
    //ESP_LOGV("chunk", "Chunk %5lu took %llu us", chunk_counter, chunk_diff);
    chunk_time_sum += chunk_diff;
    ++chunk_counter;
    if(last || (chunk_counter % 500) == 0){
        //ESP_LOGV("chunk", "First chunk start: %llu, last chunk end %llu", first_chunk_time, chunk_end_us);
        int64_t total_time_passed = chunk_end_us - first_chunk_time;
        //ESP_LOGV("chunk", "Total time passed %llu, in %lu chunks spent %llu", total_time_passed, chunk_counter-1, chunk_time_sum);
        float percent = chunk_time_sum / (float) total_time_passed;
        int64_t average = chunk_time_sum / chunk_counter;
        ESP_LOGV("chunk", "time percent spent in chnks %f - average time in each chunk %llu - %llu", percent, average, esp_timer_get_time() - chunk_end_us);
    }
}

void setup()
{
    Serial.begin(115200);
    esp_log_level_set("*", (esp_log_level_t)CORE_DEBUG_LEVEL);

    Serial.println("Connecting Ethernet");
    ETH.begin(ETH_PHY_TYPE, ETH_PHY_ADDR, ETH_PHY_MDC, ETH_PHY_MDIO, ETH_PHY_POWER, ETH_CLK_MODE);
    while (!ETH.connected()){
        delay(50);
        Serial.print(".");
    }
    Serial.println("Ethernet connected");
    //delay(2000);
    Serial.print("Ethernet IP address: ");
    Serial.println(ETH);

    server.on("/partition", HTTP_GET, [](AsyncWebServerRequest *request) {
        int64_t part_start_us = esp_timer_get_time();
        ESP_LOGV("main", "Got partition request at %llu", part_start_us);
        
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

        chunk_counter = 0;
        chunk_time_sum = 0;
        AsyncWebServerResponse *response =
        request->beginChunkedResponse("application/octet-stream", [partition, raw](uint8_t *buffer, size_t maxLen, size_t index) -> size_t {
            int64_t chunk_start_us = esp_timer_get_time();
            if(chunk_counter == 0){
                first_chunk_time = chunk_start_us;
            }
            const size_t remaining = partition->size*4 - index;
            if (!remaining) {
                logChunkTime(chunk_start_us, remaining == 0);
                return 0;
            }
            const size_t start = index % partition->size;
            const size_t len = std::min(std::min(maxLen, remaining), static_cast<size_t>(partition->size) - start);
            if (raw && esp_partition_read_raw(partition, start, buffer, len) == ESP_OK) {
                logChunkTime(chunk_start_us, len == remaining);
                return len;
            }
            if (!raw && esp_partition_read(partition, start, buffer, len) == ESP_OK) {
                logChunkTime(chunk_start_us, len == remaining);
                return len;
            }
            logChunkTime(chunk_start_us, len == remaining);
            return 0;
        });

        response->addHeader("Content-Disposition", "attachment; filename=" + String(partition->label) + ".bin");
        response->setContentLength(partition->size*4);

        int64_t part_send_us = esp_timer_get_time();
        ESP_LOGV("main", "Time in partition callback until send %llu", part_send_us - part_start_us);
        request->send(response);
        int64_t part_end_us = esp_timer_get_time();
        ESP_LOGV("main", "Time in partition callback for sending %llu", part_end_us - part_send_us);
        ESP_LOGV("main", "Total Time in partition callback %llu", part_end_us - part_start_us);
    });

  server.begin();

  vTaskDelete(NULL);
}

void loop()
{
    delay(1);
}