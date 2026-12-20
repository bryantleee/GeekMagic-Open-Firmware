// SPDX-License-Identifier: GPL-3.0-or-later
#include "cube/Startup.h"
#include <cassert>
#include <iostream>
#include <string>
#include <map>

struct Memory {
    std::map<std::string,std::string> records;
    int writes = 0;
    bool failWrite = false, failRename = false;
    struct File {
        std::string *data;
        bool fail;
        explicit operator bool() const {return data;}
        size_t size() {return data->size();}
        size_t readBytes(char *p, size_t n) {memcpy(p,data->data(),n);return n;}
        size_t write(const uint8_t *p,size_t n) {
            if (fail) return 0;
            data->assign(reinterpret_cast<const char*>(p),n);
            return n;
        }
        void close() {}
    };
    File open(const char *path,const char *mode) {
        if (*mode == 'w') ++writes;
        else if (!exists(path)) return {nullptr,false};
        return {&records[path],failWrite};
    }
    bool exists(const char *path) {return records.count(path);}
    bool remove(const char *path) {return records.erase(path);}
    bool rename(const char *from,const char *to) {
        if (failRename) return false;
        records[to] = records[from];
        return remove(from);
    }
};

int main() {
    cube::PlaybackRetry retry;
    assert(retry.ready(0));
    assert(retry.defer(0xfffffff0) && !retry.ready(0) && retry.ready(350));
    assert(retry.defer(350) && !retry.ready(1549) && retry.ready(1550));
    assert(!retry.defer(1550));
    retry.reset();
    assert(retry.ready(1551) && retry.defer(1551));
    Memory fs;
    cube::Startup pick;
    pick.read(fs);
    assert(!*pick.name && !pick.due(30000));
    assert(!pick.save(fs,"../bad.gif"));
    assert(pick.save(fs,"orbit.gif") && pick.save(fs,"orbit.gif") && fs.writes==1);
    fs.failWrite=true;
    assert(!pick.save(fs,"bad.gif"));
    fs.failWrite=false; fs.failRename=true;
    assert(!pick.save(fs,"bad.gif"));
    cube::Startup boot;
    boot.read(fs);
    assert(!strcmp(boot.name,"orbit.gif"));
    boot.arm(0xffffff00,6000);
    assert(!boot.due(0x10) && boot.due(6000) && !boot.due(12000));
    boot.arm(100,6000);
    assert(boot.save(fs,"") && !boot.due(6100) && fs.records.empty());
    for (const auto &bad : {std::string("../a.gif"),std::string(40,'z'),std::string("a.gif\0bad",9)}) {
        fs.records["/startup"]=bad;
        boot.read(fs);boot.arm(0,15);
        assert(!*boot.name && !boot.due(17));
    }
    std::cout<<"Startup selection, failed writes, timer wrap, cancellation and corrupt names passed\n";
}
