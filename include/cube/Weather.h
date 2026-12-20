// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <ArduinoJson.h>
#include <cmath>
#include <cstdio>
#include "cube/Policy.h"

namespace cube {
struct WeatherLayout {
    char id[33]{}, city[21]{}, bg[8]{}, unit{};
    float lat{}, lon{};
    uint32_t interval{};
    int art = -1;
    struct Row {
        char ink[8]{};
        uint8_t field{}, size{}, y{};
    } rows[6]{};
    uint8_t count{};
};

inline bool ascii(JsonVariantConst v, size_t limit) {
    const char *s = v.as<const char*>();
    if (!s || !*s || strlen(s) > limit || strlen(s) != v.as<JsonString>().size()) return false;
    for (; *s; ++s) if (*s < 32 || *s > 126) return false;
    return true;
}

inline bool bounded(JsonVariantConst v, double limit) {
    return v.is<double>() && std::isfinite(v.as<double>()) && std::abs(v.as<double>()) <= limit;
}

inline bool layout(JsonObjectConst o, WeatherLayout &w) {
    // Exact key count and mandatory fields. No URL, query string, headers,
    // credentials or expressions can be supplied by the manifest.
    if (o.size() != 10 || !ascii(o["provider"], 10) || o["provider"] != "open-meteo" ||
        !ascii(o["id"],32) || !ascii(o["city"],20) || !ascii(o["unit"],1) ||
        !(o["unit"] == "C" || o["unit"] == "F") ||
        !bounded(o["lat"],90) || !bounded(o["lon"],180) ||
        !o["interval"].is<uint32_t>() || o["interval"] < 900 || o["interval"] > 86400 ||
        !ascii(o["background"],7) || color(o["background"]) < 0 ||
        !o["art"].is<int>() || o["art"].as<int>() < -1 || o["art"].as<int>() > 138) return false;
    const char *id = o["id"];
    if (*id < 'a' || *id > 'z') return false;
    for (const char *c=id; *c; ++c) {
        if (!(*c >= 'a' && *c <= 'z') && !(*c >= '0' && *c <= '9') && *c != '-') return false;
    }
    strcpy(w.id,id);
    strcpy(w.city,o["city"].as<const char*>());
    strcpy(w.bg,o["background"].as<const char*>());
    w.lat = round(o["lat"].as<double>() * 1000) / 1000;
    w.lon = round(o["lon"].as<double>() * 1000) / 1000;
    w.unit = o["unit"].as<const char*>()[0];
    w.interval = o["interval"];
    w.art = o["art"];
    JsonArrayConst rows = o["rows"];
    if (rows.size() < 1 || rows.size() > 6) return false;
    w.count = 0;
    for (JsonArrayConst row : rows) {
        if (row.size() != 4 || !ascii(row[0],9) || !row[1].is<int>() || !row[2].is<int>() ||
            !fits("x",row[1],row[2]) || !ascii(row[3],7) || color(row[3]) < 0) return false;
        const char *keys[] = {"city","temp","condition","range","detail","stamp"};
        unsigned i = 0;
        while (i < 6 && row[0] != keys[i]) ++i;
        if (i == 6) return false;
        auto &r=w.rows[w.count++];
        r.field=i;
        r.size=row[1];
        r.y=row[2];
        strcpy(r.ink,row[3].as<const char*>());
    }
    return true;
}

enum class Icon : uint8_t { Sun, Moon, Fair, Night, Cloud, Fog, Rain, Snow, Storm };

struct Forecast {
    char fields[6][24]{};
    Icon icon{};
    bool parse(JsonObjectConst data, const WeatherLayout &w) {
        JsonObjectConst now=data["current"], day=data["daily"];
        JsonVariantConst hi=day["temperature_2m_max"][0], lo=day["temperature_2m_min"][0];
        if (!bounded(hi,200) || !bounded(lo,200) || hi.as<float>() < lo.as<float>() ||
            !bounded(now["temperature_2m"],200) || !now["relative_humidity_2m"].is<uint8_t>() ||
            now["relative_humidity_2m"] > 100 || !now["weather_code"].is<uint8_t>() ||
            !now["is_day"].is<uint8_t>() || now["is_day"] > 1 || !ascii(now["time"],16) ||
            data["current_units"]["temperature_2m"] != (w.unit=='F' ? "\xc2\xb0" "F" : "\xc2\xb0" "C"))
            return false;
        const char *stamp=now["time"];
        if (strlen(stamp)!=16 || stamp[10]!='T' || stamp[13]!=':' ||
            stamp[11]>'2' || (stamp[11]=='2' && stamp[12]>'3') || stamp[14]>'5') return false;
        for (int i : {11,12,14,15}) if (stamp[i]<'0' || stamp[i]>'9') return false;
        const bool light=now["is_day"] == 1;
        const char *condition=nullptr;
        switch (now["weather_code"].as<int>()) {
            case 0: condition="Clear"; icon=light?Icon::Sun:Icon::Moon; break;
            case 1: case 2:
                condition=now["weather_code"]==1 ? "Mostly clear" : "Partly cloudy";
                icon=light?Icon::Fair:Icon::Night; break;
            case 3: condition="Overcast"; icon=Icon::Cloud; break;
            case 45: case 48: condition="Fog"; icon=Icon::Fog; break;
            case 51: case 53: case 55: condition="Drizzle"; icon=Icon::Rain; break;
            case 56: case 57: condition="Freezing drizzle"; icon=Icon::Rain; break;
            case 61: case 63: case 65: condition="Rain"; icon=Icon::Rain; break;
            case 66: case 67: condition="Freezing rain"; icon=Icon::Rain; break;
            case 71: case 73: case 75: case 77: condition="Snow"; icon=Icon::Snow; break;
            case 80: case 81: case 82: condition="Rain showers"; icon=Icon::Rain; break;
            case 85: case 86: condition="Snow showers"; icon=Icon::Snow; break;
            case 95: case 96: case 99: condition="Thunderstorm"; icon=Icon::Storm; break;
            default: return false;
        }
        strcpy(fields[0],w.city);
        snprintf(fields[1],24,"%d %c",int(lround(now["temperature_2m"].as<double>())),w.unit);
        strcpy(fields[2],condition);
        snprintf(fields[3],24,"Hi %d   Lo %d",int(lround(hi.as<double>())),int(lround(lo.as<double>())));
        snprintf(fields[4],24,"%.5s  RH %d%%",stamp+11,now["relative_humidity_2m"].as<int>());
        strcpy(fields[5],stamp+11);
        return true;
    }

    bool scene(const WeatherLayout &w, JsonDocument &out) const {
        out["background"]=w.bg;
        auto lines=out["lines"].to<JsonArray>();
        for (uint8_t i=0; i<w.count; i++) {
            const auto &r=w.rows[i];
            const char *s=fields[r.field];
            auto row=lines.add<JsonObject>();
            row["color"]=r.ink;
            row["text"]=s;
            row["size"]=strlen(s)*r.size>40 ? 40/strlen(s) : r.size;
            row["y"]=r.y;
        }
        return !out.overflowed();
    }
};
} // namespace cube
