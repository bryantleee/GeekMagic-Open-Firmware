// SPDX-License-Identifier: GPL-3.0-or-later
#include "cube/Weather.h"
#include "cube/ForecastHttp.h"
#include <cassert>
#include <iostream>
#include <string>
using namespace cube;

static size_t readResponse(const std::string &s) {
    size_t at=0;
    auto get=[&]() { return at==s.size() ? -1 : int(uint8_t(s[at++])); };
    char buf[1536];
    return forecastBody(get,buf,sizeof(buf));
}
int main(int argc,char **argv) {
    const char config[]=R"({"id":"weather","provider":"open-meteo","city":"SAMPLE","lat":40.7459,"lon":-73.9911,"unit":"F","interval":900,"art":26,"background":"#0c1832","rows":[["city",2,5,"#a4dfff"],["temp",5,132,"#ffffff"],["condition",3,180,"#fdbe00"],["range",2,206,"#ffffff"],["detail",1,229,"#ffffff"]]})";
    JsonDocument doc;
    auto valid=[&]() {
        WeatherLayout w;
        return layout(doc.as<JsonObjectConst>(),w);
    };
    assert(!deserializeJson(doc,config,DeserializationOption::NestingLimit(4)));
    WeatherLayout w;
    assert(layout(doc.as<JsonObjectConst>(),w));
    assert(w.count==5 && w.interval==900 && w.art==26 && w.unit=='F');
    assert(std::abs(w.lat-40.746)<.00001 && std::abs(w.lon+73.991)<.00001);
    for (const char *change : {R"({"provider":"other"})",R"({"url":"https://example.org"})",
         R"({"id":"my/other"})",R"({"city":"Bad\u0000City"})",R"({"unit":"K"})",R"({"lon":181})",
         R"({"lat":-95})",R"({"lat":"0"})",R"({"lat":false})",R"({"interval":899})",
         R"({"interval":86401})",R"({"background":"blue"})",R"({"rows":[]})",R"({"art":139})",
         R"({"rows":[["temp",0,1,"#eeeaff"]]})",R"({"rows":[["temp",2,238,"#ffffff"]]})",
         R"({"rows":[["script",2,10,"#ffffff"]]})"}) {
        JsonDocument patch;
        assert(!deserializeJson(patch,change));
        assert(!deserializeJson(doc,config));
        for (JsonPair kv: patch.as<JsonObject>()) doc[kv.key()]=kv.value();
        assert(!valid());
    }
    assert(!deserializeJson(doc,config));
    doc["id"]="another-layout";
    doc["art"]=-1;
    doc["interval"]=1800;
    assert(valid());
    JsonDocument payload;
    assert(!deserializeJson(payload,R"({"current_units":{"temperature_2m":"°F"},"current":{"time":"2026-12-20T15:00","weather_code":0,"temperature_2m":41.8,"relative_humidity_2m":70,"is_day":0},"daily":{"temperature_2m_min":[31],"temperature_2m_max":[52.3]}})"));
    Forecast result;
    auto parse=[&]() {return result.parse(payload.as<JsonObjectConst>(),w);};
    assert(parse() && result.icon==Icon::Moon);
    assert(!strcmp(result.fields[1],"42 F") && !strcmp(result.fields[4],"15:00  RH 70%"));
    payload["current"]["is_day"]=1;
    assert(parse() && result.icon==Icon::Sun);
    for (int code : {1,2,3,45,51,56,61,66,71,80,85,99}) {
        payload["current"]["weather_code"]=code;
        JsonDocument screen;
        assert(parse() && result.scene(w,screen));
        for (JsonObject row : screen["lines"].as<JsonArray>())
            assert(fits(row["text"],row["size"],row["y"]));
    }
    payload["current"]["weather_code"]=222;
    assert(!parse());
    payload["current"]["weather_code"]=0;
    payload["current"]["time"]="2026-12-20T25:00";
    assert(!parse());
    payload["current"]["time"]="2026-12-20T15:00";
    payload["current"]["temperature_2m"]=nullptr;
    assert(!parse());
    const std::string ok="HTTP/1.1 200 OK\r\nContent-Type: application/json; charset=utf-8\r\n";
    assert(readResponse(ok+"\r\n{}\n")==2);
    assert(readResponse(ok+"Content-Length: 2\r\n\r\n{}")==2);
    assert(!readResponse(ok+"Content-Length: 8\r\n\r\n{}"));
    assert(!readResponse("HTTP/1.1 302 Found\r\nContent-Type: application/json\r\n\r\n{}"));
    assert(!readResponse(ok+"Transfer-Encoding: chunked\r\n\r\n{}"));
    assert(!readResponse(ok+"Content-Encoding: gzip\r\n\r\n{}"));
    assert(!readResponse(ok+"\r\n{"+std::string(1535,' ')+"}"));
    if (argc==2) {
        std::string data((std::istreambuf_iterator<char>(std::cin)),{});
        size_t i=0;
        auto next=[&](){return i==data.size() ? -1 : int(uint8_t(data[i++]));};
        char buf[1536];
        size_t n=forecastBody(next,buf,sizeof(buf));
        assert(n && !deserializeJson(payload,buf,n) && parse());
        std::cout<<argv[1]<<" "<<result.fields[1]<<" "<<result.fields[2]<<" "<<result.fields[4]<<"\n";
    }
    std::cout<<"Layout, provider, schema, HTTP limits and forecast rendering passed\n";
}
