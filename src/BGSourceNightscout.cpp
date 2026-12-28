#include "BGSourceNightscout.h"

#include <ArduinoJson.h>
#include <Hash.h>
#include <StreamUtils.h>

#include "SettingsManager.h"
#include "globals.h"

void BGSourceNightscout::updateReadings(GlucoseReadings& readings) {
    auto baseUrl = SettingsManager.settings.nightscout_url;
    auto apiKey = SettingsManager.settings.nightscout_api_key;
    bool simplifiedApi = SettingsManager.settings.nightscout_simplified_api;

    const unsigned long long newestBefore = readings.empty() ? 0 : readings.back().epoch;
    updateReadings(baseUrl, apiKey, simplifiedApi, readings);

    // Treatments with each new reading, and at least every 5 minutes. The simplified API (xDrip+
    // Open Web Service and similar) has none.
    const bool newReading = !readings.empty() && readings.back().epoch != newestBefore;
    const unsigned long long now = ServerManager.getUtcEpoch();
    if (readsTreatments() && firstConnectionSuccess &&
        (newReading || now >= lastTreatmentsAttemptEpoch + 5 * 60)) {
        lastTreatmentsAttemptEpoch = now;
        const unsigned long long pumpBefore = pumpEpoch;
        updateTreatments(baseUrl, apiKey);
        // Only when the read had no newer one and the pump would otherwise count as lost or absent,
        // and not every 5 minutes: without a pump the answer stays the same.
        if (pumpEpoch == pumpBefore && pumpLink(pumpEpoch, now) != PumpLink::CONNECTED &&
            now >= lastPumpQueryEpoch + 15 * 60) {
            lastPumpQueryEpoch = now;
            updatePumpEpoch(baseUrl, apiKey);
        }
        updateSourceIob(baseUrl, apiKey);
    }
}

void BGSourceNightscout::updateSourceIob(String baseUrl, String apiKey) {
    LCBUrl url;
    if (!url.setUrl(baseUrl + "api/v1/devicestatus.json?count=1")) {
        return;
    }
    client->useHTTP10(true);
    const int responseCode = initiateCall(url, url.getScheme() == "https", apiKey);
    if (responseCode != HTTP_CODE_OK) {
        DEBUG_PRINTF("Error getting device status %d\n", responseCode);
        client->end();
        client->useHTTP10(false);
        return;
    }
    JsonDocument filter;
    filter[0]["glurooIob"] = true;
    filter[0]["openaps"]["iob"]["iob"] = true;
    filter[0]["loop"]["iob"]["iob"] = true;
    filter[0]["pump"]["iob"]["iob"] = true;
    filter[0]["pump"]["iob"]["bolusiob"] = true;
    JsonDocument doc;
    ReadBufferingStream bufferedStream(client->getStream(), 64);
    const DeserializationError error =
        deserializeJson(doc, bufferedStream, DeserializationOption::Filter(filter));
    client->end();
    client->useHTTP10(false);
    if (error || !doc.is<JsonArray>() || doc.as<JsonArray>().size() == 0) {
        return;
    }
    JsonObject status = doc[0];
    // Gluroo's own figure first; then a closed loop's, which counts basal too; then a pump's.
    JsonVariant candidates[] = {
        status["glurooIob"], status["loop"]["iob"]["iob"], status["openaps"]["iob"]["iob"],
        status["pump"]["iob"]["iob"], status["pump"]["iob"]["bolusiob"]};
    for (JsonVariant v : candidates) {
        if (v.is<float>()) {
            const float units = v.as<float>();
            if (units > -50 && units < 100) {
                // Below 0 (a closed loop's suspended basal) shows as 0.0.
                sourceIobCenti = units > 0 ? static_cast<int>(lroundf(units * 100)) : 0;
                sourceIobEpoch = ServerManager.getUtcEpoch();
                return;
            }
        }
    }
}

void BGSourceNightscout::updatePumpEpoch(String baseUrl, String apiKey) {
    LCBUrl url;
    if (!url.setUrl(baseUrl + "api/v1/treatments.json?find[eventType]=Temp%20Basal&count=1")) {
        return;
    }
    client->useHTTP10(true);
    const int responseCode = initiateCall(url, url.getScheme() == "https", apiKey);
    if (responseCode != HTTP_CODE_OK) {
        DEBUG_PRINTF("Error getting the newest temp basal %d\n", responseCode);
        client->end();
        client->useHTTP10(false);
        return;
    }
    JsonDocument filter;
    filter[0]["created_at"] = true;
    filter[0]["mills"] = true;
    filter[0]["eventType"] = true;
    JsonDocument doc;
    ReadBufferingStream bufferedStream(client->getStream(), 64);
    const DeserializationError error =
        deserializeJson(doc, bufferedStream, DeserializationOption::Filter(filter));
    client->end();
    client->useHTTP10(false);
    if (error || !doc.is<JsonArray>() || doc.as<JsonArray>().size() == 0) {
        return;
    }
    JsonObject item = doc[0];
    // A server that ignores the filter answers with its newest treatment of any kind.
    if (strcmp(item["eventType"] | "", "Temp Basal") != 0) {
        return;
    }
    const long long mills = item["mills"] | 0LL;
    const int64_t epoch =
        mills > 1000000000000LL ? mills / 1000 : parseIsoTime(item["created_at"] | "");
    if (epoch > 0 && static_cast<unsigned long long>(epoch) > pumpEpoch) {
        pumpEpoch = epoch;
    }
}

bool BGSourceNightscout::readsTreatments() const {
    const auto& face = SettingsManager.settings.face_graph_arrow;
    return (face.treatments || face.iob_screen) && !SettingsManager.settings.nightscout_simplified_api;
}

void BGSourceNightscout::updateTreatments(String baseUrl, String apiKey) {
    const unsigned long long now = ServerManager.getUtcEpoch();
    const time_t since = static_cast<time_t>(now - TREATMENT_SECONDS);
    struct tm sinceTm;
    gmtime_r(&since, &sinceTm);
    char sinceIso[24];
    strftime(sinceIso, sizeof sinceIso, "%Y-%m-%dT%H:%M:%SZ", &sinceTm);

    LCBUrl url;
    if (!url.setUrl(
            baseUrl + "api/v1/treatments.json?find[created_at][$gte]=" + sinceIso +
            "&count=" + String(MAX_TREATMENTS))) {
        return;
    }

    // HTTP/1.0 has no chunked encoding, so the response can be parsed straight from the connection
    // without holding the whole body in memory.
    client->useHTTP10(true);
    const int responseCode = initiateCall(url, url.getScheme() == "https", apiKey);
    if (responseCode != HTTP_CODE_OK) {
        DEBUG_PRINTF("Error getting treatments %d\n", responseCode);
        treatmentsStatus = "http_" + String(responseCode);
        client->end();
        client->useHTTP10(false);
        return;
    }

    JsonDocument filter;
    filter[0]["created_at"] = true;
    filter[0]["mills"] = true;
    filter[0]["date"] = true;
    filter[0]["insulin"] = true;
    filter[0]["carbs"] = true;
    filter[0]["eventType"] = true;
    filter[0]["automatic"] = true;
    JsonDocument doc;
    ReadBufferingStream bufferedStream(client->getStream(), 64);
    const DeserializationError error =
        deserializeJson(doc, bufferedStream, DeserializationOption::Filter(filter));
    client->end();
    client->useHTTP10(false);
    if (error || !doc.is<JsonArray>()) {
        DEBUG_PRINTF("Error reading treatments: %s\n", error.c_str());
        treatmentsStatus = "invalid_response";
        return;
    }

    TreatmentBuffer fresh;
    for (JsonObject item : doc.as<JsonArray>()) {
        Treatment t;
        // Nightscout gives `mills` or `date` in milliseconds; Gluroo and older uploaders only `created_at`.
        const long long mills = item["mills"] | 0LL;
        const long long date = item["date"] | 0LL;
        t.epoch = mills > 1000000000000LL   ? mills / 1000
                  : date > 1000000000000LL ? date / 1000
                                           : parseIsoTime(item["created_at"] | "");
        if (t.epoch == 0) {
            continue;
        }
        const float units = item["insulin"] | 0.0f;
        const float grams = item["carbs"] | 0.0f;
        if (units > 0 && units < 100) {
            t.insulinCenti = static_cast<uint16_t>(lroundf(units * 100));
        }
        if (grams > 0 && grams < 1000) {
            t.carbs = static_cast<uint16_t>(lroundf(grams));
        }
        const char* eventType = item["eventType"] | "";
        if (strcmp(eventType, "Temp Basal") == 0) {
            if (static_cast<unsigned long long>(t.epoch) > pumpEpoch) {
                pumpEpoch = t.epoch;
            }
            continue;
        }
        // A bolus reaching the source shows the pump's data gets through, as a Temp Basal does.
        if (t.insulinCenti > 0 && static_cast<unsigned long long>(t.epoch) > pumpEpoch &&
            static_cast<unsigned long long>(t.epoch) <= now) {
            pumpEpoch = t.epoch;
        }
        t.automatic = (item["automatic"] | false) || strstr(eventType, "Automatic") != nullptr ||
                      strstr(eventType, "SMB") != nullptr;
        fresh.add(t);
    }
    // The source is the record: a treatment deleted there disappears here too.
    treatments = fresh;
    treatmentsEpoch = now;
    treatmentsStatus = "ok";
    DEBUG_PRINTF("Treatments: %u in the last 6 hours\n", static_cast<unsigned>(treatments.size()));
}

void BGSourceNightscout::updateReadings(
    String baseUrl, String apiKey, bool simplifiedApi, GlucoseReadings& readings) {
    unsigned long long currentEpoch = ServerManager.getUtcEpoch();
    // set last epoch to now - 3 hours (we don't want to get too many readings)
    unsigned long long lastReadingEpoch = currentEpoch - BG_BACKFILL_SECONDS;
    // get last epoch from existing readings if it is newer than default one
    if (readings.size() > 0 && readings.back().epoch > lastReadingEpoch) {
        lastReadingEpoch = readings.back().epoch;
    }
#ifdef DEBUG_BG_SOURCE
    DEBUG_PRINTLN(
        "Updating NS values since epoch: " + String(lastReadingEpoch) + " (-" +
        String((currentEpoch - lastReadingEpoch) / 60) + "m)");
#endif
    // retrieve new readings until there are no new readings or until we reach
    // the point of now - 5 minutes (as we don't want readings from the future)
    do {
        // retrieve readings since lastReadingEpoch until lastReadingEpoch + 1 hour
        unsigned long long readToEpoch = lastReadingEpoch + 60 * 60;
        if (readToEpoch > currentEpoch) {
            readToEpoch = currentEpoch;
        }

        // retrieve readings starting from the last reading plus one second (to not include the existing
        // reading)
        std::list<GlucoseReading> retrievedReadings =
            retrieveReadings(baseUrl, apiKey, simplifiedApi, lastReadingEpoch + 1, readToEpoch, 30);

        // if we didn't get any readings and the last reading is older than now, try to get the last
        // readings this is the case when there are gaps in readings for more than one hour for e.g.
        // sensor change
        if (retrievedReadings.size() == 0 && readToEpoch < currentEpoch) {
            DEBUG_PRINTLN("Second try to get readings");
            retrievedReadings =
                retrieveReadings(baseUrl, apiKey, simplifiedApi, lastReadingEpoch + 1, currentEpoch, 30);
        }

#ifdef DEBUG_BG_SOURCE
        if (retrievedReadings.size() == 0) {
            DEBUG_PRINTLN("Retrieved no readings");
        } else {
            DEBUG_PRINTLN(
                "Retrieved readings: " + String(retrievedReadings.size()) +
                ", last reading epoch: " + String(retrievedReadings.back().epoch) + " (-" +
                String((currentEpoch - retrievedReadings.back().epoch) / 60) + "m)" +
                " Difference between first reading and last reading in minutes: " +
                String((retrievedReadings.back().epoch - retrievedReadings.front().epoch) / 60));
        }
#endif

        // Readings the clock already has are left out, because some servers (Gluroo) don't process
        // from-to in an expected way.
        if (readings.addAll(retrievedReadings) == 0) {
            DEBUG_PRINTLN("No new readings");
            break;
        }
        lastReadingEpoch = readings.back().epoch;

#ifdef DEBUG_BG_SOURCE
        DEBUG_PRINTLN(
            "Existing readings: " + String(readings.size()) +
            ", last reading epoch: " + String(lastReadingEpoch) +
            " Difference to now is: " + String((currentEpoch - lastReadingEpoch) / 60) + " minutes");
#endif

    } while (lastReadingEpoch < currentEpoch - 5 * 60);
}

std::list<GlucoseReading> BGSourceNightscout::retrieveReadings(
    String baseUrl, String apiKey, bool simplifiedApi, unsigned long long readingSinceEpoch,
    unsigned long long readingToEpoch, int numberOfvalues) {
    std::list<GlucoseReading> lastReadings;

    LCBUrl url = prepareUrl(baseUrl, readingSinceEpoch, readingToEpoch, numberOfvalues, simplifiedApi);
    bool ssl = url.getScheme() == "https";

#ifdef DEBUG_BG_SOURCE
    DEBUG_PRINTLN(ssl ? "SSL Active" : "No SSL")
#endif

    // HTTP/1.0, so the body arrives without chunk headers and is parsed as it is read: a whole
    // response held in memory would come on top of the TLS connection's buffers.
    client->useHTTP10(true);
    auto responseCode = initiateCall(url, ssl, apiKey);

    if (responseCode == HTTP_CODE_OK) {
        JsonDocument doc;

        JsonDocument filter;
        filter[0]["sgv"] = true;
        filter[0]["date"] = true;
        filter[0]["trend"] = true;
        filter[0]["direction"] = true;

        ReadBufferingStream bufferedStream(client->getStream(), 64);
        DeserializationError error =
            deserializeJson(doc, bufferedStream, DeserializationOption::Filter(filter));

        if (error) {
            DEBUG_PRINTF("Error deserializing NS response: %s\n", error.c_str());
            if (!firstConnectionSuccess) {
                status = "deserialization_error";
                DisplayManager.showFatalError(String("Invalid Nightscout response: ") + error.c_str());
            }

            client->end();
            client->useHTTP10(false);
            return lastReadings;
        }

        if (doc.is<JsonArray>()) {
            JsonArray jsonArray = doc.as<JsonArray>();
            for (JsonVariant v : jsonArray) {
                GlucoseReading reading;
                reading.sgv = v["sgv"].as<int>();
                reading.epoch = v["date"].as<unsigned long long>() / 1000;
                // sensor.epoch = v["mills"].as<unsigned long>();
                if (v["trend"].is<int>()) {
                    reading.trend = (BG_TREND)(v["trend"].as<int>());
                } else if (v["direction"].is<String>()) {
                    reading.trend = parseDirection(v["direction"].as<String>());
                } else {
                    reading.trend = BG_TREND::NONE;
                }

                lastReadings.push_front(reading);
            }

            firstConnectionSuccess = true;
            status = "connected";

            // Sort readings by epoch (no idea if they come sorted from the API)
            lastReadings.sort([](const GlucoseReading& a, const GlucoseReading& b) -> bool {
                return a.epoch < b.epoch;
            });

            if (lastReadings.size() == 0) {
#ifdef DEBUG_BG_SOURCE
                DEBUG_PRINTLN("No readings received");
#endif
            } else {
                String debugLog = "Received readings: ";
                for (auto& reading : lastReadings) {
                    debugLog += " " + String(reading.sgv) + " -" + String(reading.getSecondsAgo() / 60) +
                                "m " + toString(reading.trend) + ", ";
                }

                debugLog += "\n";
#ifdef DEBUG_BG_SOURCE
                DEBUG_PRINTLN(debugLog);
#endif
            }
        }
        ServerManager.failedAttempts = 0;  // Reset failed attempts counter
    } else {
        DEBUG_PRINTF("Error getting readings %d\n", responseCode);
        if (!firstConnectionSuccess) {
            status = "connection_error";
            String reason = String(responseCode);
            if (responseCode == HTTP_CODE_UNAUTHORIZED) {
                reason = "Missing API secret";
            } else if (responseCode == HTTP_CODE_FORBIDDEN) {
                reason = "Invalid API secret";
            }
            DisplayManager.showFatalError("Error connecting to Nightscout: " + reason);
        }
        if (responseCode == -1) {
            handleFailedAttempt();
        }
    }

    client->end();
    client->useHTTP10(false);
    return lastReadings;
}

LCBUrl BGSourceNightscout::prepareUrl(
    String baseUrl, unsigned long long readingSinceEpoch, unsigned long long readingToEpoch,
    int numberOfvalues, bool simplifiedApi) {
    unsigned long long currentEpoch = ServerManager.getUtcEpoch();

#ifdef DEBUG_BG_SOURCE
    DEBUG_PRINTLN(
        "Getting NS values. Reading since epoch: " + String(readingSinceEpoch) + " (-" +
        String((currentEpoch - readingSinceEpoch) / 60) + "m)" + ", number of values: " +
        String(numberOfvalues) + ", reading to epoch: " + String(readingToEpoch) + " (-" +
        String((currentEpoch - readingToEpoch) / 60) + "m)");
#endif

    if (baseUrl == "") {
        status = "not_configured";
        DisplayManager.showFatalError(
            "Nightscout clock is not configured, please go to http://" + ServerManager.myIP.toString() +
            "/ and configure the device");
    }

    LCBUrl url;
    String urlString;

    if (simplifiedApi) {
        // simplified API does not use from/to, just count of last readings.
        // We'll calculate the count based on readingSinceEpoch
        unsigned long long secondsDiff = currentEpoch - readingSinceEpoch;
        int count = secondsDiff / 5 / 60 + 1;  // assuming reading every 5 minutes
        urlString = String(baseUrl + "sgv.json?brief_mode=Y&count=" + String(count));
    } else {
        // Full-blown Nightscout API, supporting from/to parameters
        String sinceEpoch = String(readingSinceEpoch * 1000);
        String toEpoch = String(readingToEpoch * 1000);

        urlString = String(
            baseUrl + "api/v1/entries?find[date][$gt]=" + sinceEpoch + "&find[date][$lte]=" + toEpoch +
            "&count=" + numberOfvalues);
    }

#ifdef DEBUG_BG_SOURCE
    DEBUG_PRINTLN("URL: " + urlString)
#endif

    auto urlIsOk = url.setUrl(urlString);
    if (!urlIsOk) {
        status = "invalid_url";
        DisplayManager.showFatalError("Invalid Nightscout URL: " + urlString);
    }
    return url;
}

int BGSourceNightscout::initiateCall(LCBUrl url, bool ssl, String apiKey) {
    if (ssl) {
        client->begin(
            *wifiSecureClient, url.getHost(), url.getPort(),
            String("/") + url.getPath() + url.getAfterPath(), true);
    } else {
        client->begin(url.getHost(), url.getPort(), String("/") + url.getPath() + url.getAfterPath());
    }

    client->setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
    client->addHeader("Accept", "application/json");

    if (apiKey != "") {
        auto hashedApiKey = sha1(apiKey);
        client->addHeader("api-secret", hashedApiKey);
#ifdef DEBUG_BG_SOURCE
        DEBUG_PRINTLN("API Key: " + apiKey);
        DEBUG_PRINTLN("Hashed API Key: " + hashedApiKey);
#endif
    }

    logNetworkAndMemoryStats("before", "Nightscout");
    auto responseCode = client->GET();
    logNetworkAndMemoryStats("after", "Nightscout");
    return responseCode;
}
