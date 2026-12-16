#pragma once
#include "launcher.h"

#ifdef RECOMP_JIT
extern "C" int rt_jit_cached(const char *exe);       // host/jit.cpp
extern "C" void rt_jit_start(const char *exe);
extern "C" int rt_jit_poll(const char *exe, char *text, size_t size);
extern "C" int rt_jit_ensure(const char *exe);

// the settings window prepares the game code for the chosen exe (host/jit.cpp)
static const LauncherPrepare kPrepare = {
    [](const std::string &dir, const std::string &exePath) { rt_jit_start(ExeFor(dir, exePath).c_str()); },
    [](const std::string &dir, const std::string &exePath, std::string &text) {
        char buf[256];
        int state = rt_jit_poll(ExeFor(dir, exePath).c_str(), buf, sizeof buf);
        text = buf;
        return state;
    },
};
#endif
