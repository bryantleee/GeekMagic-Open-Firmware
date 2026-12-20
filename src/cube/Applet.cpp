// SPDX-License-Identifier: GPL-3.0-or-later
#include "cube/App.h"
#include "cube/Weather.h"
#include "cube/ForecastHttp.h"
#include "cube/WeatherRoots.h"
#include "display/DisplayManager.h"
#include "WeatherArt.h"
#include "DeviceIdentity.h"
#include <Crypto.h>
#include <LittleFS.h>
#include <WiFiClientSecureBearSSL.h>
#include <sntp.h>
#include <ctime>
#include <memory>

namespace cube {
namespace {
WeatherLayout plan;
const char *status = "off";
uint32_t since=0, waitMs=0, updates=0;
bool publicTime=false;
int tlsError=0;
char observed[6]{};
int lastIcon=-1;
uint32_t frameTime=0, framesDrawn=0;
unsigned phase=0;
uint16_t artBackground=0;
bool animating=false;
constexpr char path[]="/applet";
constexpr char temp[]="/applet.new";
constexpr char host[]="api.open-meteo.com";

// A private record, separate from the user-visible media directory. Serialize
// only a validated manifest. Readings and retry timers never wear the flash.
struct Saved {
    uint8_t salt[16], nonce[12], tag[16];
    char data[MAX_JSON+1];
};

bool savePlan(const JsonDocument &doc) {
    std::unique_ptr<Saved> record(new (std::nothrow) Saved{});
    if (!record || measureJson(doc) > MAX_JSON) return false;
    serializeJson(doc, record->data, sizeof(record->data));
    uint8_t key[32];
    memcpy_P(key,identity::SETTINGS_KEY,sizeof(key));
    ESP.random(record->salt,sizeof(record->salt));
    experimental::crypto::ChaCha20Poly1305::encrypt(
        record->data,sizeof(record->data),key,record->salt,sizeof(record->salt),record->nonce,record->tag);
    auto f=LittleFS.open(temp,"w");
    if (!f) return false;
    bool ok=f.write(reinterpret_cast<const uint8_t*>(record.get()),sizeof(Saved))==sizeof(Saved);
    f.close();
    if (ok && LittleFS.rename(temp,path)) return true;
    LittleFS.remove(temp);
    return false;
}

void schedule(const char *phase, uint32_t ms) {
    status=phase;
    since=millis();
    waitMs=ms;
}

void activate(const WeatherLayout &next, uint32_t delayMs) {
    cancelStartup();
    plan=next;
    animating=false;
    framesDrawn=0;
    updates=0;
    tlsError=0;
    schedule("queued",delayMs);
}

void drawIcon(unsigned frame) {
    const unsigned index=unsigned(lastIcon)*(artFrames+1)+frame;
    const auto end=pgm_read_word(artOffsets+index+1);
    for (unsigned i=pgm_read_word(artOffsets+index); i<end; ++i) {
        const auto *r=artRuns+4*i;
        const unsigned ink=pgm_read_byte(r+3);
        DisplayManager::getGfx()->fillRect(48+3*pgm_read_byte(r),plan.art+3*pgm_read_byte(r+1),
            3*pgm_read_byte(r+2),3,ink ? pgm_read_word(artPalette+ink) : artBackground);
    }
    ++framesDrawn;
}

void startIcon(Icon icon) {
    lastIcon=plan.art>=0 ? int(icon) : -1;
    animating=lastIcon>=0;
    if (!animating) return;
    // A legacy custom layout can place text in the sprite band. Preserve
    // its static rendering instead of erasing letters as the icon moves.
    for (unsigned i=0; i<plan.count; ++i) {
        const auto &row=plan.rows[i];
        if (row.y<plan.art+102 && row.y+8*row.size>plan.art) animating=false;
    }
    artBackground=uint16_t(color(plan.bg));
    phase=0;
    drawIcon(0);
    frameTime=millis();
}

void stepIcon() {
    const uint32_t now=millis();
    if (!animating || !elapsed(now,frameTime,artFrameMs)) return;
    // Deltas depend on the last displayed frame. Continue one frame at a
    // time after a blocking TLS request without skipping or replay bursts.
    frameTime=now;
    phase=phase%artFrames+1;
    drawIcon(phase);
}

constexpr size_t capacity=1536;
size_t download(char *data) {
    tlsError=0;
    BearSSL::X509List roots(ISRG_X2,sizeof(ISRG_X2));
    if (roots.getCount()!=1 || !roots.append(ISRG_X1,sizeof(ISRG_X1))) return 0;
    BearSSL::WiFiClientSecure client;
    client.setTrustAnchors(&roots);
    client.setX509Time(time(nullptr));
    if (!client.setSSLVersion(BR_TLS12,BR_TLS12)) return 0;
    client.setBufferSizes(16384,512);
    client.setTimeout(8000);
    if (!client.connect(host,443)) {
        tlsError=client.getLastSSLError();
        return 0;
    }
    // Numeric coordinates only. All other request bytes are fixed literals.
    char lat[16],lon[16];
    dtostrf(plan.lat,1,3,lat);
    dtostrf(plan.lon,1,3,lon);
    int length=snprintf_P(data,capacity,PSTR("GET /v1/forecast?latitude=%s&longitude=%s"
        "&current=temperature_2m,weather_code,relative_humidity_2m,is_day"
        "&daily=temperature_2m_max,temperature_2m_min&forecast_days=1&temperature_unit=%s"
        "&timezone=auto HTTP/1.0\r\nHost: api.open-meteo.com\r\n"
        "Accept: application/json\r\nAccept-Encoding: identity\r\n"
        "User-Agent: CubeDesk/1.0\r\nConnection: close\r\n\r\n"),
        lat,lon,plan.unit=='F' ? "fahrenheit" : "celsius");
    if (length<=0 || size_t(length)>=capacity ||
        client.write(reinterpret_cast<const uint8_t*>(data),length)!=size_t(length)) return 0;
    const uint32_t start=millis();
    auto next=[&]() -> int {
        while (!elapsed(millis(),start,8000)) {
            if (client.available()) return client.read();
            if (!client.connected()) return -1;
            delay(1);
        }
        return -2;
    };
    size_t n=forecastBody(next,data,capacity);
    client.stop(250);
    return n;
}

bool paint(char *data, size_t bytes) {
    Forecast values;
    {
        JsonDocument response;
        if (deserializeJson(response,data,bytes,DeserializationOption::NestingLimit(4)) ||
            !values.parse(response.as<JsonObjectConst>(),plan)) return false;
    }
    JsonDocument scene;
    if (!values.scene(plan,scene) || render(Op::Screen,scene)!=200) return false;
    startIcon(values.icon);
    strlcpy(observed,values.fields[5],sizeof(observed));
    return true;
}
} // namespace

void restoreApplet() {
    if (!mounted || !LittleFS.exists(path)) return;
    auto f=LittleFS.open(path,"r");
    if (!f || f.size()!=sizeof(Saved)) return;
    std::unique_ptr<Saved> record(new (std::nothrow) Saved{});
    if (!record || f.readBytes(reinterpret_cast<char*>(record.get()),sizeof(Saved))!=sizeof(Saved)) return;
    f.close();
    uint8_t key[32];
    memcpy_P(key,identity::SETTINGS_KEY,sizeof(key));
    if (!experimental::crypto::ChaCha20Poly1305::decrypt(
        record->data,sizeof(record->data),key,record->salt,sizeof(record->salt),record->nonce,record->tag)
        || record->data[MAX_JSON]) return;
    JsonDocument doc;
    WeatherLayout next;
    if (!deserializeJson(doc,record->data,DeserializationOption::NestingLimit(4)) &&
        layout(doc.as<JsonObjectConst>(),next)) activate(next,6500);
}

bool disableApplet() {
    if (publicTime) {
        sntp_stop();
        publicTime=false;
    }
    plan=WeatherLayout{};
    animating=false;
    updates=0;
    tlsError=0;
    schedule("off",0);
    return !mounted || !LittleFS.exists(path) || LittleFS.remove(path);
}

int configureApplet(JsonDocument &doc) {
    if (doc.size()==1 && doc["enabled"].is<bool>() && !doc["enabled"].as<bool>())
        return disableApplet() ? 200 : 500;
    WeatherLayout next;
    if (!layout(doc.as<JsonObjectConst>(),next)) return 400;
    if (!mounted) return 409;
    if (!savePlan(doc)) return 507;
    activate(next,1500);
    banner(plan.city,"Weather","Updating...");
    return 202;
}

void tickApplet(bool online) {
    if (!plan.id[0]) return;
    if (!online || !elapsed(millis(),since,waitMs)) {
        stepIcon();
        return;
    }
    animating=false;
    if (!settings.ntp[0] && !publicTime) {
        configTime(0,0,"time.cloudflare.com");
        publicTime=true;
    }
    if (time(nullptr)<1735689600) {
        if (strcmp(status,"waiting_time")) banner(plan.city,"Waiting for time","Check NTP");
        schedule("waiting_time",2000);
        return;
    }
    // Called only between controller connections. Release TLS state before
    // parsing JSON and rendering, and release the response after each poll.
    std::unique_ptr<char[]> data(new (std::nothrow) char[capacity]);
    const size_t n=data ? download(data.get()) : 0;
    if (!n || !paint(data.get(),n)) {
        const char *reason=tlsError ? "TLS error" : n ? "Forecast error" : "Network error";
        banner(plan.city,reason,"Retry in 5 min");
        schedule(tlsError ? "tls_error" : n ? "data_error" : "network_error",300000);
        return;
    }
    ++updates;
    schedule("updated",plan.interval*1000);
}

void appletState(JsonDocument &out) {
    out["providers"].to<JsonArray>().add("open-meteo");
    out["weather_animation"]=true;
    if (!plan.id[0]) return;
    auto a=out["applet"].to<JsonObject>();
    a["id"]=plan.id;
    a["provider"]="open-meteo";
    a["status"]=status;
    a["updates"]=updates;
    a["animating"]=animating;
    a["frames"]=framesDrawn;
    if (updates) {
        a["observed"]=observed;
        a["icon"]=lastIcon;
    }
    if (tlsError) a["tls_error"]=tlsError;
    const uint32_t delta=millis()-since;
    a["next_s"]=delta>=waitMs ? 0 : (waitMs-delta+999)/1000;
}
} // namespace cube
