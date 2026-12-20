// SPDX-License-Identifier: GPL-3.0-or-later
// Test the real scheduler and HTTP client code. Hardware, time, TLS and
// persistence are fakes. The hardware test exercises the actual connection.
#include <cassert>
#include <cstdio>
#include <ctime>
#include <map>
#include <memory>
#include <string>
#include "cube/Weather.h"

#define PROGMEM
#define memcpy_P memcpy
#define PSTR(s) s
#define snprintf_P snprintf
#define pgm_read_byte(p) (*(p))
#define pgm_read_word(p) (*(p))
#define BR_TLS12 0x0303
#define strlcpy(dst,src,n) snprintf(dst,n,"%s",src)

static uint32_t ticks=UINT32_MAX-60000;
static bool synced=false, ntp=false, connectOK=true;
static unsigned fetches=0, frames=0, writes=0, blocks=0;
static time_t fakeTime(time_t *) { return synced ? 1800000000 : 0; }
static uint32_t millis() { return ticks; }
static void delay(uint32_t ms) { ticks+=ms; }
static void dtostrf(double v, int, int, char *out) { snprintf(out,16,"%.3f",v); }
static void configTime(int,int,const char *name) {
    assert(!ntp && !strcmp(name,"time.cloudflare.com"));
    ntp=true;
}
static void sntp_stop() { ntp=false; }
namespace identity { const uint8_t SETTINGS_KEY[32]{}; }
namespace experimental::crypto::ChaCha20Poly1305 {
    void encrypt(...) {}
    bool decrypt(...) { return true; }
}
struct Random { void random(uint8_t *,size_t) {} } ESP;
struct File {
    std::string &bytes;
    explicit operator bool() const { return true; }
    void close() {}
    size_t size() const { return bytes.size(); }
    size_t write(const uint8_t *p,size_t n) {
        ++writes;
        bytes.assign(reinterpret_cast<const char*>(p),n);
        return n;
    }
    size_t readBytes(char *p,size_t n) {
        assert(size()==n);
        memcpy(p,bytes.data(),n);
        return n;
    }
};
struct Disk {
    std::map<std::string,std::string> files;
    bool exists(const char *name) { return files.count(name); }
    bool remove(const char *name) { return files.erase(name); }
    bool rename(const char *a,const char *b) { files[b]=files[a]; return remove(a); }
    File open(const char *name,const char *) { return {files[name]}; }
} LittleFS;
namespace DisplayManager {
    struct Graphics {
        void fillRect(int x,int y,int w,int h,uint16_t) {
            assert(x>=0 && y>=0 && x+w<=240 && y+h<=240);
            ++blocks;
        }
    } graphics;
    Graphics *getGfx() { return &graphics; }
}
namespace cube {
    bool mounted=true;
    struct Settings { char ntp[16]{}; } settings;
    void cancelStartup() {}
    void banner(const char *,const char *,const char *) {}
    int render(Op op, JsonDocument &doc) {
        assert(op==Op::Screen && doc["lines"][0]["text"]=="42 F");
        ++frames;
        return 200;
    }
}
namespace BearSSL {
struct X509List {
    X509List(const uint8_t *,size_t) {}
    int getCount() { return 1; }
    bool append(const uint8_t *,size_t) { return true; }
};
struct WiFiClientSecure {
    bool trust=false, validTime=false;
    std::string data;
    size_t at=0;
    void setTrustAnchors(X509List *roots) { trust=roots!=nullptr; }
    void setX509Time(time_t t) { validTime=t==1800000000; }
    bool setSSLVersion(int low,int high) { return low==BR_TLS12 && low==high; }
    void setBufferSizes(int,int) {}
    void setTimeout(int) {}
    bool connect(const char *name,int port) {
        assert(!strcmp(name,"api.open-meteo.com") && port==443 && trust && validTime);
        ++fetches;
        return connectOK;
    }
    int getLastSSLError() { return 42; }
    size_t write(const uint8_t *bytes,size_t n) {
        assert(connectOK);
        std::string s(reinterpret_cast<const char*>(bytes),n);
        assert(s.find("GET /v1/forecast?latitude=36.600&longitude=-121.890&")==0);
        assert(s.find("HTTP/1.0\r\nHost: api.open-meteo.com\r\n")!=s.npos);
        assert(s.find("SECRET")==s.npos && s.find("Authorization")==s.npos);
        data="HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n\r\n"
            R"({"current_units":{"temperature_2m":"°F"},"current":{"time":"2026-12-20T15:00","weather_code":1,"temperature_2m":42,"relative_humidity_2m":70,"is_day":1},"daily":{"temperature_2m_min":[31],"temperature_2m_max":[52]}})";
        return n;
    }
    bool connected() { return at<data.size(); }
    bool available() { return connected(); }
    int read() { return uint8_t(data.at(at++)); }
    void stop(int) {}
};
}
#define time fakeTime
#include "../src/cube/Applet.cpp"
#undef time

int main() {
    using namespace cube;
    auto tick=[](uint32_t ms) { ticks+=ms; tickApplet(); };
    JsonDocument cfg;
    assert(!deserializeJson(cfg,R"({"id":"weather","provider":"open-meteo","city":"SECRET","lat":36.6,"lon":-121.89,"unit":"F","interval":900,"art":26,"background":"#071c32","rows":[["temp",5,132,"#ffffff"]]})"));
    restoreApplet();
    tick(10000);
    assert(!ntp && !fetches);
    assert(configureApplet(cfg)==202 && writes==1);
    tick(1500);
    assert(ntp && !fetches);
    synced=true;
    tick(2000);
    assert(fetches==1 && frames==1 && blocks);
    tick(899999);
    assert(fetches==1);
    tick(1); // Crosses millis() rollover.
    assert(fetches==2 && frames==2 && writes==1);
    connectOK=false;
    tick(900000);
    JsonDocument out;
    appletState(out);
    assert(out["applet"]["status"]=="tls_error" && out["applet"]["updates"]==2);
    connectOK=true;
    tick(299999);
    assert(fetches==3 && frames==2);
    tick(1);
    assert(fetches==4 && frames==3 && writes==1);
    restoreApplet();
    tick(6499);
    assert(fetches==4);
    tick(1);
    assert(fetches==5 && writes==1);
    JsonDocument off;
    off["enabled"]=false;
    assert(configureApplet(off)==200);
    restoreApplet();
    tick(900000);
    assert(!ntp && fetches==5 && LittleFS.files.empty());
    strcpy(settings.ntp,"192.168.1.2");
    cfg["id"]="second-layout";
    cfg["art"]=-1;
    cfg["interval"]=1800;
    unsigned oldBlocks=blocks;
    assert(configureApplet(cfg)==202);
    tick(1500);
    tick(1799999);
    assert(!ntp && fetches==6 && blocks==oldBlocks);
    tick(1);
    assert(fetches==7 && writes==2);
    puts("Autonomous fetch, retry, timer rollover, persistence, stop and second layout passed");
}
